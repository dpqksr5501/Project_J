#include "Movement/Project_JPlayerMoverPrioritizerConfig.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Engine/NetConnection.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Network/Project_JCrowdDensityNetObjectFilter.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Project_JPlayerCharacter.h"

static TAutoConsoleVariable<int32> CVarEngagementPriority(TEXT("ProjectJ.Net.EngagementPriority"), 1,
	TEXT("Raise active combat priority for nearby and directly engaged opponents per connection."));

void UProject_JEngagementPrioritizer::Init(FNetObjectPrioritizerInitParams& Params)
{
	Super::Init(Params);
	System = Params.ReplicationSystem.Get();
}

void UProject_JEngagementPrioritizer::Deinit()
{
	System.Reset();
	Super::Deinit();
}

float UProject_JEngagementPrioritizer::Score(float Base, double DistanceSquared, bool bDirect)
{
	// Active spatial score is 3 inside the default 25 m sphere. Avoid stacking
	// these boosts when a single contact also qualifies for both distance bands.
	if (bDirect) return FMath::Max(Base, 9.f);
	if (DistanceSquared <= 350. * 350.) return FMath::Max(Base, 6.f);
	if (DistanceSquared <= 550. * 550.) return FMath::Max(Base, 4.5f);
	return Base;
}

void UProject_JEngagementPrioritizer::Prioritize(FNetObjectPrioritizationParams& Params)
{
	Super::Prioritize(Params);
	if (!IsInGameThread() || !CVarEngagementPriority.GetValueOnGameThread()) return;
	const auto* RepSystem = System.Get();
	if (!RepSystem) return;
	const auto* Connection = Cast<UNetConnection>(RepSystem->GetConnectionUserData(Params.ConnectionId));
	const auto* PC = IsValid(Connection) ? Connection->PlayerController.Get() : nullptr;
	const APawn* Viewer = IsValid(PC) ? PC->GetPawn() : nullptr;
	if (!IsValid(Viewer) || Viewer->IsActorBeingDestroyed()) return;
	const auto* Filter = Cast<UProject_JCrowdDensityNetObjectFilter>(
		RepSystem->GetFilter(UProject_JCrowdDensityNetObjectFilter::FilterName_CrowdDensity));
	if (!Filter) return;

	const FVector Origin = Viewer->GetActorLocation();
	const auto* Player = Cast<AProject_JPlayerCharacter>(Viewer);
	const auto* Outgoing = Player ? Player->GetCombatHitValidationComponent() : nullptr;
#if CSV_PROFILER
	int32 Raised = 0, Direct = 0;
#endif
	for (uint32 I = 0; I < Params.ObjectCount; ++I)
	{
		const uint32 Index = Params.ObjectIndices[I];
		bool bTargetingViewer;
		const auto* Actor = Filter->GetActiveParticipant(Index, Viewer, bTargetingViewer);
		if (!Actor || Actor == Viewer || Actor->IsActorBeingDestroyed()) continue;
		const auto* Opponent = Cast<AProject_JPlayerCharacter>(Actor);
		const auto* Incoming = Opponent ? Opponent->GetCombatHitValidationComponent() : nullptr;
		const bool bDirect = bTargetingViewer || (IsValid(Outgoing) && Outgoing->HasServerContact(Actor))
			|| (IsValid(Incoming) && Incoming->HasServerContact(Viewer));
		float& Priority = Params.Priorities[Index];
		const float NewPriority = Score(Priority, FVector::DistSquared(Origin, Actor->GetActorLocation()), bDirect);
#if CSV_PROFILER
		Raised += NewPriority > Priority;
		Direct += bDirect;
#endif
		Priority = NewPriority;
	}
#if CSV_PROFILER
	CSV_CUSTOM_STAT_GLOBAL(ProjectJEngagementRaised, Raised, ECsvCustomStatOp::Accumulate);
	CSV_CUSTOM_STAT_GLOBAL(ProjectJEngagementDirect, Direct, ECsvCustomStatOp::Accumulate);
#endif
}

UProject_JPlayerMoverPrioritizerConfig::UProject_JPlayerMoverPrioritizerConfig()
{
	// At a 30Hz server, priority 0.5 reaches scheduling eligibility every two
	// ticks. OwnerPriorityBoost protects the owning client under 200-player congestion.
	OuterPriority = 0.5f;
	OutsidePriority = 0.5f;
	OwnerPriorityBoost = 2.0f;
}

UProject_JCombatActivePrioritizerConfig::UProject_JCombatActivePrioritizerConfig()
{
	InnerRadius = 2500.0f;
	OuterRadius = 10000.0f;
	InnerPriority = 3.0f;
	OuterPriority = 1.5f;
	OutsidePriority = 1.0f;
	OwnerPriorityBoost = 3.0f;
}

UProject_JCombatModePrioritizerConfig::UProject_JCombatModePrioritizerConfig()
{
	InnerRadius = 2500.0f;
	OuterRadius = 10000.0f;
	InnerPriority = 1.5f;
	OuterPriority = 0.75f;
	OutsidePriority = 0.5f;
	OwnerPriorityBoost = 2.0f;
}

UProject_JCombatDeadPrioritizerConfig::UProject_JCombatDeadPrioritizerConfig()
{
	InnerRadius = 2000.0f;
	OuterRadius = 8000.0f;
	InnerPriority = 0.25f;
	OuterPriority = 0.10f;
	OutsidePriority = 0.05f;
	OwnerPriorityBoost = 1.0f;
}

UProject_JCombatBossPrioritizerConfig::UProject_JCombatBossPrioritizerConfig()
{
	InnerRadius = 4000.0f;
	OuterRadius = 15000.0f;
	InnerPriority = 3.0f;
	OuterPriority = 2.0f;
	OutsidePriority = 1.0f;
	OwnerPriorityBoost = 2.0f;
}
