#include "Components/Project_JCombatHitValidationComponent.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JAreaContacts.h"
#include "Combat/Project_JGroundPath.h"
#include "Combat/Project_JMultiPartHitComponent.h"
#include "Components/Project_JEquipmentRuntimeComponent.h"
#include "Project_JAbilitySystemComponent.h"
#include "Project_JGameplayTags.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "GameplayEffect.h"

struct UProject_JCombatHitValidationComponent::FReleasedGroundStrike
{
	ProjectJGroundPath::FSurfacePath Path;
	FVector Heading;
	FTimerHandle PulseTimer;
	float Radius = 0.f;
	int32 Next = 0;
	int32 BurstSteps = 1;
	uint64 Spatial = 0, EquipmentRevision = 0, AbilityRevision = 0;
	TWeakObjectPtr<UProject_JEquipmentRuntimeComponent> Equipment;
	TWeakObjectPtr<UProject_JAbilitySystemComponent> ASC;
	TWeakObjectPtr<UClass> Damage;
	FGameplayTag DamageSetByCallerTag;
	float DamageMagnitude = 0.0f;
	FGameplayTag ImpactCueTag;
	TSet<TWeakObjectPtr<AActor>> Victims;
};

void UProject_JCombatHitValidationComponent::CancelActiveGroundStrikes()
{
	UWorld* World = GetWorld();
	const auto Strikes = MoveTemp(ActiveGroundStrikes);
	for (const TWeakPtr<FReleasedGroundStrike>& WeakStrike : Strikes)
	{
		if (TSharedPtr<FReleasedGroundStrike> Strike = WeakStrike.Pin())
		{
			if (World) { World->GetTimerManager().ClearTimer(Strike->PulseTimer); }
			Strike->Next = MAX_int32;
		}
	}
}

void UProject_JCombatHitValidationComponent::CaptureGroundAim(const UProject_JAttackDefinition& Attack)
{
	const auto& Spec = Attack.GroundStrike;
	if (!GetWorld() || !GetOwner() || Spec.Placement != EProject_JCombatGroundPlacement::LockedCameraCenter) return;
	PendingGroundAim = ProjectJGroundPath::Resolve(*GetOwner(), Spec.Placement, Spec.RangeCm, Spec.PathLengthCm);
	PendingGroundAttack = &Attack;
	PendingGroundTime = GetWorld()->GetTimeSeconds();
}

FProject_JCombatCueGroundContact UProject_JCombatHitValidationComponent::GetGroundContact()
{
	if (ActiveGroundContact.State == FProject_JCombatCueGroundContact::Unset && ActiveAttackDefinition && GetOwner())
	{
		const auto& Spec = ActiveAttackDefinition->GroundStrike;
		ActiveGroundContact = ProjectJGroundPath::Resolve(*GetOwner(), Spec.Placement, Spec.RangeCm, Spec.PathLengthCm);
	}
	return ActiveGroundContact;
}

const ProjectJGroundPath::FSurfacePath* UProject_JCombatHitValidationComponent::GetGroundPath()
{
	if (!ActiveAttackDefinition || ActiveAttackDefinition->GroundStrike.PathLengthCm <= 0.f) return nullptr;
	const auto Contact = GetGroundContact();
	if (Contact.State != FProject_JCombatCueGroundContact::HasSurface) return nullptr;
	if (!ActiveGroundPath)
	{
		const FVector Heading = FRotator(0., FRotator::DecompressAxisFromShort(Contact.HeadingYaw), 0.).Vector();
		ActiveGroundPath = MakeShared<ProjectJGroundPath::FSurfacePath>(
			ProjectJGroundPath::Sample(*GetOwner(), Contact.Point, Heading, ActiveAttackDefinition->GroundStrike.PathLengthCm));
	}
	return ActiveGroundPath.Get();
}

void UProject_JCombatHitValidationComponent::ReleaseGroundStrike()
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !ActiveAttackDefinition || !ActiveAttackDefinition->DamageEffect ||
		!HasValidAttackWeapon() || bGroundReleased) return;
	const auto& Spec = ActiveAttackDefinition->GroundStrike;
	if (Spec.Placement == EProject_JCombatGroundPlacement::None || !(Spec.RadiusCm > 0 && Spec.RadiusCm <= 400.f) ||
		!(Spec.PathLengthCm >= 0 && Spec.PathLengthCm <= 480.f) || !(Spec.SpreadSeconds >= 0.f && Spec.SpreadSeconds <= 1.f) ||
		(Spec.PathLengthCm > 0.f && Spec.SpreadSeconds > 0.f)) return;
	bGroundReleased = true;
	const auto Contact = GetGroundContact();
	auto* ASC = Cast<UProject_JAbilitySystemComponent>(ResolveOwnerAbilitySystemComponent());
	if (!ASC || Contact.State != FProject_JCombatCueGroundContact::HasSurface) return;

	auto Strike = MakeShared<FReleasedGroundStrike>();
	Strike->Heading = FRotator(0., FRotator::DecompressAxisFromShort(Contact.HeadingYaw), 0.).Vector();
	Strike->Radius = Spec.RadiusCm;
	Strike->ASC = ASC;
	Strike->AbilityRevision = ASC->GetActorInfoRevision();
	Strike->Equipment = AttackEquipment;
	Strike->EquipmentRevision = AttackWeaponRevision;
	Strike->Spatial = SpatialRevision;
	Strike->Damage = ActiveAttackDefinition->DamageEffect.Get();
	Strike->DamageSetByCallerTag = ActiveAttackDefinition->DamageSetByCallerTag;
	Strike->DamageMagnitude = ActiveAttackDefinition->DamageMagnitude;
	Strike->ImpactCueTag = ActiveAttackDefinition->ImpactCueTag;
	float Interval = 0.f;
	if (Spec.PathLengthCm > 0.f)
	{
		const auto* Path = GetGroundPath();
		if (!Path || Path->Points.Num() < 2) return;
		Strike->Path = *Path;
		Strike->Next = 1;
		if (Path->Points.Num() > 2) Interval = Path->Spacing / 1200.f;
	}
	else
	{
		Strike->Path.Points.Add(Contact.Point);
		if (Spec.SpreadSeconds > 0.f)
		{
			Strike->BurstSteps = 4;
			Interval = Spec.SpreadSeconds / (Strike->BurstSteps - 1);
		}
	}
	if (Interval > 0.f)
	{
		ActiveGroundStrikes.RemoveAll([](const TWeakPtr<FReleasedGroundStrike>& Entry) { return !Entry.IsValid(); });
		ActiveGroundStrikes.Add(Strike);
		const auto Pulse = FTimerDelegate::CreateUObject(this, &ThisClass::AdvanceGroundStrike, Strike);
		GetWorld()->GetTimerManager().SetTimer(Strike->PulseTimer, Pulse, Interval, true);
	}
	AdvanceGroundStrike(Strike);
}

void UProject_JCombatHitValidationComponent::AdvanceGroundStrike(TSharedRef<FReleasedGroundStrike> Strike)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Combat_GroundStrike);
	auto* Source = GetOwner();
	auto* World = GetWorld();
	const auto IsCurrent = [&]
	{
		const auto* ASC = Strike->ASC.Get();
		return IsRegistered() && !IsBeingDestroyed() && World && !World->bIsTearingDown && IsValid(Source) &&
			!Source->IsActorBeingDestroyed() && Source->HasAuthority() && SpatialRevision == Strike->Spatial &&
			ASC && ASC->GetAvatarActor() == Source && !ASC->IsActorInfoChanging() && ASC->GetActorInfoRevision() == Strike->AbilityRevision &&
			!ASC->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Dead) && Strike->Damage.IsValid() &&
			(!Strike->EquipmentRevision || (Strike->Equipment.IsValid() && Strike->Equipment->GetWeaponRevision() == Strike->EquipmentRevision));
	};
	const bool bWave = Strike->Path.Points.Num() > 1;
	const int32 Count = bWave ? Strike->Path.Points.Num() : Strike->BurstSteps;
	if (!IsCurrent() || Strike->Next >= Count || Strike->Path.Points.IsEmpty())
	{
		if (World) World->GetTimerManager().ClearTimer(Strike->PulseTimer);
		return;
	}
	const int32 Index = Strike->Next++;
	FProject_JHitQuerySpec Query;
	Query.Origin = Strike->Path.Points[bWave ? Index : 0];
	Query.ForwardDir = Strike->Heading;
	Query.TargetPaddingCm = 0.f;
	Query.bTestBodyVolume = true;
	Query.OuterRadius = bWave ? Strike->Radius : Strike->Radius * float(Index + 1) / Strike->BurstSteps;
	FVector Extent(Query.OuterRadius, Query.OuterRadius, Project_J::Combat::GetCircleHalfHeight(Query.OuterRadius));
	if (bWave)
	{
		Query.Kind = EProject_JHitQueryKind::AoERectangle;
		const FVector& Previous = Strike->Path.Points[Index-1];
		Query.Origin = (Previous + Query.Origin) * .5;
		// Query from just above the visible ground, never extend the front past the last supported station.
		Query.HalfExtents = FVector(Strike->Path.Spacing * .5f, Strike->Radius, 150.);
		Extent = Query.HalfExtents;
	}
	Query.Origin.Z += 6.;
	constexpr int32 VictimLimit = 16;
	Query.MaxTargets = VictimLimit - Strike->Victims.Num();
	ApplyAreaHits(Query, Extent, Strike->Damage.Get(), Strike->Victims, IsCurrent,
		Strike->DamageSetByCallerTag, Strike->DamageMagnitude, Strike->ImpactCueTag);
	if (Strike->Next == Count || Strike->Victims.Num() >= VictimLimit || !IsCurrent())
		World->GetTimerManager().ClearTimer(Strike->PulseTimer);
}

void UProject_JCombatHitValidationComponent::ReleaseStrikePulse(uint8 Index)
{
	auto* Owner = GetOwner();
	const auto* Attack = ActiveAttackDefinition.Get();
	if (!Owner || !Owner->HasAuthority() || !Attack || Index >= 8 || (ConsumedPulseMask & (1u << Index)) ||
		!(Attack->PulseRadiusCm > 0 && Attack->PulseRadiusCm <= 240.f) || !Attack->DamageEffect) return;
	const auto* ASC = Cast<UProject_JAbilitySystemComponent>(ResolveOwnerAbilitySystemComponent());
	const auto Spatial = SpatialRevision;
	const auto Visit = ActiveNodeVisitOrdinal;
	const auto Key = ActivePredictionKey;
	const auto ActorRevision = ASC ? ASC->GetActorInfoRevision() : 0;
	const auto IsCurrent = [&]
	{
		return IsRegistered() && !IsBeingDestroyed() && IsValid(Owner) && !Owner->IsActorBeingDestroyed() &&
			IsValid(ASC) && ASC->GetAvatarActor() == Owner && !ASC->IsActorInfoChanging() && ASC->GetActorInfoRevision() == ActorRevision &&
			!ASC->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Dead) && ActiveAttackDefinition == Attack &&
			ActiveNodeVisitOrdinal == Visit && ActivePredictionKey == Key && SpatialRevision == Spatial && HasValidAttackWeapon();
	};
	if (!IsCurrent()) return;
	ConsumedPulseMask |= 1u << Index;
	FProject_JHitQuerySpec Query;
	Query.ForwardDir = Owner->GetActorForwardVector().GetSafeNormal2D();
	Query.Origin = ActivePulseOrigin;
	Query.OuterRadius = Attack->PulseRadiusCm;
	Query.TargetPaddingCm = 0;
	Query.bTestBodyVolume = true;
	TSet<TWeakObjectPtr<AActor>> Victims;
	ApplyAreaHits(Query, FVector(Query.OuterRadius, Query.OuterRadius, Project_J::Combat::GetCircleHalfHeight(Query.OuterRadius)),
		Attack->DamageEffect, Victims, IsCurrent, Attack->DamageSetByCallerTag, Attack->DamageMagnitude, Attack->ImpactCueTag);
}

int32 Project_J::Combat::CollectAreaContacts(const UProject_JCombatHitValidationComponent& Hit, const FProject_JHitQuerySpec& Query,
	const FVector& Extent, TArray<AActor*>& Targets, TArray<FVector>& Contacts, const TSet<TWeakObjectPtr<AActor>>* AlreadyHit)
{
	auto* Source = Hit.GetOwner();
	auto* World = Hit.GetWorld();
	Targets.Reset();
	Contacts.Reset();
	if (!World || !Source || !Source->HasAuthority() || Query.MaxTargets <= 0) return 0;
	TArray<FOverlapResult> Overlaps;
	FCollisionObjectQueryParams Types(ECC_Pawn);
	Types.AddObjectTypesToQuery(UProject_JMultiPartHitComponent::PartObjectChannel);
	World->OverlapMultiByObjectType(Overlaps, Query.Origin, Query.ForwardDir.ToOrientationQuat(), Types,
		FCollisionShape::MakeBox(Extent), FCollisionQueryParams(SCENE_QUERY_STAT(ProjectJGroundStrike), false, Source));

	TSet<AActor*, DefaultKeyFuncs<AActor*>, TInlineSetAllocator<16>> Unique;
	for (const auto& Overlap : Overlaps)
	{
		auto* Target = Overlap.GetActor();
		if (IsValid(Target) && (!AlreadyHit || !AlreadyHit->Contains(Target))) Unique.Add(Target);
	}
	if (Unique.IsEmpty()) return 0;
	TArray<AActor*> Candidates;
	Candidates.Reserve(Unique.Num());
	for (auto* Target : Unique) Candidates.Add(Target);
	Candidates.Sort([&](const AActor& A, const AActor& B)
	{
		const double DA = FVector::DistSquared(A.GetActorLocation(), Query.Origin);
		const double DB = FVector::DistSquared(B.GetActorLocation(), Query.Origin);
		return DA == DB ? A.GetUniqueID() < B.GetUniqueID() : DA < DB;
	});
	TArray<float> Multipliers;
	Hit.ServerExecuteHitQuery(Query, Candidates, Targets, Multipliers, -1., &Contacts);
	return Candidates.Num();
}

void UProject_JCombatHitValidationComponent::ApplyAreaHits(const FProject_JHitQuerySpec& Query, const FVector& Extent,
	TSubclassOf<UGameplayEffect> Damage, TSet<TWeakObjectPtr<AActor>>& Victims, TFunctionRef<bool()> IsCurrent,
	FGameplayTag DamageSetByCallerTag, float DamageMagnitude, FGameplayTag ImpactCueTag)
{
	TArray<AActor*> Targets;
	TArray<FVector> Contacts;
	Project_J::Combat::CollectAreaContacts(*this, Query, Extent, Targets, Contacts, &Victims);
	for (int32 Index = 0; Index < Targets.Num(); ++Index)
	{
		if (!IsCurrent()) return;
		auto* Target = Targets[Index];
		if (!IsValid(Target)) continue;
		const FVector Contact = Contacts[Index];
		Victims.Add(Target);
		FHitResult Impact(Target, nullptr, Contact, FVector::UpVector);
		Impact.TraceStart = Query.Origin;
		ApplyHitEffect(Target, Damage, IsCurrent, &Impact, DamageSetByCallerTag, DamageMagnitude, ImpactCueTag);
	}
}
