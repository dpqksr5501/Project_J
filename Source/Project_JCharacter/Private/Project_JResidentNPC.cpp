#include "Project_JResidentNPC.h"

#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Project_JPlayerCharacter.h"
#include "TimerManager.h"

namespace
{
constexpr float IdleGreetingInterval = 0.45f;
constexpr float ActiveGreetingInterval = 0.2f;
constexpr double ReleaseRangeScale = 1.2;
constexpr double AcquireFacingDot = 0.258819; // 75 degrees
constexpr double RetainFacingDot = 0.0; // 90 degrees
constexpr int32 MaxSightChecks = 4;

bool IsCandidate(const APawn* Pawn)
{
	const auto* Player = Cast<AProject_JPlayerCharacter>(Pawn);
	return IsValid(Player) && !Player->IsActorBeingDestroyed() && Player->GetController<APlayerController>()
		&& Player->IsPlayerControlled() && !Player->IsDead_Implementation();
}
}

AProject_JResidentNPC::AProject_JResidentNPC()
{
	AutoPossessAI = EAutoPossessAI::Disabled;
	BaseEyeHeight = 65.0f;
	SetCanBeDamaged(false);
}

void AProject_JResidentNPC::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AProject_JResidentNPC, LookTarget);
}

void AProject_JResidentNPC::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority() && FMath::IsFinite(GreetingRadius) && GreetingRadius > 0.0f)
	{
		// Stagger placed residents rather than scheduling a burst at level activation.
		ScheduleLookRefresh(FRandomStream(GetUniqueID()).FRandRange(0.05f, IdleGreetingInterval));
	}
}

void AProject_JResidentNPC::EndPlay(EEndPlayReason::Type Reason)
{
	GetWorldTimerManager().ClearTimer(LookTimer);
	LookTarget = nullptr;
	Super::EndPlay(Reason);
}

void AProject_JResidentNPC::ScheduleLookRefresh(float Delay)
{
	GetWorldTimerManager().SetTimer(LookTimer, this, &ThisClass::RefreshLookTarget, Delay);
}

void AProject_JResidentNPC::RefreshLookTarget()
{
	UWorld* World = GetWorld();
	if (!World || World->bIsTearingDown) return;
	if (IsHidden() || HasCombatActions() || IsDead_Implementation())
	{
		SetLookTarget(nullptr);
		ScheduleLookRefresh(IdleGreetingInterval);
		return;
	}

	const double Range = FMath::Min(GreetingRadius, 1000.0f);
	const FVector Origin = GetPawnViewLocation();
	const FVector Forward = GetActorForwardVector();
	const auto IsWithinGreeting = [&](const FVector& Offset, double Radius, double FacingDot)
	{
		return Offset.SizeSquared() <= FMath::Square(Radius)
			&& FVector::DotProduct(Forward, Offset.GetSafeNormal2D()) >= FacingDot;
	};
	const auto CanSee = [&](const APawn& Pawn)
	{
		FCollisionQueryParams Params(SCENE_QUERY_STAT(ProjectJResidentGreetingSight), false, this);
		Params.AddIgnoredActor(&Pawn);
		return !World->LineTraceTestByChannel(Origin, Pawn.GetPawnViewLocation(), ECC_Visibility, Params);
	};

	// Keep the incumbent through small movement so two players cannot bounce the gaze between them.
	if (APawn* Current = LookTarget.Get(); IsValid(Current) && IsWithinGreeting(Current->GetPawnViewLocation() - Origin, Range * ReleaseRangeScale, RetainFacingDot)
		&& IsCandidate(Current) && CanSee(*Current))
	{
		ScheduleLookRefresh(ActiveGreetingInterval);
		return;
	}

	TArray<FOverlapResult> Overlaps;
	World->OverlapMultiByObjectType(Overlaps, GetActorLocation(), FQuat::Identity, FCollisionObjectQueryParams(ECC_Pawn),
		FCollisionShape::MakeSphere(Range), FCollisionQueryParams(SCENE_QUERY_STAT(ProjectJResidentGreeting), false, this));

	struct FCandidate { APawn* Pawn; double DistanceSquared; };
	TArray<FCandidate, TInlineAllocator<MaxSightChecks + 1>> Nearest;
	for (const FOverlapResult& Overlap : Overlaps)
	{
		APawn* Pawn = Cast<APawn>(Overlap.GetActor());
		if (!IsValid(Pawn) || Pawn == LookTarget ||
			Nearest.ContainsByPredicate([Pawn](const FCandidate& Entry) { return Entry.Pawn == Pawn; })) continue;
		const FVector Offset = Pawn->GetPawnViewLocation() - Origin;
		const double DistanceSquared = Offset.SizeSquared();
		// Equal distances retain original overlap order. A full shortlist can
		// only get closer, so farther actors cannot displace its last entry.
		if ((Nearest.Num() == MaxSightChecks && DistanceSquared >= Nearest.Last().DistanceSquared)
			|| !IsWithinGreeting(Offset, Range, AcquireFacingDot) || !IsCandidate(Pawn)) continue;
		int32 Index = 0;
		while (Index < Nearest.Num() && Nearest[Index].DistanceSquared <= DistanceSquared) ++Index;
		if (Index >= MaxSightChecks) continue;
		Nearest.Insert(FCandidate{Pawn, DistanceSquared}, Index);
		if (Nearest.Num() > MaxSightChecks) Nearest.Pop(EAllowShrinking::No);
	}
	for (const FCandidate& Entry : Nearest)
	{
		if (CanSee(*Entry.Pawn))
		{
			SetLookTarget(Entry.Pawn);
			ScheduleLookRefresh(ActiveGreetingInterval);
			return;
		}
	}
	SetLookTarget(nullptr);
	ScheduleLookRefresh(IdleGreetingInterval);
}

void AProject_JResidentNPC::SetLookTarget(APawn* NewTarget)
{
	if (LookTarget == NewTarget) return;
	LookTarget = NewTarget;
	ForceNetUpdate();
}
