#include "Network/Project_JCrowdDensityNetObjectFilter.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "AI/Project_JThreatComponent.h"
#include "Components/Project_JNPCActionComponent.h"

#include "Combat/Project_JMultiPartHitComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Optimization/Project_JServerLoadGovernorSubsystem.h"
#include "Network/Project_JNetObjectPrioritizer_Combat.h"
#include "Project_JNPCCharacter.h"
#include "Project_JSocialStateInterface.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJCrowdFilter, Log, All);

namespace
{
TAutoConsoleVariable<int32> CVarEnableIrisCrowdDensityFilter(
	TEXT("ProjectJ.Net.EnableIrisCrowdDensityFilter"),
	1,
	TEXT("Enables the Iris spatial + dynamic Top-K crowd density filter on characters (1 = enabled, 0 = disabled)."),
	ECVF_Default);

TAutoConsoleVariable<int32> CVarMaxVisibleRemoteActors(
	TEXT("ProjectJ.Net.MaxVisibleRemoteActors"),
	60,
	TEXT("Base per-connection cap on non-exempt remote replicated actors before Governor scaling (0 = uncapped)."),
	ECVF_Default);

TAutoConsoleVariable<int32> CVarOptionalImpactsPerViewer(
	TEXT("ProjectJ.Net.OptionalImpactsPerViewer"), 4,
	TEXT("Per server frame across all emitters. Skip optional impacts on busy links. 0 restores per-impact selection alone."));

const UObject* ResolveSocialObject(const AActor* Actor)
{
	if (!IsValid(Actor)) return nullptr;
	if (Actor->Implements<UProject_JSocialStateInterface>()) return Actor;
	if (const APawn* Pawn = Cast<APawn>(Actor))
	{
		if (const APlayerState* PS = Pawn->GetPlayerState(); PS && PS->Implements<UProject_JSocialStateInterface>())
		{
			return PS;
		}
	}
	if (const AController* PC = Cast<AController>(Actor))
	{
		if (const APlayerState* PS = PC->GetPlayerState<APlayerState>(); PS && PS->Implements<UProject_JSocialStateInterface>())
		{
			return PS;
		}
	}
	return nullptr;
}

bool IsBossEntity(const AActor* Actor)
{
	if (const AProject_JNPCCharacter* NPC = Cast<AProject_JNPCCharacter>(Actor))
	{
		if (NPC->BrainDefinition && NPC->BrainDefinition->bIsGiantBoss) return true;
		if (const auto* MultiPart = NPC->FindComponentByClass<UProject_JMultiPartHitComponent>();
			IsValid(MultiPart) && MultiPart->IsRegistered() && !MultiPart->IsBeingDestroyed())
		{
			return true;
		}
	}
	return false;
}

}

const FName UProject_JCrowdDensityNetObjectFilter::FilterName_CrowdDensity(TEXT("ProjectJCrowdDensity"));

// Use the same scoring and tie breaking for an array and a live spatial query.
// In the common case a candidate goes straight from the snapshot to the heap.
template <typename TEnumerate>
static FProject_JCrowdDensitySelectionCounts RankCrowdCandidates(
	const FVector& ViewerLocation,
	int32 CandidateBound,
	TEnumerate&& Enumerate,
	const TSet<uint32>& PreviouslyAllowed,
	int32 MaxNonExemptAllowed,
	float HysteresisBonus,
	TSet<uint32>& OutAllowed)
{
	OutAllowed.Reset();
	FProject_JCrowdDensitySelectionCounts Counts;

	struct FScoredCandidate
	{
		uint32 ObjectId = 0;
		double Score = 0.0;
		bool bDirectThreat = false;
	};
	TArray<FScoredCandidate, TInlineAllocator<128>> Ranked;
	Ranked.Reserve(FMath::Min(CandidateBound, FMath::Max(0, MaxNonExemptAllowed)));
	const auto IsWorse = [](const FScoredCandidate& A, const FScoredCandidate& B)
	{
		if (A.bDirectThreat != B.bDirectThreat) return B.bDirectThreat;
		return A.Score == B.Score ? A.ObjectId > B.ObjectId : A.Score < B.Score;
	};

	const double SafeBonus = FMath::IsFinite(HysteresisBonus) ? FMath::Max(1.0f, HysteresisBonus) : 1.0f;
	Enumerate([&](const FProject_JCrowdDensityCandidate& Cand)
	{
		if (Cand.bAlwaysExempt)
		{
			++Counts.Exempt;
			OutAllowed.Add(Cand.ObjectId);
			return;
		}
		const double DistSq = FVector::DistSquared(ViewerLocation, Cand.Location);
		if (!FMath::IsFinite(DistSq) || !FMath::IsFinite(Cand.MaxCullDistanceSq) ||
			(Cand.MaxCullDistanceSq > 0.0 && DistSq > Cand.MaxCullDistanceSq))
		{
			++Counts.OutsideDistance;
			return;
		}
		if (MaxNonExemptAllowed <= 0)
		{
			OutAllowed.Add(Cand.ObjectId);
			return;
		}
		const float Weight = FMath::IsFinite(Cand.CombatWeight) ? FMath::Max(0.05f, Cand.CombatWeight) : 1.f;
		double Score = static_cast<double>(Weight) / (DistSq + 10000.0);
		// Once K slots are full, avoid a history hash lookup even for dense
		// cells when the maximum possible retention bonus still cannot win.
		if (Ranked.Num() == MaxNonExemptAllowed &&
			IsWorse({Cand.ObjectId, Score * SafeBonus, Cand.bDirectThreat}, Ranked.HeapTop()))
		{
			++Counts.OverCap;
			return;
		}
		if (PreviouslyAllowed.Contains(Cand.ObjectId))
		{
			Score *= SafeBonus;
		}
		const FScoredCandidate Candidate{Cand.ObjectId, Score, Cand.bDirectThreat};
		if (Ranked.Num() < MaxNonExemptAllowed)
		{
			Ranked.HeapPush(Candidate, IsWorse);
		}
		else
		{
			++Counts.OverCap;
			if (IsWorse(Ranked.HeapTop(), Candidate))
			{
				Ranked.HeapPopDiscard(IsWorse, EAllowShrinking::No);
				Ranked.HeapPush(Candidate, IsWorse);
			}
		}
	});
	for (const FScoredCandidate& Item : Ranked) OutAllowed.Add(Item.ObjectId);
	return Counts;
}

void FProject_JCrowdDensityBudgetSolver::EvaluateForViewer(const FVector& ViewerLocation,
	TConstArrayView<FProject_JCrowdDensityCandidate> Candidates, const TSet<uint32>& PreviouslyAllowed,
	int32 MaxNonExemptAllowed, float HysteresisBonus, TSet<uint32>& OutAllowed, int32& OutCulledCount,
	FProject_JCrowdDensitySelectionCounts* OutCounts)
{
	const auto Counts = RankCrowdCandidates(ViewerLocation, Candidates.Num(), [Candidates](auto&& Score)
	{
		for (const auto& Candidate : Candidates) Score(Candidate);
	}, PreviouslyAllowed, MaxNonExemptAllowed, HysteresisBonus, OutAllowed);
	OutCulledCount = Counts.OutsideDistance + Counts.OverCap;
	if (OutCounts) *OutCounts = Counts;
}

bool UProject_JCrowdDensityNetObjectFilter::IsCrowdDensityFilterEnabled()
{
	return CVarEnableIrisCrowdDensityFilter.GetValueOnAnyThread() != 0;
}

int32 UProject_JCrowdDensityNetObjectFilter::GetConfiguredBaseCrowdCap()
{
	return FMath::Max(0, CVarMaxVisibleRemoteActors.GetValueOnAnyThread());
}

FProject_JCrowdDensityStats UProject_JCrowdDensityNetObjectFilter::GetLatestStats(const UWorld* World)
{
	check(IsInGameThread());
	const auto* Driver = World ? World->GetNetDriver() : nullptr;
	auto* System = Driver ? Driver->GetReplicationSystem() : nullptr;
	const auto* Filter = System ? Cast<UProject_JCrowdDensityNetObjectFilter>(System->GetFilter(FilterName_CrowdDensity)) : nullptr;
	return Filter ? Filter->LatestStats : FProject_JCrowdDensityStats{};
}

bool UProject_JCrowdDensityNetObjectFilter::AssignActorToCrowdFilter(AActor* TargetActor)
{
	check(IsInGameThread());
	if (!IsCrowdDensityFilterEnabled() || !IsValid(TargetActor) || TargetActor->IsActorBeingDestroyed()
		|| !TargetActor->HasAuthority() || TargetActor->bAlwaysRelevant || TargetActor->bOnlyRelevantToOwner)
	{
		return false;
	}

	UWorld* World = TargetActor->GetWorld();
	UNetDriver* NetDriver = World && !World->bIsTearingDown ? TargetActor->GetNetDriver() : nullptr;
	UReplicationSystem* RepSys = NetDriver ? NetDriver->GetReplicationSystem() : nullptr;
	if (!IsValid(RepSys) || !RepSys->IsServer())
	{
		return false;
	}
	UObjectReplicationBridge* RepBridge = Cast<UObjectReplicationBridge>(RepSys->GetReplicationBridge());
	if (!IsValid(RepBridge))
	{
		return false;
	}
	const UE::Net::FNetRefHandle Handle = RepBridge->GetReplicatedRefHandle(TargetActor);
	if (!Handle.IsCompleteHandle())
	{
		return false;
	}
	const UE::Net::FNetObjectFilterHandle FilterHandle = RepSys->GetFilterHandle(FilterName_CrowdDensity);
	if (FilterHandle == UE::Net::InvalidNetObjectFilterHandle)
	{
		return false;
	}
	if (!RepSys->SetFilter(Handle, FilterHandle))
	{
		return false;
	}
	if (auto* FilterObj = Cast<UProject_JCrowdDensityNetObjectFilter>(RepSys->GetFilter(FilterName_CrowdDensity)))
	{
		FilterObj->RegisterTrackedActor(Handle, TargetActor);
	}
	return true;
}

void UProject_JCrowdDensityNetObjectFilter::RegisterTrackedActor(UE::Net::FNetRefHandle Handle, AActor* Actor)
{
	if (!IsValid(Actor) || !Handle.IsCompleteHandle()) return;
	const UE::Net::FInternalNetRefIndex ObjectIndex = GetObjectIndex(Handle);
	if (ObjectIndex != UE::Net::InvalidInternalNetRefIndex)
	{
		TrackedActors.Add(ObjectIndex, Actor);
	}
}

void UProject_JCrowdDensityNetObjectFilter::OnInit(const FNetObjectFilterInitParams& Params)
{
	AddFilterTraits(ENetFilterTraits::Spatial);
	ReplicationSystem = Params.ReplicationSystem;
	Bridge = ReplicationSystem ? Cast<UObjectReplicationBridge>(ReplicationSystem->GetReplicationBridge()) : nullptr;
	FilterConfig = Cast<UProject_JCrowdDensityNetObjectFilterConfig>(Params.Config);
	PreviousAllowedByConnection.SetNum(static_cast<int32>(Params.MaxConnectionCount) + 1);
	ImpactBudgets.SetNum(PreviousAllowedByConnection.Num());
}

void UProject_JCrowdDensityNetObjectFilter::OnDeinit()
{
	TrackedActors.Reset();
	FrameActorIndices.Reset();
	FrameActors.Reset();
	BuildCandidateIndex(0);
	Viewers.Empty(); ViewerCells.Empty(); ImpactViewers.Empty();
	FeedbackFrame = MAX_uint64;
	SelectionReady.Empty();
	Visited.Empty();
	PreviousAllowedByConnection.Reset();
	ImpactBudgets.Reset();
	ScratchCandidates.Reset();
	ScratchAllowed.Reset();
	Bridge = nullptr;
	ReplicationSystem = nullptr;
	FilterConfig = nullptr;
}

void UProject_JCrowdDensityNetObjectFilter::OnMaxInternalNetRefIndexIncreased(UE::Net::FInternalNetRefIndex)
{
}

void UProject_JCrowdDensityNetObjectFilter::AddConnection(uint32 ConnectionId)
{
	FeedbackFrame = MAX_uint64;
	const int32 Idx = static_cast<int32>(ConnectionId);
	if (Idx >= PreviousAllowedByConnection.Num())
	{
		PreviousAllowedByConnection.SetNum(Idx + 1);
	}
	if (Idx >= ImpactBudgets.Num()) ImpactBudgets.SetNum(Idx + 1);
	ImpactBudgets[Idx] = {};
	PreviousAllowedByConnection[Idx].Reset();
	if (SelectionReady.IsValidIndex(Idx)) SelectionReady[Idx] = false;
}

void UProject_JCrowdDensityNetObjectFilter::RemoveConnection(uint32 ConnectionId)
{
	FeedbackFrame = MAX_uint64;
	const int32 Idx = static_cast<int32>(ConnectionId);
	if (ImpactBudgets.IsValidIndex(Idx)) ImpactBudgets[Idx] = {};
	if (PreviousAllowedByConnection.IsValidIndex(Idx))
	{
		PreviousAllowedByConnection[Idx].Reset();
		if (SelectionReady.IsValidIndex(Idx)) SelectionReady[Idx] = false;
	}
}

bool UProject_JCrowdDensityNetObjectFilter::AddObject(UE::Net::FInternalNetRefIndex ObjectIndex, FNetObjectFilterAddObjectParams&)
{
	TrackedActors.FindOrAdd(ObjectIndex);
	return true;
}

void UProject_JCrowdDensityNetObjectFilter::RemoveObject(UE::Net::FInternalNetRefIndex ObjectIndex, const FNetObjectFilteringInfo&)
{
	TrackedActors.Remove(ObjectIndex);
	FrameActorIndices.Remove(ObjectIndex);
	ImpactViewers.Remove(ObjectIndex);
	for (auto& PreviouslyAllowed : PreviousAllowedByConnection) PreviouslyAllowed.Remove(ObjectIndex);
}

void UProject_JCrowdDensityNetObjectFilter::PreFilter(FNetObjectPreFilteringParams&)
{
	FrameActors.Reset();
	FrameActorIndices.Reset();
	Viewers.Reset(); ViewerCells.Reset(); ImpactViewers.Reset();
	ViewerCellSize = 0;
	FeedbackFrame = MAX_uint64;
	PassVisitedPairs = 0;
	SelectionReady.Init(false, PreviousAllowedByConnection.Num());
	PassAllowedPairs = 0;
	PassCulledPairs = 0;
	PassExemptPairs = 0;
	PassOverCapPairs = 0;

	const float DefaultDist = FilterConfig ? FilterConfig->DefaultMaxDistanceCm : 12000.0f;
	const double DefaultDistSq = static_cast<double>(DefaultDist) * static_cast<double>(DefaultDist);
	int32 BaseCap = GetConfiguredBaseCrowdCap();
	if (BaseCap == 60 && FilterConfig && FilterConfig->DefaultMaxVisibleRemoteActors > 0)
	{
		BaseCap = FilterConfig->DefaultMaxVisibleRemoteActors;
	}

	ActiveEffectiveCap = IsCrowdDensityFilterEnabled() ? BaseCap : 0;
	const bool bNeedWeights = ActiveEffectiveCap > 0 || UE_LOG_ACTIVE(LogProjectJCrowdFilter, VeryVerbose);
	UWorld* SampleWorld = nullptr;

	for (auto It = TrackedActors.CreateIterator(); It; ++It)
	{
		AActor* Actor = It.Value().Get();
		if (!IsValid(Actor) || Actor->IsActorBeingDestroyed())
		{
			continue;
		}
		if (!SampleWorld) SampleWorld = Actor->GetWorld();
		FPreFilteredActor Entry;
		Entry.ObjectIndex = It.Key();
		Entry.Actor = Actor;
		Entry.Location = Actor->GetActorLocation();
		const double ActorCullSq = static_cast<double>(Actor->GetNetCullDistanceSquared());
		Entry.MaxCullDistSq = (ActorCullSq > 0.0) ? FMath::Min(ActorCullSq, DefaultDistSq) : DefaultDistSq;
		Entry.OwnerConnection = Actor->GetNetConnection();
		Entry.bAlwaysRelevant = Actor->bAlwaysRelevant;
		Entry.bOnlyRelevantToOwner = Actor->bOnlyRelevantToOwner;
		Entry.bIsBoss = IsBossEntity(Actor);
		if (bNeedWeights && !Entry.bIsBoss && !Entry.bAlwaysRelevant)
			Entry.CombatWeight = UProject_JNetObjectPrioritizer_Combat::ResolveCrowdWeight(Actor);
		// Take one authoritative snapshot per object. The selection loop never
		// traverses components or threat tables for each viewer.
		if (!Entry.bIsBoss && !Entry.bAlwaysRelevant)
		{
			if (const auto* NPC = Cast<AProject_JNPCCharacter>(Actor))
			{
				const auto* Action = NPC->FindComponentByClass<UProject_JNPCActionComponent>();
				const auto* Threat = NPC->GetThreatComponent();
				if (IsValid(Action) && Action->IsRegistered() && !Action->IsBeingDestroyed() &&
					Action->GetOwnershipToken() && (!IsValid(Threat) || !Threat->bIsEvading) &&
					(Action->GetActionState() == EProjectJNPCActionState::InRange ||
					 Action->GetActionState() == EProjectJNPCActionState::Attacking))
				{
					Entry.AttackTarget = Action->GetIntentTarget();
				}
			}
		}
		if (const UObject* Social = ResolveSocialObject(Actor))
		{
			Entry.PartyId = IProject_JSocialStateInterface::Execute_GetPartyId(Social);
			Entry.GuildId = IProject_JSocialStateInterface::Execute_GetGuildId(Social);
		}
		FrameActorIndices.Add(It.Key(), FrameActors.Add(MoveTemp(Entry)));
	}

	BuildCandidateIndex(DefaultDist);
	if (SampleWorld)
	{
		if (UGameInstance* GI = SampleWorld->GetGameInstance())
		{
			if (const auto* Gov = GI->GetSubsystem<UProject_JServerLoadGovernorSubsystem>())
			{
				ActiveEffectiveCap = Gov->GetEffectiveCrowdCap(ActiveEffectiveCap);
			}
		}
	}
}

const AActor* UProject_JCrowdDensityNetObjectFilter::GetActiveParticipant(uint32 Index, const APawn* Viewer, bool& bTargetingViewer) const
{
	bTargetingViewer = false;
	if (FeedbackFrame != GFrameCounter) return nullptr;
	const int32* Slot = FrameActorIndices.Find(Index);
	if (!Slot) return nullptr;
	const auto& Entry = FrameActors[*Slot];
	bTargetingViewer = Viewer && Entry.AttackTarget.Get() == Viewer;
	return Entry.Actor.Get();
}

bool UProject_JCrowdDensityNetObjectFilter::TracksActor(uint32 Index, const AActor* Actor) const
{
	const auto* Tracked = TrackedActors.Find(Index);
	return Tracked && Tracked->Get() == Actor && IsObjectFiltered(Index);
}

namespace
{
bool TryCrowdCell(const FVector& Location, double CellSize, FIntPoint& Cell)
{
	if (CellSize <= 0 || Location.ContainsNaN()) return false;
	const double X = Location.X / CellSize;
	const double Y = Location.Y / CellSize;
	if (!(FMath::Abs(X) < 1.e9 && FMath::Abs(Y) < 1.e9)) return false;
	Cell = FIntPoint(FMath::FloorToInt(X), FMath::FloorToInt(Y));
	return true;
}
}

void UProject_JCrowdDensityNetObjectFilter::BuildCandidateIndex(double MaxDistance)
{
	Cells.Reset(); Parties.Reset(); Guilds.Reset(); Owners.Reset(); ActorIndices.Reset(); GlobalExemptions.Reset();
	CellSize = 0;
	// Small lists are cheaper to scan. Twice the maximum radius leaves rounding
	// margin at cell edges; the solver still tests each candidate's exact 3D radius.
	if (FrameActors.Num() < 64 || !FMath::IsFinite(MaxDistance) || MaxDistance <= 0) return;
	const double Width = 2.0 * MaxDistance;
	for (int32 Index = 0; Index < FrameActors.Num(); ++Index)
	{
		auto& Entry = FrameActors[Index];
		FIntPoint& Cell = Entry.Cell;
		if (!TryCrowdCell(Entry.Location, Width, Cell) || Entry.bOnlyRelevantToOwner ||
			!(Entry.MaxCullDistSq > 0 && Entry.MaxCullDistSq <= MaxDistance * MaxDistance)) return;
		if (!Index) CellMin = CellMax = Cell;
		else
		{
			CellMin.X = FMath::Min(CellMin.X, Cell.X); CellMin.Y = FMath::Min(CellMin.Y, Cell.Y);
			CellMax.X = FMath::Max(CellMax.X, Cell.X); CellMax.Y = FMath::Max(CellMax.Y, Cell.Y);
		}
	}
	CellSize = Width;
}

void UProject_JCrowdDensityNetObjectFilter::PopulateCandidateBuckets()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Crowd_PopulateBuckets);
	for (int32 Index = 0; Index < FrameActors.Num(); ++Index)
	{
		const auto& Entry = FrameActors[Index];
		Cells.Add(Entry.Cell, Index);
		if (Entry.bIsBoss || Entry.bAlwaysRelevant) GlobalExemptions.Add(Index);
		if (!Entry.PartyId.IsNone()) Parties.Add(Entry.PartyId, Index);
		if (!Entry.GuildId.IsNone()) Guilds.Add(Entry.GuildId, Index);
		if (Entry.OwnerConnection.IsValid()) Owners.Add(Entry.OwnerConnection, Index);
		ActorIndices.Add(Entry.Actor, Index);
	}
}

const TSet<uint32>* UProject_JCrowdDensityNetObjectFilter::GetPassSelection(const FNetObjectFilteringParams& Params)
{
	const int32 ConnIdx = static_cast<int32>(Params.ConnectionId);
	if (!SelectionReady.IsValidIndex(ConnIdx)) return nullptr;
	auto& Selection = PreviousAllowedByConnection[ConnIdx];
	if (SelectionReady[ConnIdx]) return &Selection;
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Crowd_SelectConnection);

	// Resolve viewer connection identity for Owner/Party/Guild exemptions.
	UNetConnection* Connection = ReplicationSystem
		? Cast<UNetConnection>(ReplicationSystem->GetConnectionUserData(Params.ConnectionId)) : nullptr;
	const APlayerController* ViewerPC = Connection ? Connection->PlayerController.Get() : nullptr;
	APawn* ViewerPawn = ViewerPC ? ViewerPC->GetPawn() : nullptr;
	FName ViewerPartyId = NAME_None;
	FName ViewerGuildId = NAME_None;
	if (const UObject* ViewerSocial = ResolveSocialObject(ViewerPC ? static_cast<const AActor*>(ViewerPC) : static_cast<const AActor*>(ViewerPawn)))
	{
		ViewerPartyId = IProject_JSocialStateInterface::Execute_GetPartyId(ViewerSocial);
		ViewerGuildId = IProject_JSocialStateInterface::Execute_GetGuildId(ViewerSocial);
	}

	FVector ViewerLocation = FVector::ZeroVector;
	if (!Params.View.Views.IsEmpty())
	{
		ViewerLocation = Params.View.Views[0].Pos;
		if (Connection && !ViewerLocation.ContainsNaN())
			Viewers.Add(FViewer{Connection, ViewerLocation, Params.ConnectionId});
	}
	else if (IsValid(ViewerPawn))
	{
		ViewerLocation = ViewerPawn->GetActorLocation();
	}

	const float Hysteresis = FilterConfig ? FilterConfig->HysteresisRetentionBonus : 1.35f;
	FProject_JCrowdDensitySelectionCounts Counts;
	const bool bTrace = UE_LOG_ACTIVE(LogProjectJCrowdFilter, VeryVerbose);
	const int32 NumVisited = SelectCandidates(ViewerLocation, ViewerPawn, Connection, ViewerPartyId, ViewerGuildId,
		Selection, Hysteresis, Counts, bTrace);
	// Selection is not a delivery acknowledgement. Inspect per-view churn only
	// when explicitly tracing the cohort, without allocating per-pair histories.
	if (bTrace)
	{
		int32 Retained = 0, Boosted = 0;
		for (const auto& Candidate : ScratchCandidates)
		{
			if (!ScratchAllowed.Contains(Candidate.ObjectId)) continue;
			Retained += int32(Selection.Contains(Candidate.ObjectId));
			Boosted += int32(!Candidate.bAlwaysExempt && Candidate.CombatWeight > 1.0f);
		}
		UE_LOG(LogProjectJCrowdFilter, VeryVerbose,
			TEXT("CrowdSelection frame=%llu connection=%u cap=%d visited=%d exempt=%d boosted=%d over_cap=%d allowed=%d entered=%d left=%d"),
			uint64(GFrameCounter), Params.ConnectionId, ActiveEffectiveCap, ScratchCandidates.Num(), Counts.Exempt, Boosted,
			Counts.OverCap, ScratchAllowed.Num(), ScratchAllowed.Num() - Retained, Selection.Num() - Retained);
	}
	Swap(Selection, ScratchAllowed);
	SelectionReady[ConnIdx] = true;
	PassAllowedPairs += Selection.Num();
	PassVisitedPairs += NumVisited;
	PassCulledPairs += Counts.OutsideDistance + Counts.OverCap + (CellSize > 0 ? FrameActors.Num() - NumVisited : 0);
	PassExemptPairs += Counts.Exempt;
	PassOverCapPairs += Counts.OverCap;
	return &Selection;
}

template <typename TConsumer>
void UProject_JCrowdDensityNetObjectFilter::VisitCandidates(const FVector& Location, APawn* ViewerPawn,
	UNetConnection* Connection, FName ViewerPartyId, FName ViewerGuildId, TConsumer&& Consume)
{
	const auto Append = [&](const FPreFilteredActor& Entry)
	{
		const AActor* Actor = Entry.Actor.Get();
		if (!IsValid(Actor)) return;

		FProject_JCrowdDensityCandidate Cand;
		Cand.ObjectId = Entry.ObjectIndex;
		Cand.Location = Entry.Location;
		Cand.MaxCullDistanceSq = Entry.MaxCullDistSq;
		Cand.CombatWeight = Entry.CombatWeight;

		const bool bOwner = (Actor == ViewerPawn) || (Connection && Entry.OwnerConnection.Get() == Connection);
		if (Entry.bOnlyRelevantToOwner && !bOwner) return;
		const bool bSameParty = !ViewerPartyId.IsNone() && ViewerPartyId == Entry.PartyId;
		const bool bSameGuild = !ViewerGuildId.IsNone() && ViewerGuildId == Entry.GuildId;
		Cand.bDirectThreat = ViewerPawn && Entry.AttackTarget.Get() == ViewerPawn;
		Cand.bAlwaysExempt = bOwner || Entry.bIsBoss || bSameParty || bSameGuild || Entry.bAlwaysRelevant;
		Consume(Cand);
	};
	FIntPoint Cell;
	// All actors are inside the 3x3 broad phase at a packed encounter. A
	// contiguous pass avoids nine hash queries and deduplicating every actor.
	if (!TryCrowdCell(Location, CellSize, Cell) ||
		(CellMin.X >= Cell.X - 1 && CellMax.X <= Cell.X + 1 && CellMin.Y >= Cell.Y - 1 && CellMax.Y <= Cell.Y + 1))
	{
		for (const auto& Entry : FrameActors) Append(Entry);
		return;
	}
	// A single-cell encounter normally never needs the five hash tables.
	// A detached camera or late remote viewer can still trigger them once.
	if (Cells.IsEmpty()) PopulateCandidateBuckets();
	Visited.Init(false, FrameActors.Num());
	const auto Visit = [&](int32 Index)
	{
		if (Visited[Index]) return;
		Visited[Index] = true;
		Append(FrameActors[Index]);
	};
	const auto VisitBucket = [&](const auto& Buckets, const auto& Key)
	{
		for (auto It = Buckets.CreateConstKeyIterator(Key); It; ++It) Visit(It.Value());
	};
	for (int32 X = -1; X <= 1; ++X)
		for (int32 Y = -1; Y <= 1; ++Y)
			VisitBucket(Cells, Cell + FIntPoint(X, Y));
	for (int32 Index : GlobalExemptions) Visit(Index);
	if (ViewerPawn) if (const int32* Index = ActorIndices.Find(ViewerPawn)) Visit(*Index);
	if (Connection) VisitBucket(Owners, TWeakObjectPtr<UNetConnection>(Connection));
	if (!ViewerPartyId.IsNone()) VisitBucket(Parties, ViewerPartyId);
	if (!ViewerGuildId.IsNone()) VisitBucket(Guilds, ViewerGuildId);
}

int32 UProject_JCrowdDensityNetObjectFilter::SelectCandidates(const FVector& Location, APawn* ViewerPawn,
	UNetConnection* Connection, FName ViewerPartyId, FName ViewerGuildId, const TSet<uint32>& Previous,
	float Hysteresis, FProject_JCrowdDensitySelectionCounts& Counts, bool bTrace)
{
	ScratchCandidates.Reset();
	int32 NumVisited = 0;
	Counts = RankCrowdCandidates(Location, FrameActors.Num(), [&](auto&& Score)
	{
		VisitCandidates(Location, ViewerPawn, Connection, ViewerPartyId, ViewerGuildId, [&](const auto& Candidate)
		{
			++NumVisited;
			if (bTrace) ScratchCandidates.Add(Candidate);
			Score(Candidate);
		});
	}, Previous, ActiveEffectiveCap, Hysteresis, ScratchAllowed);
	return NumVisited;
}

#if WITH_DEV_AUTOMATION_TESTS
void UProject_JCrowdDensityNetObjectFilter::GatherCandidates(const FVector& Location, APawn* ViewerPawn,
	UNetConnection* Connection, FName ViewerPartyId, FName ViewerGuildId)
{
	ScratchCandidates.Reset();
	VisitCandidates(Location, ViewerPawn, Connection, ViewerPartyId, ViewerGuildId,
		[this](const auto& Candidate) { ScratchCandidates.Add(Candidate); });
}
#endif

void UProject_JCrowdDensityNetObjectFilter::Filter(FNetObjectFilteringParams& Params)
{
	Params.OutAllowedObjects.ClearAllBits();
	if (const auto* Selection = GetPassSelection(Params))
		for (uint32 Index : *Selection) Params.OutAllowedObjects.SetBit(Index);
}

void UProject_JCrowdDensityNetObjectFilter::PostFilter(FNetObjectPostFilteringParams&)
{
	SelectionReady.Reset();
	FeedbackFrame = GFrameCounter;
	LatestStats.TrackedObjects = FrameActors.Num();
	LatestStats.EffectiveCap = ActiveEffectiveCap;
	LatestStats.LastPassAllowedPairs = PassAllowedPairs;
	LatestStats.LastPassCulledPairs = PassCulledPairs;
	LatestStats.LastPassExemptPairs = PassExemptPairs;
	LatestStats.LastPassOverCapPairs = PassOverCapPairs;
	LatestStats.LastPassVisitedPairs = PassVisitedPairs;
}

void UProject_JCrowdDensityNetObjectFilter::RankImpactViewers(uint32 ObjectIndex, FVector Origin, double Radius,
	FImpactRanking& Ranking)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Crowd_BuildImpactAudience);
	Ranking.Origin = Origin;
	Ranking.Pending.Reset();
	Ranking.Prefix.Reset();
	// No reverse index upkeep when there are no impacts. Build only on first
	// demand, and share this emitter's distance order across a multi-target hit.
	if (ViewerCellSize != Radius * 2)
	{
		ViewerCells.Reset();
		ViewerCellSize = Radius * 2;
		for (int32 Index = 0; Index < Viewers.Num(); ++Index)
		{
			FIntPoint Cell;
			if (TryCrowdCell(Viewers[Index].Position, ViewerCellSize, Cell)) ViewerCells.Add(Cell, Index);
		}
	}
	FIntPoint Cell;
	if (!TryCrowdCell(Origin, ViewerCellSize, Cell)) return;
	for (int32 X = -1; X <= 1; ++X)
		for (int32 Y = -1; Y <= 1; ++Y)
			for (auto It = ViewerCells.CreateConstKeyIterator(Cell + FIntPoint(X, Y)); It; ++It)
			{
				const auto& Viewer = Viewers[It.Value()];
				const double DistanceSquared = FVector::DistSquared(Viewer.Position, Origin);
				if (DistanceSquared <= Radius * Radius && PreviousAllowedByConnection[Viewer.Id].Contains(ObjectIndex))
					Ranking.Pending.Add({DistanceSquared, Viewer.Id, It.Value()});
			}
	// Build in linear time. Extract only enough nearest candidates to satisfy
	// this hit after exclusions, retaining the prefix for the next target.
	Ranking.Pending.Heapify();
	++LatestStats.ImpactRankBuilds;
	LatestStats.ImpactRankCandidates += Ranking.Num();
}

bool UProject_JCrowdDensityNetObjectFilter::AppendNearbyImpactRecipients(AActor* Source, int32 Limit, FProjectJImpactRecipients& Recipients)
{
	check(IsInGameThread());
	if (Limit <= 0 || !IsValid(Source) || !Bridge || !ReplicationSystem || !FilterConfig || Viewers.IsEmpty() ||
		FeedbackFrame == MAX_uint64 || GFrameCounter - FeedbackFrame > 1 || IsBossEntity(Source) ||
		Source->bAlwaysRelevant || Source->bOnlyRelevantToOwner) return false;
	const auto Handle = Bridge->GetReplicatedRefHandle(Source);
	if (!Handle.IsCompleteHandle()) return false;
	const uint32 Index = GetObjectIndex(Handle);
	if (!TracksActor(Index, Source)) return false;
	const double Radius = FilterConfig->DefaultMaxDistanceCm;
	if (!(Radius > 0) || !FMath::IsFinite(Radius)) return false;
	const FVector Origin = Source->GetActorLocation();
	if (Origin.ContainsNaN()) return false;
	if (ViewerCellSize != Radius * 2) ImpactViewers.Reset();
	auto* Ranking = ImpactViewers.Find(Index);
	if (!Ranking || Ranking->Origin != Origin)
	{
		if (!Ranking) Ranking = &ImpactViewers.Add(Index);
		RankImpactViewers(Index, Origin, Radius, *Ranking);
	}
	if (!Ranking->Num()) return false;
	const int32 ProtectedCount = Recipients.Num();
	const int32 PerViewer = CVarOptionalImpactsPerViewer.GetValueOnGameThread();
	const int64 SkippedBefore = LatestStats.ImpactOptionalSkipped;
	AppendImpactViewers(*Ranking, Limit, Recipients, [this, PerViewer](const FViewer& Viewer)
	{
		const auto* Connection = Viewer.Connection.Get();
		if (!Connection || Connection->GetConnectionState() != USOCK_Open ||
			ReplicationSystem->GetConnectionUserData(Viewer.Id) != Connection) return EImpactDecision::Stale;
		if (PerViewer <= 0) return EImpactDecision::Admit;
		return ImpactBudgets[Viewer.Id].TryReserve(GFrameCounter, PerViewer, Connection->IsNetReady(),
			Connection->OutBytesPerSecond, Connection->CurrentNetSpeed) ? EImpactDecision::Admit : EImpactDecision::Skip;
	});
	// A valid, exhausted optional-only audience must not turn back into a multicast.
	if (Recipients.IsEmpty() && SkippedBefore == LatestStats.ImpactOptionalSkipped) return false;
	++LatestStats.ImpactSelections;
	LatestStats.ImpactRecipients += Recipients.Num();
	LatestStats.ImpactProtectedRecipients += ProtectedCount;
	UE_LOG(LogProjectJCrowdFilter, VeryVerbose,
		TEXT("ImpactSelection frame=%llu source=%u eligible=%d extracted=%d protected=%d optional=%d limit=%d"),
		uint64(GFrameCounter), Index, Ranking->Num(), Ranking->Prefix.Num(), ProtectedCount, Recipients.Num() - ProtectedCount, Limit);
	return true;
}

void UProject_JCrowdDensityNetObjectFilter::AppendImpactViewers(FImpactRanking& Ranking, int32 Limit,
	FProjectJImpactRecipients& Recipients, TFunctionRef<EImpactDecision(const FViewer&)> Select)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Crowd_SelectImpactRecipients);
	const int32 Protected = Recipients.Num();
	int32 Considered = 0;
	for (int32 Rank = 0; Rank < Ranking.Num() && Considered < Limit; ++Rank)
	{
		if (Rank == Ranking.Prefix.Num())
		{
			FImpactRanking::FCandidate Next;
			Ranking.Pending.HeapPop(Next, EAllowShrinking::No);
			Ranking.Prefix.Add(Next.ViewerIndex);
			++LatestStats.ImpactRankExtractions;
		}
		const auto& Viewer = Viewers[Ranking.Prefix[Rank]];
		if (MakeArrayView(Recipients.GetData(), Protected).Contains(Viewer.Id)) continue;
		const EImpactDecision Decision = Select(Viewer);
		if (Decision == EImpactDecision::Stale) continue;
		// Do not transfer a congested viewer's allocation to the next distant observer.
		++Considered;
		if (Decision == EImpactDecision::Admit) Recipients.Add(Viewer.Id);
		else ++LatestStats.ImpactOptionalSkipped;
	}
}
