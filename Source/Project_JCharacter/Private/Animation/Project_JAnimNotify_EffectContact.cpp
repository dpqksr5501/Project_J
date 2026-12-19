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
	if (bSeedPassage && (!bSweepPassage || SampleIndex != 0)) return false;
	const auto* Def = Attack.Get();
	const auto* Limits = Def ? Def->ContactLimits.Get() : nullptr;
	const float Reach = Limits ? Limits->MaxEndpointCm : 800.f;
	const float Radius = Limits ? Limits->MaxRadiusCm : 125.f;
	if (!(Reach > 0.f && Reach <= 4500.f && Radius > 0.f && Radius <= 500.f)) return false;
	for (const FVector& Point : FloorProbes)
		if (Point.ContainsNaN() || Point.SizeSquared() > FMath::Square(800.)) return false;
	for (const auto& Stroke : Strokes)
		if (!(Stroke.Radius > 0.f && Stroke.Radius <= Radius) || Stroke.Start.ContainsNaN() || Stroke.End.ContainsNaN()
			|| Stroke.Start.SizeSquared() > FMath::Square(Reach) || Stroke.End.SizeSquared() > FMath::Square(Reach)) return false;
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
