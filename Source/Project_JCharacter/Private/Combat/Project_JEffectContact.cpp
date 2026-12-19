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
#include "Components/CapsuleComponent.h"
#include "Movement/Project_JMovementQueries.h"
#include "Engine/World.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJEffectContact, Log, All);

void UProject_JCombatHitValidationComponent::EnterContactFrame(const UProject_JAttackDefinition& Attack)
{
	if (!Attack.SaveOrigin.IsNone())
	{
		auto& Origin = ChainOrigin.Emplace();
		Origin.Key = Attack.SaveOrigin;
		Origin.Frame = GetOwner()->GetActorTransform();
		Origin.Frame.AddToTranslation(GetOwner()->GetActorForwardVector() * Attack.OriginForwardCm);
		Origin.Expires = GetWorld()->GetTimeSeconds() + 3.;
	}
	else if (!Attack.UseOrigin.IsNone() && ChainOrigin && ChainOrigin->Key == Attack.UseOrigin)
	{
		ChainOrigin->Spent |= Attack.OriginCost;
		if (Attack.bAimFromOrigin) ChainOrigin->Frame.SetRotation(GetOwner()->GetActorQuat());
	}
}

FVector UProject_JCombatHitValidationComponent::GetComboReturnDirection() const
{
	return ChainOrigin ? (ChainOrigin->Frame.GetLocation() - GetOwner()->GetActorLocation()).GetSafeNormal2D() : FVector::ZeroVector;
}

bool UProject_JCombatHitValidationComponent::CanUseComboOrigin(const UProject_JAttackDefinition& Attack) const
{
	if (!ChainOrigin || ChainOrigin->Key != Attack.UseOrigin || (ChainOrigin->Spent & Attack.OriginCost)
		|| !GetWorld() || GetWorld()->GetTimeSeconds() >= ChainOrigin->Expires || !GetOwner()) return false;
	const FVector Here = GetOwner()->GetActorLocation(), There = ChainOrigin->Frame.GetLocation();
	const double Distance = FVector::Dist2D(Here,There);
	if (Distance > 3400. || FMath::Abs(Here.Z - There.Z) > 220.) return false;
	if (Attack.ReturnDistanceCm > 0.f && FMath::Abs(Distance - Attack.ReturnDistanceCm) > 110.) return false;
	return !GetWorld()->LineTraceTestByChannel(Here,There,ECC_WorldStatic,
		FCollisionQueryParams(SCENE_QUERY_STAT(ComboOrigin),false,GetOwner()));
}

FTransform UProject_JCombatHitValidationComponent::GetContactFrame() const
{
	const auto* Attack = ActiveAttackDefinition.Get();
	if (!Attack || !ChainOrigin || ChainOrigin->Key != Attack->UseOrigin || Attack->ReturnDistanceCm > 0.f)
		return GetOwner()->GetActorTransform();
	FTransform Frame = ChainOrigin->Frame;
	if (Attack->bRecallToOwner)
	{
		const FVector Delta = GetOwner()->GetActorLocation() - Frame.GetLocation();
		Frame.SetRotation(Delta.ToOrientationQuat());
		// Recall strokes use a ten metre reference length. Width stays in cm.
		Frame.SetScale3D(FVector(FMath::Clamp(Delta.Size()/1000., .001, 3.4),1.,1.));
	}
	return Frame;
}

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
	if (!Attack->UseOrigin.IsNone() && (!ChainOrigin || ChainOrigin->Key != Attack->UseOrigin)) return;
	FTransform Frame = Contact.bActorSpace && !Contact.bSweepPassage ? GetContactFrame() :
		Contact.bActorSpace ? Source->GetActorTransform() : Mesh.GetSocketTransform(Contact.MeshSocket);
	if (Contact.bKeepReleaseFrame)
	{
		// Never reinterpret a late station as a fresh release after skipping its launch.
		if (Contact.SampleIndex == 0) EffectReleaseFrame = Frame;
		if (!EffectReleaseFrame.IsSet()) return;
		Frame = EffectReleaseFrame.GetValue();
	}
	ConsumedEffectContacts |= 1u << Contact.SampleIndex;
	if (Contact.bRequireFloor)
	{
		const auto* Capsule = Cast<UCapsuleComponent>(Source->GetRootComponent());
		if (!Capsule) return;
		const FVector Origin = Capsule->GetComponentLocation();
		FHitResult Support;
		const bool bFound = World->LineTraceSingleByChannel(Support, Origin,
			Origin - FVector::UpVector * (Capsule->GetScaledCapsuleHalfHeight() + 40.), ECC_WorldStatic,
			FCollisionQueryParams(SCENE_QUERY_STAT(EffectSupport),false,Source));
		const bool bSupported = bFound && !Cast<APawn>(Support.GetActor()) && Project_J::Movement::IsWalkable(Source, Support);
		UE_LOG(LogProjectJEffectContact, Verbose, TEXT("Landing %s origin=%s support=%s gap=%.2f valid=%d"),
			*GetNameSafe(Attack), *Origin.ToCompactString(), *GetNameSafe(Support.GetActor()),
			Support.Distance-Capsule->GetScaledCapsuleHalfHeight(), bSupported);
		if (!bSupported) return;
	}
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
		if (Contact.bSeedPassage) return;
		if (PassageOffset.SizeSquared() > FMath::Square(1600.) || FMath::Abs(PassageOffset.Z) > 110.) return;
	}
	TArray<FProject_JEffectStroke,TInlineAllocator<16>> Strokes;
	FBox Bounds(ForceInit);
	for (const auto& Local : Contact.Strokes)
	{
		auto& Stroke = Strokes.AddDefaulted_GetRef();
		Stroke.Start = Frame.TransformPosition(Local.Start) + PassageOffset;
		Stroke.End = Frame.TransformPosition(Local.End);
		Stroke.Radius = Local.Radius * (Attack->bRecallToOwner ? 1.f : Frame.GetMaximumAxisScale());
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
	UE_LOG(LogProjectJEffectContact, Verbose, TEXT("Contact %s sample=%d centre=%s candidates=%d"),
		*GetNameSafe(Attack), Contact.SampleIndex, *Bounds.GetCenter().ToCompactString(), Candidates.Num());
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
			if (!Attack->UseOrigin.IsNone() && IsTargetObstructedFromLocation(Target,Frame.GetLocation(),Hit.ImpactPoint)) continue;
			if (!IsCurrent()) return;
			if (!Part.IsNone()) Hit.BoneName = Part;
			ServerHitActors.Add(Target); // Shared with the weapon trace and rewind, before GAS callbacks.
			ApplyHitEffect(Target, Attack->DamageEffect, IsCurrent, &Hit, Attack->DamageSetByCallerTag, Attack->DamageMagnitude, Attack->ImpactCueTag);
			break;
		}
	}
}
