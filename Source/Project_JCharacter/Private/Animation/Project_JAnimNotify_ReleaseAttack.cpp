#include "Animation/Project_JAnimNotify_ReleaseAttack.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Combat/Project_JGameplayAbility_Melee.h"
#include "Components/SkeletalMeshComponent.h"
#include "Movement/Project_JMontageLocomotionHandoff.h"

UProject_JAnimNotify_ReleaseAttack::UProject_JAnimNotify_ReleaseAttack()
{
	bIsNativeBranchingPoint = true;
}

void UProject_JAnimNotify_ReleaseAttack::BranchingPointNotify(FBranchingPointNotifyPayload& Payload)
{
	const auto* Montage = Cast<UAnimMontage>(Payload.SequenceAsset);
	const auto* Mesh = Payload.SkelMeshComponent;
	const auto* ASC = Mesh ? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Mesh->GetOwner()) : nullptr;
	if (auto* Ability = ASC && Montage ? Cast<UProject_JGameplayAbility_Melee>(ASC->GetAnimatingAbility()) : nullptr)
	{
		Ability->ReleaseAttackForVisualRecovery(*Mesh, *Montage, Payload.MontageInstanceID);
	}
}

#if WITH_EDITOR
bool UProject_JAnimNotify_ReleaseAttack::CanBePlaced(UAnimSequenceBase* Animation) const
{
	return Animation && Animation->IsA<UAnimMontage>();
}

bool UProject_JAnimNotify_ReleaseAttack::HasRelease(const UAnimMontage& Montage)
{
	return Montage.Notifies.ContainsByPredicate([](const FAnimNotifyEvent& Event)
	{
		return Event.Notify.IsA<UProject_JAnimNotify_ReleaseAttack>();
	});
}

FString UProject_JAnimNotify_ReleaseAttack::GetValidationFailure(const UAnimMontage& Montage)
{
	const FAnimNotifyEvent* Release = nullptr;
	for (const FAnimNotifyEvent& Event : Montage.Notifies)
	{
		if (!Event.Notify.IsA<UProject_JAnimNotify_ReleaseAttack>()) { continue; }
		if (Release) { return TEXT("Requires a single attack release marker."); }
		Release = &Event;
	}
	if (!Release) { return {}; }

	const auto* Handoff = Montage.FindMetaDataByClass<UProject_JMontageLocomotionHandoff>();
	const float Time = Release->GetTriggerTime();
	if (!Handoff || Handoff->RecoveryStart < 0.f || Handoff->bKeepReturnTravelUntilMoveInput
		|| Montage.SlotAnimTracks.Num() != 1 || Montage.SlotAnimTracks[0].SlotName != TEXT("DefaultSlot")
		|| Montage.CompositeSections.Num() != 1 || !Montage.CompositeSections[0].NextSectionName.IsNone()
		|| !Release->bTriggerOnDedicatedServer || !FMath::IsFinite(Time)
		|| Time < Handoff->RecoveryStart || Time >= Montage.GetPlayLength())
	{
		return TEXT("Attack release requires a single grounded DefaultSlot section with a root-free handoff and a marker before its end.");
	}
	for (const FAnimNotifyEvent& Event : Montage.Notifies)
	{
		if (&Event != Release && Event.GetEndTriggerTime() >= Time)
		{
			return TEXT("All other montage notifies must complete before attack release.");
		}
	}
	for (const FAnimSegment& Segment : Montage.SlotAnimTracks[0].AnimTrack.AnimSegments)
	{
		if (Segment.GetEndPos() < Time) { continue; }
		const auto* Sequence = Segment.GetAnimReference().Get();
		if (!Sequence || !Sequence->Notifies.IsEmpty() || !Sequence->IsA<UAnimSequence>())
		{
			return TEXT("Visual recovery requires plain animation sequences without sequence notifies.");
		}
	}
	return Handoff->GetValidationFailure(Montage);
}
#endif
