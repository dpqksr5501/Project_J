#include "Animation/Project_JPlayerAnimInstance.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JCharacterAnimInstanceProxy.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimMontageEvaluationState.h"

namespace
{
const FName FullBodySlot(TEXT("DefaultSlot"));

bool MatchesAuthoredPose(const FPoseContext& Output, const FPoseContext& Reference)
{
	double MaxLocation = 0.0;
	double MaxRotation = 0.0;
	double MaxScale = 0.0;
	for (const FCompactPoseBoneIndex Bone : Output.Pose.ForEachBoneIndex())
	{
		const FTransform& A = Output.Pose[Bone];
		const FTransform& B = Reference.Pose[Bone];
		if (A.ContainsNaN() || B.ContainsNaN() || !A.IsRotationNormalized() || !B.IsRotationNormalized()) return false;
		const FQuat D = A.GetRotation().Inverse() * B.GetRotation();
		MaxLocation = FMath::Max(MaxLocation, FVector::Dist(A.GetTranslation(), B.GetTranslation()));
		MaxRotation = FMath::Max(MaxRotation, FMath::RadiansToDegrees(2.0 * FMath::Atan2(FVector(D.X, D.Y, D.Z).Size(), FMath::Abs(D.W))));
		MaxScale = FMath::Max(MaxScale, (A.GetScale3D() - B.GetScale3D()).GetAbsMax());
	}
	float MaxCurve = 0.0f;
	bool bSameCurves = true;
	UE::Anim::FNamedValueArrayUtils::Union(static_cast<const FBlendedCurve&>(Output.Curve), static_cast<const FBlendedCurve&>(Reference.Curve),
		[&](const UE::Anim::FCurveElement& A, const UE::Anim::FCurveElement& B, UE::Anim::ENamedValueUnionFlags Flags)
		{
			bSameCurves &= EnumHasAllFlags(Flags, UE::Anim::ENamedValueUnionFlags::ValidArg0 | UE::Anim::ENamedValueUnionFlags::ValidArg1);
			bSameCurves &= FMath::IsFinite(A.Value) && FMath::IsFinite(B.Value);
			MaxCurve = FMath::Max(MaxCurve, FMath::Abs(A.Value - B.Value));
		});
	return MaxLocation <= .001 && MaxRotation <= .01 && MaxScale <= .0001 &&
		MaxCurve <= .0001f && bSameCurves && Output.CustomAttributes == Reference.CustomAttributes;
}
}

bool UProject_JPlayerAnimInstance::PrepareRemotePose(float DeltaSeconds, FProject_JAnimThreadSafeData& Data,
	FProject_JCharacterAnimInstanceProxy& Proxy)
{
	using ERoute = EProjectJRemotePose;
	auto* Mesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(GetSkelMeshComponent());
	const int32 Mode = Mesh ? Mesh->GetRemoteCompactMode() : 0;
	if (Mode != 1 && Mode != 2) return false;

	Proxy.CompactResult = ERoute::Candidate;
	const auto& States = Proxy.GetPresentationMontages();
	const auto* Montage = States.Num() == 1 ? States[0].Montage.Get() : nullptr;
	const auto* Instance = GetActiveMontageInstance();
	if (!Montage || !Instance || Instance->Montage != Montage || MontageInstances.Num() != 1 ||
		Montage->SlotAnimTracks.Num() != 1 || Montage->SlotAnimTracks[0].SlotName != FullBodySlot ||
		Montage->SlotAnimTracks[0].AnimTrack.IsAdditive() || States[0].ActiveBlendProfile ||
		!States[0].bIsActive || !States[0].bIsPlaying || !Montage->SyncGroup.IsNone() ||
		!Instance->GetSyncGroupName().IsNone()) return false;

	Proxy.CompactResult = ERoute::Slot;
	float Weight, Source, Total;
	Proxy.GetSlotWeight(FullBodySlot, Weight, Source, Total);
	FInertializationRequest Inertialization;
	if (Weight != 1.f || Source != 0.f || Total != 1.f || Data.Mount.bIsMounted ||
		Data.Combat.bIsHitReacting || Data.Combat.bIsDodging || Data.Montage.bReleasedLocomotion ||
		AttackRecoveryFrame.bCapture || AttackRecoveryFrame.bSettle || AttackRecoveryFrame.bCastActive ||
		GraphRecoveryLocomotionWeight != 0.f || GraphStationaryCastLegWeight != 0.f ||
		RootMotionMode == ERootMotionMode::RootMotionFromEverything ||
		Proxy.GetSlotInertializationRequestData(FullBodySlot, Inertialization) ||
		ActiveAnimNotifyState.ContainsByPredicate([Montage](const FAnimNotifyEvent& Event)
			{ return Event.GetLinkedMontage() != Montage; })) return false;

	// The first fully covered pose always uses the authored graph. The worker
	// compares it with UE's own slot sample, including curves and attributes.
	const bool bAdmitted = Proxy.RemoteWindow.Admit(Instance->GetInstanceID(), LocomotionSourceGeneration,
		Mesh->GetPredictedLODLevel(), Mode == 2);
	if (!bAdmitted)
	{
		Proxy.CompactResult = Proxy.RemoteWindow.bMismatch && Mode != 2 ? ERoute::Rejected : ERoute::Comparing;
		return false;
	}
	if (!TryCoveredForecast(DeltaSeconds, Data)) return false;
	Proxy.CompactResult = ERoute::Compact;
	return true;
}

bool FProject_JCharacterAnimInstanceProxy::EvaluateRemotePose(FPoseContext& Output, FAnimNode_Base* Root)
{
	using ERoute = EProjectJRemotePose;
	if (!Root || Root != GetRootNode() || (CompactResult != ERoute::Compact && CompactResult != ERoute::Comparing))
		return false;

	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_RemoteFullBodySlot);
	FPoseContext Base(Output);
	const FAnimationPoseData BaseData(Base);
	if (CompactResult == ERoute::Compact)
	{
		FAnimationPoseData Direct(Output);
		SlotEvaluatePose(FullBodySlot, BaseData, 0.f, Direct, 1.f, 1.f);
		return true;
	}

	EvaluateAnimationNode_WithRoot(Output, Root);
	FPoseContext Reference(Output);
	FAnimationPoseData Sample(Reference);
	SlotEvaluatePose(FullBodySlot, BaseData, 0.f, Sample, 1.f, 1.f);
	const bool bMatches = MatchesAuthoredPose(Output, Reference);
	RemoteWindow.Observe(bMatches);
	CompactResult = bMatches ? ERoute::Matched : ERoute::Mismatch;
	return true;
}
