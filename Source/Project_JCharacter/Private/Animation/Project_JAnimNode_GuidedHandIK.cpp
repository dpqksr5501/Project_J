#include "Animation/Project_JAnimNode_GuidedHandIK.h"
#include "Animation/Project_JBiomechanicalRecovery.h"
#include "Animation/Project_JGuidedArmSolver.h"
#include "Animation/Project_JGuidedHandIKTrace.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/Project_JRetargetAnimInstance.h"
#include "Animation/Project_JRetargetAnimInstanceProxy.h"
#include "Animation/Project_JHandContact.h"
#include "Components/SkeletalMeshComponent.h"

void FProject_JAnimNode_GuidedHandIK::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	FAnimNode_SkeletalControlBase::Initialize_AnyThread(Context);
	bProfileArmValid = false;
	Chain = {};
	CachedArmNames = {};
	InputPoseContact = {};
	ResetDynamics(ETeleportType::ResetPhysics);
}

void FProject_JAnimNode_GuidedHandIK::ResetDynamics(ETeleportType)
{
	BendState.Reset();
	LastActiveUpdate.Reset();
	PendingGuideDeltaTime = 0.0;
	OffHandReachState.Reset();
}

void FProject_JAnimNode_GuidedHandIK::UpdateInternal(const FAnimationUpdateContext& Context)
{
	FAnimNode_SkeletalControlBase::UpdateInternal(Context);
	InputPoseContact = {};
	ActiveReachMode = EProject_JOffHandReachMode::UseProfileDefault;
	if (ArmDefinitionSource != EProject_JGuidedArmDefinitionSource::NodeSettings)
	{
		if (ContactProxy && Context.AnimInstanceProxy == ContactProxy)
		{
			if (!bUseBoneSpaceEffector)
			{
				const int32 Side = ArmDefinitionSource == EProject_JGuidedArmDefinitionSource::PrimaryBodyProfile ? 0 : 1;
				InputPoseContact = ContactProxy->HandContacts.PoseContacts[Side];
			}
			if (ArmDefinitionSource == EProject_JGuidedArmDefinitionSource::SecondaryBodyProfile)
			{
				ActiveReachMode = ContactProxy->HandContacts.SecondaryReachMode;
			}
		}
	}
	const FGraphTraversalCounter& Counter = Context.AnimInstanceProxy->GetUpdateCounter();
	if (!LastActiveUpdate.WasSynchronizedCounter(Counter))
	{
		BendState.Reset();
		OffHandReachState.Reset();
		PendingGuideDeltaTime = 0.0;
	}
	if (!LastActiveUpdate.IsSynchronized_All(Counter))
	{
		PendingGuideDeltaTime += Context.GetDeltaTime();
		LastActiveUpdate.SynchronizeWith(Counter);
	}
}

void FProject_JAnimNode_GuidedHandIK::PreUpdate(const UAnimInstance* InAnimInstance)
{
	ContactProxy = nullptr;
	bProfileArmValid = false;
	if (ArmDefinitionSource != EProject_JGuidedArmDefinitionSource::NodeSettings)
	{
		const UProject_JRetargetAnimInstance* Retarget = Cast<UProject_JRetargetAnimInstance>(InAnimInstance);
		const USkeletalMeshComponent* Mesh = InAnimInstance ? InAnimInstance->GetSkelMeshComponent() : nullptr;
		if (Retarget && Mesh)
		{
			ContactProxy = &Retarget->GetRetargetProxyOnGameThread();
			const FProject_JHandGripCalibration Calibration = Retarget->GetHandGripCalibration();
			const bool bPrimary = ArmDefinitionSource == EProject_JGuidedArmDefinitionSource::PrimaryBodyProfile;
			ProfileArmSnapshot = bPrimary ? Calibration.PrimaryArm : Calibration.SecondaryArm;
			ProfileStabilitySnapshot = bPrimary ? Calibration.PrimaryBendStability : Calibration.SecondaryBendStability;
			ProfileReachabilitySnapshot = Calibration.OffHandReachability;
			const Project_J::Animation::FResolvedHandContact Contact = Retarget->GetBodyHandContact(bPrimary, Calibration);
			ProfileArmSnapshot.Hand = Contact.Hand;
			bProfileArmValid = Contact.IsValid() && !Contact.Hand.IsNone() && ProfileStabilitySnapshot.IsValid();
		}
	}
#if !UE_BUILD_SHIPPING
	const FProject_JGripArmBones Requested = GetRequestedArm();
	SnapshotGuidedIKTrace(TraceState, this, InAnimInstance, Requested.Hand, Requested.Elbow, Requested.Shoulder);
#endif
}

FProject_JGripArmBones FProject_JAnimNode_GuidedHandIK::GetRequestedArm() const
{
	if (ArmDefinitionSource != EProject_JGuidedArmDefinitionSource::NodeSettings)
	{
		return bProfileArmValid ? ProfileArmSnapshot : FProject_JGripArmBones();
	}
	FProject_JGripArmBones Names;
	Names.Hand = HandBone.BoneName;
	Names.Elbow = ForearmBone.BoneName;
	Names.Shoulder = UpperArmBone.BoneName;
	return Names;
}

void FProject_JAnimNode_GuidedHandIK::EvaluateComponentPose_AnyThread(FComponentSpacePoseContext& Output)
{
	FAnimNode_SkeletalControlBase::EvaluateComponentPose_AnyThread(Output);
	if (!FAnimWeight::IsRelevant(ActualAlpha) || !IsLODEnabled(Output.AnimInstanceProxy) ||
		!IsValidToEvaluate(nullptr, Output.Pose.GetPose().GetBoneContainer()))
	{
		ResetDynamics(ETeleportType::ResetPhysics);
	}
#if !UE_BUILD_SHIPPING
	if (!ShouldCaptureGuidedIKTrace(TraceState)) { return; }
	const FBoneContainer& Bones = Output.Pose.GetPose().GetBoneContainer();
	const bool bChainValid = IsValidToEvaluate(nullptr, Bones);
	FTransform TraceTarget;
	ResolveComponentSpaceEffector(Output, TraceTarget);
	if (!bChainValid)
	{
		LogGuidedIKTrace(*TraceState, Output, nullptr, nullptr, TraceTarget, Alpha, ActualAlpha, TEXT("InvalidChainOrTargetSpace"));
	}
	else if (!FAnimWeight::IsRelevant(ActualAlpha))
	{
		const FTransform Input[] = {
			Output.Pose.GetComponentSpaceTransform(Chain.Upper),
			Output.Pose.GetComponentSpaceTransform(Chain.Forearm),
			Output.Pose.GetComponentSpaceTransform(Chain.Hand) };
		LogGuidedIKTrace(*TraceState, Output, Input, Input, TraceTarget, Alpha, ActualAlpha,
			IsLODEnabled(Output.AnimInstanceProxy) ? TEXT("AlphaBypass") : TEXT("LODBypass"));
	}
#endif
}

void FProject_JAnimNode_GuidedHandIK::InitializeBoneReferences(const FBoneContainer& RequiredBones)
{
	ResetDynamics(ETeleportType::ResetPhysics);
	CachedArmNames = GetRequestedArm();
	CachedArmSource = ArmDefinitionSource;
	Project_J::Animation::ResolveGuidedArmChain(RequiredBones, CachedArmNames.Hand,
		CachedArmNames.Elbow, CachedArmNames.Shoulder, Chain);
	auto ResolveOpt = [&RequiredBones](const TCHAR* Name)
	{
		FBoneReference Ref(Name);
		Ref.Initialize(RequiredBones);
		return Ref.IsValidToEvaluate(RequiredBones) ? Ref.GetCompactPoseIndex(RequiredBones) : FCompactPoseBoneIndex(INDEX_NONE);
	};
	ClavicleBoneIndex = Chain.IsValid() ? RequiredBones.GetParentBoneIndex(Chain.Upper) : FCompactPoseBoneIndex(INDEX_NONE);
	using namespace Project_J::Animation::BioRecovery;
	bIsRightOffHand = !FProject_JGripArmBones::IsLeftHandBone(CachedArmNames.Hand);
	ResolveReachTorsoBones(RequiredBones, PelvisBoneIndex, SpineTopBoneIndex);
	OtherShoulderIndex = ResolveOpt(bIsRightOffHand ? TEXT("upperarm_l") : TEXT("upperarm_r"));
	if (OtherShoulderIndex == INDEX_NONE)
	{
		OtherShoulderIndex = ResolveOpt(bIsRightOffHand ? TEXT("Bip01-L-UpperArm") : TEXT("Bip01-R-UpperArm"));
	}
	RefForwardCrossSign = ResolveReachForwardSign(RequiredBones, bIsRightOffHand ? OtherShoulderIndex : Chain.Upper,
		bIsRightOffHand ? Chain.Upper : OtherShoulderIndex);
	if (ClavicleBoneIndex == SpineTopBoneIndex || ClavicleBoneIndex == PelvisBoneIndex) { ClavicleBoneIndex = FCompactPoseBoneIndex(INDEX_NONE); }
	CachedEffectorSpaceBoneName = TargetSpaceBone();
	bCachedUseBoneSpaceEffector = UsesBoneSpaceEffector();
	EffectorSpaceIndex = FCompactPoseBoneIndex(INDEX_NONE);
	bEffectorSpaceValid = false;
	if (UsesBoneSpaceEffector() && Chain.IsValid() && !TargetSpaceBone().IsNone())
	{
		FBoneReference Reference;
		Reference.BoneName = TargetSpaceBone();
		Reference.Initialize(RequiredBones);
		if (Reference.IsValidToEvaluate(RequiredBones))
		{
			EffectorSpaceIndex = Reference.GetCompactPoseIndex(RequiredBones);
			bEffectorSpaceValid = true;
			for (FCompactPoseBoneIndex Index = EffectorSpaceIndex; Index != INDEX_NONE; Index = RequiredBones.GetParentBoneIndex(Index))
			{
				if (Index == Chain.Upper) { bEffectorSpaceValid = false; break; }
			}
		}
	}
}

bool FProject_JAnimNode_GuidedHandIK::IsValidToEvaluate(const USkeleton*, const FBoneContainer& RequiredBones)
{
	const FProject_JGripArmBones Requested = GetRequestedArm();
	if (Requested.Hand != CachedArmNames.Hand || Requested.Elbow != CachedArmNames.Elbow ||
		Requested.Shoulder != CachedArmNames.Shoulder || CachedArmSource != ArmDefinitionSource ||
		bCachedUseBoneSpaceEffector != UsesBoneSpaceEffector() || CachedEffectorSpaceBoneName != TargetSpaceBone())
	{
		InitializeBoneReferences(RequiredBones);
	}
	return Chain.IsValid() && (!UsesBoneSpaceEffector() || bEffectorSpaceValid);
}

bool FProject_JAnimNode_GuidedHandIK::ResolveComponentSpaceEffector(FComponentSpacePoseContext& Output, FTransform& OutTarget) const
{
	OutTarget = FTransform::Identity;
	if (UsesBoneSpaceEffector())
	{
		if (!bEffectorSpaceValid) { return false; }
		OutTarget = (InputPoseContact.IsValid() ? InputPoseContact.Wrist : EffectorBoneSpaceTransform) *
			Output.Pose.GetComponentSpaceTransform(EffectorSpaceIndex);
	}
	else { OutTarget = EffectorTransform; }
	return !OutTarget.ContainsNaN();
}

void FProject_JAnimNode_GuidedHandIK::EvaluateSkeletalControl_AnyThread(FComponentSpacePoseContext& Output,
	TArray<FBoneTransform>& OutBoneTransforms)
{
	FTransform Target;
	if (!ResolveComponentSpaceEffector(Output, Target)) { ResetDynamics(ETeleportType::ResetPhysics); return; }
	FTransform UpperArm = Output.Pose.GetComponentSpaceTransform(Chain.Upper);
	FTransform Forearm = Output.Pose.GetComponentSpaceTransform(Chain.Forearm);
	FTransform Hand = Output.Pose.GetComponentSpaceTransform(Chain.Hand);
	const FTransform OrigUpperArm = UpperArm;
	const FTransform OrigForearm = Forearm;
	const FTransform OrigHand = Hand;

	// For secondary (off-hand) body profile, run shared anatomical reachability + behind-head/torso occlusion + hysteresis + clavicle protraction!
	float ReachGateAlpha = 1.0f;
	Project_J::Animation::BioRecovery::FTorsoFrame TorsoFrame;
	bool bApplyClavicleProtraction = false;
	FTransform SolvedClavicle = FTransform::Identity;
	const auto* GuardedGoal = EffectorSpaceIndex != INDEX_NONE
		? Output.CustomAttributes.Find<FNonBlendableFloatAnimationAttribute>(
			UE::Anim::FAttributeId(Project_J::Animation::BioRecovery::GuardedHandGoalAttribute, EffectorSpaceIndex)) : nullptr;
	if (GuardedGoal) { OffHandReachState.Reset(); }
	if (ArmDefinitionSource == EProject_JGuidedArmDefinitionSource::SecondaryBodyProfile
		&& (!GuardedGoal || GuardedGoal->Value > UE_SMALL_NUMBER))
	{
		double ShoulderWidth = 34.0;
		if (PelvisBoneIndex != INDEX_NONE && SpineTopBoneIndex != INDEX_NONE && OtherShoulderIndex != INDEX_NONE)
		{
			const FVector PelvisP = Output.Pose.GetComponentSpaceTransform(PelvisBoneIndex).GetLocation();
			const FVector SpineTopP = Output.Pose.GetComponentSpaceTransform(SpineTopBoneIndex).GetLocation();
			const FVector OtherShP = Output.Pose.GetComponentSpaceTransform(OtherShoulderIndex).GetLocation();
			ShoulderWidth = FVector::Distance(UpperArm.GetLocation(), OtherShP);
			TorsoFrame = Project_J::Animation::BioRecovery::BuildTorsoFrame(
				PelvisP, SpineTopP,
				bIsRightOffHand ? OtherShP : UpperArm.GetLocation(), bIsRightOffHand ? UpperArm.GetLocation() : OtherShP,
				FVector::YAxisVector, RefForwardCrossSign);
		}

		float ClavicleProtraction = GuardedGoal ? GuardedGoal->Value : 0.f;
		if (!GuardedGoal)
		{
			const double MaxArmLen = FVector::Distance(UpperArm.GetLocation(), Forearm.GetLocation())
				+ FVector::Distance(Forearm.GetLocation(), Hand.GetLocation());
			const auto ReachResult = Project_J::Animation::BioRecovery::EvaluateOffHandReachability(
				UpperArm.GetLocation(), Target.GetLocation(), MaxArmLen, TorsoFrame, ShoulderWidth, bIsRightOffHand,
				ProfileReachabilitySnapshot, ActiveReachMode, static_cast<float>(PendingGuideDeltaTime), OffHandReachState);
			ReachGateAlpha = ReachResult.GateAlpha;
			ClavicleProtraction = ReachResult.ClavicleProtractAlpha;
		}

		if (ReachGateAlpha <= UE_SMALL_NUMBER)
		{
			PendingGuideDeltaTime = 0.0;
			BendState.Reset();
			return;
		}

		// Subtle organic clavicle protraction (80%..94% reach) before detaching, mimicking human shoulder follow!
		if (ClavicleProtraction > UE_SMALL_NUMBER && ClavicleBoneIndex != INDEX_NONE
			&& TorsoFrame.bValid && ProfileReachabilitySnapshot.MaxClavicleProtractDeg > UE_SMALL_NUMBER)
		{
			const FTransform OrigClav = Output.Pose.GetComponentSpaceTransform(ClavicleBoneIndex);
			const double ProtractRad = FMath::DegreesToRadians(
				static_cast<double>(ProfileReachabilitySnapshot.MaxClavicleProtractDeg * ClavicleProtraction));
			// Rotate the off-side clavicle toward the live torso front.
			const FVector ClavAxis = FVector::CrossProduct((UpperArm.GetLocation() - OrigClav.GetLocation()).GetSafeNormal(), TorsoFrame.Forward).GetSafeNormal();
			if (!ClavAxis.IsNearlyZero())
			{
				const FQuat DeltaRot(ClavAxis, ProtractRad);
				const FVector ClavPivot = OrigClav.GetLocation();
				SolvedClavicle = OrigClav;
				SolvedClavicle.SetRotation((DeltaRot * OrigClav.GetRotation()).GetNormalized());
				auto ShiftChild = [&](FTransform& T)
				{
					T.SetLocation(ClavPivot + DeltaRot.RotateVector(T.GetLocation() - ClavPivot));
					T.SetRotation((DeltaRot * T.GetRotation()).GetNormalized());
				};
				ShiftChild(UpperArm);
				ShiftChild(Forearm);
				ShiftChild(Hand);
				bApplyClavicleProtraction = true;
			}
		}
	}

	FTransform SolvedUpperArm, SolvedForearm, SolvedHand;
	Project_J::Animation::FGuidedArmBendSettings Settings;
	Settings.HoldBendRatio = HoldBendRatio;
	Settings.ReliableBendRatio = ReliableBendRatio;
	Settings.ReacquireDegreesPerSecond = ReacquireDegreesPerSecond;
	Settings.MaxHistorySeconds = MaxGuideHistorySeconds;
	bool bStabilize = bStabilizeBendPlane;
	FVector PoleAxis = FallbackPoleAxis;
	if (ArmDefinitionSource != EProject_JGuidedArmDefinitionSource::NodeSettings)
	{
		Settings.HoldBendRatio = ProfileStabilitySnapshot.HoldBendRatio;
		Settings.ReliableBendRatio = ProfileStabilitySnapshot.ReliableBendRatio;
		Settings.ReacquireDegreesPerSecond = ProfileStabilitySnapshot.ReacquireDegreesPerSecond;
		Settings.MaxHistorySeconds = ProfileStabilitySnapshot.MaxHistorySeconds;
		bStabilize = ProfileStabilitySnapshot.bEnabled;
		PoleAxis = ProfileStabilitySnapshot.FallbackPoleAxis;
	}
	if (!bStabilize) { BendState.Reset(); }
	Project_J::Animation::FGuidedArmSolveDiagnostics* Diagnostics = nullptr;
#if !UE_BUILD_SHIPPING
	Project_J::Animation::FGuidedArmSolveDiagnostics TraceDiagnostics;
	if (ShouldCaptureGuidedIKTrace(TraceState)) { Diagnostics = &TraceDiagnostics; }
#endif
	// Use torso-anchored outward-downward elbow pole fallback when torso frame is available (prevents elbow flip!)
	const FVector FallbackBendDir = (ArmDefinitionSource == EProject_JGuidedArmDefinitionSource::SecondaryBodyProfile && TorsoFrame.bValid)
		? Project_J::Animation::BioRecovery::ComputeAnatomicalElbowPole(UpperArm.GetLocation(), Forearm.GetLocation(), Target.GetLocation(), TorsoFrame, false)
		: UpperArm.GetRotation().RotateVector(PoleAxis);
	const bool bSolved = Project_J::Animation::SolveGuidedArm(UpperArm, Forearm, Hand, Target,
		FallbackBendDir, bUseExplicitElbowGuide ? &ElbowGuideLocation : nullptr,
		bMatchWristRotation, SolvedUpperArm, SolvedForearm, SolvedHand, Diagnostics,
		bStabilize ? &BendState : nullptr, &Settings, PendingGuideDeltaTime);
	// Updates skipped by URO accumulate elapsed time once; repeated evaluations
	// without a new update must not advance the guide a second time.
	PendingGuideDeltaTime = 0.0;
#if !UE_BUILD_SHIPPING
	if (!bSolved && ShouldCaptureGuidedIKTrace(TraceState))
	{
		const FTransform Input[] = { OrigUpperArm, OrigForearm, OrigHand };
		LogGuidedIKTrace(*TraceState, Output, Input, Input, Target, Alpha, ActualAlpha, TEXT("SolveFailed"));
	}
#endif
	if (!bSolved) { BendState.Reset(); return; }

	// Blend solved arm cleanly by ReachGateAlpha so detaching/re-attaching is C1-smooth (never pops!)
	if (ReachGateAlpha < 1.0f - UE_SMALL_NUMBER)
	{
		SolvedUpperArm.Blend(OrigUpperArm, SolvedUpperArm, ReachGateAlpha);
		SolvedForearm.Blend(OrigForearm, SolvedForearm, ReachGateAlpha);
		SolvedHand.Blend(OrigHand, SolvedHand, ReachGateAlpha);
	}

	if (bApplyClavicleProtraction)
	{
		OutBoneTransforms.Emplace(ClavicleBoneIndex, SolvedClavicle);
	}

	// SkeletalControlBase applies the graph's Alpha exactly once and bypasses
	// the solve at zero. The guide is reset on bypass, reinit, gaps and teleports.
	const FTransform Input[] = { OrigUpperArm, OrigForearm, OrigHand };
	const FTransform Solved[] = { SolvedUpperArm, SolvedForearm, SolvedHand };
	if (!Project_J::Animation::AppendGuidedArmTransforms(Chain, Output.Pose, Input, Solved, OutBoneTransforms))
	{
		BendState.Reset();
		return;
	}
	if (bApplyClavicleProtraction)
	{
		OutBoneTransforms.Sort([](const FBoneTransform& A, const FBoneTransform& B) { return A.BoneIndex < B.BoneIndex; });
	}
#if !UE_BUILD_SHIPPING
	if (ShouldCaptureGuidedIKTrace(TraceState))
	{
		const FCompactPoseBoneIndex ArmIndices[] = { Chain.Upper, Chain.Forearm, Chain.Hand };
		LogGuidedIKTrace(*TraceState, Output, Input, Solved, Target, Alpha, ActualAlpha,
			TEXT("Solved"), &OutBoneTransforms, Diagnostics, ArmIndices);
	}
#endif
}
