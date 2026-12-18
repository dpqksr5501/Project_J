#include "Animation/Project_JAnimNotify_EffectContact.h"
#include "Animation/AnimMontage.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JGameplayAbility_Melee.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Components/SkeletalMeshComponent.h"

bool UProject_JAnimNotify_EffectContact::IsGeometryValid() const
{
	if (Strokes.IsEmpty() || Strokes.Num() > 16 || FloorProbes.Num() > 3 || SampleIndex >= 8 ||
		(bActorSpace && !MeshSocket.IsNone()) ||
		(bSweepPassage && (!bActorSpace || bKeepReleaseFrame || !FloorProbes.IsEmpty()))) return false;
	for (const FVector& Point : FloorProbes)
		if (Point.ContainsNaN() || Point.SizeSquared() > FMath::Square(800.)) return false;
	for (const auto& Stroke : Strokes)
		if (!(Stroke.Radius > 0.f && Stroke.Radius <= 125.f) || Stroke.Start.ContainsNaN() || Stroke.End.ContainsNaN()
			|| Stroke.Start.SizeSquared() > FMath::Square(800.) || Stroke.End.SizeSquared() > FMath::Square(800.)) return false;
	return true;
}

void UProject_JAnimNotify_EffectContact::Notify(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& Event)
{
	Super::Notify(Mesh, Animation, Event);
	auto* Owner = Mesh ? Mesh->GetOwner() : nullptr;
	if (!Owner || !Owner->HasAuthority() || !UProject_JGameplayAbility_Melee::CanDispatchAttackNotify(*Mesh, Event)) return;
	auto* Hit = Owner->FindComponentByClass<UProject_JCombatHitValidationComponent>();
	const auto* Definition = Attack.Get();
	if (Hit && Definition && Hit->GetActiveAttackDefinition() == Definition && Definition->Montage == Event.GetSourceObject())
		Hit->ReleaseEffectContact(*this, *Mesh);
}
