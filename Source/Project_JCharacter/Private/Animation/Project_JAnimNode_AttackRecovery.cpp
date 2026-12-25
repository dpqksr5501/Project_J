#include "Animation/Project_JAnimNode_AttackRecovery.h"

#include "Animation/Project_JCharacterAnimInstanceProxy.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Animation/Project_JBiomechanicalRecovery.h"
#include "Animation/Project_JGuidedArmSolver.h"
#include "Misc/MemStack.h"
#include "TwoBoneIK.h"
#include "Animation/Project_JBladeContact.h"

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
	constexpr float StanceFadeStart = 0.84f;

	double HipExtrapolationDegrees(float DeepCrouch)
	{
		return FMath::Lerp(4.5, 2.0, static_cast<double>(DeepCrouch));
	}

	using FLimb = TStaticArray<FCompactPoseBoneIndex, 3>;

	FTransform GetParentComponent(FCSPose<FCompactPose>& Pose, FCompactPoseBoneIndex Bone)
	{
		const auto Parent = Pose.GetPose().GetParentBoneIndex(Bone);
		return Parent != INDEX_NONE ? Pose.GetComponentSpaceTransform(Parent) : FTransform::Identity;
	}

	void ApplyBladeContact(FCompactPose& Pose, const FProject_JBladePlane& Plane, const TStaticArray<FLimb, 2>& Arms)
	{
		FCSPose<FCompactPose> CS;
		CS.InitPose(Pose);
		const int32 Side = Plane.bPrimaryLeft ? 0 : 1;
		const auto Wrist = Arms[Side][2];
		const FTransform Primary = CS.GetComponentSpaceTransform(Wrist);
		const FQuat DeltaQ = BladeContactRotation(Plane, Primary);
		if (DeltaQ.IsIdentity() || DeltaQ.ContainsNaN()) return;
		const FQuat Parent = GetParentComponent(CS, Wrist).GetRotation();
		Pose[Wrist].SetRotation((Parent.Inverse() * DeltaQ * Primary.GetRotation()).GetNormalized());

		// Carry only the authored supporting hand. A free arm retains its FK pose.
		if (Plane.OffHand <= UE_SMALL_NUMBER) return;
		const auto& Arm = Arms[1 - Side];
		const FTransform Shoulder = GetParentComponent(CS, Arm[0]);
		FTransform Upper = CS.GetComponentSpaceTransform(Arm[0]);
		FTransform Lower = CS.GetComponentSpaceTransform(Arm[1]);
		FTransform Hand = CS.GetComponentSpaceTransform(Arm[2]);
		const FQuat Carry = FQuat::Slerp(FQuat::Identity, DeltaQ, Plane.OffHand);
		const FVector Goal = Primary.GetLocation() + Carry.RotateVector(Hand.GetLocation() - Primary.GetLocation());
		const FVector Elbow = Lower.GetLocation();
		const FVector Pole = FVector::VectorPlaneProject(Elbow - Upper.GetLocation(), (Goal - Upper.GetLocation()).GetSafeNormal());
		if (Pole.IsNearlyZero()) return;
		const FQuat Rotation = Carry * Hand.GetRotation();
		AnimationCore::SolveTwoBoneIK(Upper, Lower, Hand, Upper.GetLocation() + Pole.GetSafeNormal()*100., Goal, false, 1., 1.);
		Hand.SetRotation(Rotation.GetNormalized());
		Pose[Arm[0]] = Upper.GetRelativeTransform(Shoulder);
		Pose[Arm[1]] = Lower.GetRelativeTransform(Upper);
		Pose[Arm[2]] = Hand.GetRelativeTransform(Lower);
	}

	void SolveLegIK(FCompactPose& Pose, const FTransform& HipCS, const FLimb& Leg,
		const FVector& GoalPos, const FQuat& GoalRot, const FVector& ForwardAxis, const FVector& RightAxis,
		const FVector* BlendFromPole, float PoleBlendAlpha, bool bIsRightLeg, float BlendWeight, const FQuat& StanceYaw = FQuat::Identity)
	{
		if (BlendWeight <= UE_SMALL_NUMBER) { return; }
		const FTransform OrigThigh = Pose[Leg[0]] * HipCS;
		const FTransform OrigCalf = Pose[Leg[1]] * OrigThigh;
		const FTransform OrigFoot = Pose[Leg[2]] * OrigCalf;

		FTransform Thigh = OrigThigh;
		FTransform Calf = OrigCalf;
		FTransform Foot = OrigFoot;

		const FVector ThighPos = Thigh.GetLocation();
		const double OutSign = bIsRightLeg ? 1.0 : -1.0;
		const FVector AnatomicalKneePole = (ForwardAxis * 0.92 + RightAxis * (OutSign * 0.24)).GetSafeNormal();
		// A stance brace uses the live bend. Recovery owns a captured direction
		// independent of the outgoing slot's leg orientation.
		const FVector StartPole = BlendFromPole ? *BlendFromPole : ReferenceKneePole(
			Calf.GetLocation() - ThighPos, (Foot.GetLocation() - ThighPos).GetSafeNormal(), AnatomicalKneePole);
		const FVector GoalAxis = (GoalPos - ThighPos).GetSafeNormal();
		// Component-space foot goals already include the locomotion share.
		// Blend the bend direction, then solve once at the true leg lengths.
		const bool bRelease = BlendFromPole && BlendWeight < 1.f - UE_SMALL_NUMBER;
		const FVector Outward = RightAxis * OutSign;
		FVector Pole = RecoveryKneePole(StartPole, AnatomicalKneePole,
			bRelease ? FVector::DownVector : GoalAxis, Outward, PoleBlendAlpha);
		if (bRelease)
		{
			const FVector LivePole = ReferenceKneePole(Calf.GetLocation() - ThighPos,
				(Foot.GetLocation() - ThighPos).GetSafeNormal(), AnatomicalKneePole);
			Pole = RecoveryKneePole(LivePole, StanceYaw.RotateVector(Pole), GoalAxis, Outward, BlendWeight);
		}
		AnimationCore::SolveTwoBoneIK(Thigh, Calf, Foot, ThighPos + Pole * 100.0, GoalPos, false, 1.0, 1.0);
		Foot.SetRotation(EnsureSameHemisphere(GoalRot.GetNormalized(), OrigFoot.GetRotation()));

		if (!BlendFromPole && BlendWeight < 1.f - UE_SMALL_NUMBER)
		{
			Thigh.Blend(OrigThigh, Thigh, BlendWeight);
			Calf.Blend(OrigCalf, Calf, BlendWeight);
			Foot.Blend(OrigFoot, Foot, BlendWeight);
		}

		Pose[Leg[0]] = Thigh.GetRelativeTransform(HipCS);
		Pose[Leg[1]] = Calf.GetRelativeTransform(Thigh);
		Pose[Leg[2]] = Foot.GetRelativeTransform(Calf);
	}
}

void FProject_JAnimNode_AttackRecovery::ResetRecoveryState()
{
	CapturedVisit = INDEX_NONE;
	bHasVelocitySample = false;
	bMovingRecovery = bLowerBodyReleased = false;
	Duration = 0.f;
	UpperDuration = MovingUpperDuration = 0.f;
	LowerProgress = 0.f;
	UpperProgress = 0.f;
	LowerBodyWeight = 0.f;
	DeepCrouchFactor = 0.f;
	SwingFootIndex = 0;
	bHasAnchorTorsoForward = false;
	bHasAnchorHeadCS = false;
	bArmDepartCaptured = false;
	bArmsNeedCatchup = false;
	bTwoHandedGuard = false;
	bHasFilteredLiveTargets = false;
	bRecoveryBypassedAlreadyIdle = false;
	PrimaryArmBendState.Reset();
}

void FProject_JAnimNode_AttackRecovery::ResetPresentationState()
{
	ResetRecoveryState();
	ReturnOwner = BlendRecipient = INDEX_NONE;
	RemainingReturn = 0.f;
	bHasCachedIdle = false;
	bHasCachedIdleHeadCS = false;
	IdleCacheCooldown = 0.f;
	CastBraceWeight = 0.f;
	CastWalkSpineWeight = 0.f;
	ActiveCastVisit = INDEX_NONE;
	CastPoseElapsed = CastPoseDuration = 0.f;
}

void FProject_JAnimNode_AttackRecovery::PreUpdate(const UAnimInstance* Instance)
{
	const auto* Player = Cast<UProject_JPlayerAnimInstance>(Instance);
	RecoveryProxy = Player ? &Player->GetProxyOnGameThread<FProject_JCharacterAnimInstanceProxy>() : nullptr;
}

void FProject_JAnimNode_AttackRecovery::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	SourcePose.Initialize(Context);
	ResetPresentationState();
	Frame = {};
	PoseOwnership = {};
	CachedIdleStyleKey = 0;
	BoneAsset = nullptr;
	LastUpdate.Reset();
	PendingDelta = 0.f;
}

void FProject_JAnimNode_AttackRecovery::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
	SourcePose.CacheBones(Context);
	const FBoneContainer& Bones = Context.AnimInstanceProxy->GetRequiredBones();
	TStaticArray<FCompactPoseBoneIndex, UpperJointCount> PreviousJoints;
	if (BoneAsset) { PreviousJoints = Joints; }
	const bool bHadFeet = bHaveFeet;
	const bool bHadArms = bHaveArms;
	const FCompactPoseBoneIndex PrevNeck02 = Neck02Bone;
	const FCompactPoseBoneIndex PrevHead = HeadBone;
	bool bSameLayout = BoneAsset && BoneAsset == Bones.GetAsset();
	BoneAsset = Bones.GetAsset();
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
		if (bSameLayout)
		{
			bSameLayout = (PreviousJoints[Index] == INDEX_NONE) == (Joints[Index] == INDEX_NONE);
		}
	}
	// Resolve highest available chest spine bone (supports both 5-spine UE5 Manny/Quinn and 3-spine custom rigs!)
	TopSpineBone = (Joints[4] != INDEX_NONE) ? Joints[4] : ((Joints[3] != INDEX_NONE) ? Joints[3] : Joints[2]);
	Neck02Bone = Resolve(TEXT("neck_02"));
	HeadBone = Resolve(TEXT("head"));
	if (bSameLayout)
	{
		bSameLayout = ((PrevNeck02 == INDEX_NONE) == (Neck02Bone == INDEX_NONE))
			&& ((PrevHead == INDEX_NONE) == (HeadBone == INDEX_NONE));
	}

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

	if (bSameLayout && bHadFeet == bHaveFeet && bHadArms == bHaveArms) { return; }
	ResetPresentationState();
	PoseOwnership = {};

	FMemMark Mark(FMemStack::Get());
	FCompactPose Reference;
	Reference.ResetToRefPose(Bones);
	for (int32 Index = 0; Index < UpperJointCount; ++Index)
	{
		RefLocalRot[Index] = Joints[Index] != INDEX_NONE ? Reference[Joints[Index]].GetRotation().GetNormalized() : FQuat::Identity;
		PrevSolvedLocalRot[Index] = RefLocalRot[Index];
	}
	PrevSolvedNeck02Rot = (Neck02Bone != INDEX_NONE) ? Reference[Neck02Bone].GetRotation().GetNormalized() : FQuat::Identity;
	PrevSolvedHeadRot   = (HeadBone != INDEX_NONE)   ? Reference[HeadBone].GetRotation().GetNormalized()   : FQuat::Identity;

	RefPelvisLocal = bHaveFeet ? Reference[Hip].GetLocation() : FVector::ZeroVector;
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
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FVector ThighPos = RefCS.GetComponentSpaceTransform(Legs[Side][0]).GetLocation();
			const FVector CalfPos = RefCS.GetComponentSpaceTransform(Legs[Side][1]).GetLocation();
			const FTransform& FootCS = RefCS.GetComponentSpaceTransform(Legs[Side][2]);
			const FVector FootPos = FootCS.GetLocation();
			RefFeetPos[Side] = FootPos;
			const auto Ball = Resolve(Side == 0 ? TEXT("ball_l") : TEXT("ball_r"));
			FootCenterLocal[Side] = Ball != INDEX_NONE
				? 0.5 * FootCS.InverseTransformPosition(RefCS.GetComponentSpaceTransform(Ball).GetLocation())
				: FVector::ZeroVector;
			RefLegLength[Side] = FVector::Distance(ThighPos, CalfPos) + FVector::Distance(CalfPos, FootPos);
		}
	}

}

void FProject_JAnimNode_AttackRecovery::Update_AnyThread(const FAnimationUpdateContext& Context)
{
	Frame = RecoveryProxy && Context.AnimInstanceProxy == RecoveryProxy
		? RecoveryProxy->GetAttackRecoveryFrame() : FProject_JAttackRecoveryFrame{};
	const FGraphTraversalCounter& Counter = Context.AnimInstanceProxy->GetUpdateCounter();
	if (LastUpdate.HasEverBeenUpdated() && !LastUpdate.WasSynchronizedCounter(Counter))
	{
		// Another graph branch was evaluated while this node was irrelevant.
		ResetPresentationState();
		PendingDelta = 0.f;
	}
	if (!LastUpdate.IsSynchronized_All(Counter))
	{
		PendingDelta = FMath::Min(1.f, PendingDelta + SanitizeRecoveryDelta(Context.GetDeltaTime()));
		LastUpdate.SynchronizeWith(Counter);
	}
	SourcePose.Update(Context);
}

bool FProject_JAnimNode_AttackRecovery::ApplyBiomechanicalArms(FCSPose<FCompactPose>& ComponentPose, FCompactPose& OutPose,
	const FTransform& GoalHandL, const FTransform& GoalHandR,
	float EffectiveUpperAge, float HoldDuration, float TotalDuration,
	float UpperPhase, float ArmPhase, float UpperAlpha,
	float CleanLiveTargetWeight, float PivotTurnWeight, float MoveShare,
	bool bUseOuterArc, bool bSkipOuterIK)
{
	if (!bHaveArms || UpperAlpha <= UE_SMALL_NUMBER) { return false; }

	const FVector PelvisPos = Hip != INDEX_NONE ? ComponentPose.GetComponentSpaceTransform(Hip).GetLocation() : FVector::ZeroVector;
	const FVector SpineTopPos = TopSpineBone != INDEX_NONE ? ComponentPose.GetComponentSpaceTransform(TopSpineBone).GetLocation() : (PelvisPos + RefUpAxis * 52.0);
	const FVector ShL = ComponentPose.GetComponentSpaceTransform(Arms[0][0]).GetLocation();
	const FVector ShR = ComponentPose.GetComponentSpaceTransform(Arms[1][0]).GetLocation();
	const FTorsoFrame Torso = BuildTorsoFrame(PelvisPos, SpineTopPos, ShL, ShR, RefForwardAxis, RefForwardCrossSign);

	// Sample the live arm locals and mask the remaining montage tail with the cached idle.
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

	// The profile selects which anatomical arm carries the weapon.
	const int32 PrimarySide = Frame.bPrimaryHandIsLeft ? 0 : 1;
	const int32 OffSide = 1 - PrimarySide;
	const bool bPrimaryIsRight = (PrimarySide == 1);
	const double PrimarySideSign = bPrimaryIsRight ? 1.0 : -1.0;

	// A moving handoff releases the gesture without reopening the passive grip gate.
	const EProject_JOffHandReadyStyle ReadyStyle = Frame.OffHandReachability.RecoveryReadyStyle;
	if (!bArmDepartCaptured)
	{
		const FVector GuardL = bHasCachedIdle ? CachedIdleHandsCS[0].GetLocation() : GoalHandL.GetLocation();
		const FVector GuardR = bHasCachedIdle ? CachedIdleHandsCS[1].GetLocation() : GoalHandR.GetLocation();
		bTwoHandedGuard = Frame.bHasSecondaryGrip && FVector::DistSquared(GuardL, GuardR) < FMath::Square(24.0);
	}
	const bool bGatePassiveGrip = bTwoHandedGuard
		&& ReadyStyle != EProject_JOffHandReadyStyle::CounterBalanceSide
		&& ReadyStyle != EProject_JOffHandReadyStyle::KeepOwnIdle
		&& !bSkipOuterIK;
	const bool bUseTwoHandedDelayedFK = bGatePassiveGrip && MoveShare < 1.f;

	const float RejoinStart = FMath::Clamp(Frame.OffHandReachability.RecoveryOffHandRejoinStartPhase, 0.10f, 0.90f);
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
		// Keep one continuously changing arm clock across the stance release.
		// Switching end times in one sample can skip the entire reach.
		const bool bOff = Side == OffSide;
		const float MoveEnd = bOff ? FMath::Lerp(.56f, .42f, PivotTurnWeight)
			: FMath::Lerp(.86f, .62f, PivotTurnWeight);
		const float MoveDecay = bOff ? .65f : FMath::Lerp(.85f, .55f, PivotTurnWeight);
		const double MoveLimit = bOff ? 3.5 : FMath::Lerp(5., 2.5, double(PivotTurnWeight));
		const bool bDelayed2HOffHand = bOff && bUseTwoHandedDelayedFK;
		const int32 Idx[3] = { UpperArmStartIdx + Side, LowerArmStartIdx + Side, HandStartIdx + Side };
		for (int32 K = 0; K < 3; ++K)
		{
			const int32 J = Idx[K];
			if (Joints[J] == INDEX_NONE) { continue; }
			const FQuat TargetQ = PreIKLocalRot[Side * 3 + K];
			FQuat DeadQ = TargetQ;
			if (!bDelayed2HOffHand || MoveShare > 0.f)
			{
				DeadQ = DeadBlendRotationStaged(AnchorLocalRot[J], AnchorLocalAngVel[J], TargetQ,
					EffectiveUpperAge, HoldDuration * (1.f - MoveShare), TotalDuration * FMath::Lerp(1.f, MoveEnd, MoveShare),
					ArmHalfLife * FMath::Lerp(1.f, MoveDecay, MoveShare), FMath::Lerp(6.5, MoveLimit, double(MoveShare)));
			}
			if (bDelayed2HOffHand)
			{
				const FQuat SafeRef = RefLocalRot[J].GetNormalized();
				const FQuat ReadyQ = FQuat::Slerp(SafeRef, TargetQ, ReadyRatios[K]).GetNormalized();
				const FQuat Stage1Q = DeadBlendRotationStaged(AnchorLocalRot[J], AnchorLocalAngVel[J], ReadyQ,
					EffectiveUpperAge, HoldDuration * 0.5f, RejoinStartTime, ArmHalfLife, 6.5);
				const float RejoinAlpha = SmootherStep(RejoinStart, 0.96f, UpperPhase);
				const FQuat StanceQ = FQuat::Slerp(Stage1Q, TargetQ, RejoinAlpha).GetNormalized();
				DeadQ = MoveShare > 0.f ? FQuat::Slerp(StanceQ, DeadQ, MoveShare).GetNormalized() : StanceQ;
			}
			const FQuat BlendedFK = FQuat::Slerp(TargetQ, EnsureSameHemisphere(DeadQ, TargetQ), UpperAlpha).GetNormalized();
			const FQuat FinalQ = EnsureSameHemisphere(BlendedFK, PrevSolvedLocalRot[J]);
			OutPose[Joints[J]].SetRotation(FinalQ);
		}
	}

	// The arm chains are independent. Rebuild their component transforms from the FK locals
	// and their unchanged clavicle parents, without copying the whole compact pose again.
	const FTransform OffParent = GetParentComponent(ComponentPose, Arms[OffSide][0]);
	const FTransform PrimaryParent = GetParentComponent(ComponentPose, Arms[PrimarySide][0]);
	const FTransform InUpper = OutPose[Arms[PrimarySide][0]] * PrimaryParent;
	const FTransform InLower = OutPose[Arms[PrimarySide][1]] * InUpper;
	FTransform InHand = OutPose[Arms[PrimarySide][2]] * InLower;

	// Pure-FK Off-Hand Torso Clearance Guard: if a wide slash ended with the off-hand crossed over the chest,
	// apply a gentle single-bone outward/forward swing on upperarm_off (<= 26 deg) ONLY when elbow/hand enters
	// the torso cylinder — zero IK, zero elbow inversion, zero chicken-wing!
	if (Torso.bValid && !bSkipOuterIK && UpperAlpha > UE_SMALL_NUMBER)
	{
		const FTransform ShOffT = OutPose[Arms[OffSide][0]] * OffParent;
		const FTransform ElOffT = OutPose[Arms[OffSide][1]] * ShOffT;
		const FVector ElOffP = ElOffT.GetLocation();
		const FVector HdOffP = (OutPose[Arms[OffSide][2]] * ElOffT).GetLocation();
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
	const float EntryRamp = SmoothStep(0.0f, 0.08f, UpperPhase);
	FQuat RawHandRot = InHand.GetRotation().GetNormalized();
	if (bUseOuterArc && bHasCachedIdle)
	{
		RawHandRot = GuardReturnRotation(AnchorHandsCS[PrimarySide].GetRotation(),
			CachedIdleHandsCS[PrimarySide].GetRotation(), AnchorWristAngularVelocity, EffectiveUpperAge, ArmPhase);
		if (Frame.bHasWeaponBladeAxis)
		{
			RawHandRot = LimitBladeDip(RawHandRot, Frame.WeaponBladeAxisInHandLocal,
				Frame.WeaponBladeLengthCm, InHand.GetLocation().Z);
		}
		// Seed FK and the entering IK from the same blade motion. Summing the
		// independently braked shoulder, elbow and wrist overshoots a fast cut.
		if (EntryRamp < 1.f)
		{
			InHand.SetRotation(RawHandRot);
			OutPose[Arms[PrimarySide][2]].SetRotation((InLower.GetRotation().Inverse() * RawHandRot).GetNormalized());
		}
	}
	if (!bArmDepartCaptured || ArmPhase <= UE_SMALL_NUMBER)
	{
		const FTransform& LiveFKPrimary = InHand;
		PrimaryArmDepartRelTorso = ToTorsoPos(LiveFKPrimary.GetLocation());
		SmoothedHandRelTorso = PrimaryArmDepartRelTorso;
		SmoothedHandRotRelTorso = ToTorsoRot(LiveFKPrimary.GetRotation());
		bArmDepartCaptured = true;
	}

	// Engage Primary Weapon Arm Outer-Arc + Forearm-Chord + Real 3D Blade Clearance cleanly.
	// Drive exit fades from LINEAR UpperPhase (not S-curved ArmPhase, which compressed 0.84..1.0 into ~1 frame!)
	// so SmoothedHand converges smoothly onto BaseFKPrimary well before recovery ends even during 180-deg pivot turns!
	const float TargetExitFade = 1.f - SmootherStep(FMath::Lerp(0.54f, 0.36f, PivotTurnWeight), FMath::Lerp(0.94f, 0.76f, PivotTurnWeight), UpperPhase);
	const float JointExitFade = 1.f - SmootherStep(FMath::Lerp(0.76f, 0.56f, PivotTurnWeight), FMath::Lerp(1.0f, 0.88f, PivotTurnWeight), UpperPhase);
	// Let the extrapolated arm brake before handing it to the filtered arc.
	// Applying full IK to an interpolated target on entry filters the moving
	// FK chain as well, causing a discontinuous drop in blade velocity.
	const float PrimaryIKEnv = bSkipOuterIK ? 0.f : (TargetExitFade * UpperAlpha);
	const float IKApplyWeight = bSkipOuterIK ? 0.f : (EntryRamp * JointExitFade * UpperAlpha);
	if (IKApplyWeight <= UE_SMALL_NUMBER)
	{
		return bGatePassiveGrip;
	}

	const FGuidedArmBendSettings BendSettings;
	const FQuat BaseFKPrimary[3] = {
		OutPose[Arms[PrimarySide][0]].GetRotation().GetNormalized(),
		OutPose[Arms[PrimarySide][1]].GetRotation().GetNormalized(),
		OutPose[Arms[PrimarySide][2]].GetRotation().GetNormalized()
	};

	const FVector DepartPosCS = FromTorsoPos(PrimaryArmDepartRelTorso);

	const FVector* BladeAxisPtr = Frame.bHasWeaponBladeAxis ? &Frame.WeaponBladeAxisInHandLocal : nullptr;
	const float BladeLenCm = Frame.bHasWeaponBladeAxis ? Frame.WeaponBladeLengthCm : 0.f;
	const FVector ShPrimaryPos = InUpper.GetLocation();

	// Always sweep around the torso's cylindrical front/weapon-side hemisphere (never linear chord through the chest!)
	FVector ArcPos = EvaluateOuterArcHandPosition(DepartPosCS, GoalPrimaryHand.GetLocation(), Torso, bPrimaryIsRight, ArmPhase,
		bUseOuterArc ? 14.0 : 13.0);
	if (!bUseOuterArc && Torso.bValid && PivotTurnWeight > UE_SMALL_NUMBER)
	{
		// Moving / Sharp-Turn Pivot: pure lateral/forward chest clearance (no downward dip that drops the blade!)
		const float MoveW = SmoothStep(0.f, 1.f, ArmPhase);
		const double SweepEnv = static_cast<double>(FMath::Sin(PI * MoveW) * PivotTurnWeight);
		ArcPos += (Torso.Right * (PrimarySideSign * 5.0) + Torso.Forward * 3.0) * SweepEnv;
	}
	const FVector RawTargetPos = EnforceBladeAndTorsoClearance(ArcPos, RawHandRot, Torso, bPrimaryIsRight,
		bUseOuterArc ? 14.0 : 13.0, BladeAxisPtr, BladeLenCm, &RawHandRot, &ShPrimaryPos);

	// Filter wrist goal in Torso-Relative Space with per-frame velocity/angular-rate safeguard (makes 1-frame pops impossible!)
	const FVector DesiredPosRel = ToTorsoPos(FMath::Lerp(InHand.GetLocation(), RawTargetPos, PrimaryIKEnv));
	const FQuat DesiredRotRel = ToTorsoRot(FQuat::Slerp(InHand.GetRotation(), EnsureSameHemisphere(RawHandRot, InHand.GetRotation()), PrimaryIKEnv).GetNormalized());
	const float MoveGoalTau = FMath::Lerp(0.020f, 0.010f, PivotTurnWeight);
	const float GoalSmoothAlpha = 1.f - FMath::Exp(-Delta / (bMovingRecovery ? MoveGoalTau : GoalFilterTauSeconds));
	const FVector NextPos = FMath::Lerp(SmoothedHandRelTorso, DesiredPosRel, GoalSmoothAlpha);
	const FQuat SafeTargetRot = EnsureSameHemisphere(DesiredRotRel, SmoothedHandRotRelTorso);
	const FQuat NextRot = FQuat::Slerp(SmoothedHandRotRelTorso, SafeTargetRot, GoalSmoothAlpha).GetNormalized();
	LimitWristTargetStep(SmoothedHandRelTorso, SmoothedHandRotRelTorso, NextPos, NextRot, Delta, bMovingRecovery);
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
		? FMath::Lerp(PreIKPole, AnatomicalPole, PrimaryIKEnv).GetSafeNormal()
		: AnatomicalPole;
	const FVector ExplicitElbowGuide = InUpper.GetLocation() + (BlendedPole.IsNearlyZero() ? AnatomicalPole : BlendedPole) * 45.0;

	FTransform OutUpper, OutLower, OutHand;
	if (SolveGuidedArm(InUpper, InLower, InHand, WristTarget, AnatomicalPole, &ExplicitElbowGuide, true,
		OutUpper, OutLower, OutHand, nullptr, &PrimaryArmBendState, &BendSettings, static_cast<double>(Delta)))
	{
		OutPose[Arms[PrimarySide][0]] = OutUpper.GetRelativeTransform(PrimaryParent);
		OutPose[Arms[PrimarySide][1]] = OutLower.GetRelativeTransform(OutUpper);
		OutPose[Arms[PrimarySide][2]] = OutHand.GetRelativeTransform(OutLower);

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
		}
	}
	return bGatePassiveGrip;
}

void FProject_JAnimNode_AttackRecovery::ApplyArmContinuity(FCompactPose& Pose, FCSPose<FCompactPose>& ComponentPose)
{
	bArmsNeedCatchup = false;
	if (!bHaveArms || Frame.bAuthoredUpperReturn) return;

	// Commit the final pose once, after both FK and IK. Capture seeds the same
	// history for the first evaluation and for independent weapon handoffs.
	const double Dt = FMath::Clamp(double(Delta), 0.0, 1.0 / 30.0);
	const auto Advance = [this](const FQuat& Previous, const FQuat& Target, double Step, double MinDot)
	{
		const FQuat Aligned = EnsureSameHemisphere(Target, Previous);
		if ((Previous | Aligned) >= MinDot) return Aligned;
		const double Angle = Previous.AngularDistance(Aligned);
		if (Angle <= UE_DOUBLE_SMALL_NUMBER) return Aligned;
		bArmsNeedCatchup = true;
		return FQuat::Slerp(Previous, Aligned, Step / Angle).GetNormalized();
	};

	const int32 Primary = Frame.bPrimaryHandIsLeft ? 0 : 1;
	const auto& Arm = Arms[Primary];
	const auto Clav = Joints[ClavicleStartIdx + Primary];
	const bool bDirectClavicle = Clav != INDEX_NONE && Pose.GetParentBoneIndex(Arm[0]) == Clav;
	const FQuat ShoulderBase = GetParentComponent(ComponentPose, bDirectClavicle ? Clav : Arm[0]).GetRotation();
	const auto ForearmRotation = [&]()
	{
		const FQuat Shoulder = bDirectClavicle ? ShoulderBase * Pose[Clav].GetRotation() : ShoulderBase;
		return (Shoulder * Pose[Arm[0]].GetRotation() * Pose[Arm[1]].GetRotation()).GetNormalized();
	};
	// Capture the solved blade orientation before limiting the shoulder and
	// elbow. Their catch-up must not send the blade back through the same arc.
	const FQuat Desired = (ForearmRotation() * Pose[Arm[2]].GetRotation()).GetNormalized();
	const double JointStep = FMath::DegreesToRadians(540. * Dt);
	const double JointDot = FMath::Cos(JointStep * .5);
	// A fast slot fade can rotate the clavicle and upper arm in the same
	// direction. These proximal rotations have the longest lever at the grip.
	const double ShoulderStep = FMath::DegreesToRadians(240. * Dt);
	const double ShoulderDot = FMath::Cos(ShoulderStep * .5);
	for (int32 J = ClavicleStartIdx; J < UpperJointCount; ++J)
	{
		if (J == HandStartIdx + Primary || Joints[J] == INDEX_NONE) continue;
		FQuat& Previous = PrevSolvedLocalRot[J];
		const bool bShoulder = J < LowerArmStartIdx;
		Previous = Advance(Previous, Pose[Joints[J]].GetRotation(),
			bShoulder ? ShoulderStep : JointStep, bShoulder ? ShoulderDot : JointDot);
		Pose[Joints[J]].SetRotation(Previous);
	}

	// Transport the previous output with the chest on movement. Releasing
	// movement input cannot reset the wrist or reacquire a planted stance.
	const FQuat Chest = TopSpineBone != INDEX_NONE
		? ComponentPose.GetComponentSpaceTransform(TopSpineBone).GetRotation() : FQuat::Identity;
	const FQuat Start = bMovingRecovery
		? (Chest * PreviousChestCS.Inverse() * PreviousWristCS).GetNormalized() : PreviousWristCS;
	const FQuat Parent = ForearmRotation();
	const double WristStep = FMath::DegreesToRadians((bMovingRecovery ? 420. : 298.5) * Dt);
	PreviousWristCS = Advance(Start, Desired, WristStep, FMath::Cos(WristStep * .5));
	PreviousChestCS = Chest;
	FQuat& Local = PrevSolvedLocalRot[HandStartIdx + Primary];
	Local = EnsureSameHemisphere((Parent.Inverse() * PreviousWristCS).GetNormalized(), Local);
	Pose[Arm[2]].SetRotation(Local);
}

void FProject_JAnimNode_AttackRecovery::ApplyGroundedReturn(FCompactPose& OutPose, FCSPose<FCompactPose>& LiveTargetCS,
	const FVector& TargetHip, const FQuat& TargetHipRot, const TStaticArray<FTransform, 2>& TargetFeetCS)
{
	const float PhaseLower = LowerProgress;
	const float LowerAge = PhaseLower * Duration;
	const FVector LiveHipPos = OutPose[Hip].GetLocation();
	const FQuat LiveHipRot = OutPose[Hip].GetRotation().GetNormalized();
	const int32 SupportIdx = 1 - SwingFootIndex;
	const float EffectiveLegWeight = LowerBodyWeight * (1.f - SmootherStep(StanceFadeStart, 1.0f, PhaseLower));

	// From a deep kneel/crouch, add a brief pelvis lead-in so the chest begins unfolding first without
	// creating a visible stall/freeze at recovery entry!
	const float HipRiseHold = Duration * (0.04f * DeepCrouchFactor);
	const float HipRiseEnd  = Duration * FMath::Lerp(0.86f, 0.94f, DeepCrouchFactor);
	FVector DesiredHip = DeadBlendPositionStaged(AnchorHipPos, AnchorHipVel, TargetHip, LowerAge, HipRiseHold, HipRiseEnd, DefaultDeadBlendHalfLife);
	const float DipBell = FMath::Sin(PI * SmootherStep(0.0f, 0.18f, PhaseLower));
	DesiredHip -= RefUpAxis * (Frame.bAuthoredUpperReturn ? 0.7 : 1.4) * static_cast<double>(DipBell);

	const double SupportSign = (SupportIdx == 1) ? 1.0 : -1.0;
	const float ShiftBell = FMath::Sin(PI * SmootherStep(0.04f, StepTransferPhase + 0.03f, PhaseLower));
	DesiredHip += RefRightAxis * (SupportSign * 4.8 * static_cast<double>(ShiftBell));

	const FTransform HipParentCS = GetParentComponent(LiveTargetCS, Hip);
	const float HipRotHold = Duration * (0.03f * DeepCrouchFactor);
	const float HipRotEnd  = Duration * FMath::Lerp(0.82f, 0.90f, DeepCrouchFactor);
	const FQuat DesiredHipRot = DeadBlendRotationStaged(AnchorHipRot, AnchorHipAngVel, TargetHipRot, LowerAge,
		HipRotHold, HipRotEnd, DefaultDeadBlendHalfLife, HipExtrapolationDegrees(DeepCrouchFactor), ERotationPath::ContinuousTarget);
	const FQuat FinalHipRot = EnsureSameHemisphere(
		FQuat::Slerp(LiveHipRot, EnsureSameHemisphere(DesiredHipRot, LiveHipRot), EffectiveLegWeight).GetNormalized(),
		PrevSolvedHipRot);
	OutPose[Hip].SetRotation(FinalHipRot);
	PrevSolvedHipRot = FinalHipRot;

	// Large pivots can take the pelvis and an independently interpolated
	// foot around opposite sides of 180 degrees. Express both endpoints
	// at the current pelvis heading, leaving pitch and roll to the step.
	const FQuat Parent = HipParentCS.GetRotation();
	const auto TurnAngle = [&](const FQuat& From, const FQuat& To)
	{
		return (Parent * To * From.Inverse() * Parent.Inverse()).GetTwistAngle(RefUpAxis);
	};
	const double Arc = FMath::Abs(TurnAngle(AnchorHipRot, TargetHipRot));
	const double PivotWeight = SmootherStep(65.f, 135.f, float(FMath::RadiansToDegrees(Arc)));
	const bool bPivotStep = PivotWeight > UE_SMALL_NUMBER;
	FQuat PlantYaw = FQuat::Identity, RestYaw = FQuat::Identity;
	if (bPivotStep)
	{
		PlantYaw = FQuat(RefUpAxis, PivotWeight * TurnAngle(AnchorHipRot, DesiredHipRot));
		RestYaw = FQuat(RefUpAxis, PivotWeight * TurnAngle(TargetHipRot, DesiredHipRot));
	}
	FQuat StanceYaw = FQuat::Identity, MoveYaw = FQuat::Identity;
	if (bLowerBodyReleased)
	{
		StanceYaw = FQuat(RefUpAxis, TurnAngle(DesiredHipRot, FinalHipRot));
		MoveYaw = FQuat(RefUpAxis, TurnAngle(LiveHipRot, FinalHipRot));
	}
	const FVector StanceOrigin = HipParentCS.TransformPosition(DesiredHip);
	const FVector MoveOrigin = HipParentCS.TransformPosition(LiveHipPos);

	TStaticArray<FVector, 2> FootGoalPos;
	TStaticArray<FQuat, 2> FootGoalRot;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const bool bIsSwing = (Side == SwingFootIndex);
		const FVector StartFoot = AnchorFeetCS[Side].GetLocation();
		const FVector EndFoot = TargetFeetCS[Side].GetLocation();
		const float Span = static_cast<float>(FVector::Dist2D(StartFoot, EndFoot));
		const float Lift = DepartureLift[Side];
		const bool bRaised = Lift >= 12.f;
		// A raised support foot first takes weight under its current position.
		// Its lateral adjustment still gets the full second step.
		const float Landing = !bIsSwing && bRaised ? SmootherStep(0.f, 0.18f, PhaseLower) : 0.f;
		const float StepStart = bIsSwing ? (bRaised ? 0.02f : 0.04f) : StepTransferPhase - 0.01f;
		const float StepEnd = bIsSwing ? StepTransferPhase + 0.01f : 0.90f;
		const float StepP = SmootherStep(StepStart, StepEnd, PhaseLower);
		const float StepWeight = SmootherStep(2.f, bIsSwing ? 8.f : 10.f, Span)
			* (bIsSwing ? 1.f - SmootherStep(8.f, 32.f, Lift) : 1.f);
		const float MaxArc = bIsSwing ? 12.2f : 8.2f;
		const float MinArc = bIsSwing ? (bRaised ? 3.5f : 6.5f) : 4.5f;
		const float LiftCurve = StepWeight * FMath::Max(0.f, FMath::Sin(UE_PI * StepP));
		const float ArcHeight = LiftCurve * FMath::Clamp(Span * (bIsSwing ? 0.28f : 0.22f), MinArc, MaxArc);

		const double OutSign = (Side == 1) ? 1.0 : -1.0;
		const float LatClear = bIsSwing ? 5.5f * LiftCurve * SmootherStep(5.f, 15.f, Span) : 0.f;

		const FVector Departing = StartFoot + RecoveryFootDrift(AnchorFootVelocity[Side], Lift, LowerAge);
		const FVector PlantedFoot = Departing + RefUpAxis * (Landing * FVector::DotProduct(EndFoot - Departing, RefUpAxis));
		FVector DesiredFoot = FMath::Lerp(PlantedFoot, EndFoot, StepP)
			+ RefUpAxis * static_cast<double>(ArcHeight)
			+ RefRightAxis * (OutSign * static_cast<double>(LatClear));

		const FQuat StartRot = AnchorFeetCS[Side].GetRotation();
		const FQuat EndRot = TargetFeetCS[Side].GetRotation();
		const float StepTurn = FMath::Max(Landing, StepP);
		FQuat BaseFootRot = FQuat::Slerp(PlantYaw * StartRot, RestYaw * EndRot, StepTurn).GetNormalized();
		if (LiftCurve > UE_SMALL_NUMBER)
		{
			const float PitchDeg = FMath::Lerp(12.f, -4.f, StepP) * LiftCurve;
			BaseFootRot = (FQuat(RefRightAxis, FMath::DegreesToRadians(PitchDeg)) * BaseFootRot).GetNormalized();
		}
		if (bPivotStep)
		{
			// Pivot about the sole, not the ankle behind it. Preserve authored
			// heights and release the contact as the foot lifts.
			const FVector Offset = FootCenterLocal[Side];
			const FVector Shift = FMath::Lerp(StartRot.RotateVector(Offset), EndRot.RotateVector(Offset), StepTurn)
				- BaseFootRot.RotateVector(Offset);
			DesiredFoot += FVector::VectorPlaneProject(Shift, RefUpAxis) * (PivotWeight * (1. - LiftCurve));
		}

		// Solve once between the original component-space foot and the
		// recovering stance. FK from the lowered hip would sink the foot.
		const FTransform& LiveFoot = LiveTargetCS.GetComponentSpaceTransform(Legs[Side][2]);
		FVector MovePoint = LiveFoot.GetLocation();
		if (bLowerBodyReleased)
		{
			DesiredFoot = StanceOrigin + StanceYaw.RotateVector(DesiredFoot - StanceOrigin);
			MovePoint = MoveOrigin + MoveYaw.RotateVector(MovePoint - MoveOrigin);
		}
		FootGoalPos[Side] = FMath::Lerp(MovePoint, DesiredFoot, EffectiveLegWeight);
		FootGoalRot[Side] = FQuat::Slerp(MoveYaw * LiveFoot.GetRotation(),
			StanceYaw * BaseFootRot, EffectiveLegWeight).GetNormalized();
	}

	// A walk request can redirect a half-finished step across its support.
	// Lift only the foot that was transferring, fading to the unmodified
	// stance and moving contacts at the two ends of the handoff.
	if (bLowerBodyReleased && bPivotStep)
	{
		const int32 Other = 1 - ReleaseFootIndex;
		const auto Sole = [&](int32 I) { return FootGoalPos[I] + FootGoalRot[I].RotateVector(FootCenterLocal[I]); };
		const FVector Gap = Sole(ReleaseFootIndex) - Sole(Other);
		const double Length = FMath::Min(RefLegLength[0], RefLegLength[1]);
		const float Span = float(FVector::VectorPlaneProject(Gap, RefUpAxis).Size());
		const float Proximity = 1.f - SmoothStep(float(Length * .10), float(Length * .34), Span);
		const float Release = SmoothStep(0.f, .28f, 1.f - EffectiveLegWeight) * SmoothStep(0.f, .28f, EffectiveLegWeight);
		const double Height = FMath::Max(0., FVector::DotProduct(Gap, RefUpAxis));
		const double Lift = FMath::Max(0., Length * .16 * Proximity - Height);
		FootGoalPos[ReleaseFootIndex] += RefUpAxis * (Lift * PivotWeight * Release);
	}

	// Evaluate reach with the pelvis rotation actually used by the solver.
	// During a pivot the fading slot may face the opposite direction.
	const FTransform SolvedPelvis = OutPose[Hip] * HipParentCS;
	const FVector LeftOffset = SolvedPelvis.TransformVector(OutPose[Legs[0][0]].GetLocation());
	const FVector RightOffset = SolvedPelvis.TransformVector(OutPose[Legs[1][0]].GetLocation());
	const double Reach = FMath::Lerp(InitialLegReach, 0.972, double(SmootherStep(0.f, 0.20f, PhaseLower)));
	DesiredHip = HipParentCS.InverseTransformPosition(ApplySoftIKPelvisClamp(HipParentCS.TransformPosition(DesiredHip),
		LeftOffset, RightOffset, FootGoalPos[0], FootGoalPos[1], RefLegLength[0], RefLegLength[1], RefUpAxis, Reach));
	OutPose[Hip].SetLocation(FMath::Lerp(LiveHipPos, DesiredHip, EffectiveLegWeight));

	const float KneePoleBlend = SmootherStep(0.04f, 0.66f, PhaseLower);
	const FTransform HipCS = OutPose[Hip] * HipParentCS;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const auto& Leg = Legs[Side];
		// Two-bone IK preserves axial twist from its input. Carry the last
		// solved twist when the incoming branch switches to clean locomotion.
		if (bLowerBodyReleased)
		{
			for (int32 Bone = 0; Bone < 2; ++Bone)
			{
				auto& Local = OutPose[Leg[Bone]];
				Local.SetRotation(FQuat::Slerp(Local.GetRotation(), StanceLegRot[2 * Side + Bone],
					EffectiveLegWeight).GetNormalized());
			}
		}
		SolveLegIK(OutPose, HipCS, Leg, FootGoalPos[Side], FootGoalRot[Side], RefForwardAxis, RefRightAxis,
			&AnchorKneePole[Side], KneePoleBlend, Side == 1, EffectiveLegWeight, StanceYaw);
		if (!bLowerBodyReleased)
		{
			StanceLegRot[2 * Side] = OutPose[Leg[0]].GetRotation();
			StanceLegRot[2 * Side + 1] = OutPose[Leg[1]].GetRotation();
		}
	}
}

void FProject_JAnimNode_AttackRecovery::EvaluateRecovery(FPoseContext& Output)
{
	if (bRecoveryBypassedAlreadyIdle) { return; }

	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_AttackRecovery_Solve);
	FCSPose<FCompactPose> LiveTargetCS;
	LiveTargetCS.InitPose(Output.Pose);

	if (Duration <= 0.f)
	{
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
			const float RefHipDrop   = static_cast<float>(FMath::Max(0.0, RefPelvisLocal.Z - AnchorHipPos.Z));
			HipDrop = bHasCachedIdle ? IdealHipDrop : FMath::Max(IdealHipDrop, RefHipDrop);

			const FVector IdealFootL = bHasCachedIdle ? CachedIdleFeetCS[0].GetLocation() : LiveTargetCS.GetComponentSpaceTransform(Legs[0][2]).GetLocation();
			const FVector IdealFootR = bHasCachedIdle ? CachedIdleFeetCS[1].GetLocation() : LiveTargetCS.GetComponentSpaceTransform(Legs[1][2]).GetLocation();
			const float SpanL = bHasCachedIdle
				? static_cast<float>(FVector::Dist2D(AnchorFeetCS[0].GetLocation(), IdealFootL))
				: FMath::Max(static_cast<float>(FVector::Dist2D(AnchorFeetCS[0].GetLocation(), IdealFootL)),
					static_cast<float>(FVector::Dist2D(AnchorFeetCS[0].GetLocation(), RefFeetPos[0])));
			const float SpanR = bHasCachedIdle
				? static_cast<float>(FVector::Dist2D(AnchorFeetCS[1].GetLocation(), IdealFootR))
				: FMath::Max(static_cast<float>(FVector::Dist2D(AnchorFeetCS[1].GetLocation(), IdealFootR)),
					static_cast<float>(FVector::Dist2D(AnchorFeetCS[1].GetLocation(), RefFeetPos[1])));
			MaxFootSpan = FMath::Max(SpanL, SpanR);

			const FVector UprightHipLocal = (bHasCachedIdle || IdealHipDrop >= RefHipDrop) ? IdealHip : RefPelvisLocal;
			const FVector UprightHipRef = GetParentComponent(LiveTargetCS, Hip).TransformPosition(UprightHipLocal);
			const double CostL = SpanL + (AnchorFeetCS[0].GetLocation().Z - IdealFootL.Z) * 1.5
				+ 0.25 * FVector::Dist2D(AnchorFeetCS[0].GetLocation(), UprightHipRef);
			const double CostR = SpanR + (AnchorFeetCS[1].GetLocation().Z - IdealFootR.Z) * 1.5
				+ 0.25 * FVector::Dist2D(AnchorFeetCS[1].GetLocation(), UprightHipRef);
			SwingFootIndex = (CostL >= CostR) ? 0 : 1;
			if (bHasCachedIdle && Frame.bGroundedStance)
			{
				SwingFootIndex = SelectRecoveryLead(
					AnchorFeetCS[0].TransformPosition(FootCenterLocal[0]), AnchorFeetCS[1].TransformPosition(FootCenterLocal[1]),
					CachedIdleFeetCS[0].TransformPosition(FootCenterLocal[0]), CachedIdleFeetCS[1].TransformPosition(FootCenterLocal[1]),
					0.22 * FMath::Min(RefLegLength[0], RefLegLength[1]), SwingFootIndex);
			}
			// Divide the available stride time once, before live targets drift.
			// A short adjustment still needs time to lift and set the foot down.
			const float LeadSpan = SwingFootIndex == 0 ? SpanL : SpanR;
			const float LeadShare = (LeadSpan + 24.f) / (SpanL + SpanR + 48.f);
			StepTransferPhase = FMath::Lerp(0.55f, FMath::Clamp(0.04f + 0.86f * LeadShare, 0.40f, 0.66f),
				SmootherStep(22.f, 58.f, MaxFootSpan));
			// A moving target must not switch the support foot between the early
			// landing and late adjustment schedules partway through a step.
			for (int32 Side = 0; Side < 2; ++Side)
			{
				const double RestZ = bHasCachedIdle ? CachedIdleFeetCS[Side].GetLocation().Z : RefFeetPos[Side].Z;
				DepartureLift[Side] = static_cast<float>(AnchorFeetCS[Side].GetLocation().Z - RestZ);
			}
			Effort = FMath::Max(Effort, FMath::GetMappedRangeValueClamped(FVector2f(4.f, 28.f), FVector2f(0.f, 1.f), HipDrop));
			Effort = FMath::Max(Effort, FMath::GetMappedRangeValueClamped(FVector2f(8.f, 38.f), FVector2f(0.f, 1.f), MaxFootSpan));
		}
		if (bHaveArms)
		{
			const FVector IdealHandL = bHasCachedIdle ? CachedIdleHandsCS[0].GetLocation() : LiveTargetCS.GetComponentSpaceTransform(Arms[0][2]).GetLocation();
			const FVector IdealHandR = bHasCachedIdle ? CachedIdleHandsCS[1].GetLocation() : LiveTargetCS.GetComponentSpaceTransform(Arms[1][2]).GetLocation();
			HandTravel = static_cast<float>(FMath::Max(
				FVector::Distance(AnchorHandsCS[0].GetLocation(), IdealHandL),
				FVector::Distance(AnchorHandsCS[1].GetLocation(), IdealHandR)));
			Effort = FMath::Max(Effort, FMath::GetMappedRangeValueClamped(FVector2f(15.f, 80.f), FVector2f(0.f, 1.f), HandTravel));
		}

		// Future-class compatibility: if an attack already played a COMPLETE full-body authored return animation
		// that finishes upright in Idle (minimal hip drop, foot spread, and hand delta), bypass cleanly with 0 overhead!
		if (ShouldBypassAuthoredReturn(Frame.bAuthoredUpperReturn && bHaveFeet && bHaveArms,
			HipDrop, MaxFootSpan, HandTravel))
		{
			bRecoveryBypassedAlreadyIdle = true;
			LowerProgress = UpperProgress = 1.f;
			return;
		}

		// Allow genuine kneeling / low-lunge stances (pelvis drop 45..65cm) to keep full synchronized lower-body
		// recovery; only reject impossible root-teleport / aerial-launch spans (>= 85cm).
		const bool bValidHipSpan = bHaveFeet
			&& FVector::Distance(AnchorHipPos, bHasCachedIdle ? CachedIdleHipPos : Output.Pose[Hip].GetLocation()) < 85.0;
		DeepCrouchFactor = bHaveFeet ? SmootherStep(16.f, 44.f, HipDrop) : 0.f;
		if (Frame.bAuthoredUpperReturn)
		{
			// Upper-only authored return (e.g. Greatsword shoulder-hoist): keep upper body calm, run smooth lower stand-up & step-in!
			Duration = FMath::Lerp(Frame.AuthoredReturnMinLowerDuration, Frame.AuthoredReturnMaxLowerDuration, Effort);
			UpperDuration = FMath::Lerp(0.75f, 1.05f, Effort);
		}
		else
		{
			Duration = FMath::Lerp(Frame.MinRecoveryDuration, Frame.MaxRecoveryDuration, Effort);
			UpperDuration = Duration;
		}
		if (Frame.bPreserveUpperPose) UpperProgress = 1.f;
		MovingUpperDuration = FMath::Lerp(Frame.MovingUpperDurationMin, Frame.MovingUpperDurationMax, Effort);
		LowerBodyWeight = (bHaveFeet && bValidHipSpan && Frame.bGroundedStance && !Frame.bIsMoving) ? 1.f : 0.f;
		bLowerBodyReleased = (LowerBodyWeight <= 0.f);
	}

	bMovingRecovery |= Frame.bIsMoving;

	// Latch lower-body release as soon as the player moves or leaves ground (never snaps back into a crouch!).
	if (!bLowerBodyReleased && (Frame.bIsMoving || !Frame.bGroundedStance))
	{
		ReleaseFootIndex = LowerProgress < StepTransferPhase ? SwingFootIndex : 1 - SwingFootIndex;
		bLowerBodyReleased = true;
	}
	if (bLowerBodyReleased)
	{
		LowerBodyWeight = FMath::Max(0.f, LowerBodyWeight - Delta / LowerReleaseBlendTime);
	}

	// Measure total horizontal turn since attack finish (both Actor world yaw AND live Torso/OffsetRoot pivot yaw!)
	float MaxTurnDeg = FMath::Abs(FMath::FindDeltaAngleDegrees(AnchorActorYawDeg, Frame.ActorYawDeg));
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

	// Monotonic phase integration: brisk 0.28..0.42s catch-up during sharp 90..180 deg pivot turns
	// so the weapon arm tracks the rotating torso tightly without lagging behind or snapping!
	const float MoveShare = bMovingRecovery ? SmoothStep(0.f, 1.f, 1.f - LowerBodyWeight) : 0.f;
	const float PivotTurnWeight = MoveShare * SmootherStep(18.f, 95.f, MaxTurnDeg);
	const float TurnScale = FMath::Lerp(1.0f, 0.42f, PivotTurnWeight);
	const float MinMoveUpperDur = FMath::Lerp(0.42f, 0.28f, PivotTurnWeight);
	const float EffectiveUpperDur = bMovingRecovery
		? FMath::Max(MinMoveUpperDur, FMath::Min(UpperDuration, MovingUpperDuration) * TurnScale)
		: UpperDuration;

	// CaptureAnchor already emitted the time-zero pose. The current evaluation
	// is one sample later, including when a budgeted mesh skipped an evaluation.
	LowerProgress = FMath::Min(1.f, LowerProgress + Delta / FMath::Max(0.05f, Duration));
	UpperProgress = FMath::Min(1.f, UpperProgress + Delta / FMath::Max(0.05f, EffectiveUpperDur));
	const float PhaseLower = LowerProgress;
	const float PhaseUpper = UpperProgress;
	if (PhaseLower >= 1.f && PhaseUpper >= 1.f)
	{
		if (bArmsNeedCatchup) ApplyArmContinuity(Output.Pose, LiveTargetCS);
		return;
	}

	const float EffectiveUpperAge = PhaseUpper * UpperDuration;

	const bool bAuthoredUpper = Frame.bAuthoredUpperReturn;
	const float HoldArm = bAuthoredUpper ? 0.01f : 0.f;

	// Live already contains a slot fade. Do not accelerate that fade a second
	// time as the legs return to locomotion while the attack is still visible.
	const float BaseWeight = 1.f - FMath::Clamp(Frame.MontageSlotWeight, 0.f, 1.f);
	const float CleanLiveWeight = !bHasCachedIdle ? 1.f : FMath::Lerp(BaseWeight, FMath::Square(BaseWeight), MoveShare);

	const FVector LiveHipPos = bHaveFeet ? Output.Pose[Hip].GetLocation() : FVector::ZeroVector;
	const FQuat LiveHipRot = bHaveFeet ? Output.Pose[Hip].GetRotation().GetNormalized() : FQuat::Identity;
	const FVector RawTargetHip = (bHaveFeet && bHasCachedIdle && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
		? FMath::Lerp(CachedIdleHipPos, LiveHipPos, CleanLiveWeight)
		: LiveHipPos;
	const FQuat RawTargetHipRot = (bHaveFeet && bHasCachedIdle && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
		? FQuat::Slerp(CachedIdleHipRot, EnsureSameHemisphere(LiveHipRot, CachedIdleHipRot), CleanLiveWeight).GetNormalized()
		: LiveHipRot;

	TStaticArray<FTransform, 2> RawTargetFeetCS { FTransform::Identity, FTransform::Identity };
	TStaticArray<FTransform, 2> RawTargetHandsCS { FTransform::Identity, FTransform::Identity };
	if (bHaveFeet)
	{
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FTransform LiveF = LiveTargetCS.GetComponentSpaceTransform(Legs[Side][2]);
			if (bHasCachedIdle && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
			{
				// A blended pivot can put the transient ankle on the other side
				// of the planted foot. Take stance targets from clean poses only.
				const float FootWeight = bMovingRecovery ? CleanLiveWeight : SmootherStep(.80f, 1.f, BaseWeight);
				RawTargetFeetCS[Side].Blend(CachedIdleFeetCS[Side], LiveF, FootWeight);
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
		// Resolve the turn once against the end of the captured momentum.
		// Later filter samples follow that sign even if the idle pose rocks
		// across the half-turn, or a source quaternion changes sign.
		const FQuat Predicted = ExtrapolateRecoveryRotation(AnchorHipRot, AnchorHipAngVel, Duration,
			DefaultDeadBlendHalfLife, HipExtrapolationDegrees(DeepCrouchFactor));
		FilteredTargetHipRot = EnsureSameHemisphere(RawTargetHipRot, Predicted);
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
	const float UnfilterUpper = bMovingRecovery ? 1.f : SmootherStep(0.35f, 0.72f, PhaseUpper);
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
		const float SpineHoldFrac[SpineJointCount] = { 0.f, 0.f, 0.006f, 0.012f, 0.018f, 0.f };
		const float SpineEndFrac[SpineJointCount]  = { 0.80f, 0.84f, 0.88f, 0.91f, 0.94f, 0.48f };
		// Biomechanical stand-up coordination ("Chest-Up Lead"): when rising from a deep kneel or low lunge,
		// unfold the spine upright AHEAD of the pelvis rising so the hips never shoot up underneath a folded torso!
		const float CrouchSpineLead = (1.f - MoveShare) * (0.18f * DeepCrouchFactor);
		const float TurnSpineBoost = 0.48f * PivotTurnWeight;
		const float RunningSpineCoupling = bMovingRecovery
			? FMath::Clamp((MovingLowerSpineCoupling + TurnSpineBoost) * (1.f - LowerBodyWeight), 0.f, 0.92f)
			: 0.f;

		for (int32 I = 0; I < SpineJointCount; ++I)
		{
			if (Joints[I] == INDEX_NONE) { continue; }
			const FQuat LiveQ = Output.Pose[Joints[I]].GetRotation().GetNormalized();
			const FQuat TargetRot = (bHasCachedIdle && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
				? FQuat::Slerp(CachedIdleLocalRot[I], EnsureSameHemisphere(LiveQ, CachedIdleLocalRot[I]), CleanLiveWeight).GetNormalized()
				: LiveQ;
			const float HoldT = bMovingRecovery ? 0.f : (UpperDuration * SpineHoldFrac[I] * (1.f - 0.5f * DeepCrouchFactor));
			const float EndFrac = (I < 5) ? FMath::Max(0.54f, SpineEndFrac[I] - CrouchSpineLead) : SpineEndFrac[I];
			const float EndT  = UpperDuration * EndFrac;
			// Distribute total torso follow-through budget (~11 deg across 5 spine bones, even tighter when already
			// deep-crouched) so high downward ground-slam angular velocity NEVER stacks across 5 bones to fold the torso!
			const double SpineExtrap = FMath::Lerp(2.4, 1.0, static_cast<double>(DeepCrouchFactor));
			const double MaxExtrap = (I == 5) ? 2.0 : SpineExtrap;
			FQuat Solved = DeadBlendRotationStaged(AnchorLocalRot[I], AnchorLocalAngVel[I], TargetRot,
				EffectiveUpperAge, HoldT, EndT, DefaultDeadBlendHalfLife, MaxExtrap);
			if (RunningSpineCoupling > UE_SMALL_NUMBER && I <= 4)
			{
				const float JointCoupling = (I == 0) ? RunningSpineCoupling
					: (I == 1 ? RunningSpineCoupling * 0.72f
					: (I == 2 ? RunningSpineCoupling * 0.58f
					: FMath::Max(RunningSpineCoupling * 0.42f, TurnSpineBoost * 0.72f)));
				Solved = FQuat::Slerp(Solved, EnsureSameHemisphere(TargetRot, Solved), FMath::Clamp(JointCoupling, 0.f, 1.f)).GetNormalized();
			}
			const FQuat SafeSolved = EnsureSameHemisphere(Solved, PrevSolvedLocalRot[I]);
			Output.Pose[Joints[I]].SetRotation(SafeSolved);
			PrevSolvedLocalRot[I] = SafeSolved;

			// Also stabilize spine local translation (some authored ground-slam/retargeted montages translate
			// spine_01..05 during blend-out; leaving raw montage translation while holding pelvis crushes the torso!).
			const FVector LiveP = Output.Pose[Joints[I]].GetLocation();
			const FVector TargetPos = (bHasCachedIdle && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
				? FMath::Lerp(CachedIdleSpineLocalPos[I], LiveP, CleanLiveWeight)
				: LiveP;
			const float PosBlend = SmoothStep(HoldT, EndT, EffectiveUpperAge);
			FVector SolvedPos = FMath::Lerp(AnchorSpineLocalPos[I], TargetPos, PosBlend);
			if (RunningSpineCoupling > UE_SMALL_NUMBER && I <= 4)
			{
				const float JointCoupling = (I == 0) ? RunningSpineCoupling
					: (I == 1 ? RunningSpineCoupling * 0.72f
					: (I == 2 ? RunningSpineCoupling * 0.58f
					: FMath::Max(RunningSpineCoupling * 0.42f, TurnSpineBoost * 0.72f)));
				SolvedPos = FMath::Lerp(SolvedPos, TargetPos, FMath::Clamp(JointCoupling, 0.f, 1.f));
			}
			Output.Pose[Joints[I]].SetLocation(SolvedPos);
		}
		// Anchor-blend neck_02 & head locals before ArmCS so Frame 0 of recovery has exact 0.0 deg cervical continuity.
		if (bHasAnchorHeadCS)
		{
			const float HeadEndT = UpperDuration * 0.48f;
			const float HeadLocalBlend = SmoothStep(0.f, HeadEndT, EffectiveUpperAge);
			if (Neck02Bone != INDEX_NONE)
			{
				const FQuat LiveN2 = Output.Pose[Neck02Bone].GetRotation().GetNormalized();
				const FQuat TargetN2 = (bHasCachedIdle && bHasCachedIdleHeadCS && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
					? FQuat::Slerp(CachedIdleNeck02LocalRot, EnsureSameHemisphere(LiveN2, CachedIdleNeck02LocalRot), CleanLiveWeight).GetNormalized()
					: LiveN2;
				const FQuat SolvedN2 = EnsureSameHemisphere(
					FQuat::Slerp(AnchorNeck02LocalRot, EnsureSameHemisphere(TargetN2, AnchorNeck02LocalRot), HeadLocalBlend).GetNormalized(),
					PrevSolvedNeck02Rot);
				Output.Pose[Neck02Bone].SetRotation(SolvedN2);
				PrevSolvedNeck02Rot = SolvedN2;
			}
			if (HeadBone != INDEX_NONE)
			{
				const FQuat LiveHd = Output.Pose[HeadBone].GetRotation().GetNormalized();
				const FQuat TargetHd = (bHasCachedIdle && bHasCachedIdleHeadCS && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
					? FQuat::Slerp(CachedIdleHeadLocalRot, EnsureSameHemisphere(LiveHd, CachedIdleHeadLocalRot), CleanLiveWeight).GetNormalized()
					: LiveHd;
				const FQuat SolvedHd = EnsureSameHemisphere(
					FQuat::Slerp(AnchorHeadLocalRot, EnsureSameHemisphere(TargetHd, AnchorHeadLocalRot), HeadLocalBlend).GetNormalized(),
					PrevSolvedHeadRot);
				Output.Pose[HeadBone].SetRotation(SolvedHd);
				PrevSolvedHeadRot = SolvedHd;
			}
		}
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const int32 ClavIdx = ClavicleStartIdx + Side;
			if (Joints[ClavIdx] == INDEX_NONE) { continue; }
			const FQuat LiveQ = Output.Pose[Joints[ClavIdx]].GetRotation().GetNormalized();
			const FQuat TargetRot = (bHasCachedIdle && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
				? FQuat::Slerp(CachedIdleLocalRot[ClavIdx], EnsureSameHemisphere(LiveQ, CachedIdleLocalRot[ClavIdx]), CleanLiveWeight).GetNormalized()
				: LiveQ;
			const float ClavEndT = UpperDuration * FMath::Lerp(.92f, FMath::Lerp(.84f, .58f, PivotTurnWeight), MoveShare);
			FQuat Solved = DeadBlendRotationStaged(AnchorLocalRot[ClavIdx], AnchorLocalAngVel[ClavIdx], TargetRot,
				EffectiveUpperAge, HoldArm * 0.85f, ClavEndT, DefaultDeadBlendHalfLife * 0.9f, 7.5);
			if (TurnSpineBoost > UE_SMALL_NUMBER)
			{
				Solved = FQuat::Slerp(Solved, EnsureSameHemisphere(TargetRot, Solved), FMath::Clamp(TurnSpineBoost * 0.65f, 0.f, 0.85f)).GetNormalized();
			}
			Output.Pose[Joints[ClavIdx]].SetRotation(EnsureSameHemisphere(Solved, PrevSolvedLocalRot[ClavIdx]));
			if (!bHaveArms) PrevSolvedLocalRot[ClavIdx] = Solved;
		}
	}

	if (bHaveFeet && LowerBodyWeight > UE_SMALL_NUMBER && PhaseLower < 1.f)
	{
		ApplyGroundedReturn(Output.Pose, LiveTargetCS, TargetHip, TargetHipRot, TargetFeetCS);
	}

	// 3. Head/Neck Vestibulo-Ocular Gaze Stabilization + Arms
	if (bHaveArms && (PhaseUpper < 1.f || bArmsNeedCatchup))
	{
		const float ArmPhase = SmoothStep(HoldArm, UpperDuration * 0.98f, EffectiveUpperAge);
		FCSPose<FCompactPose> ArmCS;
		ArmCS.InitPose(Output.Pose);

		// Keep eyes & head calmly focused forward instead of rigidly riding the unwinding torso/weapon sweep!
		// Reuses ArmCS (zero extra pose copies) and distributes a bounded counter-rotation across neck_01/neck_02/head.
		if (!bAuthoredUpper && HeadBone != INDEX_NONE && Joints[5] != INDEX_NONE && bHasAnchorHeadCS && UpperAlpha > UE_SMALL_NUMBER)
		{
			const FQuat LiveHeadCS = LiveTargetCS.GetComponentSpaceTransform(HeadBone).GetRotation().GetNormalized();
			const FQuat TargetHeadCS = (bHasCachedIdle && bHasCachedIdleHeadCS && CleanLiveWeight < 1.f - UE_SMALL_NUMBER)
				? FQuat::Slerp(CachedIdleHeadCSRot, EnsureSameHemisphere(LiveHeadCS, CachedIdleHeadCSRot), CleanLiveWeight).GetNormalized()
				: LiveHeadCS;
			const float GazeReacquire = SmootherStep(0.f, bMovingRecovery ? 0.24f : 0.34f, PhaseUpper);
			const FQuat DesiredHeadCS = FQuat::Slerp(AnchorHeadCSRot,
				EnsureSameHemisphere(TargetHeadCS, AnchorHeadCSRot), GazeReacquire).GetNormalized();
			const FQuat CurrentHeadCS = ArmCS.GetComponentSpaceTransform(HeadBone).GetRotation().GetNormalized();
			const FQuat SafeDesired = EnsureSameHemisphere(DesiredHeadCS, CurrentHeadCS);
			const FQuat FullDeltaCS = (SafeDesired * CurrentHeadCS.Inverse()).GetNormalized();
			FVector CorrAxis;
			float CorrAngle = 0.f;
			FullDeltaCS.ToAxisAndAngle(CorrAxis, CorrAngle);
			if (CorrAngle > PI) { CorrAngle -= TWO_PI; }
			// Preserve ~16% subtle organic follow-through so the head feels natural, never robotic, and cap total
			// cervical counter-twist at 40 deg for anatomical comfort on any rig.
			const float StabilizeStrength = 0.84f * UpperAlpha;
			const float MaxNeckRad = FMath::DegreesToRadians(40.f);
			const float TotalRad = FMath::Clamp(CorrAngle * StabilizeStrength, -MaxNeckRad, MaxNeckRad);
			if (FMath::Abs(TotalRad) > UE_SMALL_NUMBER && !CorrAxis.IsNearlyZero())
			{
				const bool bHasNeck02 = (Neck02Bone != INDEX_NONE);
				const FCompactPoseBoneIndex CervBones[3] = { Joints[5], Neck02Bone, HeadBone };
				const float CervWeights[3] = { bHasNeck02 ? 0.45f : 0.55f, bHasNeck02 ? 0.20f : 0.f, bHasNeck02 ? 0.35f : 0.45f };
				FQuat* PrevPtrs[3] = { &PrevSolvedLocalRot[5], &PrevSolvedNeck02Rot, &PrevSolvedHeadRot };
				FQuat AccumDeltaCS = FQuat::Identity;
				for (int32 C = 0; C < 3; ++C)
				{
					if (CervBones[C] == INDEX_NONE || CervWeights[C] <= 0.f) { continue; }
					const FQuat OldLocal = Output.Pose[CervBones[C]].GetRotation().GetNormalized();
					const FQuat OrigCS = ArmCS.GetComponentSpaceTransform(CervBones[C]).GetRotation().GetNormalized();
					const FQuat UpdatedCS = (AccumDeltaCS * OrigCS).GetNormalized();
					const FQuat StepDeltaCS(CorrAxis, TotalRad * CervWeights[C]);
					const FQuat NewLocal = EnsureSameHemisphere(
						(OldLocal * UpdatedCS.Inverse() * StepDeltaCS * UpdatedCS).GetNormalized(), *PrevPtrs[C]);
					Output.Pose[CervBones[C]].SetRotation(NewLocal);
					*PrevPtrs[C] = NewLocal;
					AccumDeltaCS = (StepDeltaCS * AccumDeltaCS).GetNormalized();
				}
			}
		}

		const bool bGatePassiveGrip = ApplyBiomechanicalArms(ArmCS, Output.Pose,
			TargetHandsCS[0], TargetHandsCS[1],
			EffectiveUpperAge, HoldArm, UpperDuration * 0.98f,
			PhaseUpper, ArmPhase, UpperAlpha,
			CleanLiveWeight, PivotTurnWeight, MoveShare,
			!bAuthoredUpper && !bMovingRecovery, bAuthoredUpper);
		ApplyArmContinuity(Output.Pose, ArmCS);
		if (bGatePassiveGrip)
		{
			PoseOwnership = {Frame.Visit, Frame.StyleCacheKey, PhaseUpper};
		}
	}
}

void FProject_JAnimNode_AttackRecovery::EvaluateCastStanceBrace(FPoseContext& Output)
{
	if (!bHaveFeet) { return; }

	const bool bWantStationaryBrace = Frame.bCastActive && Frame.bCastStationary && !Frame.bCastUsesAuthoredLegs;
	const bool bWantWalkingSpine    = Frame.bCastActive && !Frame.bCastStationary;

	if (Frame.bCastActive)
	{
		if (Frame.CastVisit != ActiveCastVisit)
		{
			ActiveCastVisit = Frame.CastVisit;
			CastBraceWeight = CastWalkSpineWeight = 0.f;
		}
		CastPoseElapsed = Frame.CastElapsed;
		CastPoseDuration = Frame.CastDuration;
	}

	const float BraceRate = bWantStationaryBrace ? (Delta / 0.24f) : (Delta / 0.22f);
	CastBraceWeight = FMath::Clamp(CastBraceWeight + (bWantStationaryBrace ? BraceRate : -BraceRate), 0.f, 1.f);

	const float WalkRate = Delta / 0.20f;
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

	const float Dur = FMath::Max(0.8f, CastPoseDuration);
	const float Elap = CastPoseElapsed;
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

	const FTransform HipParentCS = GetParentComponent(LiveCS, Hip);
	const FVector LiveHipCS = LiveCS.GetComponentSpaceTransform(Hip).GetLocation();
	const FVector LiveHipToThighL = LiveCS.GetComponentSpaceTransform(Legs[0][0]).GetLocation() - LiveHipCS;
	const FVector LiveHipToThighR = LiveCS.GetComponentSpaceTransform(Legs[1][0]).GetLocation() - LiveHipCS;
	DesiredHip = HipParentCS.InverseTransformPosition(ApplySoftIKPelvisClamp(HipParentCS.TransformPosition(DesiredHip),
		LiveHipToThighL, LiveHipToThighR, GoalFootL, GoalFootR, RefLegLength[0], RefLegLength[1], RefUpAxis, 0.975));
	Output.Pose[Hip].SetLocation(DesiredHip);

	const FTransform HipCS = Output.Pose[Hip] * HipParentCS;
	SolveLegIK(Output.Pose, HipCS, Legs[0], GoalFootL, GoalRotL, RefForwardAxis, RefRightAxis, nullptr, 0.25f * CastBraceWeight, false, CastBraceWeight);
	SolveLegIK(Output.Pose, HipCS, Legs[1], GoalFootR, GoalRotR, RefForwardAxis, RefRightAxis, nullptr, 0.25f * CastBraceWeight, true, CastBraceWeight);
}

void FProject_JAnimNode_AttackRecovery::CaptureAnchor(const FPoseContext& Output)
{
	const bool bNewVisit = CapturedVisit != Frame.Visit;
	if (bNewVisit || Duration > 0.f)
	{
		ResetRecoveryState();
	}
	// Sample in seconds. A fast swing may already be braking at handoff.
	const float VelocityWeight = 1.f - FMath::Exp(-SampleDelta / 0.012f);
	FCSPose<FCompactPose> Comp;
	Comp.InitPose(Output.Pose);

	for (int32 I = 0; I < UpperJointCount; ++I)
	{
		if (Joints[I] == INDEX_NONE) { continue; }
		const FQuat Rot = Output.Pose[Joints[I]].GetRotation().GetNormalized();
		if (!bNewVisit && bHasVelocitySample && SampleDelta > UE_SMALL_NUMBER)
		{
			const FVector InstantVel = ComputeClampedAngularVelocity(PrevCapturedLocalRot[I], Rot, SampleDelta, 10.0);
			AnchorLocalAngVel[I] = FMath::Lerp(AnchorLocalAngVel[I], InstantVel, VelocityWeight);
		}
		else
		{
			AnchorLocalAngVel[I] = FVector::ZeroVector;
		}
		AnchorLocalRot[I] = PrevCapturedLocalRot[I] = PrevSolvedLocalRot[I] = Rot;
		if (I < SpineJointCount)
		{
			AnchorSpineLocalPos[I] = Output.Pose[Joints[I]].GetLocation();
		}
	}

	if (bHaveFeet)
	{
		const FVector HipPos = Output.Pose[Hip].GetLocation();
		const FQuat HipRot = Output.Pose[Hip].GetRotation().GetNormalized();
		if (!bNewVisit && bHasVelocitySample && SampleDelta > UE_SMALL_NUMBER)
		{
			const FVector InstHipVel = ((HipPos - PrevCapturedHipPos) / SampleDelta).GetClampedToMaxSize(350.0);
			AnchorHipVel = FMath::Lerp(AnchorHipVel, InstHipVel, VelocityWeight);
			const FVector InstHipAngVel = ComputeClampedAngularVelocity(PrevCapturedHipRot, HipRot, SampleDelta, 8.0);
			AnchorHipAngVel = FMath::Lerp(AnchorHipAngVel, InstHipAngVel, VelocityWeight);
		}
		else
		{
			AnchorHipVel = FVector::ZeroVector;
			AnchorHipAngVel = FVector::ZeroVector;
		}
		AnchorHipPos = PrevCapturedHipPos = HipPos;
		AnchorHipRot = PrevCapturedHipRot = PrevSolvedHipRot = HipRot;

		InitialLegReach = 0.972;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FTransform FootCS = Comp.GetComponentSpaceTransform(Legs[Side][2]);
			AnchorFootVelocity[Side] = !bNewVisit && bHasVelocitySample && SampleDelta > UE_SMALL_NUMBER
				? ((FootCS.GetLocation() - AnchorFeetCS[Side].GetLocation()) / SampleDelta).GetClampedToMaxSize(650.)
				: FVector::ZeroVector;
			AnchorFeetCS[Side] = FootCS;

			// Capture exact live knee bend direction so Frame 0 of recovery has 0.0 deg knee pop
			const FVector ThP = Comp.GetComponentSpaceTransform(Legs[Side][0]).GetLocation();
			const FVector CfP = Comp.GetComponentSpaceTransform(Legs[Side][1]).GetLocation();
			const FVector FtP = FootCS.GetLocation();
			const FVector LegAx = (FtP - ThP).GetSafeNormal();
			// Keep a nearly straight leg's captured extension on entry. An
			// immediate full extension changes its knee angle disproportionately.
			const double Ratio = FVector::Distance(FtP, ThP) / FMath::Max(1., RefLegLength[Side]);
			InitialLegReach = FMath::Max(InitialLegReach, FMath::Min(1., Ratio));
			AnchorKneePole[Side] = ReferenceKneePole(CfP - ThP, LegAx, RefForwardAxis);
		}
	}

	if (bHaveArms)
	{
		for (int32 Side = 0; Side < 2; ++Side)
		{
			AnchorHandsCS[Side] = Comp.GetComponentSpaceTransform(Arms[Side][2]);
		}
		const FQuat Wrist = AnchorHandsCS[Frame.bPrimaryHandIsLeft ? 0 : 1].GetRotation();
		AnchorWristAngularVelocity = !bNewVisit && bHasVelocitySample
			? ComputeClampedAngularVelocity(PreviousWristCS, Wrist, SampleDelta, 9.) : FVector::ZeroVector;
		PreviousWristCS = Wrist;
		PreviousChestCS = TopSpineBone != INDEX_NONE ? Comp.GetComponentSpaceTransform(TopSpineBone).GetRotation() : FQuat::Identity;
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

	bHasAnchorHeadCS = (HeadBone != INDEX_NONE);
	if (bHasAnchorHeadCS)
	{
		AnchorHeadCSRot = Comp.GetComponentSpaceTransform(HeadBone).GetRotation().GetNormalized();
		AnchorHeadLocalRot = Output.Pose[HeadBone].GetRotation().GetNormalized();
		PrevSolvedHeadRot = AnchorHeadLocalRot;
	}
	if (Neck02Bone != INDEX_NONE)
	{
		AnchorNeck02LocalRot = Output.Pose[Neck02Bone].GetRotation().GetNormalized();
		PrevSolvedNeck02Rot = AnchorNeck02LocalRot;
	}

	AnchorActorYawDeg = Frame.ActorYawDeg;
	CapturedVisit = Frame.Visit;
	bHasVelocitySample = true;
	Duration = UpperDuration = LowerProgress = UpperProgress = 0.f;
}

void FProject_JAnimNode_AttackRecovery::RememberRecoveryPose(const FCompactPose& Pose)
{
	ReturnPose.SetNumUninitialized(UpperJointCount + 3 + 6);
	ForReturnJoints([&](FCompactPoseBoneIndex Joint, int32 Role)
	{
		if (Joint == INDEX_NONE) return;
		ReturnPose[Role] = {FQuat4f(Pose[Joint].GetRotation()), FVector3f(Pose[Joint].GetTranslation())};
	});
	ReturnOwner = Frame.Visit;
	BlendRecipient = INDEX_NONE;
	RemainingReturn = 1.f;
}

void FProject_JAnimNode_AttackRecovery::BlendInterruptedReturn(FCompactPose& Pose)
{
	if (ReturnOwner == INDEX_NONE) return;
	if (Frame.Visit == ReturnOwner && Frame.bSettle && !Frame.bInterrupted && !Frame.bWeaponOwnsGrip) return;
	if (Frame.IncomingVisit == INDEX_NONE || Frame.IncomingVisit == ReturnOwner ||
		Frame.bInterrupted || Frame.bWeaponOwnsGrip || Frame.bSettle || !FMath::IsFinite(Frame.IncomingWeight) ||
		(BlendRecipient != INDEX_NONE && BlendRecipient != Frame.IncomingVisit))
	{
		ReturnOwner = INDEX_NONE;
		return;
	}
	// The slot is already blending the new action. Fade just the missing local correction
	// over that blend, without restarting recovery or modifying root motion, curves or notifies.
	RemainingReturn = FMath::Min(RemainingReturn, 1.f - Frame.IncomingWeight);
	if (!FAnimWeight::IsRelevant(RemainingReturn))
	{
		ReturnOwner = INDEX_NONE;
		return;
	}
	const bool bFirst = BlendRecipient == INDEX_NONE;
	BlendRecipient = Frame.IncomingVisit;
	ForReturnJoints([&](FCompactPoseBoneIndex Joint, int32 Role)
	{
		if (Joint == INDEX_NONE) return;
		FTransform& Live = Pose[Joint];
		auto& Offset = ReturnPose[Role];
		if (bFirst)
		{
			Offset.Rotation = (Offset.Rotation * FQuat4f(Live.GetRotation()).Inverse()).GetNormalized();
			Offset.Position -= FVector3f(Live.GetTranslation());
		}
		const FQuat Delta = FQuat::Slerp(FQuat::Identity, FQuat(Offset.Rotation), RemainingReturn);
		Live.SetRotation((Delta * Live.GetRotation()).GetNormalized());
		Live.AddToTranslation(FVector(Offset.Position) * RemainingReturn);
	});
}

void FProject_JAnimNode_AttackRecovery::Evaluate_AnyThread(FPoseContext& Output)
{
	SourcePose.Evaluate(Output);

	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_AttackRecovery_Evaluate);
	// An update without evaluation contributes time only once, on the next evaluated pose.
	SampleDelta = PendingDelta;
	Delta = FMath::Min(SampleDelta, MaxRecoveryEvaluationDelta);
	PendingDelta = 0.f;
	PoseOwnership = {};
	if (Frame.Mode == 0 || Output.AnimInstanceProxy->GetLODLevel() > 1)
	{
		ResetPresentationState();
		return;
	}

	if (Frame.StyleCacheKey != CachedIdleStyleKey)
	{
		ResetPresentationState();
		CachedIdleStyleKey = Frame.StyleCacheKey;
	}

	// Passively cache the equipped weapon's clean Combat Idle pose whenever standing idle with no active montage!
	// Throttled to ~8Hz once warm (~87% idle worker savings for MMO crowds); guarantees sped-up montage tails NEVER contaminate recovery!
	if (Frame.bCanCacheIdle && !Frame.bSettle && !Frame.bCapture && !Frame.bIsMoving
		&& !Frame.bCastActive && !Frame.bWeaponOwnsGrip && Frame.MontageSlotWeight <= 0.01f && Frame.StyleCacheKey != 0)
	{
		IdleCacheCooldown -= Delta;
		if (!bHasCachedIdle || IdleCacheCooldown <= 0.f)
		{
			for (int32 I = 0; I < UpperJointCount; ++I)
			{
				CachedIdleLocalRot[I] = (Joints[I] != INDEX_NONE) ? Output.Pose[Joints[I]].GetRotation().GetNormalized() : FQuat::Identity;
				if (I < SpineJointCount)
				{
					CachedIdleSpineLocalPos[I] = (Joints[I] != INDEX_NONE) ? Output.Pose[Joints[I]].GetLocation() : FVector::ZeroVector;
				}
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
			bHasCachedIdleHeadCS = (HeadBone != INDEX_NONE);
			if (bHasCachedIdleHeadCS)
			{
				CachedIdleHeadCSRot = IdleCS.GetComponentSpaceTransform(HeadBone).GetRotation().GetNormalized();
				CachedIdleHeadLocalRot = Output.Pose[HeadBone].GetRotation().GetNormalized();
			}
			if (Neck02Bone != INDEX_NONE)
			{
				CachedIdleNeck02LocalRot = Output.Pose[Neck02Bone].GetRotation().GetNormalized();
			}
			bHasCachedIdle = true;
			IdleCacheCooldown = 0.125f;
		}
	}

	// 1. Handle Standing/Walking CastUpperBody Stance Brace independently of DefaultSlot attacks.
	if (Frame.bCastActive || CastBraceWeight > UE_SMALL_NUMBER || CastWalkSpineWeight > UE_SMALL_NUMBER)
	{
		EvaluateCastStanceBrace(Output);
	}

	// 2. Handle DefaultSlot Attack Recovery (Pure Runtime Biomechanical Recovery)
	BlendInterruptedReturn(Output.Pose);
	if (Frame.Visit == INDEX_NONE || Frame.bInterrupted)
	{
		ResetRecoveryState();
		return;
	}

	if (bHaveArms && Frame.BladePlane.Shape && !Frame.bWeaponOwnsGrip && !Frame.bSettle)
	{
		ApplyBladeContact(Output.Pose, Frame.BladePlane, Arms);
	}
	if (!Frame.bSettle || Frame.bWeaponOwnsGrip || CapturedVisit != Frame.Visit)
	{
		// A skipped capture window seeds from the first evaluated source pose. Never reuse another visit's anchor.
		if (Frame.bCapture || Frame.bSettle)
		{
			CaptureAnchor(Output);
		}
		else if (CapturedVisit != INDEX_NONE)
		{
			ResetRecoveryState();
		}
		return;
	}

	const bool bAlreadyFinished = bRecoveryBypassedAlreadyIdle || (LowerProgress >= 1.f && UpperProgress >= 1.f);
	if (!bAlreadyFinished)
	{
		EvaluateRecovery(Output);
	}
	else if (bArmsNeedCatchup)
	{
		FCSPose<FCompactPose> ComponentPose;
		ComponentPose.InitPose(Output.Pose);
		ApplyArmContinuity(Output.Pose, ComponentPose);
	}
	if ((LowerProgress >= 1.f && UpperProgress >= 1.f && !bArmsNeedCatchup) || bRecoveryBypassedAlreadyIdle)
	{
		ReturnOwner = INDEX_NONE;
		PoseOwnership = {Frame.Visit, Frame.StyleCacheKey, 1.f, true};
	}
	else
	{
		RememberRecoveryPose(Output.Pose);
	}
	if (!PoseOwnership.bFinished && PoseOwnership.Visit != INDEX_NONE)
	{
		const UE::Anim::FAttributeId Id(RecoveryUpperPhaseAttribute, FCompactPoseBoneIndex(0));
		Output.CustomAttributes.FindOrAdd<FNonBlendableFloatAnimationAttribute>(Id)->Value = PoseOwnership.UpperPhase;
	}
	if (!bLowerBodyReleased && LowerBodyWeight >= 1.f && LowerProgress < StanceFadeStart)
	{
		PoseOwnership.PlantedVisit = Frame.Visit;
		PoseOwnership.StyleCacheKey = Frame.StyleCacheKey;
	}
	if (RecoveryProxy && Output.AnimInstanceProxy == RecoveryProxy)
	{
		static_cast<FProject_JCharacterAnimInstanceProxy*>(Output.AnimInstanceProxy)->SetEvaluatedAttackRecovery(PoseOwnership);
	}
}
