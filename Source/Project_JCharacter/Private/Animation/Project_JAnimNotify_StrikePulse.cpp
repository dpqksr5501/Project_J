#include "Animation/Project_JAnimNotify_StrikePulse.h"
#include "Animation/AnimMontage.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JGameplayAbility_Melee.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Components/SkeletalMeshComponent.h"

void UProject_JAnimNotify_StrikePulse::Notify(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& Event)
{
	Super::Notify(Mesh, Animation, Event);
	auto* Owner = Mesh ? Mesh->GetOwner() : nullptr;
	if (!Owner || !Owner->HasAuthority() || !UProject_JGameplayAbility_Melee::CanDispatchAttackNotify(*Mesh, Event)) return;
	auto* Hits = Owner->FindComponentByClass<UProject_JCombatHitValidationComponent>();
	const auto* Attack = Hits ? Hits->GetActiveAttackDefinition() : nullptr;
	if (Attack && Attack->Montage == Event.GetSourceObject()) Hits->ReleaseStrikePulse(PulseIndex);
}
