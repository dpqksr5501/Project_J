#include "Components/Project_JCombatHitValidationComponent.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JCombatSurfaceSubsystem.h"
#include "Components/Project_JEquipmentRuntimeComponent.h"
#include "Engine/World.h"
#include "Project_JAbilitySystemComponent.h"

void UProject_JCombatHitValidationComponent::ResolveSeam(TFunctionRef<bool()> IsCurrent)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Combat_Seam);
    // Called only by a validated, consumed server contact. Neither the line
    // nor the victim list can be provided by a prediction packet.
    auto* Owner = GetOwner();
    auto* World = GetWorld();
    const auto* Attack = ActiveAttackDefinition.Get();
    auto* Ability = Cast<UProject_JAbilitySystemComponent>(ResolveOwnerAbilitySystemComponent());
    if (!Owner || !Owner->HasAuthority() || !World || !Attack || !Ability || !IsCurrent()) return;
    const double Now = World->GetTimeSeconds();
    const FVector Position = Owner->GetActorLocation();
    FCollisionQueryParams Params(SCENE_QUERY_STAT(ProjectJSeamCover), false, Owner);
    TArray<AActor*> Attachments;
    Owner->GetAttachedActors(Attachments);
    Params.AddIgnoredActors(Attachments);
    FCollisionObjectQueryParams Walls(ECC_WorldStatic);
    Walls.AddObjectTypesToQuery(ECC_WorldDynamic);
    auto Blocked = [&](FVector A, FVector B)
    {
        return World->LineTraceTestByObjectType(A, B, Walls, Params);
    };

    if (Attack->SeamAction == EProject_JCombatSeam::Detonate)
    {
        if (!LastSeam) return;
        const FCombatSeam Mark = *LastSeam;
        // Consume before dispatch. A nested death, unequip or a new node may
        // invalidate this execution during the first target's GAS callback.
        LastSeam.Reset();
        const FVector Center = (Mark.From + Mark.To) * .5;
        if (Now >= Mark.Expires || Mark.Ability.Get() != Ability || Mark.AbilityRevision != Ability->GetActorInfoRevision()
            || Mark.Equipment != AttackEquipment || Mark.WeaponRevision != AttackWeaponRevision
            || FVector::DistSquared(Position,Center) > FMath::Square(3200.)
            || Blocked(Position, Center) || Blocked(Mark.From,Mark.To)) return;

        MulticastSeam(Mark.From, Mark.To, true);
        if (!IsCurrent()) return;
        FProject_JHitQuerySpec Query;
        Query.Kind = EProject_JHitQueryKind::AoERectangle;
        Query.Origin = Center;
        Query.ForwardDir = (Mark.To-Mark.From).GetSafeNormal2D();
        Query.HalfExtents = FVector(FVector::Dist2D(Mark.From,Mark.To)*.5, 96., 110.);
        Query.bRequireLineOfSight = true;
        Query.bTestBodyVolume = true;
        Query.TargetPaddingCm = 0.f;
        Query.MaxTargets = 8;
        // Separate from the sword: one additional hit per body on the old line.
        TSet<TWeakObjectPtr<AActor>> Victims;
        ApplyAreaHits(Query, Query.HalfExtents, Attack->DamageEffect, Victims, IsCurrent,
            Attack->DamageSetByCallerTag, Attack->DamageMagnitude, Attack->ImpactCueTag);
        return;
    }

    FVector From, To;
    if (Attack->SeamAction == EProject_JCombatSeam::Passage)
    {
        // A chord of actual authority movement. Never draw through a wall for
        // a curved move, or extend a stopped dash to its authored distance.
        From = SeamOrigin;
        To = Position;
        if (FMath::Abs(From.Z-To.Z)>110. || FVector::DistSquared(From,To)>FMath::Square(3100.)
            || FVector::DistSquared2D(From,To)<FMath::Square(145.) || Blocked(From,To)) return;
    }
    else if (Attack->SeamAction == EProject_JCombatSeam::Crosscut)
    {
        const FVector Center = Position + Owner->GetActorForwardVector().GetSafeNormal2D()*154.;
        if (Blocked(Position,Center)) return;
        auto Clip = [&](double Length)
        {
            const FVector End = Center + Owner->GetActorRightVector().GetSafeNormal2D()*Length;
            FHitResult Hit;
            if (!World->LineTraceSingleByObjectType(Hit,Center,End,Walls,Params)) return End;
            return FMath::Lerp(Center,End,FMath::Max(0.,double(Hit.Time)-.025));
        };
        From = Clip(-236.);
        To = Clip(236.);
        if (FVector::DistSquared2D(From,To)<FMath::Square(100.)) return;
    }
    else return;

    LastSeam.Emplace(FCombatSeam{From, To, Now+3.5, Ability, AttackEquipment,
        Ability->GetActorInfoRevision(), AttackWeaponRevision});
    MulticastSeam(From,To,false);
}

void UProject_JCombatHitValidationComponent::MulticastSeam_Implementation(
    FVector_NetQuantize10 From, FVector_NetQuantize10 To, bool bDetonate)
{
    auto* World = GetWorld();
    if (!World || !IsValid(GetOwner()) || World->GetNetMode()==NM_DedicatedServer || World->bIsTearingDown) return;
    if (auto* Surface = World->GetSubsystem<UProject_JCombatSurfaceSubsystem>())
        Surface->Seam(*GetOwner(), From, To, bDetonate);
}
