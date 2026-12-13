#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "MMO/RegionBoundary.h"
#include "Network/Project_JMMOClientBridgeComponent.h"
#if WITH_EDITOR
#include "Combat/Project_JGameplayAbility_NPCAttack.h"
#include "AI/Project_JThreatComponent.h"
#include "GameFramework/Pawn.h"
#include "Components/BoxComponent.h"
#include "Components/Project_JNPCActivationComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Game/Project_JGameMode.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/ScopeExit.h"
#include "Network/Project_JRegionBoundarySubsystem.h"
#include "Network/Project_JBoundarySight.h"
#include "Project_JNPCCharacter.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TimerManager.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Project_JWorldEncounter.h"
#include "World/Project_JWorldEventRegistry.h"
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJRegionBoundaryGrantTest, "ProjectJ.MMO.Region.BoundaryGrant",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJRegionBoundaryGrantTest::RunTest(const FString&)
{
	using namespace ProjectJ::MMO::Boundary;
	const FRect West{{-1000., -1000.}, {0., 1000.}};
	const FRect East{{0., -500.}, {1000., 500.}};
	const FRect North{{-1000., 1000.}, {0., 1500.}};
	const FRect Corner{{0., 1000.}, {1000., 1500.}};
	const FVector Safe(-200., 0., 100.);
	const FVector Across(125., 0., 100.);
	TestTrue(TEXT("Inside the shared span"), West.Allows(East, Across, Safe));
	TestTrue(TEXT("Positive side includes the exact edge"), West.Allows(East, FVector(0., 0., 100.), Safe));
	TestTrue(TEXT("Return across negative edge"), East.Allows(West, Safe, Across));
	const FRect ShiftedWest{{-10000., -5000.}, {-100., 5000.}};
	const FRect ShiftedEast{{-100., -5000.}, {10000., 5000.}};
	const FVector ReturnFrom(100., 0., 100.);
	TestTrue(TEXT("Negative full-depth endpoint remains connected"),
		ShiftedEast.Allows(ShiftedWest, FVector(-350., 0., 100.), ReturnFrom));
	TestFalse(TEXT("Beyond the shifted boundary requires a ticket even within excursion range"),
		ShiftedEast.Allows(ShiftedWest, FVector(-500., 0., 100.), ReturnFrom));
	TestTrue(TEXT("Y edge"), West.Allows(North, FVector(-10., 1100., 0.), FVector(-10., 900., 0.)));
	TestFalse(TEXT("No corner hops"), West.Allows(Corner, FVector(100., 1100., 0.), FVector(-10., 900., 0.)));
	TestFalse(TEXT("No extension of the shared span"), West.Allows(East, FVector(1., 500., 100.), Safe));
	TestFalse(TEXT("Deeper travel keeps the ticket path"), West.Allows(East, FVector(Depth, 0., 100.), Safe));
	TestFalse(TEXT("Reject long teleports"), West.Allows(East, Across, FVector(-990., 0., 100.)));
	TestFalse(TEXT("Reject invalid recovery point"), West.Allows(East, Across, Across));

	// A full set of viewpoints must all get a chance in the same exchange.
	using ProjectJ::BoundaryExchange::FSightIndex;
	for (int32 N = 1; N <= MaxSamples; ++N)
	{
		int32 Left = FSightIndex::Budget;
		for (int32 I = 0; I < N; ++I)
		{
			const int32 Part = FSightIndex::Share(Left, N - I);
			if (Part < 1 || Part > MaxVisible || Part > Left)
			{
				AddError(TEXT("Per-viewer sight allocation starved a viewer or exceeded the trace budget"));
				return false;
			}
			Left -= Part;
		}
	}
	TArray<FProject_JBoundaryMarker> Markers;
	for (int32 I = 80; I >= 1; --I)
		Markers.AddDefaulted_GetRef().Position = FVector(I * -100., 0., -40.);
	Markers.AddDefaulted_GetRef().Position = FVector(0., 0., 3000.);
	const FSightIndex Sight(Markers);
	TArray<FProject_JBoundaryMarker> Seen;
	uint8 Cursor = 0;
	const auto Clear = [](const FVector&) { return true; };
	int32 Visits = 0;
	TestEqual(TEXT("Occluded nearest uses exactly one trace"), Sight.Select(FVector::ZeroVector, 1, Cursor, Seen,
		[&](const FVector& P) { ++Visits; return P.X != -100.; }), 1);
	TestTrue(TEXT("No disclosure through cover"), Seen.IsEmpty() && Visits == 1 && Cursor == 1);
	Sight.Select(FVector::ZeroVector, 1, Cursor, Seen, Clear);
	TestTrue(TEXT("Next exchange can see around a blocked nearest"), Seen.Num() == 1 && Seen[0].Position.X == -200. && Cursor == 0);
	TestEqual(TEXT("Per-view maximum even with excess quota"), Sight.Select(FVector::ZeroVector, 99, Cursor, Seen, Clear), MaxVisible);
	TestTrue(TEXT("Nearest contacts win independent of peer order"), Seen.Num() == MaxVisible &&
		Seen[0].Position.X == -100. && Seen.Last().Position.X == -1200.);
	TestEqual(TEXT("Empty neighborhood consumes no quota"), Sight.Select(FVector(3000.,0.,0.), 1, Cursor, Seen, Clear), 0);
	TestTrue(TEXT("Previous viewer output cleared"), Seen.IsEmpty());

	// Compare the sorted query to the straight scan on either axis, on the
	// inclusive boundary, across floors, and after invalidating a prepared set.
	for (const int32 Axis : {0, 1})
	{
		FContacts Scan;
		for (int32 I = -380; I < 380; ++I)
		{
			FVector Position(0., 0., (I % 5) * 400.);
			Position[Axis] = double(I) * 375.;
			if (I % 5 == 0) Scan.AddLocal(Position);
			else Scan.Observe(Position, uint8(I & 3), I % 3 == 0 ? 3. : 2., I % 7 != 0);
		}
		FContacts Sorted = Scan;
		Sorted.Prepare();
		const FRect Band{{-500000., -500000.}, {500000., 500000.}};
		bool bEquivalent = true;
		for (int32 I = -390; I <= 390; ++I)
		{
			FVector P(0., 0., double(I % 4) * 160.);
			P[Axis] = double(I) * 375.;
			P[1 - Axis] = I % 2 == 0 ? ExclusionRadius : 750.01;
			FRect Edge = Band;
			Edge.Min[1 - Axis] = 0.;
			bEquivalent &= Scan.Blocks(P, false) == Sorted.Blocks(P, false);
			bEquivalent &= Scan.Blocks(P, true) == Sorted.Blocks(P, true);
			bEquivalent &= Scan.IsNearby(Edge, P, 1100., 2.) == Sorted.IsNearby(Edge, P, 1100., 2.);
		}
		TestTrue(TEXT("Both axes preserve local, remote, floor and TTL tests"), bEquivalent);
		FVector Far(0., 0., 100.);
		Far[Axis] = -200000.;
		Sorted.Observe(Far, 0, 9., false);
		TestTrue(TEXT("Append invalidates sort and incomplete contacts still block a fight"), Sorted.Blocks(Far, true));
		FRect Edge = Band;
		Edge.Min[1 - Axis] = 0.;
		TestFalse(TEXT("Incomplete contact does not wake AI"), Sorted.IsNearby(Edge, Far, 100., 1.));
		Sorted.Prepare();
		TestTrue(TEXT("Rebuilt range includes the new minimum"), Sorted.Blocks(Far, false));
	}

	FGrant Permission;
	Permission.Until = 9.;
	Permission.Neighbors.Add(East);
	const FGuid Actor = FGuid::NewGuid();
	TestFalse(TEXT("No grant for a pending transfer"), Permission.Allows(West, Across, Safe, Actor, 7, 8.));
	Permission.Sessions.Add(Actor, 7);
	TestTrue(TEXT("Current worker retains the player's session"), Permission.Allows(West, Across, Safe, Actor, 7, 8.));
	TestFalse(TEXT("Another incarnation of the player cannot reuse it"), Permission.Allows(West, Across, Safe, Actor, 8, 8.));
	TestFalse(TEXT("Missing updates expire without an explicit cancellation"), Permission.Allows(West, Across, Safe, Actor, 7, 9.));
	Permission.Contacts.AddLocal(Across + FVector(0., 100., 0.));
	TestFalse(TEXT("Combat or encounter activity blocks overlap"), Permission.Allows(West, Across, Safe, Actor, 7, 8.));
	Permission.Contacts = {};
	Permission.Contacts.Observe(Across + FVector(800., 0., 0.), 1, 9.);
	TestFalse(TEXT("A prepared NPC requires ordinary ticket travel before local combat"),
		Permission.Allows(West, Across, Safe, Actor, 7, 8.));
	Permission.Contacts = {};
	Permission.Neighbors.Reset();
	TestFalse(TEXT("No grant with missing neighbors"), Permission.Allows(West, Across, Safe, Actor, 7, 8.));
	const auto* RPC = UProject_JMMOClientBridgeComponent::StaticClass()->FindFunctionByName(
		GET_FUNCTION_NAME_CHECKED(UProject_JMMOClientBridgeComponent, ClientRegionBoundary));
	TestTrue(TEXT("Markers are transient server to client data"),
		RPC && RPC->HasAnyFunctionFlags(FUNC_NetClient) && !RPC->HasAnyFunctionFlags(FUNC_NetReliable | FUNC_NetServer));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJBoundaryEngagementTest, "ProjectJ.MMO.Region.BoundaryEngagement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJBoundaryEngagementTest::RunTest(const FString&)
{
	using namespace ProjectJ::MMO::Boundary;
	const FRect East{{0.,-2000.},{3000.,2000.}};
	const FRect West{{-3000.,-2000.},{0.,2000.}};
	const FGuid Actor = FGuid::NewGuid();
	FGrant Grant;
	Grant.Until = 3.;
	Grant.Sessions.Add(Actor, 7);
	Grant.Neighbors.Add(West);
	const FVector Approach(30.,0.,100.);
	const FVector Previous(90.,0.,100.);
	const FVector Rival(-200.,0.,100.);
	FVector Landing = FVector::ZeroVector;
	Grant.Meetings.Add(Actor,FGrant::FMeeting{Rival,2.});
	TestFalse(TEXT("Disabled by default"),Grant.ProjectMeeting(East,Approach,Previous,Actor,7,1.,Landing));
	Grant.bEngagement = true;
	TestFalse(TEXT("An idle player stays on their worker"),Grant.ProjectMeeting(East,Approach,Approach,Actor,7,1.,Landing));
	TestFalse(TEXT("No forced retreat"),Grant.ProjectMeeting(East,Approach,FVector(5.,0.,100.),Actor,7,1.,Landing));
	TestFalse(TEXT("Stale invitation"),Grant.ProjectMeeting(East,Approach,Previous,Actor,7,2.,Landing));
	TestFalse(TEXT("Reconnected session"),Grant.ProjectMeeting(East,Approach,Previous,Actor,8,1.,Landing));
	TestTrue(TEXT("Project only one actual step across the shared edge"),
		Grant.ProjectMeeting(East,Approach,Previous,Actor,7,1.,Landing) && Landing.Equals(FVector(-30.,0.,100.)));
	TestTrue(TEXT("The original worker may retain an admitted fight"),Grant.AllowsCombat(East,Landing,Approach,Actor,7,1.));
	TestFalse(TEXT("No deep extension"),Grant.AllowsCombat(East,FVector(-350.,0.,100.),Approach,Actor,7,1.));
	Grant.Contacts.Observe(Rival, 2, 3.);
	TestFalse(TEXT("A foreign simulation cannot join the same fight"),Grant.AllowsCombat(East,Landing,Approach,Actor,7,1.));
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJBoundaryEncounterTest, "ProjectJ.MMO.Region.BoundaryEncounter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJBoundaryEncounterTest::RunTest(const FString&)
{
	using namespace ProjectJ::MMO::Boundary;
	const FRect East{{0., -2000.}, {3000., 2000.}};
	const FVector Origin(600., 0., 100.);
	const FVector Player(-100., 0., 100.);
	FContacts Contacts;
	Contacts.Observe(Player, 1, 4.);
	Contacts.Observe(Player, 3, 4.);
	TestFalse(TEXT("NPCs never wake one another"), Contacts.IsNearby(East, Origin, 1200., 2.));
	Contacts.Observe(Player, 2, 4.);
	TestTrue(TEXT("A live player wakes the owning side"), Contacts.IsNearby(East, Origin, 1200., 2.));
	TestFalse(TEXT("Stale contact"), Contacts.IsNearby(East, Origin, 1200., 4.));
	TestFalse(TEXT("Foreign spawn"), Contacts.IsNearby(East, Player, 1200., 2.));
	TestFalse(TEXT("Small authored radius"), Contacts.IsNearby(East, Origin, 600., 2.));
	TestFalse(TEXT("Limited across floors"), Contacts.IsNearby(East, Origin + FVector(0., 0., 2000.), 50000., 2.));

	const TStrongObjectPtr<UGameInstance> Instance(NewObject<UGameInstance>(GEngine));
	Instance->InitializeStandalone();
	UWorld* World = Instance->GetWorld();
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::LevelTransition);
		Instance->Shutdown(); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
	};
	FURL URL;
	URL.AddOption(TEXT("game=/Script/Project_J.Project_JNetworkLoadGameMode"));
	if (!World->SetGameMode(URL)) return false;
	auto* Ground = World->SpawnActor<AActor>();
	auto* Floor = NewObject<UBoxComponent>(Ground);
	Ground->SetRootComponent(Floor);
	Ground->AddInstanceComponent(Floor);
	Floor->SetBoxExtent(FVector(5000., 5000., 50.));
	Floor->SetMobility(EComponentMobility::Static);
	Floor->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Floor->SetCollisionObjectType(ECC_WorldStatic);
	Floor->SetCollisionResponseToAllChannels(ECR_Block);
	Ground->SetActorLocation(FVector(0., 0., -50.));
	Floor->RegisterComponent();
	const TStrongObjectPtr<UProject_JNPCActivationDefinition> Definition(NewObject<UProject_JNPCActivationDefinition>());
	Definition->AttackAbility = UProject_JGameplayAbility_NPCAttack::StaticClass();
	auto* Encounter = World->SpawnActor<AProject_JWorldEncounter>();
	Encounter->EncounterId = TEXT("Boundary.Ordinary");
	Encounter->SetActorLocation(Origin);
	Encounter->ActivationRadius = 1200.f;
	Encounter->NPCClass = AProject_JNPCCharacter::StaticClass();
	Encounter->CombatDefinition = Definition.Get();
	World->InitializeActorsForPlay(URL);
	World->GetWorldSettings()->NotifyBeginPlay();
	World->GetWorldSettings()->NotifyMatchStarted();
	auto* Mode = World->GetAuthGameMode<AProject_JGameMode>();
	auto* Boundary = World->GetSubsystem<UProject_JRegionBoundarySubsystem>();
	if (!Mode || !Boundary) return false;
	Mode->bOnlineRegionWorker = true;
	Mode->OnlineRegion.Emplace();
	Mode->OnlineRegion->Min = East.Min;
	Mode->OnlineRegion->Max = East.Max;
	Mode->OnlineIncarnation = FGuid::NewGuid();
	Mode->OnlineChannelLeaseDeadline = FPlatformTime::Seconds() + 30.;
	Boundary->Home = East;
	Boundary->Layout = Mode->RegionGeneration = 1;
	const double Stamp = FPlatformTime::Seconds();
	const double Deadline = Mode->OnlineChannelLeaseDeadline;
	Mode->NextOnlineHeartbeat = Stamp + 5.;
	Mode->LastHeartbeatDispatch = Stamp - 1.;
	Mode->ObserveFrozenRegion(Stamp, 0);
	Mode->ObserveFrozenRegion(Stamp - 1.1, 1);
	TestEqual(TEXT("Wrong generation and expired hints ignored"), Mode->NextOnlineHeartbeat, Stamp + 5.);
	auto Frozen = MakeShared<FJsonObject>();
	Frozen->SetStringField(TEXT("status"), TEXT("FROZEN"));
	Boundary->Incarnation = Mode->OnlineIncarnation;
	Boundary->InFlight = 6;
	Boundary->Receive(Frozen, Stamp, 6, {}, true);
	TestTrue(TEXT("Authenticated freeze wakes renewal"), Mode->NextOnlineHeartbeat < Stamp + .25);
	TestTrue(TEXT("A hint never grants a lease or changes the owner"), Mode->OnlineChannelLeaseDeadline == Deadline &&
		!Mode->IsRegionCutPending() && Mode->RegionGeneration == 1 && Mode->OnlineRegion->Min == East.Min);
	Mode->LastHeartbeatDispatch = Stamp;
	Mode->NextOnlineHeartbeat = Stamp + 5.;
	Mode->ObserveFrozenRegion(Stamp, 1);
	TestEqual(TEXT("Duplicate hint respects the minimum dispatch interval"), Mode->NextOnlineHeartbeat, Stamp + .25);
	World->GetTimerManager().SetTimer(Boundary->Timer, FTimerDelegate::CreateLambda([]{}), 30.f, false);
	const FString Packet = TEXT(R"({"status":"OK","complete":true,"seq":"7","generation":"1","accepted":[],"peers":[],"combat_version":1,"arrivals":[{"x":70,"y":0,"z":100,"ttl_ms":800}]})");
	TSharedPtr<FJsonObject> Reply;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Packet), Reply)) return false;
	Boundary->InFlight = 7;
	Boundary->Receive(Reply, FPlatformTime::Seconds() - 1., 7, {}, true);
	TestFalse(TEXT("Late HTTP samples cannot wake the encounter"), Boundary->HasFieldInterest(Origin, 1200.));
	Boundary->InFlight = 7;
	Boundary->Receive(Reply, FPlatformTime::Seconds(), 7, {}, true);
	TestTrue(TEXT("Pending arrival is consumed by the destination"), Boundary->HasFieldInterest(Origin, 1200.));
	Boundary->Receive(nullptr, 0., 6, {}, true);
	TestTrue(TEXT("Stale callback cannot discard a new observation"), Boundary->HasFieldInterest(Origin, 1200.));
	// Keep this fixture independent of editor load latency after checking the
	// actual packet expiry. No player or remote AI proxy is spawned.
	Boundary->Grant.Contacts.Observe(Player, 0, FPlatformTime::Seconds() + 20.);
	bool bKnown = false, bRemote = false;
	TestTrue(TEXT("Only remote demand is present"), Encounter->HasActivationDemand(bKnown, &bRemote) && bKnown && bRemote);
	Mode->PendingRegionCut = FGuid::NewGuid();
	TestFalse(TEXT("Cut freezes speculative admission"), Encounter->HasActivationDemand(bKnown));
	Mode->PendingRegionCut.Invalidate();
	Encounter->bTriggerDungeonClearOnDefeat = true;
	TestFalse(TEXT("No dungeon or boss side effects"), Encounter->HasActivationDemand(bKnown));
	Encounter->bTriggerDungeonClearOnDefeat = false;
	Encounter->UpdateEncounter();
	if (!TestTrue(TEXT("Real registry preparation"), Encounter->PreparationToken != 0)) return false;
	// Both dependencies are resident. Drive completion twice to simulate a stale callback.
	const uint64 Token = Encounter->PreparationToken;
	Encounter->CompletePreparation(Token);
	Encounter->CompletePreparation(Token);
	// This test drives the callback directly. Mirror the registry removing
	// its owner reservation when it dispatches a completed preparation.
	auto* Registry = World->GetSubsystem<UProject_JWorldEventRegistry>();
	if (!Registry) return false;
	Registry->ReleasePreparation(Token, Encounter);
	auto* Active = Encounter->GetActiveNPC();
	TestTrue(TEXT("Exactly one home-owned native AI is prepared without a proxy player"),
		Active && Active->HasCombatActions() && Encounter->SpawnRevision == 1 && Encounter->bBoundaryOnlySpawn);
	if (!Active || !Active->GetThreatComponent()) return false;
	auto Expanded = *Mode->OnlineRegion;
	Expanded.Min.X = -600.;
	auto Shrunk = *Mode->OnlineRegion;
	Shrunk.Min.X = 900.;
	TestFalse(TEXT("An active origin cannot leave its worker"), Mode->CanHoldRegionCut(*Mode->OnlineRegion, Shrunk));
	Boundary->Grant.Contacts = {};
	Encounter->UpdateEncounter();
	TestFalse(TEXT("Cooldown still fences a discarded preparation"), Encounter->CanRelinquishRegionOrigin());
	Encounter->UpdateEncounter();
	TestTrue(TEXT("Retired unused preparation can yield without resetting its serial"),
		Encounter->SpawnRevision == 1 && Encounter->CanRelinquishRegionOrigin() &&
		Mode->CanHoldRegionCut(*Mode->OnlineRegion, Shrunk));
	Boundary->Grant.Contacts.Observe(Player, 0, FPlatformTime::Seconds() + 20.);
	Encounter->UpdateEncounter();
	const uint64 NextToken = Encounter->PreparationToken;
	if (!TestTrue(TEXT("New observation owns a fresh preparation"), NextToken && NextToken != Token)) return false;
	Encounter->CompletePreparation(NextToken);
	Registry->ReleasePreparation(NextToken, Encounter);
	Active = Encounter->GetActiveNPC();
	if (!TestTrue(TEXT("Reactivation publishes a different serial"), Active && Active->GetThreatComponent() && Encounter->SpawnRevision == 2)) return false;
	auto* Target = World->SpawnActor<APawn>();
	auto* TargetRoot = NewObject<USceneComponent>(Target);
	Target->SetRootComponent(TargetRoot);
	Target->AddInstanceComponent(TargetRoot);
	TargetRoot->RegisterComponent();
	Target->SetActorLocation(Player);
	const FGuid Character = FGuid::NewGuid();
	Boundary->bEngagement = true;
	TestTrue(TEXT("Activation published to boundary index"), Boundary->ActiveFields.Contains(Encounter));
	Boundary->SetFieldActive(*Encounter, true);
	TestEqual(TEXT("Duplicate activation cannot duplicate a sample"), Boundary->ActiveFields.Num(), 1);
	Boundary->FieldOwners.Add(Encounter);
	Active->GetThreatComponent()->AddDamageThreat(Target, Character, 5.);
	TestTrue(TEXT("Native NPC threat keeps the original pursuit"), Boundary->HasLocalOpponent(Target));
	const FVector BeforePursuit = Active->GetActorLocation();
	Active->SetActorLocation(FVector(-350.,0.,100.), false, nullptr, ETeleportType::TeleportPhysics);
	TestFalse(TEXT("Unregistered visitor still prevents expansion"), Mode->CanHoldRegionCut(*Mode->OnlineRegion, Expanded));
	Target->SetActorLocation(FVector(100.,0.,100.));
	TestTrue(TEXT("Expansion does not force a local pursuer to change owner"),
		Active->GetActorLocation().X < 0. && Mode->CanHoldRegionCut(*Mode->OnlineRegion, Expanded) &&
		Encounter->GetActiveNPC() == Active && Active->GetThreatComponent()->GetThreatValue(Target) == 5.);
	TestFalse(TEXT("Shrinking cannot give that pawn away"), Mode->CanHoldRegionCut(Expanded, *Mode->OnlineRegion));
	Target->SetActorLocation(Player);
	Active->SetActorLocation(BeforePursuit, false, nullptr, ETeleportType::TeleportPhysics);
	Boundary->Grant.bEngagement = true;
	Boundary->Grant.Until = FPlatformTime::Seconds()+10.;
	Boundary->Grant.Sessions.Add(Character, 8);
	Boundary->Grant.Neighbors.Add(FRect{{-2000.,-2000.},{0.,2000.}});
	TestFalse(TEXT("Position alone does not grant a hit"), Boundary->CanCommitCombat(Target, Character, 8));
	Boundary->CombatHolds.Add(Character, UProject_JRegionBoundarySubsystem::FCombatHold{Target,FVector(80.,0.,100.),8,FPlatformTime::Seconds()+10.});
	TestFalse(TEXT("The inbound reservation from the previous exchange blocks even a valid hold"),
		Boundary->CanCommitCombat(Target, Character, 8));
	// The next complete frame replaces the arrival list after ticket consumption.
	const FString ClearPacket = FString::Printf(TEXT(R"({"status":"OK","complete":true,"seq":"8","generation":"1","accepted":[{"id":"%s","epoch":"8"}],"peers":[{"min_x":-2000,"min_y":-2000,"max_x":0,"max_y":2000,"ttl_ms":800,"complete":true,"actors":[]}],"combat_version":1,"arrivals":[],"engagement_version":1,"rallies":[]})"),
		*Character.ToString(EGuidFormats::DigitsWithHyphensLower));
	TSharedPtr<FJsonObject> Next;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ClearPacket), Next)) return false;
	Boundary->InFlight = 8;
	Boundary->Receive(Next, FPlatformTime::Seconds(), 8, {}, true);
	TestTrue(TEXT("A completed exchange retires the arrival"), Boundary->Grant.Contacts.IsEmpty());
	TestEqual(TEXT("The replacement frame supplies the adjacent owner"), Boundary->Grant.Neighbors.Num(), 1);
	TestTrue(TEXT("One leased target is eligible"), Boundary->CanCommitCombat(Target, Character, 8));
	TestFalse(TEXT("Replacement cannot inherit a hit"), Boundary->CanCommitCombat(Target, Character, 9));
	TestTrue(TEXT("No extra threat or contribution is synthesized"), Active->GetThreatComponent()->GetThreatValue(Target) == 5.);
	Active->GetThreatComponent()->RemoveFromActiveAggro(Target);
	TestFalse(TEXT("Retired pursuit"), Boundary->HasLocalOpponent(Target));
	Mode->OnlineChannelLeaseDeadline = 0.;
	TestFalse(TEXT("Expired worker cannot commit"), Boundary->CanCommitCombat(Target, Character, 8));
	Encounter->UpdateEncounter();
	TestNull(TEXT("Lease loss retires speculative AI"), Encounter->GetActiveNPC());
	TestFalse(TEXT("Inactive encounter removed from the index"), Boundary->ActiveFields.Contains(Encounter));
	TestTrue(TEXT("Prior remote pursuit is invalidated immediately"), Boundary->FieldOwners.IsEmpty());
	TestTrue(TEXT("No respawn penalty for an unused admission"), Encounter->NextSpawnServerTime <= World->GetTimeSeconds());
	TestFalse(TEXT("No defeat settlement on retirement"), Encounter->Phase == EProject_JEncounterPhase::SettlingRewards);
	Encounter->UpdateEncounter();
	TestTrue(TEXT("Prior contribution keeps an otherwise dormant origin pinned after aggro loss"),
		Encounter->Phase == EProject_JEncounterPhase::Dormant && !Encounter->CanRelinquishRegionOrigin());
	Encounter->Destroy();
	return true;
}
#endif
#endif
