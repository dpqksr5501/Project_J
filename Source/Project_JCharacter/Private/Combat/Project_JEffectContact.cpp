#include "Components/Project_JCombatHitValidationComponent.h"
#include "Animation/Project_JAnimNotify_EffectContact.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JGroundPath.h"
#include "Combat/Project_JMultiPartHitComponent.h"
#include "AbilitySystemGlobals.h"
#include "Project_JAbilitySystemComponent.h"
#include "Project_JGameplayTags.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"

void UProject_JCombatHitValidationComponent::ReleaseEffectContact(const UProject_JAnimNotify_EffectContact& Contact, USkeletalMeshComponent& Mesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Combat_EffectContact);
	auto* Source = GetOwner();
	auto* World = GetWorld();
	const auto* Attack = ActiveAttackDefinition.Get();
	if (!Source || !Source->HasAuthority() || !World || !Attack || Contact.Attack.Get() != Attack ||
		!Attack->UsesWeaponSweep() || !Attack->DamageEffect || Mesh.GetOwner() != Source || !Contact.IsGeometryValid() ||
		(ConsumedEffectContacts & (1u << Contact.SampleIndex))) return;
	const auto* ASC = Cast<UProject_JAbilitySystemComponent>(ResolveOwnerAbilitySystemComponent());
	const auto Revision = ASC ? ASC->GetActorInfoRevision() : 0;
	const auto Spatial = SpatialRevision;
	const auto Visit = ActiveNodeVisitOrdinal;
	const auto Key = ActivePredictionKey;
	const auto IsCurrent = [&]
	{
		return IsRegistered() && !IsBeingDestroyed() && !World->bIsTearingDown && IsValid(Source) && !Source->IsActorBeingDestroyed()
			&& ActiveAttackDefinition == Attack && ActiveNodeVisitOrdinal == Visit && ActivePredictionKey == Key && SpatialRevision == Spatial
			&& IsValid(ASC) && ASC->GetAvatarActor() == Source && ASC->GetActorInfoRevision() == Revision && !ASC->IsActorInfoChanging()
			&& !ASC->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Dead) && HasValidAttackWeapon();
	};
	if (!IsCurrent() || (!Contact.MeshSocket.IsNone() && !Mesh.DoesSocketExist(Contact.MeshSocket))) return;
	FTransform Frame = Contact.bActorSpace ? Source->GetActorTransform() : Mesh.GetSocketTransform(Contact.MeshSocket);
	if (Contact.bKeepReleaseFrame)
	{
		// Never reinterpret a late station as a fresh release after skipping its launch.
		if (Contact.SampleIndex == 0) EffectReleaseFrame = Frame;
		if (!EffectReleaseFrame.IsSet()) return;
		Frame = EffectReleaseFrame.GetValue();
	}
	ConsumedEffectContacts |= 1u << Contact.SampleIndex;
	if (Contact.SampleIndex == 0 && Attack->SeamAction != EProject_JCombatSeam::None)
	{
		ResolveSeam(IsCurrent);
		if (!IsCurrent()) return;
	}

	// Notifies can bunch up in a single movement update. Bridge the actual
	// server positions, even when several distance samples share a frame.
	FVector PassageOffset = FVector::ZeroVector;
	if (Contact.bSweepPassage)
	{
		PassageOffset = PreviousPassage - Frame.GetLocation();
		PreviousPassage = Frame.GetLocation();
		if (PassageOffset.SizeSquared() > FMath::Square(1600.) || FMath::Abs(PassageOffset.Z) > 110.) return;
	}
	TArray<FProject_JEffectStroke,TInlineAllocator<16>> Strokes;
	FBox Bounds(ForceInit);
	for (const auto& Local : Contact.Strokes)
	{
		auto& Stroke = Strokes.AddDefaulted_GetRef();
		Stroke.Start = Frame.TransformPosition(Local.Start) + PassageOffset;
		Stroke.End = Frame.TransformPosition(Local.End);
		Stroke.Radius = Local.Radius * Frame.GetMaximumAxisScale();
		FBox Piece(ForceInit);
		Piece += Stroke.Start;
		Piece += Stroke.End;
		Bounds += Piece.ExpandBy(Stroke.Radius);
	}
	// Enclose every possible floor lift before spending traces on the empty swing.
	if (!Contact.FloorProbes.IsEmpty()) Bounds.Max.Z += ProjectJGroundPath::MaxBladeLiftCm;
	FCollisionObjectQueryParams Types(ECC_Pawn);
	Types.AddObjectTypesToQuery(UProject_JMultiPartHitComponent::PartObjectChannel);
	TArray<FOverlapResult> Candidates;
	World->OverlapMultiByObjectType(Candidates, Bounds.GetCenter(), FQuat::Identity, Types,
		FCollisionShape::MakeBox(Bounds.GetExtent()), FCollisionQueryParams(SCENE_QUERY_STAT(EffectContact),false,Source));
	if (Candidates.IsEmpty()) return;
	if (!Contact.FloorProbes.IsEmpty())
	{
		TArray<FVector, TInlineAllocator<3>> Edges;
		for (const FVector& Point : Contact.FloorProbes) Edges.Add(Frame.TransformPosition(Point));
		const float Lift = ProjectJGroundPath::BladeClearance(*Source, Edges);
		for (auto& Stroke : Strokes)
		{
			Stroke.Start.Z += Lift;
			Stroke.End.Z += Lift;
		}
	}
	for (const FOverlapResult& Candidate : Candidates)
	{
		if (!IsCurrent()) return;
		auto* Target = Candidate.GetActor();
		auto* Body = Candidate.GetComponent();
		if (!IsValid(Target) || !IsValid(Body) || ServerHitActors.Contains(Target) ||
			!Project_J::Combat::CanAffectCombatTarget(Source,Target,UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Target))) continue;
		FName Part;
		const auto* Parts = Target->FindComponentByClass<UProject_JMultiPartHitComponent>();
		if (Parts && Parts->bRequirePartContact && !Parts->GetPhysicalContact(Body,Part)) continue;
		for (const auto& Stroke : Strokes)
		{
			FHitResult Hit;
			if (!Body->SweepComponent(Hit, Stroke.Start, Stroke.End, FQuat::Identity, FCollisionShape::MakeSphere(Stroke.Radius))) continue;
			if (Hit.bStartPenetrating)
			{
				FVector Surface;
				if (Body->GetClosestPointOnCollision(Stroke.Start,Surface) > 0.) Hit.ImpactPoint = Surface;
				else Hit.ImpactPoint = Stroke.Start;
			}
			// An arc on the far side of a wall must not bypass cover merely by spawning there.
			if (IsTargetObstructedFromLocation(Target,Source->GetActorLocation(),Hit.ImpactPoint)) continue;
			if (!IsCurrent()) return;
			if (!Part.IsNone()) Hit.BoneName = Part;
			ServerHitActors.Add(Target); // Shared with the weapon trace and rewind, before GAS callbacks.
			ApplyHitEffect(Target, Attack->DamageEffect, IsCurrent, &Hit, Attack->DamageSetByCallerTag, Attack->DamageMagnitude, Attack->ImpactCueTag);
			break;
		}
	}
}
