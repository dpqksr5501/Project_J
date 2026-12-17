#include "Animation/Project_JAnimNode_HandContactGoals.h"
#include "Animation/Project_JBiomechanicalRecovery.h"
#include "Animation/Project_JBodyAnimInstance.h"
#include "Animation/Project_JBodyAnimInstanceProxy.h"

void FProject_JAnimNode_HandContactGoals::PreUpdate(const UAnimInstance* Instance)
{
	ContactProxy = nullptr;
	Hands[0] = Hands[1] = NAME_None;
	SecondaryPalmInHand = FVector::ZeroVector;
	if (const auto* Body=Cast<UProject_JBodyAnimInstance>(Instance))
	{
		ContactProxy = &Body->GetBodyProxyOnGameThread();
		if (ContactProxy->Anchors.IsSet())
		{
			const auto& Anchors = ContactProxy->Anchors.GetValue();
			Hands[0] = Anchors.Hands[0].Hand;
			Hands[1] = Anchors.Hands[1].Hand;
			SecondaryPalmInHand = Anchors.Hands[1].PalmInHand.GetLocation();
			return;
		}
		const auto Calibration = Body->GetHandGripCalibration();
		Hands[0] = Body->GetBodyHandContact(true, Calibration).Hand;
		const auto SecondaryContact = Body->GetBodyHandContact(false, Calibration);
		Hands[1] = SecondaryContact.Hand;
		SecondaryPalmInHand = SecondaryContact.PalmInHand.GetLocation();
	}
}

void FProject_JAnimNode_HandContactGoals::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	FAnimNode_SkeletalControlBase::Initialize_AnyThread(Context);
	Targets[0]=Targets[1]={};bFollowPublishedPrimary=false;bKeepSecondaryRotation=false;bLimitSecondaryCarryReach=false;bBonesValid=false;
	PendingDeltaTime = 0.0f;
	LastUpdate.Reset();
	OffHandReachState.Reset();
}

void FProject_JAnimNode_HandContactGoals::UpdateInternal(const FAnimationUpdateContext& Context)
{
	FAnimNode_SkeletalControlBase::UpdateInternal(Context);
	Targets[0]=Targets[1]={};bFollowPublishedPrimary=false;bKeepSecondaryRotation=false;bLimitSecondaryCarryReach=false;
	const auto& Counter = Context.AnimInstanceProxy->GetUpdateCounter();
	if (LastUpdate.HasEverBeenUpdated() && !LastUpdate.WasSynchronizedCounter(Counter))
	{
		PendingDeltaTime = 0.f;
		OffHandReachState.Reset();
	}
	if (!LastUpdate.IsSynchronized_All(Counter))
	{
		using namespace Project_J::Animation::BioRecovery;
		PendingDeltaTime = FMath::Min(MaxRecoveryEvaluationDelta, PendingDeltaTime + SanitizeRecoveryDelta(Context.GetDeltaTime()));
		LastUpdate.SynchronizeWith(Counter);
	}
	bScalePassiveGripFromInputPose = false;
	if (!ContactProxy || Context.AnimInstanceProxy != ContactProxy) return;
	const auto& Contacts = ContactProxy->HandContacts;
	bScalePassiveGripFromInputPose = Contacts.bScalePassiveGripFromInputPose;
	OffHandReachSettings = Contacts.OffHandReachability;
	OffHandReachMode = Contacts.SecondaryReachMode;
	for (int32 Side = 0; Side < 2; ++Side)
		Targets[Side] = {Contacts.PoseContacts[Side], Contacts.WristTargets[Side], Contacts.Alphas[Side]};
	if (Contacts.bUsePrimaryHandSpace && Contacts.PrimaryHandBone == Hands[0])
	{
		Targets[1].Relative = {Hands[0], Contacts.LeftWristInPrimaryHand};
		bFollowPublishedPrimary=true;
		bKeepSecondaryRotation = Contacts.bUseAuthoredCarryRotation;
		bLimitSecondaryCarryReach = Contacts.bLimitCarryReach;
	}
	for (auto& Target:Targets)
		Target.Alpha=FMath::IsFinite(Target.Alpha)?FMath::Clamp(Target.Alpha,0.f,1.f):0.f;
}

FName FProject_JAnimNode_HandContactGoals::ReferenceName(int32 Side) const
{
	return Targets[Side].Alpha>UE_SMALL_NUMBER && !(Side==1 && bFollowPublishedPrimary) && Targets[Side].Relative.IsValid()
		? Targets[Side].Relative.Bone : NAME_None;
}

void FProject_JAnimNode_HandContactGoals::InitializeBoneReferences(const FBoneContainer& Bones)
{
	bBonesValid=true;
	auto Resolve=[&Bones](FName Name)
	{
		FBoneReference Ref;Ref.BoneName=Name;Ref.Initialize(Bones);
		return Ref.IsValidToEvaluate(Bones)?Ref.GetCompactPoseIndex(Bones):FCompactPoseBoneIndex(INDEX_NONE);
	};
	for (int32 Side=0;Side<2;++Side)
	{
		CachedHands[Side]=Hands[Side];CachedGoals[Side]=Side==0?PrimaryGoalBone.BoneName:SecondaryGoalBone.BoneName;
		CachedReferences[Side]=ReferenceName(Side);
		HandIndices[Side]=Resolve(CachedHands[Side]);GoalIndices[Side]=Resolve(CachedGoals[Side]);
		ReferenceIndices[Side]=CachedReferences[Side].IsNone()?FCompactPoseBoneIndex(INDEX_NONE):Resolve(CachedReferences[Side]);
		bBonesValid&=HandIndices[Side]!=INDEX_NONE && GoalIndices[Side]!=INDEX_NONE &&
			(CachedReferences[Side].IsNone() || ReferenceIndices[Side]!=INDEX_NONE);
	}
	bBonesValid&=GoalIndices[0]!=GoalIndices[1];
	SecondaryForearmIndex = HandIndices[1] != INDEX_NONE ? Bones.GetParentBoneIndex(HandIndices[1]) : FCompactPoseBoneIndex(INDEX_NONE);
	SecondaryUpperIndex = SecondaryForearmIndex != INDEX_NONE ? Bones.GetParentBoneIndex(SecondaryForearmIndex) : FCompactPoseBoneIndex(INDEX_NONE);
	const FCompactPoseBoneIndex PrimForearm = HandIndices[0] != INDEX_NONE ? Bones.GetParentBoneIndex(HandIndices[0]) : FCompactPoseBoneIndex(INDEX_NONE);
	PrimaryUpperIndex = PrimForearm != INDEX_NONE ? Bones.GetParentBoneIndex(PrimForearm) : FCompactPoseBoneIndex(INDEX_NONE);
	using namespace Project_J::Animation::BioRecovery;
	bIsRightOffHand = FProject_JGripArmBones::IsLeftHandBone(Hands[0]);
	ResolveReachTorsoBones(Bones, PelvisIndex, SpineTopIndex);
	RefForwardCrossSign = ResolveReachForwardSign(Bones, bIsRightOffHand ? PrimaryUpperIndex : SecondaryUpperIndex,
		bIsRightOffHand ? SecondaryUpperIndex : PrimaryUpperIndex);
	OffHandReachState.Reset();
	if (!bBonesValid) return;
	// Goal markers cannot be ancestors of either body hand. Publishing them must
	// never alter the input body or the reference from which another goal is read.
	for (int32 Side=0;Side<2;++Side) for (int32 Other=0;Other<2;++Other)
	{
		for (auto Index=HandIndices[Other];Index!=INDEX_NONE;Index=Bones.GetParentBoneIndex(Index))
			if (Index==GoalIndices[Side]) bBonesValid=false;
		for (auto Index=ReferenceIndices[Other];Index!=INDEX_NONE;Index=Bones.GetParentBoneIndex(Index))
			if (Index==GoalIndices[Side]) bBonesValid=false;
	}
}

bool FProject_JAnimNode_HandContactGoals::IsValidToEvaluate(const USkeleton*,const FBoneContainer& Bones)
{
	if (CachedHands[0]!=Hands[0] || CachedHands[1]!=Hands[1] || CachedGoals[0]!=PrimaryGoalBone.BoneName ||
		CachedGoals[1]!=SecondaryGoalBone.BoneName || CachedReferences[0]!=ReferenceName(0) || CachedReferences[1]!=ReferenceName(1))
		InitializeBoneReferences(Bones);
	return bBonesValid;
}

void FProject_JAnimNode_HandContactGoals::EvaluateComponentPose_AnyThread(FComponentSpacePoseContext& Output)
{
	FAnimNode_SkeletalControlBase::EvaluateComponentPose_AnyThread(Output);
	// UE evaluates the input pose before the skeletal control. Leave the
	// accumulated update time for that solve unless it is being skipped.
	if (!FAnimWeight::IsRelevant(ActualAlpha) || !IsLODEnabled(Output.AnimInstanceProxy) || !bBonesValid)
	{
		PendingDeltaTime = 0.f;
		OffHandReachState.Reset();
	}
}

void FProject_JAnimNode_HandContactGoals::EvaluateSkeletalControl_AnyThread(FComponentSpacePoseContext& Output,TArray<FBoneTransform>& Transforms)
{
	const float EvaluationDelta = PendingDeltaTime;
	PendingDeltaTime = 0.f;
	if (!bBonesValid) return;
	FTransform Published[2];
	for (int32 Side=0;Side<2;++Side)
	{
		const FTransform Input=Output.Pose.GetComponentSpaceTransform(HandIndices[Side]);
		FTransform Target=Targets[Side].Component;
		if (Targets[Side].Relative.IsValid())
		{
			if (Side==1 && bFollowPublishedPrimary) Target=Targets[Side].Relative.Wrist*Published[0];
			else if (ReferenceIndices[Side]!=INDEX_NONE)
				Target=Targets[Side].Relative.Wrist*Output.Pose.GetComponentSpaceTransform(ReferenceIndices[Side]);
		}
		Published[Side]=Input;
		float GoalAlpha = Targets[Side].Alpha;
		float ClavicleProtraction = 0.f;
		bool bRecoveringPassiveGrip = false;
		if (Side == 1 && bScalePassiveGripFromInputPose)
		{
			using namespace Project_J::Animation::BioRecovery;
			const UE::Anim::FAttributeId Id(RecoveryUpperPhaseAttribute, FCompactPoseBoneIndex(0));
			if (const auto* Phase = Output.CustomAttributes.Find<FNonBlendableFloatAnimationAttribute>(Id))
			{
				bRecoveringPassiveGrip = true;
				if (!OffHandReachState.bInitialized) BeginPassiveRegrip(OffHandReachState);
				GoalAlpha *= EvaluatePassiveGripScale(OffHandReachSettings.RecoveryPassiveGripSuppressEndPhase, Phase->Value);
			}
		}
		if (GoalAlpha > UE_SMALL_NUMBER && !Target.ContainsNaN())
		{
			if (Side == 1 && bKeepSecondaryRotation)
			{
				// Keep the blended wrist orientation and land its palm on the same grip point.
				const FVector PalmTarget = Target.TransformPosition(SecondaryPalmInHand);
				if (bLimitSecondaryCarryReach)
				{
					// The carry track supplies the pose. IK closes its contact error
					// without pulling a departing gesture back across the chest.
					const double Gap = FVector::Distance(PalmTarget, Input.TransformPosition(SecondaryPalmInHand));
					GoalAlpha *= static_cast<float>(1. - FMath::SmoothStep(4., 12., Gap));
				}
				Target = FTransform(Input.GetRotation(), PalmTarget - Input.TransformVector(SecondaryPalmInHand), Input.GetScale3D());
			}
			if (Side == 1 && bScalePassiveGripFromInputPose && bLimitSecondaryCarryReach && GoalAlpha <= UE_SMALL_NUMBER)
			{
				// A distant carry gesture has no grip. Dropping the carry flag
				// must not restore full contact on the very next frame.
				Project_J::Animation::BioRecovery::BeginPassiveRegrip(OffHandReachState);
			}
			else if (Side == 1 && SecondaryUpperIndex != INDEX_NONE && SecondaryForearmIndex != INDEX_NONE)
			{
				const FVector SecondaryShoulder = Output.Pose.GetComponentSpaceTransform(SecondaryUpperIndex).GetLocation();
				const FVector SecondaryElbow = Output.Pose.GetComponentSpaceTransform(SecondaryForearmIndex).GetLocation();
				const FVector SecondaryWrist = Input.GetLocation();
				const double MaxArmLen = FVector::Distance(SecondaryShoulder, SecondaryElbow) + FVector::Distance(SecondaryElbow, SecondaryWrist);

				Project_J::Animation::BioRecovery::FTorsoFrame Torso;
				double ShoulderWidth = 34.0;
				if (PelvisIndex != INDEX_NONE && SpineTopIndex != INDEX_NONE && PrimaryUpperIndex != INDEX_NONE)
				{
					const FVector PelvisP = Output.Pose.GetComponentSpaceTransform(PelvisIndex).GetLocation();
					const FVector SpineTopP = Output.Pose.GetComponentSpaceTransform(SpineTopIndex).GetLocation();
					const FVector PrimaryShoulder = Output.Pose.GetComponentSpaceTransform(PrimaryUpperIndex).GetLocation();
					ShoulderWidth = FVector::Distance(SecondaryShoulder, PrimaryShoulder);
					Torso = Project_J::Animation::BioRecovery::BuildTorsoFrame(PelvisP, SpineTopP,
						bIsRightOffHand ? PrimaryShoulder : SecondaryShoulder, bIsRightOffHand ? SecondaryShoulder : PrimaryShoulder, FVector::YAxisVector, RefForwardCrossSign);
				}

				const auto ReachResult = Project_J::Animation::BioRecovery::EvaluateOffHandReachability(
					SecondaryShoulder, Target.GetLocation(), MaxArmLen, Torso, ShoulderWidth, bIsRightOffHand,
					OffHandReachSettings, OffHandReachMode, EvaluationDelta, OffHandReachState);
				ClavicleProtraction = ReachResult.ClavicleProtractAlpha;
				GoalAlpha *= ReachResult.GateAlpha;
			}
			Published[Side].Blend(Input,Target,GoalAlpha);
		}
		else if (Side == 1)
		{
			if (bRecoveringPassiveGrip)
				Project_J::Animation::BioRecovery::BeginPassiveRegrip(OffHandReachState);
			else
				OffHandReachState.Reset();
		}
		if (Side == 1)
		{
			const UE::Anim::FAttributeId Id(Project_J::Animation::BioRecovery::GuardedHandGoalAttribute, GoalIndices[Side]);
			Output.CustomAttributes.FindOrAdd<FNonBlendableFloatAnimationAttribute>(Id)->Value = ClavicleProtraction;
		}
		Transforms.Emplace(GoalIndices[Side],Published[Side]);
	}
	Transforms.Sort([](const FBoneTransform& A,const FBoneTransform& B){return A.BoneIndex<B.BoneIndex;});
}
