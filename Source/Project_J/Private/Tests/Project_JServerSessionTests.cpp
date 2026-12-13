#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Player.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/WorldSettings.h"
#include "Game/Project_JGameMode.h"
#include "Game/Project_JPlayerState.h"
#include "World/Project_JWorldEncounter.h"
#include "Project_JNPCCharacter.h"
#include "Testing/Project_JNetworkLoadFixture.h"
#include "Components/Project_JCommandBudgetComponent.h"
#include "Combat/Project_JCombatQueryTypes.h"
#include "Network/Project_JMMOClientBridgeComponent.h"
#include "Project_JAbilitySystemComponent.h"
#include "Combat/Project_JGameplayAbility_Sprint.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJRegionCheckpointTest, "ProjectJ.MMO.ServerSession.RegionCheckpointOrdering",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJRegionCheckpointTest::RunTest(const FString&)
{
    const TStrongObjectPtr<UGameInstance> Instance(NewObject<UGameInstance>(GEngine));
    Instance->InitializeStandalone();
    UWorld* World = Instance->GetWorld();
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::LevelTransition);
        Instance->Shutdown(); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
    };
    FURL URL; URL.AddOption(TEXT("game=/Script/Project_J.Project_JNetworkLoadGameMode"));
    if (!World->SetGameMode(URL)) return false;
    World->InitializeActorsForPlay(URL);
    World->GetWorldSettings()->NotifyBeginPlay();
    auto* Mode = World->GetAuthGameMode<AProject_JGameMode>();
    auto* PC = World->SpawnActor<APlayerController>();
    if (!Mode || !PC) return false;
    const FGuid ActorId = FGuid::NewGuid();
    auto& Sample = Mode->RegionPlayers.Add(PC);
    Sample.Character = ActorId;
    Sample.Epoch = 3;
    Mode->QueueRegionCheckpoint(Sample, false);
    TestFalse(TEXT("Stationary sessions stay idle"), Mode->HasPendingRegionCheckpoints());
    Sample.Checkpoint.SetLocation(FVector(100., 0., 0.));
    Mode->QueueRegionCheckpoint(Sample, false);
    auto* Periodic = Mode->RegionWrites.Find(ActorId);
    if (!Periodic) return false;
    Mode->RegionFlights.Add(Periodic->Key, AProject_JGameMode::FRegionFlight{ActorId, Periodic->QueuedAt, Periodic->Position.GetLocation()});
    Periodic->Attempts = 1;
    const FGuid OldKey = Periodic->Key;
    const int64 OldSeq = Periodic->Sequence;
    Sample.Checkpoint.SetLocation(FVector(200., 0., 0.));
    Mode->LeaveRegion(PC);
    auto* Final = Mode->RegionWrites.Find(ActorId);
    if (!Final || !TestTrue(TEXT("Logout supersedes in-flight sample"), Final->Sequence > OldSeq && Final->Key != OldKey)) return false;
    const FGuid FinalKey = Final->Key;
    const auto Reply = MakeShared<FJsonObject>();
    Reply->SetStringField(TEXT("status"), TEXT("OK"));
    Reply->SetStringField(TEXT("checkpoint_seq"), LexToString(OldSeq));
    Reply->SetStringField(TEXT("checkpoint_time"), TEXT("1700000000"));
    TestEqual(TEXT("Superseded transport and queued logout both count"), Mode->GetRegionCheckpointStats().Pending, 2);
    Mode->CompleteRegionCheckpoint(FGuid::NewGuid(), OldKey, Reply);
    TestEqual(TEXT("Wrong character cannot release the occupied slot"), Mode->RegionFlights.Num(), 1);
    TArray<FGuid> Busy;
    while (Mode->RegionFlights.Num() < Mode->MaxRegionFlights)
    {
        const FGuid K = FGuid::NewGuid();
        Busy.Add(K);
        Mode->RegionFlights.Add(K, AProject_JGameMode::FRegionFlight{ActorId, Final->QueuedAt, Final->Position.GetLocation()});
    }
    Mode->PumpRegionCheckpoints(FPlatformTime::Seconds());
    TestEqual(TEXT("Superseded HTTP requests still enforce the transport limit"), Final->Attempts, 0);
    for (const FGuid& K : Busy) Mode->CompleteRegionCheckpoint(ActorId, K, nullptr);
    Mode->CompleteRegionCheckpoint(ActorId, OldKey, Reply);
    TestEqual(TEXT("Stale completion frees exactly one slot, preserving logout"), Mode->GetRegionCheckpointStats().Pending, 1);
    Mode->RegionFlights.Add(FinalKey, AProject_JGameMode::FRegionFlight{ActorId, Final->QueuedAt, Final->Position.GetLocation()});
    Final->Attempts = 1;
    Mode->CompleteRegionCheckpoint(ActorId, FinalKey, Reply);
    if (!TestTrue(TEXT("Wrong echoed sequence cannot clear the final write"), Mode->HasPendingRegionCheckpoints())) return false;
    TestEqual(TEXT("Failed ACK counted"), Mode->GetRegionCheckpointStats().FailedAttempts, int64(1));
    TestFalse(TEXT("Retry released from in-flight state"), Mode->RegionFlights.Contains(FinalKey));
    Reply->SetStringField(TEXT("checkpoint_seq"), LexToString(Final->Sequence));
    Mode->RegionFlights.Add(FinalKey, AProject_JGameMode::FRegionFlight{ActorId, Final->QueuedAt, Final->Position.GetLocation()});
    ++Final->Attempts;
    Mode->CompleteRegionCheckpoint(ActorId, FinalKey, Reply);
    Mode->CompleteRegionCheckpoint(ActorId, FinalKey, Reply);
    TestFalse(TEXT("Drain can finish after ACK"), Mode->HasPendingRegionCheckpoints());
    TestEqual(TEXT("Duplicate ACK ignored"), Mode->GetRegionCheckpointStats().Confirmed, int64(1));
    TestEqual(TEXT("Commit time comes from DB"), Mode->GetRegionCheckpointStats().LastConfirmedUnixSeconds, int64(1700000000));

    // Exercise the same lease decoder and hold used by the live heartbeat.
    // Keep this artificial strip well away from the fixture's spawn.
    Mode->bOnlineRegionWorker = true;
    Mode->OnlineChannelLeaseDeadline = FPlatformTime::Seconds() + 30.;
    const auto Bounds = MakeShared<FJsonObject>();
    Bounds->SetStringField(TEXT("zone_id"), World->GetMapName());
    Bounds->SetNumberField(TEXT("channel_id"), Mode->GetOnlineChannelId());
    Bounds->SetNumberField(TEXT("layout_generation"), 0);
    Bounds->SetNumberField(TEXT("min_x"), 100000.);
    Bounds->SetNumberField(TEXT("max_x"), 102000.);
    Bounds->SetNumberField(TEXT("min_y"), -1000.);
    Bounds->SetNumberField(TEXT("max_y"), 1000.);
    Bounds->SetNumberField(TEXT("spawn_x"), 100500.);
    Bounds->SetNumberField(TEXT("spawn_y"), 0.);
    Bounds->SetNumberField(TEXT("spawn_z"), 0.);
    Bounds->SetNumberField(TEXT("spawn_yaw"), 0.);
    Reply->SetObjectField(TEXT("region"), Bounds);
    const FVector Strip(101500., 0., 0.);
    const auto Proposal = MakeShared<FJsonObject>();
    Proposal->SetStringField(TEXT("id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens));
    Proposal->SetNumberField(TEXT("min_x"), 100000.);
    Proposal->SetNumberField(TEXT("max_x"), 101000.);
    Proposal->SetNumberField(TEXT("min_y"), -1000.);
    Proposal->SetNumberField(TEXT("max_y"), 1000.);
    Reply->SetObjectField(TEXT("live_probe"), Proposal);
    TestTrue(TEXT("Pressure monitoring leaves the original authority and normal travel intact"),
        Mode->ReadRegionLease(*Reply) && Mode->RegionProbeId.IsValid() && !Mode->IsRegionCutPending()
        && Mode->OwnsEncounterLocation(Strip));
    if (!Mode->OnlineRegion.IsSet() || !Mode->RegionProbeBounds.IsSet()) return false;
    const FTransform Origin(Strip);
    auto* Event = World->SpawnActorDeferred<AProject_JWorldEncounter>(AProject_JWorldEncounter::StaticClass(), Origin);
    if (!Event) return false;
    Event->EncounterId = TEXT("ServerSession.RegionShift.Origin");
    Event->NPCClass = AProject_JNPCCharacter::StaticClass();
    Event->FinishSpawning(Origin);
    TestTrue(TEXT("Ordinary dormant origin has no runtime state to transfer"),
        Mode->CanHoldRegionCut(*Mode->OnlineRegion, *Mode->RegionProbeBounds));
    Event->bDailyBoss = true;
    TestFalse(TEXT("Daily occurrence claims stay on their existing owner"),
        Mode->CanHoldRegionCut(*Mode->OnlineRegion, *Mode->RegionProbeBounds));
    Event->bDailyBoss = false;
    Event->SpawnRevision = 1;
    TestFalse(TEXT("A prior spawn blocks origin migration even after returning to dormant"),
        Mode->CanHoldRegionCut(*Mode->OnlineRegion, *Mode->RegionProbeBounds));
    Event->Destroy();
    Reply->RemoveField(TEXT("live_probe"));
    const TArray<TSharedPtr<FJsonValue>> RecoveryIds{
        MakeShared<FJsonValueString>(ActorId.ToString(EGuidFormats::DigitsWithHyphens))};
    Proposal->SetArrayField(TEXT("recoveries"), RecoveryIds);
    Reply->SetObjectField(TEXT("live_cut"), Proposal);
    Mode->RegionPlayers.Add(PC).Character = ActorId;
    TestTrue(TEXT("An active identity cannot be silently reassigned as an offline recovery point"),
        Mode->ReadRegionLease(*Reply) && !Mode->RegionProbeId.IsValid()
        && !Mode->CanReleaseRegionRecoveries(Mode->RegionCutRecoveries) && !Mode->RegionCutEnvelope.IsSet());
    Mode->RegionPlayers.Remove(PC);
    Proposal->SetStringField(TEXT("id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens));
    TestTrue(TEXT("Offline recovery acknowledgement rechecks late writes before transmission"),
        Mode->ReadRegionLease(*Reply) && Mode->RegionCutRecoveries.Contains(ActorId)
        && Mode->CanReleaseRegionRecoveries(Mode->RegionCutRecoveries));
    Mode->RegionWrites.Add(ActorId);
    TestFalse(TEXT("A new checkpoint prevents an old release"), Mode->CanReleaseRegionRecoveries(Mode->RegionCutRecoveries));
    Mode->RegionWrites.Reset();
    Proposal->RemoveField(TEXT("recoveries"));
    Proposal->SetStringField(TEXT("id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens));
    Reply->SetObjectField(TEXT("live_cut"), Proposal);
    TestTrue(TEXT("Donor holds the smaller rectangle before acknowledging"),
        Mode->ReadRegionLease(*Reply) && Mode->IsRegionCutPending() && Mode->RegionCutEnvelope.IsSet()
        && !Mode->OwnsEncounterLocation(Strip) && Mode->OwnsEncounterLocation(FVector(100500., 0., 0.)));
    Reply->RemoveField(TEXT("live_cut"));
    TestTrue(TEXT("Cancellation restores the committed edge"),
        Mode->ReadRegionLease(*Reply) && !Mode->IsRegionCutPending() && Mode->OwnsEncounterLocation(Strip));
    Mode->RegionWrites.Add(ActorId).Position.SetLocation(Strip);
    Proposal->SetStringField(TEXT("id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens));
    Reply->SetObjectField(TEXT("live_cut"), Proposal);
    TestTrue(TEXT("An outstanding checkpoint rejects a new proposal without losing ownership"),
        Mode->ReadRegionLease(*Reply) && Mode->IsRegionCutPending() && !Mode->RegionCutEnvelope.IsSet()
        && Mode->OwnsEncounterLocation(Strip));
    Mode->RegionWrites.Reset();
    Bounds->SetNumberField(TEXT("max_x"), 101000.);
    Proposal->SetStringField(TEXT("id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens));
    Proposal->SetNumberField(TEXT("max_x"), 102000.);
    TestTrue(TEXT("Receiver cannot expand on an uncommitted proposal"),
        Mode->ReadRegionLease(*Reply) && Mode->RegionCutEnvelope.IsSet() && !Mode->OwnsEncounterLocation(Strip));
    Bounds->SetNumberField(TEXT("max_x"), 102000.);
    Bounds->SetNumberField(TEXT("layout_generation"), 1);
    Reply->RemoveField(TEXT("live_cut"));
    TestTrue(TEXT("New committed generation grants the strip"),
        Mode->ReadRegionLease(*Reply) && !Mode->IsRegionCutPending() && Mode->OwnsEncounterLocation(Strip));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJServerSessionNativeOwnershipTest, "ProjectJ.MMO.ServerSession.NativeOwnership",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJServerSessionNativeOwnershipTest::RunTest(const FString&)
{
    using namespace ProjectJ::MMO;
    const TStrongObjectPtr<UGameInstance> Instance(NewObject<UGameInstance>(GEngine));
    Instance->InitializeStandalone();
    UWorld* World = Instance->GetWorld();
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::LevelTransition);
        Instance->Shutdown(); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
    };
    FURL URL; URL.AddOption(TEXT("game=/Script/Project_J.Project_JNetworkLoadGameMode"));
    if (!TestTrue(TEXT("Use native authority GameMode installation"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    World->GetWorldSettings()->NotifyBeginPlay();
    auto* Mode = Cast<AProject_JNetworkLoadGameMode>(World->GetAuthGameMode());
    if (!TestNotNull(TEXT("Existing concrete fixture inherits the trusted native entry"), Mode)) return false;
    auto* FirstPC = World->SpawnActor<APlayerController>();
    auto* SecondPC = World->SpawnActor<APlayerController>();
    // This is a Standalone native ownership test, not a socket/remote proof.
    FirstPC->SetAsLocalPlayerController(); SecondPC->SetAsLocalPlayerController();
    if (!FirstPC->GetPlayerState<AProject_JPlayerState>()) FirstPC->InitPlayerState();
    if (!SecondPC->GetPlayerState<AProject_JPlayerState>()) SecondPC->InitPlayerState();
    auto* First = FirstPC->GetPlayerState<AProject_JPlayerState>();
    auto* Second = SecondPC->GetPlayerState<AProject_JPlayerState>();
    if (!TestNotNull(TEXT("Native player state one"), First) || !TestNotNull(TEXT("Native player state two"), Second)) return false;
    TestTrue(TEXT("Unbound prototype commands retain the existing path"), UProject_JCommandBudgetComponent::AdmitClientCommand(First));
    // Concrete UPlayer supplies native PostLogin's transport metadata without
    // creating a viewport or claiming this local test is a network connection.
    FirstPC->SetPlayer(NewObject<UPlayer>(Instance.Get()));
    SecondPC->SetPlayer(NewObject<UPlayer>(Instance.Get()));
    Mode->bRequireTrustedSessions = true;
    Mode->PostLogin(FirstPC); Mode->PostLogin(SecondPC);
    TestTrue(TEXT("Trusted-mode native PostLogin holds both Pawns and prototype identities"),
        !FirstPC->GetPawn() && !SecondPC->GetPawn() && !First->GetAccountId().IsValid() && !Second->GetCharacterId().IsValid());
    TestFalse(TEXT("Native starting-player entry is held before verification"), First->CanAcceptSessionCommand());

    auto* DungeonPC = World->SpawnActor<APlayerController>();
    World->SpawnActor<APlayerStart>();
    if (!DungeonPC) return false;
    DungeonPC->SetPlayer(NewObject<UPlayer>(Instance.Get()));
    if (!DungeonPC->GetPlayerState<AProject_JPlayerState>()) DungeonPC->InitPlayerState();
    Mode->bRequireDungeonTicket = true;
    auto* Dungeon = Instance->GetSubsystem<UProject_JDungeonInstanceSubsystem>();
    Dungeon->RegisterWarmPoolServer(TEXT("127.0.0.1:7788"));
    const auto DungeonCharacter = FProject_JCharacterId::NewId();
    FGuid InstanceId;
    TArray<FProject_JDungeonJoinTicket> Tickets;
    if (!TestTrue(TEXT("Trusted dungeon admission exists before login"),
        Dungeon->RequestDungeonEntry(EProject_JDungeonEntrySource::MenuUI, TEXT("TestDungeon"),
            {DungeonCharacter.Value}, {}, Dungeon->GetCurrentUtcEpochSeconds(), InstanceId, Tickets)) || Tickets.Num() != 1) return false;
    const FString Travel = UProject_JMMOClientBridgeComponent::BuildDungeonTravelURL(Tickets[0]);
    const FString Options = Travel.Mid(Travel.Find(TEXT("?")));
    const FUniqueNetIdRepl NoRemoteIdentity;
    FString Error;
    Mode->PreLogin(Options, {}, NoRemoteIdentity, Error);
    if (!TestTrue(TEXT("PreLogin validates but does not consume the ticket"), Error.IsEmpty()
        && Dungeon->CanAdmitJoinTicket(Tickets[0], Dungeon->GetCurrentUtcEpochSeconds()))) return false;
    if (!TestTrue(TEXT("Native login retains the verified ticket for its controller"),
        Mode->InitNewPlayer(DungeonPC, NoRemoteIdentity, Options).IsEmpty())) return false;
    Mode->PostLogin(DungeonPC);
    const auto DungeonAccount = FProject_JAccountId::NewId();
    FServerSessionAttempt DungeonAttempt;
    FServerSessionLease DungeonLease;
    TestTrue(TEXT("A different character can reach the authentication boundary"),
        Mode->BeginTrustedSession(DungeonPC, DungeonAccount, FProject_JCharacterId::NewId(), DungeonAttempt));
    TestFalse(TEXT("Other authenticated character cannot consume this dungeon ticket"),
        Mode->CompleteTrustedSession(DungeonAttempt, true, DungeonLease));
    TestTrue(TEXT("Ticket remains available to its authenticated character"),
        Mode->BeginTrustedSession(DungeonPC, DungeonAccount, DungeonCharacter, DungeonAttempt));
    TestTrue(TEXT("Exact authenticated character consumes and receives its lease"),
        Mode->CompleteTrustedSession(DungeonAttempt, true, DungeonLease));
    TestFalse(TEXT("Ticket cannot be consumed twice"), Dungeon->CanAdmitJoinTicket(Tickets[0], Dungeon->GetCurrentUtcEpochSeconds()));
    TestTrue(TEXT("The ticket owner can rotate an already admitted session"),
        Mode->BeginTrustedSession(DungeonPC, DungeonAccount, DungeonCharacter, DungeonAttempt)
        && Mode->CompleteTrustedSession(DungeonAttempt, true, DungeonLease));
    Mode->bRequireDungeonTicket = false;

    const auto Account = FProject_JAccountId::NewId();
    const auto Character = FProject_JCharacterId::NewId();
    FServerSessionAttempt Attempt; FServerSessionLease FirstLease, SecondLease, Rotated;
    TestTrue(TEXT("Server begins after principal verification"), Mode->BeginTrustedSession(FirstPC, Account, Character, Attempt));
    TestFalse(TEXT("An explicitly pending state cannot dispatch gameplay commands"), UProject_JCommandBudgetComponent::AdmitClientCommand(First));
    TestFalse(TEXT("Failed ownership verification cannot install a session"), Mode->CompleteTrustedSession(Attempt, false, FirstLease));
    TestFalse(TEXT("Cancelled admission never reopens the legacy command bypass"), First->CanAcceptSessionCommand());
    TestTrue(TEXT("Trusted server starts a new verification attempt"), Mode->BeginTrustedSession(FirstPC, Account, Character, Attempt));
    if (!TestTrue(TEXT("Verified ownership installs current lease"), Mode->CompleteTrustedSession(Attempt, true, FirstLease))) return false;
    TestTrue(TEXT("Exact account published"), First->GetAccountId().Value == Account.Value);
    TestTrue(TEXT("Exact persistent character published"), First->GetCharacterId().Value == Character.Value);
    const auto CapturedBeforeReconnect = First->CaptureServerSession();
    TestTrue(TEXT("Actual shared command consumer admits the accepted lease"), UProject_JCommandBudgetComponent::AdmitClientCommand(First));
    auto* OldPawn = World->SpawnActor<APawn>(); FirstPC->Possess(OldPawn);
    auto* OldASC = First->GetProjectJAbilitySystemComponent(); OldASC->InitAbilityActorInfo(First, OldPawn);
    const auto OldGrant = OldASC->GiveAbility(FGameplayAbilitySpec(UProject_JGameplayAbility_Sprint::StaticClass(), 1));
    if (!TestTrue(TEXT("A real old-avatar ability execution is active"), OldASC->TryActivateAbility(OldGrant))) return false;
    TestTrue(TEXT("A reconnect uses the same persistent IDs on another native connection"), Mode->BeginTrustedSession(SecondPC, Account, Character, Attempt));
    if (!TestTrue(TEXT("New verified connection takes the single writer"), Mode->CompleteTrustedSession(Attempt, true, SecondLease))) return false;
    TestTrue(TEXT("Native Mover/input ownership is withdrawn through UnPossess"), FirstPC->GetPawn() == nullptr && OldPawn->GetController() == nullptr);
    TestTrue(TEXT("Old avatar actor info is cleared"), OldASC->GetAvatarActor() == nullptr);
    const auto* RetainedGrant = OldASC->FindAbilitySpecFromHandle(OldGrant);
    TestTrue(TEXT("Only old execution ended; grant ownership remains intact"), RetainedGrant && !RetainedGrant->IsActive());
    TestFalse(TEXT("Old captured work cannot apply after reconnect"), First->IsServerSessionCurrent(CapturedBeforeReconnect));
    TestFalse(TEXT("Revoked PlayerState cannot dispatch another command"), UProject_JCommandBudgetComponent::AdmitClientCommand(First));
    TestFalse(TEXT("Delayed logout for old epoch cannot detach the replacement"), Mode->RevokeTrustedSession(First, FirstLease));
    TestTrue(TEXT("New connection remains current"), Second->IsServerSessionCurrent(SecondLease));
    auto* DungeonPawn = World->SpawnActor<APawn>();
    auto* DungeonState = DungeonPC->GetPlayerState<AProject_JPlayerState>();
    DungeonPC->Possess(DungeonPawn);
    DungeonState->SetSocialState(TEXT("AuditParty"), NAME_None, DungeonCharacter.Value, {});
    Second->SetSocialState(TEXT("AuditParty"), NAME_None, DungeonCharacter.Value, {});
    auto* PartyPawn = World->SpawnActor<APawn>();
    SecondPC->Possess(PartyPawn);
    TestFalse(TEXT("Server-owned party state prevents friendly combat targeting"),
        Project_J::Combat::CanAffectCombatTarget(PartyPawn, DungeonPawn, nullptr));
    Second->SetSocialState(NAME_None, NAME_None, {}, {});
    TestTrue(TEXT("Unassigned combatants keep their existing target policy"),
        Project_J::Combat::CanAffectCombatTarget(PartyPawn, DungeonPawn, nullptr));
    const auto UnexpectedCharacter = FProject_JCharacterId::NewId();
    Second->SetIdentity(Account, UnexpectedCharacter);
    TestTrue(TEXT("Managed identity cannot bypass the trusted character lease"), Second->GetCharacterId().Value == Character.Value);

    auto* SecondPawn = World->SpawnActor<APawn>(); SecondPC->Possess(SecondPawn);
    auto* NewPawn = World->SpawnActor<APawn>();
    auto* ASC = Second->GetProjectJAbilitySystemComponent(); ASC->InitAbilityActorInfo(Second, SecondPawn);
    const auto Grant = ASC->GiveAbility(FGameplayAbilitySpec(UProject_JGameplayAbility_Sprint::StaticClass(), 1));
    if (!TestTrue(TEXT("Second avatar has an actual cancellable execution"), ASC->TryActivateAbility(Grant))) return false;
    bool Reentered = false;
    const auto EndHandle = ASC->OnAbilityEnded.AddLambda([&](const FAbilityEndedData& Data)
    {
        if (Data.AbilitySpecHandle == Grant && !Reentered)
        { Reentered = true; ASC->InitAbilityActorInfo(Second, NewPawn); }
    });
    ON_SCOPE_EXIT { ASC->OnAbilityEnded.Remove(EndHandle); };
    const uint64 BeforeRotation = ASC->GetActorInfoRevision();
    TestTrue(TEXT("Same connection can begin a new session epoch"), Mode->BeginTrustedSession(SecondPC, Account, Character, Attempt));
    if (!TestTrue(TEXT("Same-state rotation completes"), Mode->CompleteTrustedSession(Attempt, true, Rotated))) return false;
    TestTrue(TEXT("Cancellation actually reentered actor-info publication"), Reentered && ASC->GetActorInfoRevision() > BeforeRotation);
    TestTrue(TEXT("Outer old cleanup cannot clear the newer avatar tuple"), ASC->GetAvatarActor() == NewPawn);
    TestTrue(TEXT("Old native pawn is detached before new publication"), SecondPC->GetPawn() == nullptr && SecondPawn->GetController() == nullptr);
    TestFalse(TEXT("Captured old same-state epoch is stale"), Second->IsServerSessionCurrent(SecondLease));
    TestTrue(TEXT("Fresh epoch still accepts commands"), UProject_JCommandBudgetComponent::AdmitClientCommand(Second));
    ASC->OnAbilityEnded.Remove(EndHandle);
    SecondPC->Possess(NewPawn);
    ASC->CallServerTryActivateAbility(Grant, true, FPredictionKey());
    if (!TestTrue(TEXT("Accepted lease passes the actual native server activation entry"), ASC->FindAbilitySpecFromHandle(Grant)->IsActive())) return false;
    auto* RebasedPawn = World->SpawnActor<APawn>();
    bool RebasedDuringRevoke = false;
    const auto RevokeHandle = ASC->OnAbilityEnded.AddLambda([&](const FAbilityEndedData& Data)
    {
        if (Data.AbilitySpecHandle == Grant && !RebasedDuringRevoke)
        { RebasedDuringRevoke = true; ASC->InitAbilityActorInfo(Second, RebasedPawn); }
    });
    ON_SCOPE_EXIT { ASC->OnAbilityEnded.Remove(RevokeHandle); };
    TestTrue(TEXT("Exact lease logout retires the current native owner"), Mode->RevokeTrustedSession(Second, Rotated));
    TestTrue(TEXT("Logout unpossesses only its current pawn"), SecondPC->GetPawn() == nullptr && NewPawn->GetController() == nullptr);
    TestTrue(TEXT("Revoke preserves a newer callback-published actor-info tuple"), RebasedDuringRevoke && ASC->GetAvatarActor() == RebasedPawn);
    TestFalse(TEXT("Revoked commands remain denied"), Second->CanAcceptSessionCommand());
    ASC->CallServerTryActivateAbility(Grant, true, FPredictionKey());
    TestFalse(TEXT("Valid actor info cannot bypass revoked session through native server activation"), ASC->FindAbilitySpecFromHandle(Grant)->IsActive());
    FServerAbilityRPCBatch Batch; Batch.AbilitySpecHandle = Grant; Batch.Started = true;
    ASC->ServerAbilityRPCBatch(Batch);
    TestFalse(TEXT("Whole native RPC batch also rejects revoked session"), ASC->FindAbilitySpecFromHandle(Grant)->IsActive());
    ASC->OnAbilityEnded.Remove(RevokeHandle);
    FServerSessionAttempt PendingAtEnd;
    TestTrue(TEXT("A final verification can be pending at world teardown"), Mode->BeginTrustedSession(SecondPC, Account, Character, PendingAtEnd));
    Mode->EndPlay(EEndPlayReason::LevelTransition);
    FServerSessionLease Late;
    TestFalse(TEXT("Late completion cannot resurrect a closed world"), Mode->CompleteTrustedSession(PendingAtEnd, true, Late));
    return true;
}
#endif
