#include "Game/Project_JGameMode.h"

#include "Backend/Project_JOnlineWorldSubsystem.h"
#include "Components/Project_JCombatStateComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/Project_JPlayerController.h"
#include "Game/Project_JPlayerState.h"
#include "Mount/Project_JMountComponent.h"
#include "Movement/Project_JMoverComponent.h"
#include "Network/Project_JRegionBoundarySubsystem.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Project_JPlayerCharacter.h"
#include "Project_JNPCCharacter.h"
#include "World/Project_JWorldEncounter.h"

namespace ProjectJ::RegionTravel
{
static TSharedRef<FJsonObject> MakeRequest(UWorld& World, FGuid Worker, int32 Channel, FGuid Character,
	int64 Epoch, const TCHAR* Action, const FTransform& Transform)
{
	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("zone"), World.GetMapName());
	Request->SetStringField(TEXT("worker"), UProject_JOnlineWorldSubsystem::GuidText(Worker));
	Request->SetNumberField(TEXT("channel"), Channel);
	Request->SetStringField(TEXT("character_id"), UProject_JOnlineWorldSubsystem::GuidText(Character));
	Request->SetStringField(TEXT("session_epoch"), LexToString(Epoch));
	Request->SetStringField(TEXT("action"), Action);
	const FVector Location = Transform.GetLocation();
	auto Position = MakeShared<FJsonObject>();
	Position->SetNumberField(TEXT("x"), Location.X);
	Position->SetNumberField(TEXT("y"), Location.Y);
	Position->SetNumberField(TEXT("z"), Location.Z);
	Position->SetNumberField(TEXT("yaw"), FRotator::NormalizeAxis(Transform.Rotator().Yaw));
	Request->SetObjectField(TEXT("position"), Position);
	return Request;
}

static bool CanCross(AProject_JGameMode& Mode, APawn* Pawn, FGuid Character)
{
	auto* Player = Cast<AProject_JPlayerCharacter>(Pawn);
	if (!IsValid(Player) || Player->IsActorBeingDestroyed() || Player->IsDead_Implementation()
		|| Mode.IsServerDraining() || Mode.IsRegionCutPending() || !Mode.HasOnlineChannelLease()
		|| Mode.HasOnlineSnapshotEdit(Character)) return false;
	if (auto* Mount = Player->GetMountComponent(); Mount && Mount->IsMounted()) return false;
	if (const auto* Combat = Player->FindComponentByClass<UProject_JCombatStateComponent>();
		Combat && (Combat->IsCombatModeActive() || Combat->IsAttacking() || Combat->IsDodging() || Combat->IsHitReacting())) return false;
	auto* GI = Mode.GetGameInstance();
	const auto* Dungeon = GI ? GI->GetSubsystem<UProject_JDungeonInstanceSubsystem>() : nullptr;
	const auto* Online = GI ? GI->GetSubsystem<UProject_JOnlineWorldSubsystem>() : nullptr;
	return Dungeon && !Dungeon->HasActiveDungeonInstance(Character) && Online && !Online->HasOutstandingQuestProgress(Character);
}
}

void AProject_JGameMode::ObserveFrozenRegion(double SampledAt, int64 Layout)
{
	// A neighbor exchange never grants ownership. A fresh FROZEN hint only
	// wakes the ordinary heartbeat, with a ceiling during receiver preparation.
	const double Now = FPlatformTime::Seconds();
	if (!bOnlineRegionWorker || !OnlineRegion.IsSet() || Layout < 0 || Layout != RegionGeneration ||
		IsRegionCutPending() || IsServerDraining() || !HasOnlineChannelLease() ||
		!FMath::IsFinite(SampledAt) || SampledAt < LastHeartbeatDispatch ||
		SampledAt > Now || Now - SampledAt > .8) return;
	NextOnlineHeartbeat = FMath::Min(NextOnlineHeartbeat, FMath::Max(Now, LastHeartbeatDispatch + .25));
}

bool AProject_JGameMode::FOnlineRegion::Contains(const FVector& Location) const
{
	return !Location.ContainsNaN() && Location.X >= Min.X && Location.X < Max.X
		&& Location.Y >= Min.Y && Location.Y < Max.Y;
}

bool AProject_JGameMode::OwnsEncounterLocation(const FVector& Location) const
{
	return !bOnlineRegionWorker || (OnlineRegion.IsSet() && HasOnlineChannelLease() && OnlineRegion->Contains(Location));
}

bool AProject_JGameMode::CanReleaseRegionRecoveries(const TSet<FGuid>& Candidates) const
{
	if (Candidates.IsEmpty()) return true;
	if (!OnlineLoginPending.IsEmpty()) return false;
	for (const auto& Flight : RegionFlights)
		if (Candidates.Contains(Flight.Value.Character)) return false;
	for (const auto& Id : Candidates)
		if (RegionWrites.Contains(Id) || HasOnlineSnapshotEdit(Id)) return false;
	for (const auto& Pair : RegionPlayers)
		if (Candidates.Contains(Pair.Value.Character)) return false;
	for (const auto& Pair : OnlineEpochs)
		if (const auto* State = Pair.Key.Get(); State && Candidates.Contains(State->GetCharacterId().Value)) return false;
	return true;
}

bool AProject_JGameMode::CanHoldRegionCut(const FOnlineRegion& Current, const FOnlineRegion& Proposed,
	const TSet<const APawn*>* Releasing) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Region_CheckStrip);
	// Only armed heartbeat samples and the prepare/ACK path inspect the strip.
	// Active sessions and existing encounters keep their current owner.
	if (!GetWorld() || GetWorld()->bIsTearingDown || !OnlineLoginPending.IsEmpty()) return false;
	const auto Retained = [&](const FVector& P) { return Current.Contains(P) && Proposed.Contains(P); };
	for (const auto& Pair : RegionPlayers)
	{
		const auto* PC = Pair.Key.Get();
		const APawn* Pawn = PC ? PC->GetPawn().Get() : nullptr;
		const auto& Session = Pair.Value;
		if (Releasing && Releasing->Contains(Pawn)) continue;
		if (!IsValid(Pawn) || Session.Pending.IsValid() || !Retained(Pawn->GetActorLocation())
			|| !Retained(Session.LastInside.GetLocation()) || !Retained(Session.Checkpoint.GetLocation())
			|| !Retained(Session.Confirmed.GetLocation())) return false;
	}
	for (const auto& Pair : RegionWrites)
		if (!Retained(Pair.Value.Position.GetLocation())) return false;
	for (const auto& Flight : RegionFlights)
		if (!Retained(Flight.Value.Location)) return false;
	const auto ChangesOwner = [&](const FVector& P) { return Current.Contains(P) != Proposed.Contains(P); };
	// An expanding worker may already simulate a pursuer in the strip.
	// Require the exact active pawn and a retained, local encounter below.
	TSet<const APawn*, DefaultKeyFuncs<const APawn*>, TInlineSetAllocator<8>> Pursuers;
	for (TActorIterator<APawn> It(GetWorld()); It; ++It)
	{
		if (!ChangesOwner(It->GetActorLocation()) || (Releasing && Releasing->Contains(*It))) continue;
		if (Proposed.Contains(It->GetActorLocation()) && It->IsA<AProject_JNPCCharacter>() &&
			It->HasAuthority() && !It->IsActorBeingDestroyed())
		{
			Pursuers.Add(*It);
			continue;
		}
		// Only a retired, unpossessed network reference may outlive the release.
		if (It->GetController() || It->GetActorEnableCollision() ||
			!CutDepartures.ContainsByPredicate([&](const FCutDeparture& D) { return D.Pawn.Get() == *It; })) return false;
	}
	for (TActorIterator<AProject_JWorldEncounter> It(GetWorld()); It; ++It)
	{
		if (Retained(It->GetActorLocation()) && !It->bManagedDungeonSpawn && !It->IsActorBeingDestroyed())
		{
			if (!Pursuers.IsEmpty()) Pursuers.Remove(It->GetActiveNPC());
			continue;
		}
		if (ChangesOwner(It->GetActorLocation()) && !It->CanRelinquishRegionOrigin()) return false;
	}
	return Pursuers.IsEmpty();
}

bool AProject_JGameMode::BuildCutDeparturePlan(const FOnlineRegion& Current, const FOnlineRegion& Proposed,
	const TSet<FGuid>& Candidates, int32 Limit, TArray<FCutDeparture>& Plan)
{
	if (!CutDepartures.IsEmpty() || Limit < 1 || Limit > 16 || IsRegionCutPending()) return false;
	Plan.Reset();
	TSet<const APawn*> Releasing;
	TSet<FGuid> Offline = Candidates;
	for (const auto& Pair : RegionPlayers)
	{
		const auto& Session = Pair.Value;
		if (!Candidates.Contains(Session.Character)) continue;
		auto* PC = Cast<AProject_JPlayerController>(Pair.Key.Get());
		auto* State = PC ? PC->GetPlayerState<AProject_JPlayerState>() : nullptr;
		APawn* Pawn = PC ? PC->GetPawn().Get() : nullptr;
		if (!IsValid(State) || !IsValid(Pawn) || Pawn->GetController() != PC || Plan.Num() >= Limit
			|| Session.Pending.IsValid() || Session.bConfirmationUnknown || RegionWrites.Contains(Session.Character)
			|| GetOnlineEpoch(State) != Session.Epoch || State->GetCharacterId().Value != Session.Character
			|| !IsTrustedSessionCurrent(State, State->CaptureServerSession())
			|| !ProjectJ::RegionTravel::CanCross(*this, Pawn, Session.Character)
			|| Pawn->GetActorTransform().ContainsNaN() || !Current.Contains(Pawn->GetActorLocation())
			|| Proposed.Contains(Pawn->GetActorLocation()) || Proposed.Contains(Session.Confirmed.GetLocation())
			|| !Offline.Remove(Session.Character)) return false;
		Plan.Add(FCutDeparture{Pair.Key, State, Pawn, Session.Character, Session.Epoch, Pawn->GetActorTransform()});
		Releasing.Add(Pawn);
	}
	if (!CanReleaseRegionRecoveries(Offline) || !CanHoldRegionCut(Current, Proposed, &Releasing)) return false;
	return true;
}

// Probes must apply the real eligibility tests without retiring a controller,
// changing a checkpoint or blocking ordinary travel. The DB builds its own
// generation-fenced recovery set only after three independent hot windows.
bool AProject_JGameMode::CanOfferRegionStrip(const FOnlineRegion& Current, const FOnlineRegion& Proposed)
{
	if (RegionProbeLimit == 0) return CanHoldRegionCut(Current, Proposed);
	TSet<FGuid> Candidates;
	for (const auto& Pair : RegionPlayers)
	{
		if (Proposed.Contains(Pair.Value.Confirmed.GetLocation())) continue;
		if (Candidates.Num() >= RegionProbeLimit || !Pair.Value.Character.IsValid()) return false;
		Candidates.Add(Pair.Value.Character);
	}
	TArray<FCutDeparture> Preview;
	return BuildCutDeparturePlan(Current, Proposed, Candidates, RegionProbeLimit, Preview);
}

bool AProject_JGameMode::PrepareCutDepartures(const FOnlineRegion& Current, const FOnlineRegion& Proposed,
	const TSet<FGuid>& Candidates, int32 Limit)
{
	TArray<FCutDeparture> Plan;
	if (!BuildCutDeparturePlan(Current, Proposed, Candidates, Limit, Plan)) return false;
	const auto AbortPartial = [this]() -> bool
	{
		if (!CutDepartures.IsEmpty()) { CompleteCutDepartures(nullptr); }
		return false;
	};
	for (const FCutDeparture& Item : Plan)
	{
		auto* PC = Item.Controller.Get();
		auto* State = Item.State.Get();
		auto* Pawn = Item.Pawn.Get();
		if (!PC || !State || !Pawn || PC->GetPawn() != Pawn || PC->GetPlayerState<AProject_JPlayerState>() != State
			|| GetOnlineEpoch(State) != Item.Epoch || !ProjectJ::RegionTravel::CanCross(*this, Pawn, Item.Character)
			|| !Pawn->GetActorTransform().Equals(Item.Position) || !RegionPlayers.Contains(PC)) return AbortPartial();
		const auto Lease = State->CaptureServerSession();
		if (!IsTrustedSessionCurrent(State, Lease)) return AbortPartial();
		RegionPlayers.Remove(PC); // RetireSession must not queue a logout checkpoint.
		CutDepartures.Add(Item);
		if (!RevokeTrustedSession(State, Lease) || !Item.Controller.IsValid() || !Item.State.IsValid()
			|| PC->GetPawn() || State->CanAcceptSessionCommand()) return AbortPartial();
		if (Item.Pawn.IsValid() && !Pawn->GetController())
		{
			ReleaseDepartingPawn(PC);
			DepartingRegionPawns.Add(PC, FDepartingRegionPawn{Item.Pawn, FPlatformTime::Seconds() + 30.});
			Pawn->SetActorHiddenInGame(true);
			if (Item.Pawn.IsValid()) Pawn->SetActorEnableCollision(false);
		}
	}
	return true;
}

void AProject_JGameMode::WriteCutDepartures(FJsonObject& Body) const
{
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const auto& Item : CutDepartures)
	{
		const auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("id"), UProject_JOnlineWorldSubsystem::GuidText(Item.Character));
		Row->SetStringField(TEXT("epoch"), LexToString(Item.Epoch));
		const auto Request = ProjectJ::RegionTravel::MakeRequest(*GetWorld(), OnlineIncarnation, OnlineChannelId,
			Item.Character, Item.Epoch, TEXT("prepare"), Item.Position);
		Row->SetObjectField(TEXT("position"), Request->GetObjectField(TEXT("position")));
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Body.SetArrayField(TEXT("departures"), Rows);
}

void AProject_JGameMode::CompleteCutDepartures(const FJsonObject* Reply)
{
	TArray<FCutDeparture> Finished = MoveTemp(CutDepartures);
	const TArray<TSharedPtr<FJsonValue>>* Tickets = nullptr;
	FString CutId;
	FGuid Id;
	if (Reply && Reply->TryGetStringField(TEXT("travel_cut"), CutId) && FGuid::Parse(CutId, Id) && Id == PendingRegionCut)
		Reply->TryGetArrayField(TEXT("arrivals"), Tickets);
	for (const auto& Item : Finished)
	{
		auto* PC = Cast<AProject_JPlayerController>(Item.Controller.Get());
		if (!PC || PC->GetPawn() || !Item.State.IsValid() || PC->GetPlayerState<AProject_JPlayerState>() != Item.State.Get()
			|| Item.State->CanAcceptSessionCommand()) continue;
		bool bSent = false;
		if (Tickets && Tickets->Num() <= 16)
		{
			for (const auto& Value : *Tickets)
			{
				const TSharedPtr<FJsonObject>* Row = nullptr;
				FString ActorText, EpochText, TokenText, Endpoint;
				FGuid Character, Token;
				if (!Value || !Value->TryGetObject(Row) || !Row || !Row->IsValid()
					|| !(*Row)->TryGetStringField(TEXT("id"), ActorText) || !FGuid::Parse(ActorText, Character) || Character != Item.Character
					|| !(*Row)->TryGetStringField(TEXT("epoch"), EpochText) || EpochText != LexToString(Item.Epoch)
					|| !(*Row)->TryGetStringField(TEXT("ticket"), TokenText) || !FGuid::Parse(TokenText, Token) || !Token.IsValid()
					|| !(*Row)->TryGetStringField(TEXT("endpoint"), Endpoint) || Endpoint.IsEmpty() || Endpoint.Len() > 256) continue;
				PC->ClientTravelToRegion(Item.Character, Token, Endpoint);
				bSent = true;
				break;
			}
		}
		if (!bSent) PC->ClientReturnToMainMenuWithTextReason(NSLOCTEXT("ProjectJOnline", "RegionCutRetry",
			"Region transfer interrupted. Reconnect to resume at the last confirmed location."));
	}
}

bool AProject_JGameMode::ReadRegionLease(const FJsonObject& Response)
{
	if (!bOnlineRegionWorker) return !Response.HasField(TEXT("region"));
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (bRequireDungeonTicket || !Response.TryGetObjectField(TEXT("region"), Object) || !Object || !Object->IsValid()) return false;
	const FJsonObject& Row = **Object;
	FOnlineRegion Bounds;
	FVector Point = FVector::ZeroVector;
	double Yaw = 0.;
	int32 Channel = 0;
	FString Zone;
	if (!Row.TryGetStringField(TEXT("zone_id"), Zone) || Zone != GetWorld()->GetMapName()
		|| !Row.TryGetNumberField(TEXT("channel_id"), Channel) || Channel != OnlineChannelId
		|| !Row.TryGetNumberField(TEXT("min_x"), Bounds.Min.X) || !Row.TryGetNumberField(TEXT("min_y"), Bounds.Min.Y)
		|| !Row.TryGetNumberField(TEXT("max_x"), Bounds.Max.X) || !Row.TryGetNumberField(TEXT("max_y"), Bounds.Max.Y)
		|| !Row.TryGetNumberField(TEXT("spawn_x"), Point.X) || !Row.TryGetNumberField(TEXT("spawn_y"), Point.Y)
		|| !Row.TryGetNumberField(TEXT("spawn_z"), Point.Z) || !Bounds.Contains(Point)
		|| !Row.TryGetNumberField(TEXT("spawn_yaw"), Yaw) || !FMath::IsFinite(Yaw)) return false;
	Bounds.Spawn = FTransform(FRotator(0., Yaw, 0.), Point);
	int64 Generation = 0;
	if (Row.HasField(TEXT("layout_generation")) &&
		(!Row.TryGetNumberField(TEXT("layout_generation"), Generation) || Generation < 0)) return false;
	FGuid Cut;
	FGuid Probe;
	TOptional<FOnlineRegion> Envelope;
	TOptional<FOnlineRegion> ProbeBounds;
	int32 ProbeLimit = 0;
	TSet<FGuid> Recoveries;
	const bool bProbe = Response.HasField(TEXT("live_probe"));
	if (bProbe && Response.HasField(TEXT("live_cut"))) return false;
	if (bProbe || Response.HasField(TEXT("live_cut")))
	{
		const TSharedPtr<FJsonObject>* Proposal = nullptr;
		FString Id;
		FOnlineRegion Proposed = Bounds;
		if (!Response.TryGetObjectField(bProbe ? TEXT("live_probe") : TEXT("live_cut"), Proposal) || !Proposal || !Proposal->IsValid()
			|| !(*Proposal)->TryGetStringField(TEXT("id"), Id) || !FGuid::Parse(Id, Cut) || !Cut.IsValid()
			|| !(*Proposal)->TryGetNumberField(TEXT("min_x"), Proposed.Min.X)
			|| !(*Proposal)->TryGetNumberField(TEXT("min_y"), Proposed.Min.Y)
			|| !(*Proposal)->TryGetNumberField(TEXT("max_x"), Proposed.Max.X)
			|| !(*Proposal)->TryGetNumberField(TEXT("max_y"), Proposed.Max.Y)
			|| !Proposed.Contains(Point)) return false;
		if (bProbe)
		{
			// Sampling never fences a live player or suspends ordinary travel.
			if ((*Proposal)->HasField(TEXT("probe_limit")) &&
				(!(*Proposal)->TryGetNumberField(TEXT("probe_limit"), ProbeLimit) || ProbeLimit < 1 || ProbeLimit > 16)) return false;
			Probe = Cut;
			ProbeBounds = Proposed;
			Cut.Invalidate();
		}
		else if ((*Proposal)->HasField(TEXT("recoveries")))
		{
			const TArray<TSharedPtr<FJsonValue>>* Ids = nullptr;
			if (!(*Proposal)->TryGetArrayField(TEXT("recoveries"), Ids) || !Ids || Ids->Num() > 64) return false;
			for (const auto& Value : *Ids)
			{
				FString Text;
				FGuid Character;
				if (!Value || !Value->TryGetString(Text) || !FGuid::Parse(Text, Character) || !Character.IsValid()
					|| Recoveries.Contains(Character)) return false;
				Recoveries.Add(Character);
			}
		}
		int32 ActiveLimit = 0;
		const bool bOccupied = (*Proposal)->HasField(TEXT("active_limit"));
		if (bOccupied && (bProbe || !(*Proposal)->TryGetNumberField(TEXT("active_limit"), ActiveLimit))) return false;
		const bool bPrepared = !bProbe && (PendingRegionCut == Cut ? RegionCutEnvelope.IsSet() :
			(bOccupied ? PrepareCutDepartures(Bounds, Proposed, Recoveries, ActiveLimit)
				: CanReleaseRegionRecoveries(Recoveries) && CanHoldRegionCut(Bounds, Proposed)));
		// Send the first READY or REJECT promptly on either side, then poll
		// only while the short-lived cut is waiting for its peer.
		if (!bProbe) NextOnlineHeartbeat = FPlatformTime::Seconds() + (PendingRegionCut == Cut ? .25 : .1);
		if (bPrepared)
		{
			// Shrink before READY and never expand on a proposal. The receiver
			// can gain the strip only from a committed lease. A lost response
			// keeps the hold until a newer lease or ordinary lease expiry.
			Envelope = Bounds;
			Envelope->Min.X = FMath::Min(Bounds.Min.X, Proposed.Min.X);
			Envelope->Min.Y = FMath::Min(Bounds.Min.Y, Proposed.Min.Y);
			Envelope->Max.X = FMath::Max(Bounds.Max.X, Proposed.Max.X);
			Envelope->Max.Y = FMath::Max(Bounds.Max.Y, Proposed.Max.Y);
			Bounds.Min.X = FMath::Max(Bounds.Min.X, Proposed.Min.X);
			Bounds.Min.Y = FMath::Max(Bounds.Min.Y, Proposed.Min.Y);
			Bounds.Max.X = FMath::Min(Bounds.Max.X, Proposed.Max.X);
			Bounds.Max.Y = FMath::Min(Bounds.Max.Y, Proposed.Max.Y);
		}
	}
	if (!CutDepartures.IsEmpty() && !Cut.IsValid())
	{
		FString Waiting;
		FGuid WaitingId;
		if (Response.TryGetStringField(TEXT("waiting_cut"), Waiting) && FGuid::Parse(Waiting, WaitingId)
			&& WaitingId == PendingRegionCut)
		{
			Cut = PendingRegionCut;
			Envelope = RegionCutEnvelope;
			Recoveries = RegionCutRecoveries;
			NextOnlineHeartbeat = FPlatformTime::Seconds() + .25;
		}
		else CompleteCutDepartures(&Response);
	}
	if (Generation != RegionGeneration && RegionGeneration >= 0) NextOnlineHeartbeat = FPlatformTime::Seconds() + 0.1;
	PendingRegionCut = Cut;
	RegionCutEnvelope = Envelope;
	RegionCutRecoveries = MoveTemp(Recoveries);
	RegionProbeId = Probe;
	RegionProbeBounds = ProbeBounds;
	RegionProbeLimit = ProbeLimit;
	OnlineRegion = Bounds;
	RegionGeneration = Generation;
	if (auto* Boundary = GetWorld()->GetSubsystem<UProject_JRegionBoundarySubsystem>())
		Boundary->SetBounds(Bounds.Min, Bounds.Max, Generation);
	return true;
}

bool AProject_JGameMode::SpawnRegionPlayer(APlayerController* PC, const FJsonObject& Response, FGuid Character, int64 Epoch)
{
	const TSharedPtr<FJsonObject>* Position = nullptr;
	if (!OnlineRegion.IsSet() || !HasOnlineChannelLease() || !IsValid(PC) || PC->GetPawn()
		|| !Response.TryGetObjectField(TEXT("region_position"), Position) || !Position || !Position->IsValid()) return false;
	FVector Point = FVector::ZeroVector;
	double Yaw = 0.;
	if (!(*Position)->TryGetNumberField(TEXT("x"), Point.X) || !(*Position)->TryGetNumberField(TEXT("y"), Point.Y)
		|| !(*Position)->TryGetNumberField(TEXT("z"), Point.Z) || !OnlineRegion->Contains(Point)
		|| !(*Position)->TryGetNumberField(TEXT("yaw"), Yaw) || !FMath::IsFinite(Yaw)) return false;
	// A signed dungeon return retains its own anchor and completion bookkeeping.
	if (PendingDungeonReturns.Contains(PC)) HandleStartingNewPlayer(PC);
	else
	{
		RestartPlayerAtTransform(PC, FTransform(FRotator(0., Yaw, 0.), Point));
		if (IsValid(PC) && !PC->GetPawn() && GetOnlineEpoch(PC->GetPlayerState<AProject_JPlayerState>()) == Epoch)
			RestartPlayerAtTransform(PC, OnlineRegion->Spawn);
	}
	APawn* Pawn = IsValid(PC) ? PC->GetPawn().Get() : nullptr;
	if (!IsValid(Pawn) || GetOnlineEpoch(PC->GetPlayerState<AProject_JPlayerState>()) != Epoch
		|| !OnlineRegion->Contains(Pawn->GetActorLocation())) return false;
	FRegionPlayer Session;
	Session.Character = Character;
	Session.Epoch = Epoch;
	Session.LastInside = Pawn->GetActorTransform();
	Session.Checkpoint = Session.LastInside;
	Session.Confirmed = FTransform(FRotator(0., Yaw, 0.), Point);
	Session.NextCheckpointAt = FPlatformTime::Seconds() + (GetTypeHash(Character) % 1000) * 0.001
		* FMath::Clamp(RegionCheckpointIntervalSeconds, 1.f, 300.f);
	RegionWrites.Remove(Character); // The DB has already advanced the epoch.
	RegionPlayers.Add(PC, Session);
	return true;
}

AProject_JGameMode::FRegionCheckpointStats AProject_JGameMode::GetRegionCheckpointStats() const
{
	FRegionCheckpointStats Result = RegionWriteStats;
	Result.Pending = RegionWrites.Num();
	const double Now = FPlatformTime::Seconds();
	for (const auto& Pair : RegionFlights)
	{
		const auto* Latest = RegionWrites.Find(Pair.Value.Character);
		if (!Latest || Latest->Key != Pair.Key) ++Result.Pending;
		Result.OldestPendingSeconds = FMath::Max(Result.OldestPendingSeconds, Now - Pair.Value.QueuedAt);
	}
	for (const auto& Pair : RegionWrites)
		Result.OldestPendingSeconds = FMath::Max(Result.OldestPendingSeconds, Now - Pair.Value.QueuedAt);
	return Result;
}

bool AProject_JGameMode::IsRegionCheckpointBacklogged() const
{
	const int32 Limit = FMath::Max(1, ChannelCapacity);
	if (!OnlineRegion.IsSet() || RegionWrites.Num() + RegionFlights.Num() < Limit) return false;
	const auto Stats = GetRegionCheckpointStats();
	return Stats.Pending >= Limit && Stats.OldestPendingSeconds >= 1.;
}

void AProject_JGameMode::QueueRegionCheckpoint(const FRegionPlayer& Session, bool bFinal)
{
	auto SamePosition = [](const FTransform& A, const FTransform& B)
	{
		return A.GetLocation().Equals(B.GetLocation(), 0.1)
			&& FMath::Abs(FRotator::NormalizeAxis(A.Rotator().Yaw - B.Rotator().Yaw)) < 0.1;
	};
	if (const auto* Previous = RegionWrites.Find(Session.Character))
	{
		if (Previous->Epoch > Session.Epoch || (Previous->Epoch == Session.Epoch &&
			(!bFinal || SamePosition(Session.Checkpoint, Previous->Position)))) return;
	}
	else
	{
		if (!Session.bConfirmationUnknown && SamePosition(Session.Confirmed, Session.Checkpoint)) return;
		if (RegionWrites.Num() >= 2 * FMath::Max(1, ChannelCapacity))
		{
			++RegionWriteStats.Abandoned;
			return;
		}
	}
	FRegionWrite Write;
	Write.Epoch = Session.Epoch;
	Write.Position = Session.Checkpoint;
	Write.Key = FGuid::NewGuid();
	Write.Sequence = ++RegionWriteSequence;
	Write.QueuedAt = FPlatformTime::Seconds();
	RegionWrites.Add(Session.Character, Write);
}

void AProject_JGameMode::CompleteRegionCheckpoint(FGuid Character, FGuid Key, const TSharedPtr<FJsonObject>& Reply)
{
	const auto* Flight = RegionFlights.Find(Key);
	if (!Flight || Flight->Character != Character) return;
	RegionFlights.Remove(Key);
	FRegionWrite* Write = RegionWrites.Find(Character);
	// A logout may have superseded an in-flight periodic sample.
	if (!Write || Write->Key != Key) return;
	FString Status, Sequence, ConfirmedAt;
	int64 UnixSeconds = 0;
	if (Reply && Reply->TryGetStringField(TEXT("status"), Status) && Status == TEXT("OK")
		&& Reply->TryGetStringField(TEXT("checkpoint_seq"), Sequence) && Sequence == LexToString(Write->Sequence)
		&& Reply->TryGetStringField(TEXT("checkpoint_time"), ConfirmedAt)
		&& LexTryParseString(UnixSeconds, *ConfirmedAt) && UnixSeconds > 0)
	{
		for (auto& Pair : RegionPlayers)
		{
			if (Pair.Value.Character == Character && Pair.Value.Epoch == Write->Epoch)
			{
				Pair.Value.Confirmed = Write->Position;
				Pair.Value.bConfirmationUnknown = false;
				break;
			}
		}
		RegionWriteStats.LastConfirmedUnixSeconds = FMath::Max(RegionWriteStats.LastConfirmedUnixSeconds, UnixSeconds);
		++RegionWriteStats.Confirmed;
		RegionWrites.Remove(Character);
		return;
	}
	++RegionWriteStats.FailedAttempts;
	if (Write->Attempts < 4 && Status != TEXT("STALE") && Status != TEXT("CONFLICT") && Status != TEXT("INVALID"))
	{
		Write->TryAt = FPlatformTime::Seconds() + 0.25 * (1 << (Write->Attempts - 1));
		return;
	}
	++RegionWriteStats.Abandoned;
	// Lost ACKs make the previous position uncertain, even when the player
	// has since walked back to the last confirmed coordinate.
	for (auto& Pair : RegionPlayers)
		if (Pair.Value.Character == Character && Pair.Value.Epoch == Write->Epoch)
			Pair.Value.bConfirmationUnknown = true;
	UE_LOG(LogGameMode, Warning, TEXT("Region checkpoint not confirmed, sequence=%lld attempts=%d status=%s"),
		Write->Sequence, Write->Attempts, *Status);
	RegionWrites.Remove(Character);
}

void AProject_JGameMode::PumpRegionCheckpoints(double Now)
{
	if (RegionWrites.IsEmpty() || !GetWorld() || GetWorld()->bIsTearingDown) return;
	const int32 Limit = FMath::Min(8, MaxRegionFlights - RegionFlights.Num());
	if (Limit <= 0) return;
	// Select oldest ready writes independently of hash-slot reuse. A busy
	// arrival/departure loop cannot keep reoccupying the first eight slots.
	struct FCandidate { FGuid Character; int64 Sequence; };
	TArray<FCandidate, TInlineAllocator<8>> Ready;
	for (const auto& Pair : RegionWrites)
	{
		const auto& Write = Pair.Value;
		if (Write.TryAt > Now || (Ready.Num() == Limit && Ready.Last().Sequence <= Write.Sequence)
			|| RegionFlights.Contains(Write.Key)) continue;
		if (Ready.Num() == Limit) Ready.Pop(EAllowShrinking::No);
		int32 Index = Ready.Num();
		while (Index > 0 && Ready[Index-1].Sequence > Write.Sequence) --Index;
		Ready.Insert(FCandidate{Pair.Key, Write.Sequence}, Index);
	}
	for (const auto& Candidate : Ready)
	{
		if (RegionFlights.Num() >= MaxRegionFlights || !GetWorld() || GetWorld()->bIsTearingDown) break;
		const FGuid Character = Candidate.Character;
		auto* Write = RegionWrites.Find(Character);
		if (!Write || Write->Sequence != Candidate.Sequence || RegionFlights.Contains(Write->Key)) continue;
		auto Body = ProjectJ::RegionTravel::MakeRequest(*GetWorld(), OnlineIncarnation, OnlineChannelId,
			Character, Write->Epoch, TEXT("checkpoint"), Write->Position);
		Body->SetStringField(TEXT("checkpoint_seq"), LexToString(Write->Sequence));
		const FGuid Key = Write->Key;
		++Write->Attempts;
		RegionFlights.Add(Key, FRegionFlight{Character, Write->QueuedAt, Write->Position.GetLocation()});
		if (!UProject_JOnlineWorldSubsystem::Submit(GetWorld(), TEXT("World"), TEXT("Region_Transfer"), Body, Key,
			[WeakThis = TWeakObjectPtr<AProject_JGameMode>(this), Character, Key](const TSharedPtr<FJsonObject>& Reply)
			{
				if (auto* Mode = WeakThis.Get()) Mode->CompleteRegionCheckpoint(Character, Key, Reply);
			}))
			CompleteRegionCheckpoint(Character, Key, nullptr);
	}
}

void AProject_JGameMode::FlushRegionCheckpoints()
{
	for (const auto& Pair : RegionPlayers) QueueRegionCheckpoint(Pair.Value, true);
	PumpRegionCheckpoints(FPlatformTime::Seconds());
}

void AProject_JGameMode::CancelRegionTransfer(const FRegionPlayer& Session)
{
	if (!GetWorld() || GetWorld()->bIsTearingDown || !OnlineRegion.IsSet()) return;
	auto Body = ProjectJ::RegionTravel::MakeRequest(*GetWorld(), OnlineIncarnation, OnlineChannelId,
		Session.Character, Session.Epoch, TEXT("cancel"), Session.Checkpoint);
	Body->SetStringField(TEXT("transfer_id"), UProject_JOnlineWorldSubsystem::GuidText(Session.Pending));
	UProject_JOnlineWorldSubsystem::Submit(GetWorld(), TEXT("World"), TEXT("Region_Transfer"), Body, FGuid::NewGuid(), [](auto) {});
}

void AProject_JGameMode::LeaveRegion(APlayerController* PC)
{
	FRegionPlayer Session;
	if (!RegionPlayers.RemoveAndCopyValue(PC, Session)) return;
	if (IsValid(PC))
	{
		APawn* Pawn = PC->GetPawn();
		if (IsValid(Pawn) && Pawn->IsA<AProject_JPlayerCharacter>() && !Pawn->IsActorBeingDestroyed()
			&& OnlineRegion.IsSet() && OnlineRegion->Contains(Pawn->GetActorLocation()) && !Pawn->GetActorTransform().ContainsNaN())
			Session.Checkpoint = Pawn->GetActorTransform();
	}
	if (Session.Pending.IsValid()) CancelRegionTransfer(Session);
	// Logout may run after unpossession. Only save the last in-region sample.
	QueueRegionCheckpoint(Session, true);
}

void AProject_JGameMode::ReleaseDepartingPawn(TWeakObjectPtr<APlayerController> Controller)
{
	FDepartingRegionPawn Record;
	if (!DepartingRegionPawns.RemoveAndCopyValue(Controller, Record)) return;
	if (auto* OldPawn = Record.Pawn.Get(); OldPawn && !OldPawn->GetController())
		OldPawn->Destroy();
}

void AProject_JGameMode::PollRegionPlayers()
{
	const double Now = FPlatformTime::Seconds();
	NextRegionCheck = Now + 0.1;
	PumpRegionCheckpoints(Now);
	if (!CutDepartures.IsEmpty() && !HasOnlineChannelLease()) CompleteCutDepartures(nullptr);
	// Logout is the ordinary release point. Bound retention even when a peer
	// ignores ClientTravel or the controller was destroyed without logout.
	TArray<TWeakObjectPtr<APlayerController>, TInlineAllocator<4>> Expired;
	for (const auto& Entry : DepartingRegionPawns)
		if (!Entry.Key.IsValid() || Now >= Entry.Value.Deadline) Expired.Add(Entry.Key);
	for (const auto& Controller : Expired) ReleaseDepartingPawn(Controller);
	if (!GetWorld() || GetWorld()->bIsTearingDown || RegionPlayers.IsEmpty()) return;
	// Teleport, login retirement and service callbacks can all remove a player synchronously.
	TArray<TWeakObjectPtr<APlayerController>, TInlineAllocator<128>> Players;
	for (const auto& Pair : RegionPlayers) Players.Add(Pair.Key);
	// One shared request window. Rotate after each submission even if its
	// direction is disabled, or a single moving player can starve every peer.
	const int32 First = FirstApproachPlayer < Players.Num() ? FirstApproachPlayer : 0;
	for (int32 Offset = 0; Offset < Players.Num(); ++Offset)
	{
		const int32 Index = (First + Offset) % Players.Num();
		const auto& WeakPC = Players[Index];
		auto* PC = WeakPC.Get();
		auto* Session = RegionPlayers.Find(WeakPC);
		if (!Session) continue;
		if (!PC)
		{
			const FRegionPlayer Departed = *Session;
			RegionPlayers.Remove(WeakPC);
			if (Departed.Pending.IsValid()) CancelRegionTransfer(Departed);
			QueueRegionCheckpoint(Departed, true);
			continue;
		}
		auto* PS = PC->GetPlayerState<AProject_JPlayerState>();
		if (!IsValid(PS) || GetOnlineEpoch(PS) != Session->Epoch || PS->GetCharacterId().Value != Session->Character) continue;
		APawn* Pawn = PC->GetPawn();
		if (!HasOnlineChannelLease())
		{
			RevokeTrustedSession(PS, PS->CaptureServerSession());
			if (IsValid(PC)) PC->ClientReturnToMainMenuWithTextReason(NSLOCTEXT("ProjectJOnline", "RegionExpired", "The region server lost its lease. Reconnect to resume."));
			continue;
		}
		if (!IsValid(Pawn) || Pawn->IsActorBeingDestroyed()) continue;
		const FTransform Observed = Pawn->GetActorTransform();
		if (OnlineRegion->Contains(Observed.GetLocation()))
		{
			if (!Session->Pending.IsValid() && !Observed.ContainsNaN())
			{
				FTransform Rally;
				if (auto* Boundary = GetWorld()->GetSubsystem<UProject_JRegionBoundarySubsystem>();
					Boundary && Now >= Session->RetryAfter && !IsRegionCutPending() &&
					Boundary->TryCombatRendezvous(Pawn, Session->LastInside, Session->Character, Session->Epoch, Rally))
				{
					Session->LastInside = Observed;
					PrepareRegionTravel(PC, Rally);
					continue;
				}
				if (Now >= NextRegionApproach && !IsRegionCutPending() && !RegionProbeId.IsValid())
				{
					ObserveRegionApproach(*Session, Observed.GetLocation(), Now);
					if (NextRegionApproach > Now) FirstApproachPlayer = Index + 1;
				}
				Session->LastInside = Observed;
				if (Pawn->IsA<AProject_JPlayerCharacter>()) Session->Checkpoint = Observed;
				if (Now >= Session->NextCheckpointAt)
				{
					Session->NextCheckpointAt = Now + FMath::Clamp(RegionCheckpointIntervalSeconds, 1.f, 300.f);
					QueueRegionCheckpoint(*Session, false);
				}
			}
			continue;
		}
		if (!Session->Pending.IsValid() && !IsRegionCutPending() && !Observed.ContainsNaN())
		{
			if (auto* Boundary = GetWorld()->GetSubsystem<UProject_JRegionBoundarySubsystem>();
				Boundary && Boundary->CanRetainCombat(Pawn, Observed.GetLocation(), Session->LastInside.GetLocation(),
					Session->Character, Session->Epoch)) continue;
			if (auto* Boundary = GetWorld()->GetSubsystem<UProject_JRegionBoundarySubsystem>();
				Boundary && Boundary->CanStayConnected(Observed.GetLocation(), Session->LastInside.GetLocation(),
					Session->Character, Session->Epoch)
					&& ProjectJ::RegionTravel::CanCross(*this, Pawn, Session->Character)) continue;
		}
		// Hold gameplay on the source side until capacity has been reserved.
		// Failure never strands an active pawn in another worker's territory.
		const auto Lease = PS->CaptureServerSession();
		const FTransform Safe = Session->LastInside;
		const bool bPrepare = !Session->Pending.IsValid() && Now >= Session->RetryAfter && !Observed.ContainsNaN()
			&& FVector::DistSquared2D(Safe.GetLocation(), Observed.GetLocation()) <= FMath::Square(2000.);
		// Set the pending NetworkPrediction state too, or the next simulation
		// frame can undo an actor-only correction.
		auto* Mover = Pawn->FindComponentByClass<UProject_JMoverComponent>();
		FVector Target = Safe.GetLocation();
		const bool bCorrected = Mover
			? GetWorld()->FindTeleportSpot(Pawn, Target, Safe.Rotator()) && OnlineRegion->Contains(Target)
				&& Mover->ApplyAuthorityHandoverTransform(FTransform(Safe.GetRotation(), Target))
			: Pawn->TeleportTo(Target, Safe.Rotator());
		if (!IsValid(PS) || !PS->IsServerSessionCurrent(Lease) || !IsValid(PC) || PC->GetPawn() != Pawn || !OnlineRegion.IsSet()) continue;
		if (!bCorrected || !IsValid(Pawn) || !OnlineRegion->Contains(Pawn->GetActorLocation()))
		{
			RevokeTrustedSession(PS, Lease);
			if (IsValid(PC)) PC->ClientReturnToMainMenuWithTextReason(NSLOCTEXT("ProjectJOnline", "RegionBlocked", "The last safe location is blocked. Reconnect to resume."));
			continue;
		}
		if (bPrepare) PrepareRegionTravel(PC, Observed);
	}
}

void AProject_JGameMode::PrepareRegionTravel(APlayerController* Controller, const FTransform& Destination)
{
	auto* PC = Cast<AProject_JPlayerController>(Controller);
	auto* Session = RegionPlayers.Find(Controller);
	auto* PS = PC ? PC->GetPlayerState<AProject_JPlayerState>() : nullptr;
	if (!PC || !Session || Session->Pending.IsValid() || GetOnlineEpoch(PS) != Session->Epoch
		|| PS->GetCharacterId().Value != Session->Character || !ProjectJ::RegionTravel::CanCross(*this, PC->GetPawn(), Session->Character)) return;

	const double Started = FPlatformTime::Seconds();
	Session->Pending = FGuid::NewGuid();
	const FRegionPlayer Attempt = *Session;
	const auto Lease = PS->CaptureServerSession();
	const TWeakObjectPtr<AProject_JGameMode> WeakThis(this);
	const TWeakObjectPtr<AProject_JPlayerController> WeakPC(PC);
	const TWeakObjectPtr<AProject_JPlayerState> WeakState(PS);
	const TWeakObjectPtr<APawn> WeakPawn(PC->GetPawn());
	auto Body = ProjectJ::RegionTravel::MakeRequest(*GetWorld(), OnlineIncarnation, OnlineChannelId,
		Attempt.Character, Attempt.Epoch, TEXT("prepare"), Destination);
	const bool bSent = UProject_JOnlineWorldSubsystem::Submit(GetWorld(), TEXT("World"), TEXT("Region_Transfer"), Body, Attempt.Pending,
		[WeakThis, WeakPC, WeakState, WeakPawn, Attempt, Lease, Started](const TSharedPtr<FJsonObject>& Reply)
		{
			auto* Mode = WeakThis.Get();
			if (!Mode || !Mode->OnlineRegion.IsSet()) return;
			auto* Player = WeakPC.Get();
			auto* State = WeakState.Get();
			auto* Pawn = WeakPawn.Get();
			auto* Current = Player ? Mode->RegionPlayers.Find(Player) : nullptr;
			FString Status, TicketText, Endpoint;
			FGuid Ticket;
			int32 Channel = 0;
			const bool bReserved = Reply && Reply->TryGetStringField(TEXT("status"), Status) && Status == TEXT("OK");
			const bool bMatches = Current && Current->Pending == Attempt.Pending;
			const bool bCanCommit = bMatches && bReserved && State && Pawn && Player->GetPawn() == Pawn
				&& State->IsServerSessionCurrent(Lease) && Mode->GetOnlineEpoch(State) == Attempt.Epoch
				&& FPlatformTime::Seconds() - Started < 10. && ProjectJ::RegionTravel::CanCross(*Mode, Pawn, Attempt.Character)
				&& FVector::DistSquared(Pawn->GetActorLocation(), Attempt.LastInside.GetLocation()) <= FMath::Square(300.)
				&& Reply->TryGetStringField(TEXT("ticket"), TicketText) && FGuid::Parse(TicketText, Ticket) && Ticket.IsValid()
				&& Reply->TryGetNumberField(TEXT("channel"), Channel) && Channel > 0 && Channel != Mode->OnlineChannelId
				&& Reply->TryGetStringField(TEXT("endpoint"), Endpoint) && !Endpoint.IsEmpty() && Endpoint.Len() <= 256;
			if (!bCanCommit)
			{
				if (bMatches)
				{
					Current->Pending.Invalidate();
					Current->RetryAfter = FPlatformTime::Seconds() + 1.;
				}
				if (bReserved || Status.IsEmpty()) Mode->CancelRegionTransfer(Attempt);
				return;
			}

			// Remove before revocation so normal logout cannot cancel the handed-off ticket.
			Mode->RegionPlayers.Remove(Player);
			if (!Mode->RevokeTrustedSession(State, Lease) || !WeakPC.IsValid() || !WeakState.IsValid()
				|| Player->GetPlayerState<AProject_JPlayerState>() != State || Player->GetPawn() || State->CanAcceptSessionCommand())
			{
				Mode->CancelRegionTransfer(Attempt);
				return;
			}
			// RevokeTrustedSession has already detached input, possession and GAS.
			// Keep the NetRef resolvable for packets sent before the travel RPC.
			if (WeakPawn.IsValid() && !Pawn->GetController())
			{
				Mode->ReleaseDepartingPawn(Player);
				Mode->DepartingRegionPawns.Add(Player, FDepartingRegionPawn{WeakPawn, Started + 20.});
				Pawn->SetActorHiddenInGame(true);
				if (WeakPawn.IsValid()) Pawn->SetActorEnableCollision(false);
			}
			if (WeakPC.IsValid() && !Player->GetPawn())
				Player->ClientTravelToRegion(Attempt.Character, Ticket, Endpoint);
			else Mode->CancelRegionTransfer(Attempt);
		});
	if (!bSent)
	{
		if (auto* Current = RegionPlayers.Find(Controller); Current && Current->Pending == Attempt.Pending)
		{
			Current->Pending.Invalidate();
			Current->RetryAfter = Started + 1.;
		}
	}
}
