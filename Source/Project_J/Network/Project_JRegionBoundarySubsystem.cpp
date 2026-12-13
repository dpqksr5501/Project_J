#include "Network/Project_JRegionBoundarySubsystem.h"

#include "Backend/Project_JOnlineWorldSubsystem.h"
#include "Combat/Project_JCombatQueryTypes.h"
#include "Network/Project_JBoundarySight.h"
#include "CollisionQueryParams.h"
#include "Components/Project_JCombatStateComponent.h"
#include "Components/Project_JNPCActionComponent.h"
#include "Components/CapsuleComponent.h"
#include "AI/Project_JThreatComponent.h"
#include "HAL/IConsoleManager.h"
#include "Mount/Project_JMountComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Game/Project_JGameMode.h"
#include "Game/Project_JPlayerState.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Network/Project_JMMOClientBridgeComponent.h"
#include "Project_JNPCCharacter.h"
#include "Project_JPlayerCharacter.h"
#include "TimerManager.h"
#include "World/Project_JWorldEncounter.h"

namespace ProjectJ::BoundaryExchange
{
	static bool OpenPvP()
	{
		static const auto* Flag = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectJ.Combat.OpenWorldPvP"));
		return Flag && Flag->GetInt() != 0;
	}

	static bool PublicActor(const AProject_JBaseCharacter* Pawn)
	{
		return IsValid(Pawn) && Pawn->HasAuthority() && !Pawn->IsActorBeingDestroyed() &&
			Pawn->GetIsReplicated() && !Pawn->bOnlyRelevantToOwner && !Pawn->bNetUseOwnerRelevancy &&
			!Pawn->IsHidden() && !Pawn->IsDead_Implementation() &&
			Pawn->GetNetCullDistanceSquared() >= FMath::Square(MMO::Boundary::DisplayRadius);
	}

	static bool Combat(const AActor* Actor)
	{
		const auto* State = Actor->FindComponentByClass<UProject_JCombatStateComponent>();
		return State && (State->IsCombatModeActive() || State->IsAttacking() || State->IsDodging() || State->IsHitReacting());
	}

	static TSharedRef<FJsonObject> Sample(FVector P, uint8 Flags)
	{
		auto Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("x"), P.X);
		Row->SetNumberField(TEXT("y"), P.Y);
		Row->SetNumberField(TEXT("z"), P.Z);
		Row->SetNumberField(TEXT("flags"), Flags);
		return Row;
	}
}

void UProject_JRegionBoundarySubsystem::SetBounds(FVector2D Min, FVector2D Max, int64 Generation)
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("ProjectJRegionBoundary")) ||
		!UProject_JOnlineWorldSubsystem::UsesOnlineBackend(GetWorld())) return;
	const auto* Mode = GetWorld()->GetAuthGameMode<AProject_JGameMode>();
	if (!Mode) return;
	bEngagement = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRegionEngagement"));
	if (Generation != Layout || Min != Home.Min || Max != Home.Max || Mode->GetOnlineIncarnation() != Incarnation)
	{
		Home = {Min, Max};
		Incarnation = Mode->GetOnlineIncarnation();
		Layout = Generation;
		Grant = {};
		FieldOwners.Reset();
		CombatHolds.Reset();
		InFlight = 0;
	}
	if (!Timer.IsValid() && Home.Valid() && Layout >= 0 && Incarnation.IsValid())
		GetWorld()->GetTimerManager().SetTimer(Timer, this, &ThisClass::Exchange, .25f, true);
}

bool UProject_JRegionBoundarySubsystem::CanStayConnected(const FVector& P, const FVector& LastSafe, FGuid Character, int64 Epoch) const
{
	return Timer.IsValid() && Grant.Allows(Home, P, LastSafe, Character, Epoch, FPlatformTime::Seconds());
}

bool UProject_JRegionBoundarySubsystem::HasLocalOpponent(const APawn* Pawn) const
{
	using namespace ProjectJ::BoundaryExchange;
	using namespace ProjectJ::MMO::Boundary;
	for (const auto& Weak : FieldOwners)
	{
		const auto* Owner = Weak.Get();
		const auto* NPC = Owner ? Owner->GetActiveNPC() : nullptr;
		if (!IsValid(NPC) || NPC->IsActorBeingDestroyed() ||
			FVector::DistSquared(Pawn->GetActorLocation(), NPC->GetActorLocation()) > FMath::Square(EncounterRadius)) continue;
		const auto* Action = NPC->FindComponentByClass<UProject_JNPCActionComponent>();
		const auto* Threat = NPC->GetThreatComponent();
		if (!PublicActor(NPC) || (IsValid(Threat) && Threat->bIsEvading)) continue;
		const bool bTargeting = IsValid(Action) && Action->IsRegistered() && !Action->IsBeingDestroyed() &&
			Action->GetIntentTarget() == Pawn && Action->GetOwnershipToken();
		if ((bTargeting || (IsValid(Threat) && Threat->GetThreatValue(Pawn) > 0.)) &&
			!Project_J::Combat::AreFriendlyCombatParticipants(NPC, Pawn)) return true;
	}
	if (!OpenPvP()) return false;
	const bool bFighting = Combat(Pawn);
	const double Now = FPlatformTime::Seconds();
	const auto* Mode = GetWorld()->GetAuthGameMode<AProject_JGameMode>();
	for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		auto* PC = It->Get();
		const auto* Other = PC ? Cast<AProject_JPlayerCharacter>(PC->GetPawn()) : nullptr;
		if (!IsValid(Other) || Other == Pawn || !Mode ||
			FVector::DistSquared(Pawn->GetActorLocation(), Other->GetActorLocation()) > FMath::Square(ExclusionRadius)) continue;
		const auto* PS = PC->GetPlayerState<AProject_JPlayerState>();
		if (IsValid(PS) && PS->GetPawn() == Other &&
			Grant.IsCurrent(PS->GetCharacterId().Value, Mode->GetOnlineEpoch(PS), Now) &&
			PublicActor(Other) && (bFighting || Combat(Other)) &&
			!Project_J::Combat::AreFriendlyCombatParticipants(Pawn, Other)) return true;
	}
	return false;
}

bool UProject_JRegionBoundarySubsystem::CanRetainCombat(APawn* Pawn, const FVector& P, const FVector& LastSafe,
	FGuid Character, int64 Epoch)
{
	if (!bEngagement || !Timer.IsValid()) return false;
	CombatHolds.Remove(Character);
	const double Now = FPlatformTime::Seconds();
	if (!Grant.AllowsCombat(Home, P, LastSafe, Character, Epoch, Now)) return false;
	auto* Player = Cast<AProject_JPlayerCharacter>(Pawn);
	const auto* Mode = GetWorld()->GetAuthGameMode<AProject_JGameMode>();
	if (!Mode || !Mode->HasOnlineChannelLease() || Mode->IsServerDraining() || Mode->IsRegionCutPending() ||
		Mode->GetOnlineIncarnation() != Incarnation || !ProjectJ::BoundaryExchange::PublicActor(Player) ||
		(Player->GetMountComponent() && Player->GetMountComponent()->IsMounted()) || !HasLocalOpponent(Pawn)) return false;
	const auto* State = Player->GetPlayerState<AProject_JPlayerState>();
	if (!State || State->GetCharacterId().Value != Character || Mode->GetOnlineEpoch(State) != Epoch) return false;
	// Keep the exact actor, ASC, attack dedup set and NPC action token alive.
	// A held player never receives a transfer ticket or an outside checkpoint.
	CombatHolds.Add(Character, FCombatHold{Pawn, LastSafe, Epoch, Now + .25});
	return true;
}

bool UProject_JRegionBoundarySubsystem::CanCommitCombat(const AActor* Participant, FGuid Character, int64 Epoch) const
{
	if (!bEngagement) return true;
	const auto* Mode = GetWorld()->GetAuthGameMode<AProject_JGameMode>();
	if (!Mode || !Mode->HasOnlineChannelLease() || Mode->GetOnlineIncarnation() != Incarnation ||
		!IsValid(Participant) || Epoch <= 0) return false;
	const FVector P = Participant->GetActorLocation();
	if (Home.Contains(P)) return Mode->OwnsEncounterLocation(P);
	const auto* Hold = CombatHolds.Find(Character);
	const double Now = FPlatformTime::Seconds();
	return Hold && Hold->Pawn.Get() == Participant && Hold->Epoch == Epoch && Now < Hold->Until &&
		!Mode->IsRegionCutPending() && !Mode->IsServerDraining() &&
		Grant.AllowsCombat(Home, P, Hold->Safe, Character, Epoch, Now);
}

bool UProject_JRegionBoundarySubsystem::TryCombatRendezvous(APawn* Pawn, const FTransform& LastSafe,
	FGuid Character, int64 Epoch, FTransform& Out) const
{
	using namespace ProjectJ::BoundaryExchange;
	if (!bEngagement || !Grant.Meetings.Contains(Character) || !OpenPvP()) return false;
	auto* Player = Cast<AProject_JPlayerCharacter>(Pawn);
	if (!PublicActor(Player) || Combat(Player) || HasLocalOpponent(Player)) return false;
	const FVector P = Pawn->GetActorLocation();
	FVector Destination;
	if (!Grant.ProjectMeeting(Home, P, LastSafe.GetLocation(), Character, Epoch, FPlatformTime::Seconds(), Destination) ||
		FVector::DotProduct(Pawn->GetVelocity().GetSafeNormal2D(), (Destination - P).GetSafeNormal2D()) < .8) return false;
	// Only shorten the remaining walk through an unobstructed shared edge.
	// The receiver still validates spawn collision and the actual GAS target.
	const auto* Capsule = Player->GetCapsuleComponent();
	if (!Capsule) return false;
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(ProjectJBoundaryRally), false, Pawn);
	auto* World = GetWorld();
	FHitResult Floor;
	const float Height = Capsule->GetScaledCapsuleHalfHeight();
	if (World->LineTraceTestByChannel(P, Grant.Meetings.FindChecked(Character).Point, ECC_Visibility, Params) ||
		World->SweepTestByChannel(P, Destination, FQuat::Identity, ECC_Pawn, Capsule->GetCollisionShape(), Params) ||
		!World->LineTraceSingleByChannel(Floor, Destination, Destination - FVector(0.,0.,Height + 20.), ECC_WorldStatic, Params) ||
		Floor.ImpactNormal.Z < .8 || FMath::Abs(Floor.Distance - Height) > 20.) return false;
	Out = Pawn->GetActorTransform();
	Out.SetLocation(Destination);
	return true;
}

bool UProject_JRegionBoundarySubsystem::HasFieldInterest(const FVector& Origin, double Radius) const
{
	if (!Timer.IsValid() || Grant.Contacts.IsEmpty()) return false;
	const UWorld* World = GetWorld();
	const auto* Mode = World ? World->GetAuthGameMode<AProject_JGameMode>() : nullptr;
	return Mode && !World->bIsTearingDown && Mode->GetOnlineIncarnation() == Incarnation &&
		!Mode->IsServerDraining() && !Mode->IsRegionCutPending() && Mode->HasOnlineChannelLease() &&
		Mode->OwnsEncounterLocation(Origin) && Grant.Contacts.IsNearby(Home, Origin, Radius, FPlatformTime::Seconds());
}

void UProject_JRegionBoundarySubsystem::SetFieldActive(AProject_JWorldEncounter& Owner, bool bActive)
{
	if (bActive)
	{
		if (Owner.GetWorld() == GetWorld() && Owner.HasAuthority() && !Owner.bManagedDungeonSpawn && Owner.GetActiveNPC())
			ActiveFields.Add(&Owner);
		return;
	}
	ActiveFields.Remove(&Owner);
	FieldOwners.RemoveSwap(&Owner, EAllowShrinking::No);
}

void UProject_JRegionBoundarySubsystem::Deinitialize()
{
	if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(Timer);
	ActiveFields.Reset();
	FieldOwners.Reset();
	CombatHolds.Reset();
	InFlight = 0;
	Grant = {};
	Super::Deinitialize();
}

void UProject_JRegionBoundarySubsystem::Exchange()
{
	using namespace ProjectJ::MMO::Boundary;
	using namespace ProjectJ::BoundaryExchange;
	UWorld* World = GetWorld();
	const auto* Mode = World ? World->GetAuthGameMode<AProject_JGameMode>() : nullptr;
	if (!Mode || Mode->IsServerDraining() || Mode->IsRegionCutPending() || World->bIsTearingDown || !Mode->HasOnlineChannelLease() ||
		Mode->GetOnlineIncarnation() != Incarnation || !Home.Valid() || Layout < 0 ||
		!Mode->OwnsEncounterLocation(FVector(Home.Min.X, Home.Min.Y, 0.)))
	{
		Grant = {};
		return;
	}
	if (InFlight || NextSequence == MAX_int64) return;
	FieldOwners.Reset();
	const double Now = FPlatformTime::Seconds();
	for (auto It = CombatHolds.CreateIterator(); It; ++It)
		if (!It.Value().Pawn.IsValid() || Now >= It.Value().Until) It.RemoveCurrent();
	TArray<TSharedPtr<FJsonValue>> Samples;
	TArray<FVector> Exclusions;
	bool bComplete = true;

	for (auto It = World->GetPlayerControllerIterator(); It; ++It)
	{
		auto* PC = It->Get();
		auto* Pawn = PC ? Cast<AProject_JPlayerCharacter>(PC->GetPawn()) : nullptr;
		auto* PS = PC ? PC->GetPlayerState<AProject_JPlayerState>() : nullptr;
		const int64 Epoch = PS ? Mode->GetOnlineEpoch(PS) : 0;
		if (Epoch <= 0 || !IsValid(Pawn) || !Home.NearEdge(Pawn->GetActorLocation())) continue;
		if (Samples.Num() >= MaxSamples) { bComplete = false; break; }
		if (!PublicActor(Pawn)) { bComplete = false; continue; }
		const bool bFighting = Combat(Pawn);
		if (bFighting) Exclusions.Add(Pawn->GetActorLocation());
		auto Row = Sample(Pawn->GetActorLocation(), bFighting ? 2 : 0);
		Row->SetStringField(TEXT("id"), UProject_JOnlineWorldSubsystem::GuidText(PS->GetCharacterId().Value));
		Row->SetStringField(TEXT("epoch"), LexToString(Epoch));
		Samples.Add(MakeShared<FJsonValueObject>(Row));
	}
	// Placed residents can exist on both workers. Only a live encounter's
	// original simulation owner may advertise its mobile NPCs.
	// Possession moves the Pawn's Owner to its AIController. The encounter's
	// active spawn reference remains definitive after that change.
	for (auto It = ActiveFields.CreateIterator(); It; ++It)
	{
		auto* Encounter = (*It).Get();
		if (!Encounter) { It.RemoveCurrent(); continue; }
		if (Encounter->bManagedDungeonSpawn ||
			!Mode->OwnsEncounterLocation(Encounter->GetActorLocation())) continue;
		auto* NPC = Encounter->GetActiveNPC();
		if (!IsValid(NPC) || !Home.NearEdge(NPC->GetActorLocation())) continue;
		if (Samples.Num() >= MaxSamples) { bComplete = false; break; }
		if (!PublicActor(NPC)) { bComplete = false; continue; }
		if (bEngagement) FieldOwners.Add(Encounter);
		Exclusions.Add(NPC->GetActorLocation());
		auto Row = Sample(NPC->GetActorLocation(), Combat(NPC) ? 3 : 1);
		Samples.Add(MakeShared<FJsonValueObject>(Row));
	}
	const int64 Seq = ++NextSequence;
	auto Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("worker"), UProject_JOnlineWorldSubsystem::GuidText(Incarnation));
	Body->SetStringField(TEXT("zone"), World->GetMapName());
	Body->SetNumberField(TEXT("channel"), Mode->GetOnlineChannelId());
	Body->SetStringField(TEXT("generation"), LexToString(Layout));
	Body->SetStringField(TEXT("seq"), LexToString(Seq));
	Body->SetBoolField(TEXT("complete"), bComplete);
	Body->SetNumberField(TEXT("combat_version"), 1);
	if (bEngagement) Body->SetBoolField(TEXT("pvp"), OpenPvP());
	Body->SetArrayField(TEXT("actors"), MoveTemp(Samples));

	InFlight = Seq;
	const double Started = FPlatformTime::Seconds();
	if (!UProject_JOnlineWorldSubsystem::Submit(World, TEXT("World"), bEngagement ? TEXT("Region_Engagement") : TEXT("Region_Boundary"), Body, FGuid::NewGuid(),
		[Weak = TWeakObjectPtr<ThisClass>(this), Started, Seq, Exclusions = MoveTemp(Exclusions), bComplete]
		(const TSharedPtr<FJsonObject>& Reply)
		{
			if (auto* Self = Weak.Get()) Self->Receive(Reply, Started, Seq, Exclusions, bComplete);
		}))
	{
		InFlight = 0;
		Grant = {};
	}
}

void UProject_JRegionBoundarySubsystem::Receive(const TSharedPtr<FJsonObject>& Response, double SentAt, int64 Sequence,
	const TArray<FVector>& LocalExclusions, bool bComplete)
{
	using namespace ProjectJ::MMO::Boundary;
	if (InFlight != Sequence) return;
	InFlight = 0;
	Grant = {};
	UWorld* World = GetWorld();
	auto* Mode = World ? World->GetAuthGameMode<AProject_JGameMode>() : nullptr;
	if (!Mode || !Response || Mode->IsRegionCutPending() || Mode->GetOnlineIncarnation() != Incarnation || Mode->IsServerDraining() ||
		!Mode->HasOnlineChannelLease() || World->bIsTearingDown || !Mode->OwnsEncounterLocation(FVector(Home.Min.X, Home.Min.Y, 0.))) return;
	FString Value;
	const TArray<TSharedPtr<FJsonValue>>* Accepted = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Peers = nullptr;
	bool bCurrent = false;
	if (!Response->TryGetStringField(TEXT("status"), Value)) return;
	if (Value == TEXT("FROZEN"))
	{
		Mode->ObserveFrozenRegion(SentAt, Layout);
		return;
	}
	if (Value != TEXT("OK") ||
		!Response->TryGetBoolField(TEXT("complete"), bCurrent) ||
		!Response->TryGetStringField(TEXT("seq"), Value) || Value != LexToString(Sequence) ||
		!Response->TryGetStringField(TEXT("generation"), Value) || Value != LexToString(Layout) ||
		!Response->TryGetArrayField(TEXT("accepted"), Accepted) || Accepted->Num() > MaxSamples ||
		!Response->TryGetArrayField(TEXT("peers"), Peers) || Peers->Num() > MaxNeighbors) return;
	FGrant Candidate;
	int32 CombatVersion = 0;
	const bool bPrepareEncounters = Response->TryGetNumberField(TEXT("combat_version"), CombatVersion) && CombatVersion == 1;
	for (const FVector& P : LocalExclusions) Candidate.Contacts.AddLocal(P);
	if (bPrepareEncounters)
	{
		const TArray<TSharedPtr<FJsonValue>>* Arrivals = nullptr;
		if (!Response->TryGetArrayField(TEXT("arrivals"), Arrivals) || Arrivals->Num() > MaxArrivals) return;
		for (const auto& Item : *Arrivals)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			FVector Position = FVector::ZeroVector;
			int32 TTL = 0;
			if (!Item || !Item->TryGetObject(Row) || !Row || !*Row ||
				!(*Row)->TryGetNumberField(TEXT("x"), Position.X) || !(*Row)->TryGetNumberField(TEXT("y"), Position.Y) ||
				!(*Row)->TryGetNumberField(TEXT("z"), Position.Z) || !(*Row)->TryGetNumberField(TEXT("ttl_ms"), TTL) ||
				TTL <= 0 || TTL > 800 || !Home.Contains(Position) || !Home.NearEdge(Position)) return;
			Candidate.Contacts.Observe(Position, 0, SentAt + TTL * .001);
		}
	}
	Candidate.Until = SentAt + .8;
	for (const auto& Entry : *Accepted)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FGuid Id;
		int64 Epoch = 0;
		if (!Entry || !Entry->TryGetObject(Row) || !Row || !*Row ||
			!(*Row)->TryGetStringField(TEXT("id"), Value) || !FGuid::Parse(Value, Id) || !Id.IsValid() ||
			!(*Row)->TryGetStringField(TEXT("epoch"), Value) || !LexTryParseString(Epoch, *Value) ||
			Epoch <= 0 || Candidate.Sessions.Contains(Id)) return;
		Candidate.Sessions.Add(Id, Epoch);
	}
	if (bEngagement)
	{
		int32 Version = 0;
		const TArray<TSharedPtr<FJsonValue>>* Rallies = nullptr;
		if (!bPrepareEncounters || !Response->TryGetNumberField(TEXT("engagement_version"), Version) || Version != 1 ||
			!Response->TryGetArrayField(TEXT("rallies"), Rallies) || Rallies->Num() > MaxSamples) return;
		Candidate.bEngagement = true;
		for (const auto& Entry : *Rallies)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			FVector Point = FVector::ZeroVector;
			FGuid Id;
			int64 Epoch = 0;
			int32 TTL = 0;
			if (!Entry || !Entry->TryGetObject(Row) || !Row || !*Row ||
				!(*Row)->TryGetStringField(TEXT("id"), Value) || !FGuid::Parse(Value, Id) || !Id.IsValid() ||
				!(*Row)->TryGetStringField(TEXT("epoch"), Value) || !LexTryParseString(Epoch, *Value) ||
				Epoch <= 0 || Candidate.Sessions.FindRef(Id) != Epoch || Candidate.Meetings.Contains(Id) ||
				!(*Row)->TryGetNumberField(TEXT("x"), Point.X) || !(*Row)->TryGetNumberField(TEXT("y"), Point.Y) ||
				!(*Row)->TryGetNumberField(TEXT("z"), Point.Z) || Point.ContainsNaN() ||
				!(*Row)->TryGetNumberField(TEXT("ttl_ms"), TTL) || TTL <= 0 || TTL > 400) return;
			Candidate.Meetings.Add(Id, FGrant::FMeeting{Point, SentAt + TTL * .001});
		}
	}
	TArray<FMarker> Markers;
	for (const auto& Peer : *Peers)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FRect Rect;
		int32 Remaining = 0;
		bool bFull = false;
		const TArray<TSharedPtr<FJsonValue>>* Actors = nullptr;
		if (!Peer || !Peer->TryGetObject(Row) || !Row || !*Row ||
			!(*Row)->TryGetNumberField(TEXT("min_x"), Rect.Min.X) || !(*Row)->TryGetNumberField(TEXT("max_x"), Rect.Max.X) ||
			!(*Row)->TryGetNumberField(TEXT("min_y"), Rect.Min.Y) || !(*Row)->TryGetNumberField(TEXT("max_y"), Rect.Max.Y) ||
			!Rect.Valid() || !(*Row)->TryGetNumberField(TEXT("ttl_ms"), Remaining) || Remaining <= 0 ||
			!(*Row)->TryGetBoolField(TEXT("complete"), bFull) ||
			!(*Row)->TryGetArrayField(TEXT("actors"), Actors) || Actors->Num() > MaxSamples) return;
		if (bComplete && bCurrent && bFull) Candidate.Neighbors.Add(Rect);
		Candidate.Until = FMath::Min(Candidate.Until, SentAt + Remaining * .001);
		for (const auto& Item : *Actors)
		{
			const TSharedPtr<FJsonObject>* Sample = nullptr;
			FMarker Marker;
			int32 Flags = 0;
			if (!Item || !Item->TryGetObject(Sample) || !Sample || !*Sample ||
				!(*Sample)->TryGetNumberField(TEXT("x"), Marker.Position.X) ||
				!(*Sample)->TryGetNumberField(TEXT("y"), Marker.Position.Y) ||
				!(*Sample)->TryGetNumberField(TEXT("z"), Marker.Position.Z) ||
				!(*Sample)->TryGetNumberField(TEXT("flags"), Flags) || Flags < 0 || Flags > 3 ||
				!Rect.NearEdge(Marker.Position)) return;
			Marker.Flags = static_cast<uint8>(Flags);
			Candidate.Contacts.Observe(Marker.Position, Marker.Flags,
				FMath::Min(SentAt + .8, SentAt + Remaining * .001), bPrepareEncounters && bFull);
			Markers.Add(Marker);
		}
	}
	const double Remaining = Candidate.Until - FPlatformTime::Seconds();
	Candidate.Contacts.Prepare();
	if (Remaining <= 0.)
	{
		// Fresh arrivals can still wake their home NPC even when another
		// peer expired in transit. Never publish an expired grant.
		Grant.Contacts = MoveTemp(Candidate.Contacts);
		return;
	}
	Grant = MoveTemp(Candidate);
	if (!Markers.IsEmpty()) SendVisible(Markers, Remaining);
}

void UProject_JRegionBoundarySubsystem::SendVisible(const TArray<FMarker>& Markers, double Remaining)
{
	using namespace ProjectJ::MMO::Boundary;
	UWorld* World = GetWorld();
	const auto* Mode = World->GetAuthGameMode<AProject_JGameMode>();
	const auto* Game = World->GetGameState();
	if (!Game || !Mode || Grant.Sessions.IsEmpty()) return;
	TArray<APlayerController*, TInlineAllocator<96>> Viewers;
	for (auto It = World->GetPlayerControllerIterator(); It; ++It)
	{
		auto* PC = It->Get();
		const auto* PS = PC ? PC->GetPlayerState<AProject_JPlayerState>() : nullptr;
		const int64 Epoch = PS ? Mode->GetOnlineEpoch(PS) : 0;
		if (Epoch > 0 && Grant.Sessions.FindRef(PS->GetCharacterId().Value) == Epoch && PC->GetPawn()) Viewers.Add(PC);
	}
	if (Viewers.IsEmpty()) return;
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Region_DistributeSight);
	const ProjectJ::BoundaryExchange::FSightIndex Index(Markers);
	int32 TraceBudget = Index.Budget;
	TArray<FMarker> Visible;
	Visible.Reserve(MaxVisible);
	int32 Count = 0;
	for (; Count < Viewers.Num() && TraceBudget > 0; ++Count)
	{
		auto* PC = Viewers[(FirstViewer + Count) % Viewers.Num()];
		auto* Bridge = PC->FindComponentByClass<UProject_JMMOClientBridgeComponent>();
		auto* Pawn = PC->GetPawn().Get();
		if (!Bridge || !Pawn || PC->GetViewTarget() != Pawn) continue;
		const FVector Eye = Pawn->GetPawnViewLocation();
		FCollisionQueryParams Query(SCENE_QUERY_STAT(ProjectJBoundarySight), false, Pawn);
		const int32 Share = Index.Share(TraceBudget, Viewers.Num() - Count);
		TraceBudget -= Index.Select(Eye, Share, Bridge->BoundarySightResume, Visible, [&](const FVector& Target)
		{
			return !World->LineTraceTestByChannel(Eye, Target, ECC_Visibility, Query);
		});
		if (!Visible.IsEmpty()) Bridge->ClientRegionBoundary(NextSequence, Game->GetServerWorldTimeSeconds() + Remaining, Visible);
	}
	FirstViewer = (FirstViewer + 1) % Viewers.Num();
}

void UProject_JMMOClientBridgeComponent::ClientRegionBoundary_Implementation(int64 Sequence, double ExpiresAt,
	const TArray<FProject_JBoundaryMarker>& Markers)
{
	const auto* State = GetWorld() ? GetWorld()->GetGameState() : nullptr;
	if (!State || Sequence <= BoundarySequence || Markers.Num() > ProjectJ::MMO::Boundary::MaxVisible ||
		Markers.ContainsByPredicate([](const auto& Marker)
			{ return Marker.Position.ContainsNaN() || Marker.Flags > 3; })) return;
	const double Remaining = ExpiresAt - State->GetServerWorldTimeSeconds();
	if (!FMath::IsFinite(Remaining) || Remaining <= 0. || Remaining > 1.) return;
	BoundarySequence = Sequence;
	BoundaryUntil = FPlatformTime::Seconds() + Remaining;
	BoundaryMarkers = Markers;
}

TConstArrayView<FProject_JBoundaryMarker> UProject_JMMOClientBridgeComponent::VisibleBoundaryMarkers() const
{
	if (FPlatformTime::Seconds() >= BoundaryUntil) return {};
	return BoundaryMarkers;
}
