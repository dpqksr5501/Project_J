#include "Animation/Project_JAnimNode_AttackRecovery.h"

#include "Animation/AnimInstanceProxy.h"
#include "Animation/Project_JBiomechanicalRecovery.h"
#include "Animation/Project_JGuidedArmSolver.h"
#include "Misc/MemStack.h"
#include "TwoBoneIK.h"

using namespace Project_J::Animation;
using namespace Project_J::Animation::BioRecovery;

namespace
{
	// Internal physics solver constants (not exposed as micro-tuning DA noise)
	constexpr float DefaultDeadBlendHalfLife = 0.11f;
	constexpr float MovingLowerSpineCoupling = 0.45f;
	constexpr float GoalFilterTauSeconds = 0.036f;
	constexpr float TargetFilterTauSeconds = 0.075f;
	constexpr float LowerReleaseBlendTime = 0.22f;

	void SolveLegIK(FCSPose<FCompactPose>& Component, const TStaticArray<FCompactPoseBoneIndex, 3>& Leg,
		const FVector& GoalPos, const FQuat& GoalRot, const FVector& ForwardAxis, const FVector& RightAxis,
		const FVector* BlendFromPole, float PoleBlendAlpha,
		bool bIsRightLeg, float BlendWeight, TArray<FBoneTransform, TInlineAllocator<6>>& OutTransforms)
	{
		if (BlendWeight <= UE_SMALL_NUMBER) { return; }
		const FTransform OrigThigh = Component.GetComponentSpaceTransform(Leg[0]);
		const FTransform OrigCalf = Component.GetComponentSpaceTransform(Leg[1]);
		const FTransform OrigFoot = Component.GetComponentSpaceTransform(Leg[2]);

		FTransform Thigh = OrigThigh;
		FTransform Calf = OrigCalf;
		FTransform Foot = OrigFoot;

		const FVector ThighPos = Thigh.GetLocation();
		const FVector CalfPos = Calf.GetLocation();
		const FVector FootPos = Foot.GetLocation();

		const FVector Axis = (FootPos - ThighPos).GetSafeNormal();
		FVector RawBend = (CalfPos - ThighPos) - Axis * FVector::DotProduct(CalfPos - ThighPos, Axis);
		const double OutSign = bIsRightLeg ? 1.0 : -1.0;
		const FVector AnatomicalKneePole = (ForwardAxis * 0.92 + RightAxis * (OutSign * 0.24)).GetSafeNormal();
		FVector StartPole = RawBend.Normalize() ? RawBend : AnatomicalKneePole;
		if (BlendFromPole && !BlendFromPole->IsNearlyZero())
		{
			StartPole = BlendFromPole->GetSafeNormal();
		}
		FVector Pole = FMath::Lerp(StartPole, AnatomicalKneePole, FMath::Clamp(PoleBlendAlpha, 0.f, 1.f)).GetSafeNormal();
		if (Pole.IsNearlyZero() || FVector::DotProduct(Pole, ForwardAxis) < 0.05)
		{
			Pole = AnatomicalKneePole;
		}
		AnimationCore::SolveTwoBoneIK(Thigh, Calf, Foot, CalfPos + Pole * 100.0, GoalPos, false, 1.0, 1.0);
		Foot.SetRotation(EnsureSameHemisphere(GoalRot.GetNormalized(), OrigFoot.GetRotation()));

		if (BlendWeight < 1.f - UE_SMALL_NUMBER)
		{
			Thigh.Blend(OrigThigh, Thigh, BlendWeight);
			Calf.Blend(OrigCalf, Calf, BlendWeight);
			Foot.Blend(OrigFoot, Foot, BlendWeight);
		}

		OutTransforms.Emplace(Leg[0], Thigh);
		OutTransforms.Emplace(Leg[1], Calf);
		OutTransforms.Emplace(Leg[2], Foot);
	}
}

void FProject_JAnimNode_AttackRecovery::ResetRecoveryState()
{
	CapturedVisit = INDEX_NONE;
	bHasVelocitySample = false;
	bLowerBodyReleased = false;
	Duration = 0.f;
	UpperDuration = 0.f;
	LowerProgress = 0.f;
	UpperProgress = 0.f;
	LowerBodyWeight = 0.f;
	SwingFootIndex = 0;
	bHasAnchorTorsoForward = false;
	bArmDepartCaptured = false;
	bHasSmoothedArmTarget = false;
	bHasFilteredLiveTargets = false;
	bRecoveryBypassedAlreadyIdle = false;
	PrimaryArmBendState.Reset();
}

void FProject_JAnimNode_AttackRecovery::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	SourcePose.Initialize(Context);
	ResetRecoveryState();
	bHasCachedIdle = false;
	CachedIdleStyleKey = 0;
	CastBraceWeight = 0.f;
	CastWalkSpineWeight = 0.f;
	ActiveCastVisit = INDEX_NONE;
}

void FProject_JAnimNode_AttackRecovery::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
	SourcePose.CacheBones(Context);
	const FBoneContainer& Bones = Context.AnimInstanceProxy->GetRequiredBones();
	const auto Resolve = [&Bones](const TCHAR* Name)
	{
		FBoneReference Bone(Name);
		Bone.Initialize(Bones);
		return Bone.GetCompactPoseIndex(Bones);
	};

	const TCHAR* Names[] = {
		TEXT("spine_01"), TEXT("spine_02"), TEXT("spine_03"), TEXT("spine_04"), TEXT("spine_05"), TEXT("neck_01"),
		TEXT("clavicle_l"), TEXT("clavicle_r"),
		TEXT("upperarm_l"), TEXT("upperarm_r"),
		TEXT("lowerarm_l"), TEXT("lowerarm_r"),
		TEXT("hand_l"), TEXT("hand_r")
	};
	static_assert(UE_ARRAY_COUNT(Names) == UpperJointCount);
	for (int32 Index = 0; Index < UpperJointCount; ++Index)
	{
		Joints[Index] = Resolve(Names[Index]);
	}
	// Resolve highest available chest spine bone (supports both 5-spine UE5 Manny/Quinn and 3-spine custom rigs!)
	TopSpineBone = (Joints[4] != INDEX_NONE) ? Joints[4] : ((Joints[3] != INDEX_NONE) ? Joints[3] : Joints[2]);

	Hip = Resolve(TEXT("pelvis"));
	Legs[0] = { Resolve(TEXT("thigh_l")), Resolve(TEXT("calf_l")), Resolve(TEXT("foot_l")) };
	Legs[1] = { Resolve(TEXT("thigh_r")), Resolve(TEXT("calf_r")), Resolve(TEXT("foot_r")) };
	Arms[0] = { Joints[UpperArmStartIdx], Joints[LowerArmStartIdx], Joints[HandStartIdx] };         // upperarm_l, lowerarm_l, hand_l
	Arms[1] = { Joints[UpperArmStartIdx + 1], Joints[LowerArmStartIdx + 1], Joints[HandStartIdx + 1] }; // upperarm_r, lowerarm_r, hand_r

	bHaveFeet = Hip != INDEX_NONE;
	for (const auto& Leg : Legs)
	{
		bHaveFeet &= Leg[0] != INDEX_NONE && Leg[1] != INDEX_NONE && Leg[2] != INDEX_NONE
			&& Bones.GetParentBoneIndex(Leg[0]) == Hip
			&& Bones.GetParentBoneIndex(Leg[1]) == Leg[0]
			&& Bones.GetParentBoneIndex(Leg[2]) == Leg[1];
	}
	bHaveArms = true;
	for (const auto& Arm : Arms)
	{
		bHaveArms &= Arm[0] != INDEX_NONE && Arm[1] != INDEX_NONE && Arm[2] != INDEX_NONE
			&& Bones.GetParentBoneIndex(Arm[1]) == Arm[0]
			&& Bones.GetParentBoneIndex(Arm[2]) == Arm[1];
	}

	FMemMark Mark(FMemStack::Get());
	FCompactPose Reference;
	Reference.ResetToRefPose(Bones);
	for (int32 Index = 0; Index < UpperJointCount; ++Index)
	{
		RefLocalRot[Index] = Joints[Index] != INDEX_NONE ? Reference[Joints[Index]].GetRotation().GetNormalized() : FQuat::Identity;
		PrevSolvedLocalRot[Index] = RefLocalRot[Index];
	}

	FCSPose<FCompactPose> RefCS;
	RefCS.InitPose(MoveTemp(Reference));
	RefUpAxis = FVector(0.0, 0.0, 1.0);
	if (bHaveArms)
	{
		const FVector ShL = RefCS.GetComponentSpaceTransform(Arms[0][0]).GetLocation();
		const FVector ShR = RefCS.GetComponentSpaceTransform(Arms[1][0]).GetLocation();
		RefRightAxis = (ShR - ShL);
		RefRightAxis.Z = 0.0;
		if (!RefRightAxis.Normalize()) { RefRightAxis = FVector(-1.0, 0.0, 0.0); }
		RefForwardAxis = FVector::CrossProduct(RefRightAxis, RefUpAxis).GetSafeNormal();
		const FCompactPoseBoneIndex BallL = Resolve(TEXT("ball_l"));
		if (BallL != INDEX_NONE && bHaveFeet)
		{
			const FVector FootToBall = RefCS.GetComponentSpaceTransform(BallL).GetLocation()
				- RefCS.GetComponentSpaceTransform(Legs[0][2]).GetLocation();
			if (FVector::DotProduct(FootToBall, RefForwardAxis) < 0.0)
			{
				RefForwardAxis = -RefForwardAxis;
			}
		}
		RefForwardCrossSign = (FVector::DotProduct(FVector::CrossProduct(RefRightAxis, RefUpAxis), RefForwardAxis) >= 0.0)
			? 1.0 : -1.0;
	}

	if (bHaveFeet)
	{
		RefPelvisPos = RefCS.GetComponentSpaceTransform(Hip).GetLocation();
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FVector ThighPos = RefCS.GetComponentSpaceTransform(Legs[Side][0]).GetLocation();
			const FVector CalfPos = RefCS.GetComponentSpaceTransform(Legs[Side][1]).GetLocation();
			const FVector FootPos = RefCS.GetComponentSpaceTransform(Legs[Side][2]).GetLocation();
			RefFeetPos[Side] = FootPos;
			RefAnkleHeight[Side] = static_cast<float>(FootPos.Z);
			RefLegLength[Side] = FVector::Distance(ThighPos, CalfPos) + FVector::Distance(CalfPos, FootPos);
		}
	}

	ResetRecoveryState();
}

void FProject_JAnimNode_AttackRecovery::Update_AnyThread(const FAnimationUpdateContext& Context)
{
	GetEvaluateGraphExposedInputs().Execute(Context);
	Delta = FMath::Clamp(Context.GetDeltaTime(), 0.f, 0.1f);
	SourcePose.Update(Context);
}

void FProject_JAnimNode_AttackRecovery::ApplyBiomechanicalArms(FCSPose<FCompactPose>& ComponentPose, FCompactPose& OutPose,
	const FTransform& GoalHandL, const FTransform& GoalHandR,
	float EffectiveUpperAge, float HoldDuration, float TotalDuration,
	float UpperPhase, float ArmPhase, float UpperAlpha,
	float CleanLiveTargetWeight, float PivotTurnWeight,
	bool bUseOuterArc, bool bSkipOuterIK)
{
	if (!bHaveArms || UpperAlpha <= UE_SMALL_NUMBER) { return; }

	const FVector PelvisPos = Hip != INDEX_NONE ? ComponentPose.GetComponentSpaceTransform(Hip).GetLocation() : FVector::ZeroVector;
	const FVector SpineTopPos = TopSpineBone != INDEX_NONE ? ComponentPose.GetComponentSpaceTransform(TopSpineBone).GetLocation() : (PelvisPos + RefUpAxis * 52.0);
	const FVector ShL = ComponentPose.GetComponentSpaceTransform(Arms[0][0]).GetLocation();
	const FVector ShR = ComponentPose.GetComponentSpaceTransform(Arms[1][0]).GetLocation();
	const FTorsoFrame Torso = BuildTorsoFrame(PelvisPos, SpineTopPos, ShL, ShR, RefForwardAxis, RefForwardCrossSign);

	// Capture live pre-IK local rotations, masking early sped-up montage tails with CachedIdle so the sword NEVER jumps!
	TStaticArray<FQuat, 6> PreIKLocalRot;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const int32 Idx[3] = { UpperArmStartIdx + Side, LowerArmStartIdx + Side, HandStartIdx + Side };
		for (int32 K = 0; K < 3; ++K)
		{
			const int32 J = Idx[K];
			const FQuat LiveQ = OutPose[Arms[Side][K]].GetRotation().GetNormalized();
			PreIKLocalRot[Side * 3 + K] = (bHasCachedIdle && CleanLiveTargetWeight < 1.f - UE_SMALL_NUMBER)
				? FQuat::Slerp(CachedIdleLocalRot[J], EnsureSameHemisphere(LiveQ, CachedIdleLocalRot[J]), CleanLiveTargetWeight).GetNormalized()
				: LiveQ;
		}
	}

	// Handedness-agnostic arm assignment: supports both right-handed (default) and left-handed primary weapon classes!
	const int32 PrimarySide = RecoveryFrame.bPrimaryHandIsLeft ? 0 : 1;
	const int32 OffSide = 1 - PrimarySide;
	const bool bPrimaryIsRight = (PrimarySide == 1);
	const double PrimarySideSign = bPrimaryIsRight ? 1.0 : -1.0;

	// 2H delayed off-hand FK ONLY while standing still; when moving/pivoting, immediately release the off-hand
	// into GASP's live running arm pose so it never sticks out backward behind a turning torso!
	const EProject_JOffHandReadyStyle ReadyStyle = RecoveryFrame.OffHandReachability.RecoveryReadyStyle;
	const bool bTwoHandedGuard = FVector::Distance(GoalHandL.GetLocation(), GoalHandR.GetLocation()) < 24.0;
	const bool bUseTwoHandedDelayedFK = bTwoHandedGuard
		&& !bLowerBodyReleased
		&& ReadyStyle != EProject_JOffHandReadyStyle::CounterBalanceSide
		&& ReadyStyle != EProject_JOffHandReadyStyle::KeepOwnIdle
		&& !bSkipOuterIK;

	const float RejoinStart = FMath::Clamp(RecoveryFrame.OffHandReachability.RecoveryOffHandRejoinStartPhase, 0.10f, 0.90f);
	const float RejoinStartTime = FMath::Max(HoldDuration + 0.06f, TotalDuration * RejoinStart);
	const bool bTightChest = (ReadyStyle == EProject_JOffHandReadyStyle::GuardChestReady);
	const float ReadyRatios[3] = {
		bTightChest ? 0.54f : 0.36f,
		bTightChest ? 0.62f : 0.46f,
		bTightChest ? 0.48f : 0.35f
	};

	const float ArmHalfLife = DefaultDeadBlendHalfLife * 0.85f;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const bool bDelayed2HOffHand = (Side == OffSide && bUseTwoHandedDelayedFK);
		const int32 Idx[3] = { UpperArmStartIdx + Side, LowerArmStartIdx + Side, HandStartIdx + Side };
		for (int32 K = 0; K < 3; ++K)
		{
			const int32 J = Idx[K];
			if (Joints[J] == INDEX_NONE) { continue; }
			const FQuat TargetQ = PreIKLocalRot[Side * 3 + K];
			FQuat DeadQ;
			if (bDelayed2HOffHand)
			{
				// Stationary 2H Off-Hand: 100% pure FK (zero synthetic IK -> chicken-wing impossible!)
				const FQuat SafeRef = RefLocalRot[J].GetNormalized();
				const FQuat ReadyQ = FQuat::Slerp(SafeRef, EnsureSameHemisphere(TargetQ, SafeRef), ReadyRatios[K]).GetNormalized();
				const FQuat Stage1Q = DeadBlendRotationStaged(AnchorLocalRot[J], AnchorLocalAngVel[J], ReadyQ,
					EffectiveUpperAge, HoldDuration * 0.5f, RejoinStartTime, ArmHalfLife, 6.5);
				const float RejoinAlpha = SmootherStep(RejoinStart, 0.96f, UpperPhase);
				DeadQ = FQuat::Slerp(Stage1Q, EnsureSameHemisphere(TargetQ, Stage1Q), RejoinAlpha).GetNormalized();
			}
			else if (Side == OffSide && bLowerBodyReleased)
			{
				// Moving/Pivoting Off-Hand: release briskly into GASP's running arm stride to counterbalance the pivot!
				DeadQ = DeadBlendRotationStaged(AnchorLocalRot[J], AnchorLocalAngVel[J], TargetQ,
					EffectiveUpperAge, 0.f, TotalDuration * 0.58f, ArmHalfLife * 0.65f, 3.5);
			}
			else
			{
				DeadQ = DeadBlendRotationStaged(AnchorLocalRot[J], AnchorLocalAngVel[J], TargetQ,
					EffectiveUpperAge, HoldDuration, TotalDuration, ArmHalfLife, 6.5);
			}
			const FQuat BlendedFK = FQuat::Slerp(TargetQ, EnsureSameHemisphere(DeadQ, TargetQ), UpperAlpha).GetNormalized();
			const FQuat FinalQ = EnsureSameHemisphere(BlendedFK, PrevSolvedLocalRot[J]);
			OutPose[Joints[J]].SetRotation(FinalQ);
			if (Side == OffSide)
			{
				PrevSolvedLocalRot[J] = FinalQ;
			}
		}
	}

	// Re-init component pose from smooth FK base so Primary Weapon Arm IK sees continuous shoulder/elbow/hand
	ComponentPose.InitPose(OutPose);

	// Pure-FK Off-Hand Torso Clearance Guard: if a wide slash ended with the off-hand crossed over the chest,
	// apply a gentle single-bone outward/forward swing on upperarm_off (<= 26 deg) ONLY when elbow/hand enters
	// the torso cylinder — zero IK, zero elbow inversion, zero chicken-wing!
	if (Torso.bValid && !bSkipOuterIK && UpperAlpha > UE_SMALL_NUMBER)
	{
		const FTransform ShOffT = ComponentPose.GetComponentSpaceTransform(Arms[OffSide][0]);
		const FVector ElOffP = ComponentPose.GetComponentSpaceTransform(Arms[OffSide][1]).GetLocation();
		const FVector HdOffP = ComponentPose.GetComponentSpaceTransform(Arms[OffSide][2]).GetLocation();
		const double OffKeepOut = Torso.Radius + 7.0;
		double MaxOffPen = 0.0;
		const FVector CheckPts[2] = { ElOffP, HdOffP };
		for (int32 PIdx = 0; PIdx < 2; ++PIdx)
		{
			const FVector D = CheckPts[PIdx] - Torso.Center;
			const double ZWeight = static_cast<double>(
				SmootherStep(static_cast<float>(Torso.MinZ - 6.0), static_cast<float>(Torso.MinZ + 6.0), static_cast<float>(CheckPts[PIdx].Z))
				* (1.f - SmootherStep(static_cast<float>(Torso.MaxZ - 8.0), static_cast<float>(Torso.MaxZ + 6.0), static_cast<float>(CheckPts[PIdx].Z))));
			const FVector Planar = D - Torso.Up * FVector::DotProduct(D, Torso.Up);
			const double Dist = Planar.Size();
			if (Dist < OffKeepOut)
			{
				MaxOffPen = FMath::Max(MaxOffPen, (OffKeepOut - Dist) * ZWeight);
			}
		}
		if (MaxOffPen > 0.5)
		{
			const FVector ArmDir = (HdOffP - ShOffT.GetLocation()).GetSafeNormal();
			const FVector SafeOffOut = (Torso.Forward * 0.72 - Torso.Right * (PrimarySideSign * 0.69)).GetSafeNormal();
			const FVector SwingAxis = FVector::CrossProduct(ArmDir, SafeOffOut).GetSafeNormal();
			if (!SwingAxis.IsNearlyZero())
			{
				const double SwingRad = FMath::DegreesToRadians(FMath::Clamp(MaxOffPen * 2.0, 0.0, 26.0) * static_cast<double>(UpperAlpha));
				const FQuat ShRotCS = ShOffT.GetRotation().GetNormalized();
				const FQuat OldLocal = OutPose[Arms[OffSide][0]].GetRotation().GetNormalized();
				const FQuat DeltaCS(SwingAxis, SwingRad);
				// Exact rig-agnostic local-space equivalent of rotating upperarm_off by DeltaCS in component space:
				// swings the entire upperarm -> lowerarm -> hand chain rigidly around the shoulder!
				const FQuat NewLocal = EnsureSameHemisphere((OldLocal * ShRotCS.Inverse() * DeltaCS * ShRotCS).GetNormalized(), OldLocal);
				OutPose[Arms[OffSide][0]].SetRotation(NewLocal);
				PrevSolvedLocalRot[UpperArmStartIdx + OffSide] = NewLocal;
				ComponentPose.InitPose(OutPose);
			}
		}
	}

	// Coordinate-frame-invariant Torso Basis: keeps arm trajectory & smoothing 100% locked to the rotating chest
	// even during a 180-degree sharp pivot turn while running!
	const FQuat TorsoQuat = Torso.bValid
		? FRotationMatrix::MakeFromXZ(Torso.Forward, Torso.Up).ToQuat().GetNormalized()
		: FQuat::Identity;
	const auto ToTorsoPos = [&](const FVector& PosCS) -> FVector
	{
		return Torso.bValid ? TorsoQuat.UnrotateVector(PosCS - Torso.Center) : PosCS;
	};
	const auto FromTorsoPos = [&](const FVector& Rel) -> FVector
	{
		return Torso.bValid ? (Torso.Center + TorsoQuat.RotateVector(Rel)) : Rel;
	};
	const auto ToTorsoRot = [&](const FQuat& RotCS) -> FQuat
	{
		return Torso.bValid ? (TorsoQuat.Inverse() * RotCS).GetNormalized() : RotCS.GetNormalized();
	};
	const auto FromTorsoRot = [&](const FQuat& RelQ) -> FQuat
	{
		return Torso.bValid ? (TorsoQuat * RelQ).GetNormalized() : RelQ.GetNormalized();
	};

	const FTransform& GoalPrimaryHand = bPrimaryIsRight ? GoalHandR : GoalHandL;
	if (!bArmDepartCaptured || ArmPhase <= UE_SMALL_NUMBER)
	{
		const FTransform LiveFKPrimary = ComponentPose.GetComponentSpaceTransform(Arms[PrimarySide][2]);
		PrimaryArmDepartRelTorso = ToTorsoPos(LiveFKPrimary.GetLocation());
		SmoothedHandRelTorso = PrimaryArmDepartRelTorso;
		SmoothedHandRotRelTorso = ToTorsoRot(LiveFKPrimary.GetRotation());
		bArmDepartCaptured = true;
		bHasSmoothedArmTarget = true;
	}

	// Engage Primary Weapon Arm Outer-Arc + Forearm-Chord + Real 3D Blade Clearance cleanly.
	// Drive exit fades from LINEAR UpperPhase (not S-curved ArmPhase, which compressed 0.84..1.0 into ~1 frame!)
	// so SmoothedHand converges smoothly onto BaseFKPrimary well before recovery ends even during 180-deg pivot turns!
	const float EntryRamp = SmootherStep(0.0f, 0.08f, UpperPhase);
	const float TargetExitFade = 1.f - SmootherStep(0.54f, 0.94f, UpperPhase);
	const float JointExitFade = 1.f - SmootherStep(0.76f, 1.0f, UpperPhase);
	const float RightIKEnv = bSkipOuterIK ? 0.f : (EntryRamp * TargetExitFade * UpperAlpha);
	const float IKApplyWeight = bSkipOuterIK ? 0.f : (JointExitFade * UpperAlpha);
	if (IKApplyWeight <= UE_SMALL_NUMBER)
	{
		PrevSolvedLocalRot[UpperArmStartIdx + PrimarySide] = OutPose[Arms[PrimarySide][0]].GetRotation().GetNormalized();
		PrevSolvedLocalRot[LowerArmStartIdx + PrimarySide] = OutPose[Arms[PrimarySide][1]].GetRotation().GetNormalized();
		PrevSolvedLocalRot[HandStartIdx + PrimarySide]     = OutPose[Arms[PrimarySide][2]].GetRotation().GetNormalized();
		return;
	}

	const FGuidedArmBendSettings BendSettings;
	const FQuat BaseFKPrimary[3] = {
		OutPose[Arms[PrimarySide][0]].GetRotation().GetNormalized(),
		OutPose[Arms[PrimarySide][1]].GetRotation().GetNormalized(),
		OutPose[Arms[PrimarySide][2]].GetRotation().GetNormalized()
	};

	const FTransform InUpper = ComponentPose.GetComponentSpaceTransform(Arms[PrimarySide][0]);
	const FTransform InLower = ComponentPose.GetComponentSpaceTransform(Arms[PrimarySide][1]);
	const FTransform InHand  = ComponentPose.GetComponentSpaceTransform(Arms[PrimarySide][2]);
	const FVector DepartPosCS = FromTorsoPos(PrimaryArmDepartRelTorso);

	FQuat RawHandRot = FQuat::Slerp(InHand.GetRotation(),
		EnsureSameHemisphere(GoalPrimaryHand.GetRotation(), InHand.GetRotation()),
		SmootherStep(0.06f, 0.72f, ArmPhase) * EntryRamp).GetNormalized();

	const FVector* BladeAxisPtr = RecoveryFrame.bHasWeaponBladeAxis ? &RecoveryFrame.WeaponBladeAxisInHandLocal : nullptr;
	const float BladeLenCm = RecoveryFrame.bHasWeaponBladeAxis ? RecoveryFrame.WeaponBladeLengthCm : 0.f;
	const FVector ShPrimaryPos = InUpper.GetLocation();

	// Always sweep around the torso's cylindrical front/weapon-side hemisphere (never linear chord through the chest!)
	FVector ArcPos = EvaluateOuterArcHandPosition(DepartPosCS, GoalPrimaryHand.GetLocation(), Torso, bPrimaryIsRight, ArmPhase,
		bUseOuterArc ? 14.0 : 13.0);
	if (!bUseOuterArc && Torso.bValid && PivotTurnWeight > UE_SMALL_NUMBER)
	{
		// Moving / Sharp-Turn Pivot: weighty low-outward weapon-hip sweep (zero chest-clipping, athletic follow-through!)
		const float MoveW = SmootherStep(0.f, 1.f, ArmPhase);
		const double SweepEnv = static_cast<double>(FMath::Sin(PI * MoveW) * PivotTurnWeight);
		ArcPos += (Torso.Right * (PrimarySideSign * 13.5) - Torso.Up * 8.5 + Torso.Forward * 6.0) * SweepEnv;
	}
	const FVector RawTargetPos = EnforceBladeAndTorsoClearance(ArcPos, RawHandRot, Torso, bPrimaryIsRight,
		bUseOuterArc ? 14.0 : 13.0, BladeAxisPtr, BladeLenCm, &RawHandRot, &ShPrimaryPos);

	// Filter wrist goal in Torso-Relative Space with per-frame velocity/angular-rate safeguard (makes 1-frame pops impossible!)
	const FVector DesiredPosRel = ToTorsoPos(FMath::Lerp(InHand.GetLocation(), RawTargetPos, RightIKEnv));
	const FQuat DesiredRotRel = ToTorsoRot(FQuat::Slerp(InHand.GetRotation(), EnsureSameHemisphere(RawHandRot, InHand.GetRotation()), RightIKEnv).GetNormalized());
	const float GoalSmoothAlpha = 1.f - FMath::Exp(-Delta / (bLowerBodyReleased ? 0.022f : GoalFilterTauSeconds));
	if (!bHasSmoothedArmTarget)
	{
		SmoothedHandRelTorso = DesiredPosRel;
		SmoothedHandRotRelTorso = DesiredRotRel;
		bHasSmoothedArmTarget = true;
	}
	else
	{
		const FVector NextPos = FMath::Lerp(SmoothedHandRelTorso, DesiredPosRel, GoalSmoothAlpha);
		const double MaxLinearStep = static_cast<double>((bLowerBodyReleased ? 380.f : 220.f) * FMath::Max(Delta, 0.004f));
		const FVector PosDelta = NextPos - SmoothedHandRelTorso;
		const double PosDist = PosDelta.Size();
		SmoothedHandRelTorso = (PosDist > MaxLinearStep && PosDist > UE_DOUBLE_SMALL_NUMBER)
			? (SmoothedHandRelTorso + PosDelta * (MaxLinearStep / PosDist))
			: NextPos;

		const FQuat SafeTargetRot = EnsureSameHemisphere(DesiredRotRel, SmoothedHandRotRelTorso);
		const FQuat NextRot = FQuat::Slerp(SmoothedHandRotRelTorso, SafeTargetRot, GoalSmoothAlpha).GetNormalized();
		const double MaxAngStep = FMath::DegreesToRadians(static_cast<double>((bLowerBodyReleased ? 540.f : 280.f) * FMath::Max(Delta, 0.004f)));
		const double RotDiff = SmoothedHandRotRelTorso.AngularDistance(NextRot);
		SmoothedHandRotRelTorso = (RotDiff > MaxAngStep && RotDiff > UE_DOUBLE_SMALL_NUMBER)
			? FQuat::Slerp(SmoothedHandRotRelTorso, NextRot, static_cast<float>(MaxAngStep / RotDiff)).GetNormalized()
			: NextRot;
	}
	const FVector SolvedHandPos = FromTorsoPos(SmoothedHandRelTorso);
	const FQuat SolvedHandRot = FromTorsoRot(SmoothedHandRotRelTorso);

	FTransform WristTarget = InHand;
	WristTarget.SetLocation(SolvedHandPos);
	WristTarget.SetRotation(SolvedHandRot);

	// Blend explicit anatomical elbow guide smoothly from pre-IK bend into outward/forward-safe pole so SolveGuidedArm
	// actively steers the elbow outside the ribcage (and releases smoothly back to pre-IK bend on exit!)
	const FVector AnatomicalPole = ComputeAnatomicalElbowPole(InUpper.GetLocation(), InLower.GetLocation(), SolvedHandPos, Torso, bPrimaryIsRight);
	const FVector ArmAxis = (SolvedHandPos - InUpper.GetLocation()).GetSafeNormal();
	FVector PreIKPole = (InLower.GetLocation() - InUpper.GetLocation())
		- ArmAxis * FVector::DotProduct(InLower.GetLocation() - InUpper.GetLocation(), ArmAxis);
	const FVector BlendedPole = PreIKPole.Normalize()
		? FMath::Lerp(PreIKPole, AnatomicalPole, RightIKEnv).GetSafeNormal()
		: AnatomicalPole;
	const FVector ExplicitElbowGuide = InUpper.GetLocation() + (BlendedPole.IsNearlyZero() ? AnatomicalPole : BlendedPole) * 45.0;

	FTransform OutUpper, OutLower, OutHand;
	if (SolveGuidedArm(InUpper, InLower, InHand, WristTarget, AnatomicalPole, &ExplicitElbowGuide, true,
		OutUpper, OutLower, OutHand, nullptr, &PrimaryArmBendState, &BendSettings, static_cast<double>(Delta)))
	{
		TArray<FBoneTransform, TInlineAllocator<3>> ArmTransforms;
		ArmTransforms.Emplace(Arms[PrimarySide][0], OutUpper);
		ArmTransforms.Emplace(Arms[PrimarySide][1], OutLower);
		ArmTransforms.Emplace(Arms[PrimarySide][2], OutHand);
		ArmTransforms.Sort([](const FBoneTransform& A, const FBoneTransform& B) { return A.BoneIndex < B.BoneIndex; });
		ComponentPose.SafeSetCSBoneTransforms(ArmTransforms);
		FCSPose<FCompactPose>::ConvertComponentPosesToLocalPosesSafe(ComponentPose, OutPose);

		// Single-pass exit fade (by UpperPhase >= 0.76, SolvedHand has already converged onto InHand -> zero snap!)
		const int32 JointIdx[3] = { UpperArmStartIdx + PrimarySide, LowerArmStartIdx + PrimarySide, HandStartIdx + PrimarySide };
		for (int32 K = 0; K < 3; ++K)
		{
			const int32 J = JointIdx[K];
			if (Joints[J] == INDEX_NONE) { continue; }
			const FQuat FKQ = BaseFKPrimary[K];
			const FQuat IKQ = EnsureSameHemisphere(OutPose[Joints[J]].GetRotation().GetNormalized(), FKQ);
			const FQuat Combined = (IKApplyWeight < 1.f - UE_SMALL_NUMBER)
				? FQuat::Slerp(FKQ, IKQ, IKApplyWeight).GetNormalized()
				: IKQ;
			const FQuat FinalQ = EnsureSameHemisphere(Combined, PrevSolvedLocalRot[J].GetNormalized());
			OutPose[Joints[J]].SetRotation(FinalQ);
			PrevSolvedLocalRot[J] = FinalQ;
		}
	}
	else
	{
		PrevSolvedLocalRot[UpperArmStartIdx + PrimarySide] = BaseFKPrimary[0];
		PrevSolvedLocalRot[LowerArmStartIdx + PrimarySide] = BaseFKPrimary[1];
		PrevSolvedLocalRot[HandStartIdx + PrimarySide]     = BaseFKPrimary[2];
	}
}

void FProject_JAnimNode_AttackRecovery::EvaluateRecovery(FPoseContext& Output)
{
	if (bRecoveryBypassedAlreadyIdle) { return; }

	if (Duration <= 0.f)
	{
		FCSPose<FCompactPose> TargetCS;
		TargetCS.InitPose(Output.Pose);
		float Effort = 0.f;
		float HipDrop = 0.f;
		float MaxFootSpan = 0.f;
		float HandTravel = 0.f;

		if (bHaveFeet)
		{
			// Compare Anchor against CachedIdle (when available), LiveTarget, AND Reference Stance so Frame-0 Effort
			// and SwingFootIndex are exact even while DefaultSlot is still fading out a sped-up montage tail!
			const FVector IdealHip = bHasCachedIdle ? CachedIdleHipPos : Output.Pose[Hip].GetLocation();
			const float IdealHipDrop = static_cast<float>(FMath::Abs(IdealHip.Z - AnchorHipPos.Z));
			const float RefHipDrop   = static_cast<float>(FMath::Max(0.0, RefPelvisPos.Z - AnchorHipPos.Z));
			HipDrop = bHasCachedIdle ? IdealHipDrop : FMath::Max(IdealHipDrop, RefHipDrop);

			const FVector IdealFootL = bHasCachedIdle ? CachedIdleFeetCS[0].GetLocation() : TargetCS.GetComponentSpaceTransform(Legs[0][2]).GetLocation();
			const FVector IdealFootR = bHasCachedIdle ? CachedIdleFeetCS[1].GetLocation() : TargetCS.GetComponentSpaceTransform(Legs[1][2]).GetLocation();
			const float SpanL = bHasCachedIdle
				? static_cast<float>(FVector::Dist2D(AnchorFeetCS[0].GetLocation(), IdealFootL))
				: FMath::Max(static_cast<float>(FVector::Dist2D(AnchorFeetCS[0].GetLocation(), IdealFootL)),
					static_cast<float>(FVector::Dist2D(AnchorFeetCS[0].GetLocation(), RefFeetPos[0])));
			const float SpanR = bHasCachedIdle
				? static_cast<float>(FVector::Dist2D(AnchorFeetCS[1].GetLocation(), IdealFootR))
				: FMath::Max(static_cast<float>(FVector::Dist2D(AnchorFeetCS[1].GetLocation(), IdealFootR)),
					static_cast<float>(FVector::Dist2D(AnchorFeetCS[1].GetLocation(), RefFeetPos[1])));
			MaxFootSpan = FMath::Max(SpanL, SpanR);

			const FVector UprightHipRef = (bHasCachedIdle || IdealHipDrop >= RefHipDrop) ? IdealHip : RefPelvisPos;
			const double CostL = SpanL + (AnchorFeetCS[0].GetLocation().Z - RefAnkleHeight[0]) * 1.5
				+ 0.25 * FVector::Dist2D(AnchorFeetCS[0].GetLocation(), UprightHipRef);
			const double CostR = SpanR + (AnchorFeetCS[1].GetLocation().Z - RefAnkleHeight[1]) * 1.5
				+ 0.25 * FVector::Dist2D(AnchorFeetCS[1].GetLocation(), UprightHipRef);
			SwingFootIndex = (CostL >= CostR) ? 0 : 1;
			Effort = FMath::Max(Effort, FMath::GetMappedRangeValueClamped(FVector2f(4.f, 28.f), FVector2f(0.f, 1.f), HipDrop));
			Effort = FMath::Max(Effort, FMath::GetMappedRangeValueClamped(FVector2f(8.f, 38.f), FVector2f(0.f, 1.f), MaxFootSpan));
		}
		if (bHaveArms)
		{
			const FVector IdealHandL = bHasCachedIdle ? CachedIdleHandsCS[0].GetLocation() : TargetCS.GetComponentSpaceTransform(Arms[0][2]).GetLocation();
			const FVector IdealHandR = bHasCachedIdle ? CachedIdleHandsCS[1].GetLocation() : TargetCS.GetComponentSpaceTransform(Arms[1][2]).GetLocation();
			HandTravel = static_cast<float>(FMath::Max(
				FVector::Distance(AnchorHandsCS[0].GetLocation(), IdealHandL),
				FVector::Distance(AnchorHandsCS[1].GetLocation(), IdealHandR)));
			Effort = FMath::Max(Effort, FMath::GetMappedRangeValueClamped(FVector2f(15.f, 80.f), FVector2f(0.f, 1.f), HandTravel));
		}

		// Future-class compatibility: if an attack already played a COMPLETE full-body authored return animation
		// that finishes upright in Idle (minimal hip drop, foot spread, and hand delta), bypass cleanly with 0 overhead!
		if (RecoveryFrame.bAuthoredUpperReturn && HipDrop < 4.0f && MaxFootSpan < 7.0f && HandTravel < 14.0f)
		{
			bRecoveryBypassedAlreadyIdle = true;
			LowerProgress = UpperProgress = 1.f;
			return;
		}

		const FVector ValidCheckHip = bHasCachedIdle ? CachedIdleHipPos : Output.Pose[Hip].GetLocation();
		const bool bValidHipSpan = !bHaveFeet || FVector::Distance(AnchorHipPos, ValidCheckHip) < 42.0;
		if (RecoveryFrame.bAuthoredUpperReturn)
		{
			// Upper-only authored return (e.g. Greatsword shoulder-hoist): keep upper body calm, run smooth lower stand-up & step-in!
			Duration = FMath::Lerp(RecoveryFrame.AuthoredReturnMinLowerDuration, RecoveryFrame.AuthoredReturnMaxLowerDuration, Effort);
			UpperDuration = FMath::Lerp(0.75f, 1.05f, Effort);
		}
		else
		{
			Duration = FMath::Lerp(RecoveryFrame.MinRecoveryDuration, RecoveryFrame.MaxRecoveryDuration, Effort);
			UpperDuration = Duration;
		}
		LowerBodyWeight = (bHaveFeet && bValidHipSpan && RecoveryFrame.bGroundedStance && !RecoveryFrame.bIsMoving) ? 1.f : 0.f;
		bLowerBodyReleased = (LowerBodyWeight <= 0.f);
	}

	// Latch lower-body release as soon as the player moves or leaves ground (never snaps back into a crouch!).
	if (RecoveryFrame.bIsMoving || !RecoveryFrame.bGroundedStance)
	{
		bLowerBodyReleased = true;
	}
	if (bLowerBodyReleased)
	{
		LowerBodyWeight = FMath::Max(0.f, LowerBodyWeight - Delta / LowerReleaseBlendTime);
	}

	// Cache live TargetPose BEFORE modifying Output.Pose
	FCSPose<FCompactPose> LiveTargetCS;
	LiveTargetCS.InitPose(Output.Pose);

	// Measure total horizontal turn since attack finish (both Actor world yaw AND live Torso/OffsetRoot pivot yaw!)
	float MaxTurnDeg = FMath::Abs(FMath::FindDeltaAngleDegrees(AnchorActorYawDeg, RecoveryFrame.ActorYawDeg));
	if (bHaveArms && bHasAnchorTorsoForward)
	{
		const FVector LivePelvis = Hip != INDEX_NONE ? LiveTargetCS.GetComponentSpaceTransform(Hip).GetLocation() : FVector::ZeroVector;
		const FVector LiveSpineTop = TopSpineBone != INDEX_NONE ? LiveTargetCS.GetComponentSpaceTransform(TopSpineBone).GetLocation() : (LivePelvis + RefUpAxis * 52.0);
		const FTorsoFrame LiveTorso = BuildTorsoFrame(LivePelvis, LiveSpineTop,
			LiveTargetCS.GetComponentSpaceTransform(Arms[0][0]).GetLocation(),
			LiveTargetCS.GetComponentSpaceTransform(Arms[1][0]).GetLocation(), RefForwardAxis, RefForwardCrossSign);
		if (LiveTorso.bValid)
		{
			FVector LiveFwd2D(LiveTorso.Forward.X, LiveTorso.Forward.Y, 0.0);
			FVector AnchorFwd2D(AnchorTorsoForward.X, AnchorTorsoForward.Y, 0.0);
			if (LiveFwd2D.Normalize() && AnchorFwd2D.Normalize())
			{
				const float TorsoTurnDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
					static_cast<float>(FVector::DotProduct(LiveFwd2D, AnchorFwd2D)), -1.f, 1.f)));
				MaxTurnDeg = FMath::Max(MaxTurnDeg, TorsoTurnDeg);
			}
		}
	}

	// Monotonic phase integration: weighted, athletic 0.48..0.58s pivot sweep during sharp 90..180 deg turns
	// (gives the sword ample time to sweep smoothly into running carry with zero exit snap!).
	const float MovingUpperCap = 0.5f * (RecoveryFrame.MovingUpperDurationMin + RecoveryFrame.MovingUpperDurationMax);
	const float PivotTurnWeight = bLowerBodyReleased
		? SmootherStep(22.f, 115.f, MaxTurnDeg)
		: 0.f;
	const float TurnScale = FMath::Lerp(1.0f, 0.58f, PivotTurnWeight);
	const float EffectiveUpperDur = bLowerBodyReleased
		? FMath::Max(0.48f, FMath::Min(UpperDuration, MovingUpperCap) * TurnScale)
		: UpperDuration;

	const float PhaseLower = LowerProgress;
	const float PhaseUpper = UpperProgress;
	if (PhaseLower >= 1.f && PhaseUpper >= 1.f) { return; }

	const float LowerAge = PhaseLower * Duration;
	const float EffectiveUpperAge = PhaseUpper * UpperDuration;

	const bool bAuthoredUpper = RecoveryFrame.bAuthoredUpperReturn;
	const float HoldArm = bAuthoredUpper ? 0.02f : (bLowerBodyReleased ? 0.f : (UpperDuration * 0.02f));

	// Mask early sped-up montage tail (when DefaultSlot MontageSlotWeight > 0) with CachedIdle so the sword NEVER jumps!
	const float CleanLiveWeight = !bHasCachedIdle
		? 1.f
		: (bLowerBodyReleased
			? SmootherStep(0.85f, 0.05f, RecoveryFrame.MontageSlotWeight)
			: (1.f - FMath::Clamp(RecoveryFrame.MontageSlotWeight, 0.f, 1.f)));

	const FVector LiveHipPos = bHaveFeet ? Output.Pose[Hip].GetLocation() : FVector::ZeroVector;
	const FQuat LiveHipRot = bHaveFeet ? Output.Pose[Hip].GetRotation().GetNormalized() : FQuat::Identity;
	const FVector RawTargetHip = (bHaveFeet && bHasCachedIdle && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
		? FMath::Lerp(CachedIdleHipPos, LiveHipPos, CleanLiveWeight)
		: LiveHipPos;
	const FQuat RawTargetHipRot = (bHaveFeet && bHasCachedIdle && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
		? FQuat::Slerp(CachedIdleHipRot, EnsureSameHemisphere(LiveHipRot, CachedIdleHipRot), CleanLiveWeight).GetNormalized()
		: LiveHipRot;

	TStaticArray<FTransform, 2> RawTargetFeetCS;
	TStaticArray<FTransform, 2> RawTargetHandsCS;
	if (bHaveFeet)
	{
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FTransform LiveF = LiveTargetCS.GetComponentSpaceTransform(Legs[Side][2]);
			if (bHasCachedIdle && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
			{
				RawTargetFeetCS[Side].Blend(CachedIdleFeetCS[Side], LiveF, CleanLiveWeight);
			}
			else
			{
				RawTargetFeetCS[Side] = LiveF;
			}
		}
	}
	if (bHaveArms)
	{
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FTransform LiveH = LiveTargetCS.GetComponentSpaceTransform(Arms[Side][2]);
			if (bHasCachedIdle && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
			{
				RawTargetHandsCS[Side].Blend(CachedIdleHandsCS[Side], LiveH, CleanLiveWeight);
			}
			else
			{
				RawTargetHandsCS[Side] = LiveH;
			}
		}
	}

	const float TargetFilterAlpha = 1.f - FMath::Exp(-Delta / TargetFilterTauSeconds);
	if (!bHasFilteredLiveTargets)
	{
		FilteredTargetHipPos = RawTargetHip;
		FilteredTargetHipRot = RawTargetHipRot;
		FilteredTargetFeetCS[0] = RawTargetFeetCS[0];
		FilteredTargetFeetCS[1] = RawTargetFeetCS[1];
		FilteredTargetHandsCS[0] = RawTargetHandsCS[0];
		FilteredTargetHandsCS[1] = RawTargetHandsCS[1];
		bHasFilteredLiveTargets = true;
	}
	else
	{
		FilteredTargetHipPos = FMath::Lerp(FilteredTargetHipPos, RawTargetHip, TargetFilterAlpha);
		FilteredTargetHipRot = FQuat::Slerp(FilteredTargetHipRot, EnsureSameHemisphere(RawTargetHipRot, FilteredTargetHipRot), TargetFilterAlpha).GetNormalized();
		for (int32 Side = 0; Side < 2; ++Side)
		{
			FilteredTargetFeetCS[Side].Blend(FilteredTargetFeetCS[Side], RawTargetFeetCS[Side], TargetFilterAlpha);
			FilteredTargetHandsCS[Side].Blend(FilteredTargetHandsCS[Side], RawTargetHandsCS[Side], TargetFilterAlpha);
		}
	}
	const float UnfilterLower = SmootherStep(0.35f, 0.72f, PhaseLower);
	const float UnfilterUpper = bLowerBodyReleased ? 1.f : SmootherStep(0.35f, 0.72f, PhaseUpper);
	const FVector TargetHip = FMath::Lerp(FilteredTargetHipPos, RawTargetHip, UnfilterLower);
	const FQuat TargetHipRot = FQuat::Slerp(FilteredTargetHipRot, EnsureSameHemisphere(RawTargetHipRot, FilteredTargetHipRot), UnfilterLower).GetNormalized();
	TStaticArray<FTransform, 2> TargetFeetCS;
	TStaticArray<FTransform, 2> TargetHandsCS;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		TargetFeetCS[Side].Blend(FilteredTargetFeetCS[Side], RawTargetFeetCS[Side], UnfilterLower);
		TargetHandsCS[Side].Blend(FilteredTargetHandsCS[Side], RawTargetHandsCS[Side], UnfilterUpper);
	}

	// 1. Spine (spine_01..spine_05, neck_01) & Clavicles: Continuous Dead-blended kinematic wave + organic running waist coupling when moving
	const float UpperAlpha = 1.f - SmootherStep(0.86f, 1.f, PhaseUpper);
	if (PhaseUpper < 1.f)
	{
		const float SpineHoldFrac[SpineJointCount] = { 0.f, 0.010f, 0.020f, 0.028f, 0.036f, 0.025f };
		const float SpineEndFrac[SpineJointCount]  = { 0.80f, 0.84f, 0.88f, 0.91f, 0.94f, 0.88f };
		const float TurnSpineBoost = bLowerBodyReleased ? (0.42f * PivotTurnWeight) : 0.f;
		const float RunningSpineCoupling = bLowerBodyReleased
			? FMath::Clamp((MovingLowerSpineCoupling + TurnSpineBoost) * (1.f - LowerBodyWeight), 0.f, 0.92f)
			: 0.f;

		for (int32 I = 0; I < SpineJointCount; ++I)
		{
			if (Joints[I] == INDEX_NONE) { continue; }
			const FQuat LiveQ = Output.Pose[Joints[I]].GetRotation().GetNormalized();
			const FQuat TargetRot = (bHasCachedIdle && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
				? FQuat::Slerp(CachedIdleLocalRot[I], EnsureSameHemisphere(LiveQ, CachedIdleLocalRot[I]), CleanLiveWeight).GetNormalized()
				: LiveQ;
			const float HoldT = bLowerBodyReleased ? 0.f : (UpperDuration * SpineHoldFrac[I]);
			const float EndT  = UpperDuration * SpineEndFrac[I];
			FQuat Solved = DeadBlendRotationStaged(AnchorLocalRot[I], AnchorLocalAngVel[I], TargetRot,
				EffectiveUpperAge, HoldT, EndT, DefaultDeadBlendHalfLife, 9.5);
			if (RunningSpineCoupling > UE_SMALL_NUMBER && I <= 4)
			{
				const float JointCoupling = (I == 0) ? RunningSpineCoupling
					: (I == 1 ? RunningSpineCoupling * 0.62f
					: (I == 2 ? RunningSpineCoupling * 0.42f : TurnSpineBoost * 0.52f));
				Solved = FQuat::Slerp(Solved, EnsureSameHemisphere(TargetRot, Solved), FMath::Clamp(JointCoupling, 0.f, 1.f)).GetNormalized();
			}
			const FQuat SafeSolved = EnsureSameHemisphere(Solved, PrevSolvedLocalRot[I]);
			Output.Pose[Joints[I]].SetRotation(SafeSolved);
			PrevSolvedLocalRot[I] = SafeSolved;
		}
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const int32 ClavIdx = ClavicleStartIdx + Side;
			if (Joints[ClavIdx] == INDEX_NONE) { continue; }
			const FQuat LiveQ = Output.Pose[Joints[ClavIdx]].GetRotation().GetNormalized();
			const FQuat TargetRot = (bHasCachedIdle && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
				? FQuat::Slerp(CachedIdleLocalRot[ClavIdx], EnsureSameHemisphere(LiveQ, CachedIdleLocalRot[ClavIdx]), CleanLiveWeight).GetNormalized()
				: LiveQ;
			const FQuat Solved = DeadBlendRotationStaged(AnchorLocalRot[ClavIdx], AnchorLocalAngVel[ClavIdx], TargetRot,
				EffectiveUpperAge, HoldArm * 0.85f, UpperDuration * 0.92f, DefaultDeadBlendHalfLife * 0.9f, 7.5);
			Output.Pose[Joints[ClavIdx]].SetRotation(EnsureSameHemisphere(Solved, PrevSolvedLocalRot[ClavIdx]));
			PrevSolvedLocalRot[ClavIdx] = Solved;
		}
	}

	// 2. Lower Body (Stationary Continuous Flow: Crisp Absorption -> CoM Shift + Swing 1-Step -> Support Adjust + Soft-IK Stand-Up)
	if (bHaveFeet && LowerBodyWeight > UE_SMALL_NUMBER && PhaseLower < 1.f)
	{
		const int32 SupportIdx = 1 - SwingFootIndex;

		TStaticArray<FVector, 2> FootGoalPos;
		TStaticArray<FQuat, 2> FootGoalRot;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const bool bIsSwing = (Side == SwingFootIndex);
			const FVector StartFoot = AnchorFeetCS[Side].GetLocation();
			const FVector EndFoot = TargetFeetCS[Side].GetLocation();
			const float Span = static_cast<float>(FVector::Dist2D(StartFoot, EndFoot));
			const bool bRaised = (StartFoot.Z - RefAnkleHeight[Side]) >= 12.f;

			const float StepStart = bIsSwing ? (bRaised ? 0.03f : 0.08f) : 0.54f;
			const float StepEnd   = bIsSwing ? (bRaised ? 0.46f : 0.56f) : 0.88f;
			const float StepP = SmootherStep(StepStart, StepEnd, PhaseLower);

			const bool bNeedsStep = bIsSwing ? ((Span > 7.0f) || bRaised) : (Span > 8.5f);
			const float MaxArc = bIsSwing ? 12.2f : 8.2f;
			const float MinArc = bIsSwing ? (bRaised ? 3.5f : 6.5f) : 4.5f;
			const float ArcHeight = bNeedsStep
				? FMath::Clamp(Span * (bIsSwing ? 0.28f : 0.22f), MinArc, MaxArc) * FMath::Sin(PI * StepP)
				: 0.f;

			const double OutSign = (Side == 1) ? 1.0 : -1.0;
			const float LatClear = (bIsSwing && Span > 9.f) ? (5.5f * FMath::Sin(PI * StepP)) : 0.f;

			FVector DesiredFoot = FMath::Lerp(StartFoot, EndFoot, StepP)
				+ RefUpAxis * static_cast<double>(ArcHeight)
				+ RefRightAxis * (OutSign * static_cast<double>(LatClear));

			const double FloorZ = FMath::Min(StartFoot.Z, EndFoot.Z);
			DesiredFoot.Z = FMath::Max(DesiredFoot.Z, FloorZ);
			FootGoalPos[Side] = FMath::Lerp(EndFoot, DesiredFoot, LowerBodyWeight);

			FQuat BaseFootRot = FQuat::Slerp(
				AnchorFeetCS[Side].GetRotation(),
				EnsureSameHemisphere(TargetFeetCS[Side].GetRotation(), AnchorFeetCS[Side].GetRotation()),
				StepP).GetNormalized();
			if (ArcHeight > 1.5f)
			{
				const float LiftCurve = FMath::Sin(PI * StepP);
				const float PitchDeg = FMath::Lerp(12.f, -4.f, StepP) * LiftCurve;
				BaseFootRot = (FQuat(RefRightAxis, FMath::DegreesToRadians(PitchDeg)) * BaseFootRot).GetNormalized();
			}
			FootGoalRot[Side] = FQuat::Slerp(TargetFeetCS[Side].GetRotation(),
				EnsureSameHemisphere(BaseFootRot, TargetFeetCS[Side].GetRotation()), LowerBodyWeight).GetNormalized();
		}

		FVector DesiredHip = DeadBlendPositionStaged(AnchorHipPos, AnchorHipVel, TargetHip, LowerAge, 0.f, Duration * 0.86f, DefaultDeadBlendHalfLife);
		const float DipBell = FMath::Sin(PI * SmootherStep(0.0f, 0.18f, PhaseLower));
		DesiredHip -= RefUpAxis * (bAuthoredUpper ? 0.7 : 1.4) * static_cast<double>(DipBell);

		const double SupportSign = (SupportIdx == 1) ? 1.0 : -1.0;
		const float ShiftBell = FMath::Sin(PI * SmootherStep(0.04f, 0.58f, PhaseLower));
		DesiredHip += RefRightAxis * (SupportSign * 4.8 * static_cast<double>(ShiftBell));

		const FVector LiveHipToThighL = LiveTargetCS.GetComponentSpaceTransform(Legs[0][0]).GetLocation() - LiveHipPos;
		const FVector LiveHipToThighR = LiveTargetCS.GetComponentSpaceTransform(Legs[1][0]).GetLocation() - LiveHipPos;
		DesiredHip = ApplySoftIKPelvisClamp(DesiredHip, LiveHipToThighL, LiveHipToThighR,
			FootGoalPos[0], FootGoalPos[1], RefLegLength[0], RefLegLength[1], RefUpAxis, 0.972);

		const float LowerEndFade = 1.f - SmootherStep(0.84f, 1.0f, PhaseLower);
		const float EffectiveLegWeight = LowerBodyWeight * LowerEndFade;
		Output.Pose[Hip].SetLocation(FMath::Lerp(RawTargetHip, DesiredHip, EffectiveLegWeight));

		const FQuat DesiredHipRot = DeadBlendRotationStaged(AnchorHipRot, AnchorHipAngVel, TargetHipRot, LowerAge, 0.f, Duration * 0.82f, DefaultDeadBlendHalfLife, 12.0);
		const FQuat FinalHipRot = EnsureSameHemisphere(
			FQuat::Slerp(RawTargetHipRot, EnsureSameHemisphere(DesiredHipRot, RawTargetHipRot), EffectiveLegWeight).GetNormalized(),
			PrevSolvedHipRot);
		Output.Pose[Hip].SetRotation(FinalHipRot);
		PrevSolvedHipRot = FinalHipRot;

		const float KneePoleBlend = SmootherStep(0.10f, 0.55f, PhaseLower);
		FCSPose<FCompactPose> LegCS;
		LegCS.InitPose(Output.Pose);
		TArray<FBoneTransform, TInlineAllocator<6>> LegTransforms;
		SolveLegIK(LegCS, Legs[0], FootGoalPos[0], FootGoalRot[0], RefForwardAxis, RefRightAxis,
			&AnchorKneePole[0], KneePoleBlend, false, EffectiveLegWeight, LegTransforms);
		SolveLegIK(LegCS, Legs[1], FootGoalPos[1], FootGoalRot[1], RefForwardAxis, RefRightAxis,
			&AnchorKneePole[1], KneePoleBlend, true, EffectiveLegWeight, LegTransforms);
		if (!LegTransforms.IsEmpty())
		{
			LegTransforms.Sort([](const FBoneTransform& A, const FBoneTransform& B) { return A.BoneIndex < B.BoneIndex; });
			LegCS.SafeSetCSBoneTransforms(LegTransforms);
			FCSPose<FCompactPose>::ConvertComponentPosesToLocalPosesSafe(LegCS, Output.Pose);
		}
	}

	// 3. Arms: Torso-Relative Primary Weapon Arm (Real 3D Blade Clearance + Pivot Sweep) + 100% Pure-FK Off-Hand
	if (bHaveArms && PhaseUpper < 1.f)
	{
		const float ArmPhase = SmootherStep(HoldArm, UpperDuration * 0.98f, EffectiveUpperAge);
		FCSPose<FCompactPose> ArmCS;
		ArmCS.InitPose(Output.Pose);
		ApplyBiomechanicalArms(ArmCS, Output.Pose,
			TargetHandsCS[0], TargetHandsCS[1],
			EffectiveUpperAge, HoldArm, UpperDuration * 0.98f,
			PhaseUpper, ArmPhase, UpperAlpha,
			CleanLiveWeight, PivotTurnWeight,
			!bAuthoredUpper && !bLowerBodyReleased, bAuthoredUpper);
	}

	// Advance monotonic progress cleanly for the next frame
	LowerProgress = FMath::Min(1.f, LowerProgress + Delta / FMath::Max(0.05f, Duration));
	UpperProgress = FMath::Min(1.f, UpperProgress + Delta / FMath::Max(0.05f, EffectiveUpperDur));
}

void FProject_JAnimNode_AttackRecovery::EvaluateCastStanceBrace(FPoseContext& Output)
{
	if (!bHaveFeet) { return; }

	const bool bWantStationaryBrace = RecoveryFrame.bCastActive && RecoveryFrame.bCastStationary;
	const bool bWantWalkingSpine    = RecoveryFrame.bCastActive && !RecoveryFrame.bCastStationary;

	if (RecoveryFrame.CastVisit != ActiveCastVisit)
	{
		ActiveCastVisit = RecoveryFrame.CastVisit;
	}

	const float BraceRate = bWantStationaryBrace ? (Delta / 0.24f) : (Delta / 0.22f);
	CastBraceWeight = FMath::Clamp(CastBraceWeight + (bWantStationaryBrace ? BraceRate : -BraceRate), 0.f, 1.f);

	const float WalkRate = bWantWalkingSpine ? (Delta / 0.20f) : (Delta / 0.20f);
	CastWalkSpineWeight = FMath::Clamp(CastWalkSpineWeight + (bWantWalkingSpine ? WalkRate : -WalkRate), 0.f, 1.f);

	if (CastBraceWeight <= UE_SMALL_NUMBER && CastWalkSpineWeight <= UE_SMALL_NUMBER)
	{
		return;
	}

	// A. Walking while Casting: preserve subtle hip-to-lower-spine locomotion cadence
	if (CastWalkSpineWeight > UE_SMALL_NUMBER && Joints[0] != INDEX_NONE && Hip != INDEX_NONE)
	{
		const FQuat PelvisRot = Output.Pose[Hip].GetRotation().GetNormalized();
		const FQuat Spine01Rot = Output.Pose[Joints[0]].GetRotation().GetNormalized();
		const FQuat PelvisTwist = FQuat::Slerp(FQuat::Identity, PelvisRot, 0.18f * CastWalkSpineWeight);
		Output.Pose[Joints[0]].SetRotation((PelvisTwist * Spine01Rot).GetNormalized());
	}

	// B. Stationary Standing Cast: Natural light bracing foot step + grounded pelvis sway
	if (CastBraceWeight <= UE_SMALL_NUMBER) { return; }

	FCSPose<FCompactPose> LiveCS;
	LiveCS.InitPose(Output.Pose);
	const FVector LiveHip = Output.Pose[Hip].GetLocation();
	const FTransform LiveFootL = LiveCS.GetComponentSpaceTransform(Legs[0][2]);
	const FTransform LiveFootR = LiveCS.GetComponentSpaceTransform(Legs[1][2]);

	const float Dur = FMath::Max(0.8f, RecoveryFrame.CastDuration);
	const float Elap = RecoveryFrame.CastElapsed;
	const float EntryP = SmootherStep(0.03f, 0.38f, Elap);
	const float ExitP  = SmootherStep(FMath::Max(0.45f, Dur - 0.44f), Dur, Elap);
	const float BraceEnv = EntryP * (1.f - ExitP);

	const float StepLift = FMath::Max(FMath::Sin(PI * EntryP) * 5.6f, FMath::Sin(PI * ExitP) * 5.0f);
	const FVector StepOffsetL = (RefForwardAxis * 13.5 - RefRightAxis * 7.2) * static_cast<double>(BraceEnv)
		+ RefUpAxis * static_cast<double>(StepLift);
	const FVector StepOffsetR = (-RefForwardAxis * 4.5 + RefRightAxis * 3.5) * static_cast<double>(BraceEnv);

	const float FootYawRad = FMath::DegreesToRadians(-7.5f * BraceEnv * CastBraceWeight);
	const FQuat GoalRotL = (FQuat(RefUpAxis, FootYawRad) * LiveFootL.GetRotation()).GetNormalized();
	const FQuat GoalRotR = LiveFootR.GetRotation();

	double HandSway = 0.0;
	if (bHaveArms)
	{
		const double HandAvgZ = 0.5 * (LiveCS.GetComponentSpaceTransform(Arms[0][2]).GetLocation().Z
			+ LiveCS.GetComponentSpaceTransform(Arms[1][2]).GetLocation().Z);
		HandSway = FMath::Clamp((HandAvgZ - (LiveHip.Z + 18.0)) * 0.075, -2.6, 2.8);
	}
	const double BreathWave = FMath::Sin(static_cast<double>(Elap) * 2.8) * 1.1;
	const FVector PelvisOffset = -RefUpAxis * (6.4 - HandSway * 0.50) * static_cast<double>(BraceEnv)
		+ RefForwardAxis * (4.2 + BreathWave) * static_cast<double>(BraceEnv)
		- RefRightAxis * (2.8 * static_cast<double>(BraceEnv));

	FVector DesiredHip = LiveHip + PelvisOffset * CastBraceWeight;
	const FVector GoalFootL = LiveFootL.GetLocation() + StepOffsetL * CastBraceWeight;
	const FVector GoalFootR = LiveFootR.GetLocation() + StepOffsetR * CastBraceWeight;

	const FVector LiveHipToThighL = LiveCS.GetComponentSpaceTransform(Legs[0][0]).GetLocation() - LiveHip;
	const FVector LiveHipToThighR = LiveCS.GetComponentSpaceTransform(Legs[1][0]).GetLocation() - LiveHip;
	DesiredHip = ApplySoftIKPelvisClamp(DesiredHip, LiveHipToThighL, LiveHipToThighR,
		GoalFootL, GoalFootR, RefLegLength[0], RefLegLength[1], RefUpAxis, 0.975);
	Output.Pose[Hip].SetLocation(DesiredHip);

	FCSPose<FCompactPose> CastLegCS;
	CastLegCS.InitPose(Output.Pose);
	TArray<FBoneTransform, TInlineAllocator<6>> LegTransforms;
	SolveLegIK(CastLegCS, Legs[0], GoalFootL, GoalRotL, RefForwardAxis, RefRightAxis, nullptr, 0.25f * CastBraceWeight, false, CastBraceWeight, LegTransforms);
	SolveLegIK(CastLegCS, Legs[1], GoalFootR, GoalRotR, RefForwardAxis, RefRightAxis, nullptr, 0.25f * CastBraceWeight, true, CastBraceWeight, LegTransforms);
	if (!LegTransforms.IsEmpty())
	{
		LegTransforms.Sort([](const FBoneTransform& A, const FBoneTransform& B) { return A.BoneIndex < B.BoneIndex; });
		CastLegCS.SafeSetCSBoneTransforms(LegTransforms);
		FCSPose<FCompactPose>::ConvertComponentPosesToLocalPosesSafe(CastLegCS, Output.Pose);
	}
}

void FProject_JAnimNode_AttackRecovery::Evaluate_AnyThread(FPoseContext& Output)
{
	SourcePose.Evaluate(Output);

	// Mode 0 = Baseline (completely bypassed, zero overhead).
	if (RecoveryFrame.Mode == 0 || Delta <= 0.f || Delta > 0.12f)
	{
		if (RecoveryFrame.Mode == 0)
		{
			ResetRecoveryState();
			bHasCachedIdle = false;
			CastBraceWeight = 0.f;
			CastWalkSpineWeight = 0.f;
		}
		return;
	}

	// Invalidate CachedIdle immediately on combat style / weapon swap
	if (RecoveryFrame.StyleCacheKey != CachedIdleStyleKey)
	{
		bHasCachedIdle = false;
		IdleCacheCooldown = 0.f;
		CachedIdleStyleKey = RecoveryFrame.StyleCacheKey;
	}

	// Passively cache the equipped weapon's clean Combat Idle pose whenever standing idle with no active montage!
	// Throttled to ~8Hz once warm (~87% idle worker savings for MMO crowds); guarantees sped-up montage tails NEVER contaminate recovery!
	if (!RecoveryFrame.bSettle && !RecoveryFrame.bCapture && !RecoveryFrame.bIsMoving
		&& !RecoveryFrame.bCastActive && RecoveryFrame.MontageSlotWeight <= 0.01f && RecoveryFrame.StyleCacheKey != 0)
	{
		IdleCacheCooldown -= Delta;
		if (!bHasCachedIdle || IdleCacheCooldown <= 0.f)
		{
			for (int32 I = 0; I < UpperJointCount; ++I)
			{
				CachedIdleLocalRot[I] = (Joints[I] != INDEX_NONE) ? Output.Pose[Joints[I]].GetRotation().GetNormalized() : FQuat::Identity;
			}
			FCSPose<FCompactPose> IdleCS;
			IdleCS.InitPose(Output.Pose);
			if (bHaveFeet)
			{
				CachedIdleHipPos = Output.Pose[Hip].GetLocation();
				CachedIdleHipRot = Output.Pose[Hip].GetRotation().GetNormalized();
				CachedIdleFeetCS[0] = IdleCS.GetComponentSpaceTransform(Legs[0][2]);
				CachedIdleFeetCS[1] = IdleCS.GetComponentSpaceTransform(Legs[1][2]);
			}
			if (bHaveArms)
			{
				CachedIdleHandsCS[0] = IdleCS.GetComponentSpaceTransform(Arms[0][2]);
				CachedIdleHandsCS[1] = IdleCS.GetComponentSpaceTransform(Arms[1][2]);
			}
			bHasCachedIdle = true;
			IdleCacheCooldown = 0.125f;
		}
	}

	// 1. Handle Standing/Walking CastUpperBody Stance Brace independently of DefaultSlot attacks.
	if (RecoveryFrame.bCastActive || CastBraceWeight > UE_SMALL_NUMBER || CastWalkSpineWeight > UE_SMALL_NUMBER)
	{
		EvaluateCastStanceBrace(Output);
	}

	// 2. Handle DefaultSlot Attack Recovery (Pure Runtime Biomechanical Recovery)
	if (RecoveryFrame.Visit == INDEX_NONE || RecoveryFrame.bInterrupted)
	{
		ResetRecoveryState();
		return;
	}

	if (!RecoveryFrame.bSettle)
	{
		if (!RecoveryFrame.bCapture) { return; }

		const bool bNewVisit = (CapturedVisit != RecoveryFrame.Visit);
		if (bNewVisit)
		{
			ResetRecoveryState();
		}

		// Capture pose & exponentially smoothed velocities (Dead Blending foundation)
		FCSPose<FCompactPose> Comp;
		Comp.InitPose(Output.Pose);

		for (int32 I = 0; I < UpperJointCount; ++I)
		{
			if (Joints[I] == INDEX_NONE) { continue; }
			const FQuat Rot = Output.Pose[Joints[I]].GetRotation().GetNormalized();
			if (!bNewVisit && bHasVelocitySample)
			{
				const FVector InstantVel = ComputeClampedAngularVelocity(PrevCapturedLocalRot[I], Rot, Delta, 10.0);
				AnchorLocalAngVel[I] = FMath::Lerp(AnchorLocalAngVel[I], InstantVel, 0.45f);
			}
			else
			{
				AnchorLocalAngVel[I] = FVector::ZeroVector;
			}
			AnchorLocalRot[I] = PrevCapturedLocalRot[I] = PrevSolvedLocalRot[I] = Rot;
		}

		if (bHaveFeet)
		{
			const FVector HipPos = Output.Pose[Hip].GetLocation();
			const FQuat HipRot = Output.Pose[Hip].GetRotation().GetNormalized();
			if (!bNewVisit && bHasVelocitySample)
			{
				const FVector InstHipVel = ((HipPos - PrevCapturedHipPos) / Delta).GetClampedToMaxSize(350.0);
				AnchorHipVel = FMath::Lerp(AnchorHipVel, InstHipVel, 0.45f);
				const FVector InstHipAngVel = ComputeClampedAngularVelocity(PrevCapturedHipRot, HipRot, Delta, 8.0);
				AnchorHipAngVel = FMath::Lerp(AnchorHipAngVel, InstHipAngVel, 0.45f);
			}
			else
			{
				AnchorHipVel = FVector::ZeroVector;
				AnchorHipAngVel = FVector::ZeroVector;
			}
			AnchorHipPos = PrevCapturedHipPos = HipPos;
			AnchorHipRot = PrevCapturedHipRot = PrevSolvedHipRot = HipRot;

			for (int32 Side = 0; Side < 2; ++Side)
			{
				const FTransform FootCS = Comp.GetComponentSpaceTransform(Legs[Side][2]);
				AnchorFeetCS[Side] = FootCS;

				// Capture exact live knee bend direction so Frame 0 of recovery has 0.0 deg knee pop
				const FVector ThP = Comp.GetComponentSpaceTransform(Legs[Side][0]).GetLocation();
				const FVector CfP = Comp.GetComponentSpaceTransform(Legs[Side][1]).GetLocation();
				const FVector FtP = FootCS.GetLocation();
				const FVector LegAx = (FtP - ThP).GetSafeNormal();
				FVector KneeBend = (CfP - ThP) - LegAx * FVector::DotProduct(CfP - ThP, LegAx);
				AnchorKneePole[Side] = KneeBend.Normalize() ? KneeBend : RefForwardAxis;
			}
		}

		if (bHaveArms)
		{
			for (int32 Side = 0; Side < 2; ++Side)
			{
				AnchorHandsCS[Side] = Comp.GetComponentSpaceTransform(Arms[Side][2]);
			}
			const FVector PelvisP = Hip != INDEX_NONE ? Comp.GetComponentSpaceTransform(Hip).GetLocation() : FVector::ZeroVector;
			const FVector SpineTopP = TopSpineBone != INDEX_NONE ? Comp.GetComponentSpaceTransform(TopSpineBone).GetLocation() : (PelvisP + RefUpAxis * 52.0);
			const FTorsoFrame CapTorso = BuildTorsoFrame(PelvisP, SpineTopP,
				Comp.GetComponentSpaceTransform(Arms[0][0]).GetLocation(),
				Comp.GetComponentSpaceTransform(Arms[1][0]).GetLocation(), RefForwardAxis, RefForwardCrossSign);
			if (CapTorso.bValid)
			{
				AnchorTorsoForward = CapTorso.Forward;
				bHasAnchorTorsoForward = true;
			}
		}

		AnchorActorYawDeg = RecoveryFrame.ActorYawDeg;
		CapturedVisit = RecoveryFrame.Visit;
		bHasVelocitySample = true;
		Duration = UpperDuration = LowerProgress = UpperProgress = 0.f;
		return;
	}

	if (CapturedVisit != RecoveryFrame.Visit) { return; }
	if (Duration > 0.f && LowerProgress >= 1.f && UpperProgress >= 1.f) { return; }

	EvaluateRecovery(Output);
}
