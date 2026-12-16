#include "GameFramework/GameStateBase.h"
#include "NetworkPredictionWorldManager.h"
#include "Net/NetAnalyticsTypes.h"
#include "Serialization/JsonReader.h"
#include "Misc/SecureHash.h"
#include "Misc/App.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PawnMovementComponent.h"
#if !UE_BUILD_SHIPPING
#include "Testing/Project_JPublicMotionProbe.h"
#endif

// Optional real-role render cohort in the existing AOI/socket owner. The static
// AOI probes remain counters. Only the authored Avatars below execute movement.
namespace
{
constexpr int32 RenderedPopulation=200;
constexpr int32 RenderedAIPlayerIdBase=10000;

bool RenderedGroundCombat()
{
    static const bool bGround = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedNetworkGroundCombat"));
    return bGround;
}
FVector RenderedGrid(int32 Index)
{
    // The independent input clocks of the two owners can drift relative to the AI.
    // Keep their sweep lanes clear so the jump cannot end on another capsule.
    if (Index < 2 && RenderedGroundCombat())
    {
        static const bool bClose = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCloseOwners"));
        if (bClose) return FVector(1640 + Index * 190, -310 + Index * 130, 100);
        return FVector(900 + Index * 1450, -220, 100);
    }
    return FVector((Index%20)*180,(Index/20)*200,100);
}
int32 RenderedIndex(const AProject_JPlayerState* State)
{
    if (!IsValid(State)) return INDEX_NONE;
    const FName Id=State->GetPublicClassId();
    if (Id==TEXT("DClient0")) return 0;
    if (Id==TEXT("DClient1")) return 1;
    const int32 PlayerId=State->GetPlayerId();
    return PlayerId>=RenderedAIPlayerIdBase+2 && PlayerId<RenderedAIPlayerIdBase+RenderedPopulation ?
        PlayerId-RenderedAIPlayerIdBase:INDEX_NONE;
}
uint64 RenderedPublicId(const AActor* Actor)
{
    const auto* Bridge=Actor ? UE::Net::FReplicationSystemUtil::GetActorReplicationBridge(Actor):nullptr;
    return Bridge ? Bridge->GetReplicatedRefHandle(Actor).GetId():0;
}

// Local, opt-in diagnosis only. The phase3 observer writes its selection before
// acknowledging phase3 through the existing control RPC; server phase4 starts
// only after both acknowledgements. No additional wire traffic or frame scan.
bool ReadRenderedProbeJson(const FString& Path, TSharedPtr<FJsonObject>& Object, FString& Fingerprint, int64& Size)
{
    TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
    Size=Reader ? Reader->TotalSize():-1;
    if (Size<=0 || Size>4096) return false;
    TArray<uint8,TInlineAllocator<4097>> Bytes;
    Bytes.SetNumUninitialized(int32(Size)+1);
    Reader->Serialize(Bytes.GetData(),Size);
    if (Reader->IsError()) return false;
    for (int32 I=0;I<Size;++I) if (!Bytes[I]) return false;
    Bytes[int32(Size)]=0;
    FSHAHash Hash;
    FSHA1::HashBuffer(Bytes.GetData(),uint32(Size),Hash.Hash);
    Fingerprint=Hash.ToString();
    const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()),int32(Size));
    return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text.Length(),Text.Get())),Object) && Object.IsValid();
}

bool ReadRenderedProbeId(const FString& Text,uint64& Id)
{
    Id=0;
    if (Text.IsEmpty() || Text.Len()>20) return false;
    for (const TCHAR Character:Text)
    {
        if (Character<TEXT('0') || Character>TEXT('9')) return false;
        const uint64 Digit=uint64(Character-TEXT('0'));
        if (Id>(MAX_uint64-Digit)/10) return false;
        Id=Id*10+Digit;
    }
    return Id!=0;
}

void ProbeRenderedIrisSelection(UWorld* World,const FString& ServerOutput,
    TConstArrayView<TObjectPtr<AProject_JPlayerCharacter>> Cohort,
    TConstArrayView<TObjectPtr<AProject_JNetworkLoadController>> Owners,uint64 CohortRevision,bool bStart)
{
    using namespace UE::Net;
    if (!RenderedClientEnabled() || !FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedDecodedEndpoints"))) return;
    check(IsInGameThread());
    const TCHAR* Boundary=bStart ? TEXT("start"):TEXT("end");
    const FString Destination=ServerOutput/FString::Printf(TEXT("iris-selected-phase4-%s.json"),Boundary);
    // The two explicit stage boundaries are the only callers. Preserve any
    // existing receipt rather than silently repeating a read/print on reentry.
    if (IFileManager::Get().FileExists(*Destination)) return;
    const auto Receipt=MakeShared<FJsonObject>();
    Receipt->SetStringField(TEXT("boundary"),Boundary);
    Receipt->SetNumberField(TEXT("phase"),4);
    Receipt->SetStringField(TEXT("cohort_revision"),LexToString(CohortRevision));
    Receipt->SetNumberField(TEXT("sample_qpc_seconds"),FPlatformTime::Seconds());
    Receipt->SetNumberField(TEXT("sample_world_seconds"),World ? World->GetTimeSeconds():-1.);
    Receipt->SetNumberField(TEXT("selection_max_bytes"),4096);
    Receipt->SetNumberField(TEXT("objects_printed"),0);
    Receipt->SetBoolField(TEXT("additional_rpc"),false);
    Receipt->SetBoolField(TEXT("protocol_state_dumped"),false);
    const auto Finish=[&](bool bComplete,const TCHAR* Reason)
    {
        Receipt->SetBoolField(TEXT("complete"),bComplete);
        Receipt->SetStringField(TEXT("reason"),Reason);
        FString Json;
        const bool bSerialized=FJsonSerializer::Serialize(Receipt,TJsonWriterFactory<>::Create(&Json));
        const bool bSaved=bSerialized && FFileHelper::SaveStringToFile(Json,*Destination,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        UE_LOG(LogProjectJDNetwork,Display,TEXT("RENDERED_IRIS_PROBE boundary=%s complete=%d saved=%d reason=%s"),Boundary,bComplete,bSaved,Reason);
    };
    if (!IsValid(World) || World->bIsTearingDown || World->GetNetMode()==NM_Client || Cohort.Num()!=RenderedPopulation || Owners.Num()!=2)
    { Finish(false,TEXT("UnsupportedWorldOrCohort")); return; }
    const TStrongObjectPtr<UWorld> KeepWorld(World);
    FString Output=FPaths::ConvertRelativePathToFull(ServerOutput);
    FPaths::NormalizeDirectoryName(Output);
    if (FPaths::GetCleanFilename(Output)!=TEXT("Server")) { Finish(false,TEXT("UnexpectedRunOutput")); return; }
    const FString SelectionPath=FPaths::GetPath(Output)/TEXT("Client1/Rendered/decoded-endpoint-selection.json");
    TSharedPtr<FJsonObject> Selection;
    FString SelectionHash;
    int64 SelectionBytes=0;
    if (!ReadRenderedProbeJson(SelectionPath,Selection,SelectionHash,SelectionBytes))
    { Finish(false,TEXT("SelectionMissingOrInvalid")); return; }
    Receipt->SetNumberField(TEXT("selection_bytes"),double(SelectionBytes));
    Receipt->SetStringField(TEXT("selection_sha1"),SelectionHash);
    FString ObserverText;
    uint64 ObserverId=0;
    const TArray<TSharedPtr<FJsonValue>>* Selected=nullptr;
    double SelectionPhase=0., ObservationPhase=0.;
    if (!Selection->TryGetStringField(TEXT("observer_pawn_actor_id"),ObserverText) || !ReadRenderedProbeId(ObserverText,ObserverId)
        || !Selection->TryGetNumberField(TEXT("selection_phase"),SelectionPhase) || SelectionPhase!=3.
        || !Selection->TryGetNumberField(TEXT("observation_phase"),ObservationPhase) || ObservationPhase!=4.
        || !Selection->TryGetArrayField(TEXT("selected"),Selected) || Selected->IsEmpty() || Selected->Num()>3)
    { Finish(false,TEXT("SelectionContractInvalid")); return; }
    auto* Driver=World->GetNetDriver();
    auto* System=Driver ? Driver->GetReplicationSystem():nullptr;
    auto* Bridge=System ? Cast<UEngineReplicationBridge>(System->GetReplicationBridge()):nullptr;
    if (!System || !System->IsServer() || !Bridge) { Finish(false,TEXT("ServerBridgeUnavailable")); return; }
    const TStrongObjectPtr<UEngineReplicationBridge> KeepBridge(Bridge);
    AProject_JNetworkLoadController* Observer=nullptr;
    int32 ObserverIndex=INDEX_NONE;
    for (int32 Index=0;Index<Owners.Num();++Index)
    {
        auto* PC=Owners[Index].Get();
        if (IsValid(PC) && PC->GetPawn()==Cohort[Index].Get() && RenderedPublicId(PC->GetPawn())==ObserverId)
        { if (Observer) { Finish(false,TEXT("ObserverAmbiguous")); return; } Observer=PC; ObserverIndex=Index; }
    }
    const TStrongObjectPtr<AProject_JNetworkLoadController> KeepObserver(Observer);
    const TStrongObjectPtr<AProject_JPlayerCharacter> ObserverPawn(Observer ? Cast<AProject_JPlayerCharacter>(Observer->GetPawn()):nullptr);
    const TStrongObjectPtr<UNetConnection> Connection(Observer ? Observer->GetNetConnection():nullptr);
    const FConnectionHandle ConnectionHandle=Connection.IsValid() ? Connection->GetConnectionHandle():FConnectionHandle();
    const uint32 ConnectionId=ConnectionHandle.GetParentConnectionId();
    if (!IsValid(Observer) || Observer->IsActorBeingDestroyed() || Observer->GetWorld()!=World || Observer->FixtureSlot!=ObserverIndex
        || !Connection.IsValid() || Connection->GetDriver()!=Driver || !Driver->ClientConnections.Contains(Connection.Get())
        || !ConnectionHandle.IsValid() || !ConnectionHandle.IsParentConnection() || !System->IsValidConnection(ConnectionId)
        || !ObserverPawn.IsValid() || ObserverPawn->IsActorBeingDestroyed() || ObserverPawn->GetWorld()!=World || !ObserverPawn->HasAuthority()
        || ObserverPawn.Get()!=Observer->GetPawn() || FReplicationSystemUtil::GetActorReplicationBridge(ObserverPawn.Get())!=Bridge
        || !Bridge->GetReplicatedRefHandle(ObserverPawn.Get()).IsCompleteHandle() || RenderedPublicId(ObserverPawn.Get())!=ObserverId
        || Bridge->GetReplicatedObject(Bridge->GetReplicatedRefHandle(ObserverPawn.Get()))!=ObserverPawn.Get()
        || System->GetOwningNetConnection(Bridge->GetReplicatedRefHandle(ObserverPawn.Get()))!=ConnectionId)
    { Finish(false,TEXT("ObserverConnectionInvalid")); return; }
    TArray<FNetRefHandle,TInlineAllocator<3>> Handles;
    TArray<TStrongObjectPtr<AProject_JPlayerCharacter>,TInlineAllocator<3>> Players;
    TArray<TSharedPtr<FJsonValue>> IdRows;
    TArray<TSharedPtr<FJsonValue>> CanonicalRows;
    TSet<uint64> Seen;
    for (const auto& Value:*Selected)
    {
        const auto Entry=Value.IsValid() && Value->Type==EJson::Object ? Value->AsObject():nullptr;
        FString IdText;
        double SampleIndex=-1.;
        uint64 Id=0;
        if (!Entry || !Entry->TryGetStringField(TEXT("actor_id"),IdText) || !ReadRenderedProbeId(IdText,Id) || Id==ObserverId || Seen.Contains(Id)
            || !Entry->TryGetNumberField(TEXT("sample_index"),SampleIndex) || !FMath::IsFinite(SampleIndex)
            || SampleIndex<1. || SampleIndex>=RenderedPopulation || SampleIndex!=FMath::FloorToDouble(SampleIndex))
        { Finish(false,TEXT("SelectedIdentityInvalid")); return; }
        // The observer sampler swaps only its actual owner with canonical0.
        const int32 CanonicalIndex=int32(SampleIndex)==ObserverIndex ? 0:int32(SampleIndex);
        auto* Player=Cohort[CanonicalIndex].Get();
        const FNetRefHandle Handle=IsValid(Player) ? Bridge->GetReplicatedRefHandle(Player):FNetRefHandle();
        if (!IsValid(Player) || Player->IsActorBeingDestroyed() || Player->GetWorld()!=World || !Player->HasAuthority()
            || FReplicationSystemUtil::GetActorReplicationBridge(Player)!=Bridge || !Handle.IsCompleteHandle() || Handle.GetId()!=Id
            || Bridge->GetReplicatedObject(Handle)!=Player || !Player->GetPlayerState<AProject_JPlayerState>()
            || RenderedIndex(Player->GetPlayerState<AProject_JPlayerState>())!=CanonicalIndex)
        { Finish(false,TEXT("SelectedLiveBindingInvalid")); return; }
        Seen.Add(Id); Handles.Add(Handle); Players.Emplace(Player);
        IdRows.Add(MakeShared<FJsonValueString>(LexToString(Id)));
        CanonicalRows.Add(MakeShared<FJsonValueNumber>(CanonicalIndex));
    }
    Receipt->SetStringField(TEXT("observer_pawn_actor_id"),LexToString(ObserverId));
    Receipt->SetNumberField(TEXT("observer_slot"),ObserverIndex);
    Receipt->SetNumberField(TEXT("connection_id"),ConnectionId);
    Receipt->SetNumberField(TEXT("replication_system_id"),System->GetId());
    Receipt->SetArrayField(TEXT("selected_actor_ids"),IdRows);
    Receipt->SetArrayField(TEXT("selected_canonical_indices"),CanonicalRows);
    if (!bStart)
    {
        TSharedPtr<FJsonObject> Start;
        FString StartHash, Text;
        int64 StartBytes=0;
        double StartConnection=-1.,StartSystem=-1.;
        bool bStartComplete=false;
        if (!ReadRenderedProbeJson(Output/TEXT("iris-selected-phase4-start.json"),Start,StartHash,StartBytes)
            || !Start->TryGetBoolField(TEXT("complete"),bStartComplete) || !bStartComplete
            || !Start->TryGetStringField(TEXT("selection_sha1"),Text) || Text!=SelectionHash
            || !Start->TryGetStringField(TEXT("cohort_revision"),Text) || Text!=LexToString(CohortRevision)
            || !Start->TryGetNumberField(TEXT("connection_id"),StartConnection) || StartConnection!=double(ConnectionId)
            || !Start->TryGetNumberField(TEXT("replication_system_id"),StartSystem) || StartSystem!=double(System->GetId()))
        { Finish(false,TEXT("StartBindingOrSelectionChanged")); return; }
    }
    Receipt->SetNumberField(TEXT("current_net_speed_bytes_per_second"),Connection->CurrentNetSpeed);
    // Read-only actual native envelope at both selected phase boundaries.
    // Normal Full-batch allowance is not an absolute cap on all traffic/huge/OOB writes.
    const auto* PacketCap = IConsoleManager::Get().FindConsoleVariable(TEXT("net.Iris.ReplicationWriterMaxAllowedPacketsIfNotHugeObject"));
    const auto* Throttling = IConsoleManager::Get().FindConsoleVariable(TEXT("net.DisableBandwithThrottling"));
    Receipt->SetNumberField(TEXT("normal_writer_packet_cap"),PacketCap ? PacketCap->GetInt() : -1);
    Receipt->SetNumberField(TEXT("bandwidth_throttling_disabled"),Throttling ? Throttling->GetInt() : -1);
    Receipt->SetNumberField(TEXT("max_packet_bytes"),Connection->MaxPacket);
    Receipt->SetNumberField(TEXT("max_single_bunch_bits"),Connection->GetMaxSingleBunchSizeBits());
    // These are the public inputs consumed by NetDriver's replication-view
    // producer, sampled here; not a private read of its last published view.
    FVector ViewLocation; FRotator ViewRotation;
    Observer->GetPlayerViewPoint(ViewLocation,ViewRotation);
    const auto ViewInput=MakeShared<FJsonObject>();
    ViewInput->SetStringField(TEXT("scope"),TEXT("Current public NetDriver replication-view inputs at probe; not last published Iris view"));
    ViewInput->SetNumberField(TEXT("x"),ViewLocation.X);
    ViewInput->SetNumberField(TEXT("y"),ViewLocation.Y);
    ViewInput->SetNumberField(TEXT("z"),ViewLocation.Z);
    ViewInput->SetNumberField(TEXT("pitch"),ViewRotation.Pitch);
    ViewInput->SetNumberField(TEXT("yaw"),ViewRotation.Yaw);
    ViewInput->SetStringField(TEXT("legacy_movement_component"),GetNameSafe(ObserverPawn->GetMovementComponent()));
    if(const auto* Camera=Observer->PlayerCameraManager.Get())
    {
        ViewInput->SetBoolField(TEXT("use_client_side_camera_updates"),Camera->bUseClientSideCameraUpdates);
        ViewInput->SetBoolField(TEXT("should_send_client_side_camera_update"),Camera->bShouldSendClientSideCameraUpdate);
        ViewInput->SetNumberField(TEXT("fov"),Camera->GetFOVAngle());
    }
    Receipt->SetObjectField(TEXT("server_view_input"),ViewInput);
    // Read the cached inputs actually consumed by UNetConnection::Tick; calling
    // GEngine->GetMaxTickRate here could itself update engine timing state.
    Receipt->SetNumberField(TEXT("driver_cached_engine_max_tick_rate"),Driver->CachedEngineMaxTickRate);
    Receipt->SetNumberField(TEXT("driver_max_net_tick_rate"),Driver->MaxNetTickRate);
    Receipt->SetNumberField(TEXT("connection_last_frame_seconds"),Connection->FrameTime);
    Receipt->SetNumberField(TEXT("connection_average_frame_seconds"),Connection->AverageFrameTime);
    Receipt->SetBoolField(TEXT("connection_internal_ack"),Connection->IsInternalAck());
    Receipt->SetNumberField(TEXT("out_bytes_per_second"),Connection->OutBytesPerSecond);
    Receipt->SetNumberField(TEXT("out_packets_per_second"),Connection->OutPacketsPerSecond);
    // These engine totals are signed32 counters, not the reset-per-period rates.
    // A negative/decreasing endpoint cannot certify a lifetime interval or rollover.
    Receipt->SetNumberField(TEXT("out_total_bytes"),Connection->OutTotalBytes);
    Receipt->SetNumberField(TEXT("out_total_packets"),Connection->OutTotalPackets);
    Receipt->SetStringField(TEXT("out_total_scope"),TEXT("UNetConnection FlushNet signed32 accounting for all connection traffic; not UDP delivery. Reject negative or decreasing endpoints."));
    Receipt->SetNumberField(TEXT("queued_bits"),Connection->QueuedBits);
    Receipt->SetNumberField(TEXT("send_buffer_bits"),Connection->SendBuffer.GetNumBits());
    Receipt->SetBoolField(TEXT("is_net_ready"),Connection->IsNetReady());
    Receipt->SetNumberField(TEXT("in_packets_lost"),Connection->InPacketsLost);
    Receipt->SetNumberField(TEXT("out_packets_lost"),Connection->OutPacketsLost);
    Receipt->SetStringField(TEXT("packet_loss_snapshot_scope"),TEXT("in/out_packets_lost reset each connection stats period; use in/out_total_packets_lost for lifetime differences"));
    Receipt->SetNumberField(TEXT("in_total_packets_lost"),Connection->InTotalPacketsLost);
    Receipt->SetNumberField(TEXT("out_total_packets_lost"),Connection->OutTotalPacketsLost);
    const auto& Saturation=Connection->GetSaturationAnalytics();
    Receipt->SetNumberField(TEXT("tracked_frames"),Saturation.GetNumberOfTrackedFrames());
    Receipt->SetNumberField(TEXT("saturated_frames"),Saturation.GetNumberOfSaturatedFrames());
    Receipt->SetNumberField(TEXT("longest_saturated_frame_run"),Saturation.GetLongestRunOfSaturatedFrames());
    for (int32 Index=0;Index<Handles.Num();++Index)
    {
        UE_LOG(LogProjectJDNetwork,Display,TEXT("RENDERED_IRIS_OBJECT boundary=%s actor_id=%llu connection=%u system=%u"),Boundary,Handles[Index].GetId(),ConnectionId,System->GetId());
        Bridge->PrintDebugInfoForNetRefHandle(Handles[Index],ConnectionId,UObjectReplicationBridge::EPrintDebugInfoTraits::NoProtocolState);
    }
    Receipt->SetNumberField(TEXT("objects_printed"),Handles.Num());
    Finish(true,TEXT("ObservedCurrentSelectedRoots"));
}

void DriveRenderedInput(AProject_JPlayerCharacter* Player,int32 Phase,double Age,bool bJumpIssued,bool bAttackIssued)
{
    // Complete three full round trips, then release input to settle on the floor.
    const bool bSettling = Phase == 4 && Age >= 6.0 && RenderedGroundCombat();
    float Direction=(Phase==3 || (Phase==4 && !bSettling)) ? (FMath::Fmod(Age,2.)<1.?1.f:-1.f):0.f;
    if (Phase == 4 && Age < 4.)
    {
        // All three processes use their existing phase clock. Continue the last
        // negative leg of phase 3. Both probes have zero net input over 4 s.
        static const int32 Pattern = []()
        {
            int32 Value = 0;
            if (FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedAirInput="), Value))
                UE_LOG(LogProjectJDNetwork, Display, TEXT("RENDERED_AIR_INPUT pattern=%d"), Value);
            return Value;
        }();
        if (Pattern == 1) Direction = Age < 2. ? -1.f : 1.f;
        else if (Pattern == 2 && Age < 2.) Direction = FMath::Fmod(Age, .25) < .125 ? -1.f : 1.f;
    }
    const FVector Local=FRotator(0,Player->GetControlRotation().Yaw,0).UnrotateVector(FVector(Direction,0,0));
    Player->GetLocomotionAnimStateComponent()->SetMoveInput(FVector2D(Local.Y,Local.X));
    if (Phase==4 && !bJumpIssued) Player->Jump();
    else if (Phase!=4 || Player->GetMover()->IsAirborne()) Player->StopJumping();
    if (Phase==5 && !bAttackIssued)
    {
        const auto& Tags = FProject_JGameplayTags::Get();
        const FGameplayTag Input = RenderedGroundCombat()
            ? Tags.InputTag_Weapon_LMB : Tags.InputTag_Skill_R;
        Player->HandleSkillInputTagPressed(Input);
        Player->HandleSkillInputTagReleased(Input);
    }
}
}

void AProject_JNetworkLoadController::ConfigureRenderedStage(int32 InStage)
{
    RenderedOwnerPhaseAt=GetWorld()->GetTimeSeconds(); bRenderedOwnerJump=bRenderedOwnerAttack=false;
    if (RenderedObserverProcess())
    {
        auto* Observer=GetGameInstance()->GetSubsystem<UProject_JRenderedCrowdFixture>();
        if (Observer && Observer->PrepareNetworkView(this)) Observer->SetNetworkPhase(InStage-39);
    }
}

void AProject_JNetworkLoadController::DriveRenderedOwner()
{
    const TStrongObjectPtr<AProject_JNetworkLoadController> KeepSelf(this);
    auto* OwnedAvatar=Cast<AProject_JPlayerCharacter>(GetPawn());
    // This real autonomous connection owns exactly this Pawn's prediction input.
    // No loop over the 199 simulated proxies can write movement/ability input.
    if (!OwnedAvatar || OwnedAvatar->GetLocalRole()!=ROLE_AutonomousProxy || !OwnedAvatar->IsLocallyControlled()) return;
    const TStrongObjectPtr<AProject_JPlayerCharacter> KeepPlayer(OwnedAvatar);
    const int32 InputStage=CurrentStage;
#if !UE_BUILD_SHIPPING
    const double InputClock = CurrentStage == 44 && !bRenderedOwnerAttack &&
        FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedDeliveryTiming")) ? FPlatformTime::Seconds() : 0.;
#endif
    DriveRenderedInput(OwnedAvatar,CurrentStage-39,GetWorld()->GetTimeSeconds()-RenderedOwnerPhaseAt,bRenderedOwnerJump,bRenderedOwnerAttack);
#if !UE_BUILD_SHIPPING
    if (InputClock > 0.) UE_LOG(LogProjectJDNetwork, Display, TEXT("ENGAGEMENT_OWNER actor=%llu input=%.9f"), RenderedPublicId(OwnedAvatar), InputClock);
#endif
    if (IsActorBeingDestroyed() || !IsValid(OwnedAvatar) || GetPawn()!=OwnedAvatar || CurrentStage!=InputStage) return;
    bRenderedOwnerJump|=CurrentStage==43; bRenderedOwnerAttack|=CurrentStage==44;
#if WITH_EDITOR
    if (CurrentStage==44 && !RenderedObserverProcess() && !FApp::CanEverRender())
    {
        int32 Playing = 0, Timed = 0, Visible = 0;
        for (const auto& Entry : RenderedObserved)
        {
            auto* Other = Entry.Get();
            auto* Mesh = Other && Other != OwnedAvatar ? Other->GetMesh() : nullptr;
            if (!Mesh || !Mesh->GetAnimInstance() || !Mesh->GetAnimInstance()->IsAnyMontagePlaying()) continue;
            ++Playing;
            Visible += Mesh->IsVisible() && !Mesh->bHiddenInGame;
            Timed += Mesh->VisibilityBasedAnimTickOption == EVisibilityBasedAnimTickOption::OnlyTickMontagesWhenNotRendered;
        }
        if (Playing) UE_LOG(LogProjectJDNetwork,Display,TEXT("RENDERED_PEER_POSES playing=%d visible=%d timed=%d"),Playing,Visible,Timed);
    }
#endif
}

bool AProject_JNetworkLoadController::ObserveRenderedCrowd()
{
    const auto WaitForReadiness=[this](const FString& Detail)
    {
        if (LastObservation!=Detail)
        {
            LastObservation=Detail;
            UE_LOG(LogProjectJDNetwork,Display,TEXT("RENDERED_READY_WAIT slot=%d stage=%d %s"),LocalSlot,CurrentStage,*Detail);
        }
        return false;
    };
    if (RenderedObserved.IsEmpty())
    {
        TArray<TWeakObjectPtr<AProject_JPlayerCharacter>> Pending; Pending.SetNum(RenderedPopulation);
        int32 Found=0, Total=0, Unknown=0, FirstUnknownId=INDEX_NONE;
        int32 RawPSNull=0, WrongPSClass=0, TypedUnknownId=0;
        uint64 FirstUnknownPawnId=0;
        FString FirstRawClass=TEXT("None");
        FName FirstUnknownClass;
        for (TActorIterator<AProject_JPlayerCharacter> It(GetWorld()); It; ++It)
        {
            ++Total;
            const APlayerState* RawState=It->GetPlayerState();
            const auto* State=Cast<AProject_JPlayerState>(RawState);
            const int32 Index=RenderedIndex(State);
            if (Index==INDEX_NONE)
            {
                RawPSNull+=RawState==nullptr;
                WrongPSClass+=RawState!=nullptr && State==nullptr;
                TypedUnknownId+=State!=nullptr;
                if (Unknown++==0)
                {
                    FirstUnknownPawnId=RenderedPublicId(*It);
                    FirstRawClass=GetPathNameSafe(RawState ? RawState->GetClass():nullptr);
                    if (State) { FirstUnknownId=State->GetPlayerId(); FirstUnknownClass=State->GetPublicClassId(); }
                }
                continue;
            }
            if (Pending[Index].IsValid() || It->GetClass()->GetPathName()!=ProjectJAuthoredAnimationFixture::AvatarClassPath())
                return WaitForReadiness(FString::Printf(TEXT("DiscoveryDuplicate index=%d"),Index));
            // Same explicit collision policy on real prediction/authority worlds.
            It->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn,ECR_Ignore);
            Pending[Index]=*It; ++Found;
        }
        if (Found!=RenderedPopulation)
        {
            int32 WorldPS=0, WorldProjectPS=0;
            for (TActorIterator<APlayerState> It(GetWorld()); It; ++It)
            { ++WorldPS; WorldProjectPS+=It->IsA<AProject_JPlayerState>(); }
            const auto* StateOfWorld=GetWorld()->GetGameState();
            return WaitForReadiness(FString::Printf(TEXT("Discovery total=%d matched=%d unknown=%d rawPSNull=%d wrongPSClass=%d typedUnknownId=%d worldPS=%d worldProjectPS=%d gameStatePS=%d firstPlayerId=%d firstClass=%s firstRawPSClass=%s firstPawnId=%llu"),
                Total,Found,Unknown,RawPSNull,WrongPSClass,TypedUnknownId,WorldPS,WorldProjectPS,
                StateOfWorld ? StateOfWorld->PlayerArray.Num():INDEX_NONE,FirstUnknownId,*FirstUnknownClass.ToString(),*FirstRawClass,FirstUnknownPawnId));
        }
        RenderedObserved=MoveTemp(Pending);
    }
    FString Roster=TEXT("actor_index,class_id,actor_id,role,local,foreign_private_empty,public_equipment,presented,health,passed\n");
    TArray<AProject_JPlayerCharacter*> Actors; Actors.Reserve(RenderedPopulation);
    TSet<uint64> Ids;
    int32 Owners=0, Simulated=0;
    for (int32 I=0; I<RenderedObserved.Num(); ++I)
    {
        auto* OwnedAvatar=RenderedObserved[I].Get();
        auto* State=OwnedAvatar ? OwnedAvatar->GetPlayerState<AProject_JPlayerState>():nullptr;
        auto* ASC=State ? State->GetAbilitySystemComponent():nullptr;
        const auto* Runtime=OwnedAvatar ? OwnedAvatar->FindComponentByClass<UProject_JEquipmentRuntimeComponent>():nullptr;
        const uint64 Id=RenderedPublicId(OwnedAvatar);
        const bool bMine=I==LocalSlot;
        const bool bPrivate=State && (bMine || (State->GetInventoryComponent()->GetReplicationDiagnosticSummary().Contains(TEXT("Items=0")) &&
            State->GetEquipmentManagerComponent()->GetPrivateEquipmentCount()==0));
        if (!OwnedAvatar || !State || RenderedIndex(State)!=I || !ASC || ASC->GetOwnerActor()!=State || ASC->GetAvatarActor()!=OwnedAvatar || OwnedAvatar->GetWorld()!=GetWorld() || OwnedAvatar->HasAuthority() ||
            OwnedAvatar->GetLocalRole()!=(bMine ? ROLE_AutonomousProxy:ROLE_SimulatedProxy) || OwnedAvatar->IsLocallyControlled()!=bMine ||
            (bMine && (OwnedAvatar!=GetPawn() || State!=PlayerState)) || !bPrivate || !Id || Ids.Contains(Id) ||
            !Runtime || Runtime->GetPublicEquipment().Items.Num()!=(bMine ? 0:1) ||
            !Runtime->GetPresentedItemInSlot(EProject_JEquipmentSlot::Weapon) || !OwnedAvatar->GetCurrentCombatStyle() ||
            !OwnedAvatar->GetCurrentWeaponPresentationProfile())
            return WaitForReadiness(FString::Printf(TEXT("Representation index=%d role=%d private=%d publicItems=%d item=%d style=%d profile=%d ascOwner=%d ascAvatar=%d actorId=%llu"),
                I,OwnedAvatar ? int32(OwnedAvatar->GetLocalRole()):-1,bPrivate,Runtime ? Runtime->GetPublicEquipment().Items.Num():-1,
                Runtime && Runtime->GetPresentedItemInSlot(EProject_JEquipmentSlot::Weapon)!=nullptr,
                OwnedAvatar && OwnedAvatar->GetCurrentCombatStyle()!=nullptr,OwnedAvatar && OwnedAvatar->GetCurrentWeaponPresentationProfile()!=nullptr,
                ASC && ASC->GetOwnerActor()==State,ASC && ASC->GetAvatarActor()==OwnedAvatar,Id));
        const float Health=ASC->GetNumericAttribute(UProject_JAttributeSet::GetHealthAttribute());
        if (!FMath::IsFinite(Health) || Health<=0)
            return WaitForReadiness(FString::Printf(TEXT("Vitals index=%d health=%.9g"),I,Health));
        Ids.Add(Id); Owners+=bMine; Simulated+=!bMine; Actors.Add(OwnedAvatar);
        if (!bRenderedRosterRecorded) Roster+=FString::Printf(TEXT("%d,%s,%llu,%d,%d,1,%d,1,%.9g,1\n"),I,
            *State->GetPublicClassId().ToString(),Id,int32(OwnedAvatar->GetLocalRole()),bMine,Runtime->GetPublicEquipment().Items.Num(),Health);
    }
    if (Owners!=1 || Simulated!=199) return false;
    if (RenderedObserverProcess())
    {
        auto* Observer=GetGameInstance()->GetSubsystem<UProject_JRenderedCrowdFixture>();
        if (!Observer || Observer->HasNetworkFailed()) return false;
        // Bind is idempotently unnecessary after phase1 completion. During its
        // first warmup it may still wait for bounded async weapon/body readiness.
        if (!bRenderedRosterRecorded)
        {
            // RHI startup can change socket arrival order. Select the actual
            // autonomous Pawn for sample index0, keeping canonical roster IDs.
            Actors.Swap(0,LocalSlot);
            if (!Observer->BindNetworkPlayers(Actors))
                return WaitForReadiness(TEXT("SamplerAppearancePending"));
        }
    }
    if (!bRenderedRosterRecorded)
    {
        if (!FFileHelper::SaveStringToFile(Roster,*(OutputRoot()/TEXT("rendered-roster.csv")))) return false;
        bRenderedRosterRecorded=true;
    }
    if (RenderedObserverProcess())
    {
        const auto* Observer=GetGameInstance()->GetSubsystem<UProject_JRenderedCrowdFixture>();
        return Observer && Observer->IsNetworkPhaseComplete(CurrentStage-39);
    }
    return true;
}

void AProject_JNetworkLoadGameMode::BeginRenderedCrowd()
{
    const TStrongObjectPtr<AProject_JNetworkLoadGameMode> KeepSelf(this);
    const TStrongObjectPtr<UWorld> World(GetWorld());
    Stage=39; StageStarted=RenderedCreationStarted=FPlatformTime::Seconds();
    StageOutBytes=GetWorld()->GetNetDriver()->OutTotalBytes;
    RenderedPhaseAt=GetWorld()->GetTimeSeconds(); const uint64 Revision=++RenderedRevision;
    TArray<TStrongObjectPtr<AProject_JNetworkLoadController>> Owners;
    TArray<TStrongObjectPtr<AProject_JPlayerState>> States;
    TArray<TStrongObjectPtr<AProject_JPlayerCharacter>> Avatars;
    TArray<TStrongObjectPtr<UProject_JAbilitySystemComponent>> ASCs;
    if (Clients.Num()!=2) { Finish(false,TEXT("Rendered actual owner count changed")); return; }
    for (int32 I=0; I<2; ++I)
    {
        auto* PC=Clients[I].Get(); auto* Player=PC ? Cast<AProject_JPlayerCharacter>(PC->GetPawn()):nullptr;
        auto* State=PC ? PC->GetPlayerState<AProject_JPlayerState>():nullptr;
        auto* ASC=State ? Cast<UProject_JAbilitySystemComponent>(State->GetAbilitySystemComponent()):nullptr;
        if (!IsValid(PC) || !IsValid(Player) || !IsValid(State) || !IsValid(ASC)) { Finish(false,TEXT("Rendered actual owner retired")); return; }
        Owners.Emplace(PC); States.Emplace(State); Avatars.Emplace(Player); ASCs.Emplace(ASC);
        RenderedPlayers.Add(Player); // Define both actual owners before any inventory/gear/tag callback.
    }
    // This existing root is a cancellation lease, never the AI's net owner.
    RenderedPreparationOwner=Owners[0]->GetRootComponent();
    const auto Current=[&]
    {
        if (!IsValid(this) || IsActorBeingDestroyed() || bFinished || bRenderedRetiring || RenderedRevision!=Revision ||
            Stage!=39 || GetWorld()!=World.Get() || World->bIsTearingDown || !AreRenderedOwnersCurrent()) return false;
        for (int32 I=0; I<2; ++I)
            if (Clients[I]!=Owners[I].Get() || RenderedPlayers[I]!=Avatars[I].Get() || Owners[I]->GetPlayerState<AProject_JPlayerState>()!=States[I].Get() ||
                States[I]->GetAbilitySystemComponent()!=ASCs[I].Get() || ASCs[I]->GetOwnerActor()!=States[I].Get() || ASCs[I]->GetAvatarActor()!=Avatars[I].Get() ||
                !IsValid(States[I]->GetInventoryComponent()) || !IsValid(States[I]->GetEquipmentManagerComponent())) return false;
        return true;
    };
    const auto RequireCurrent=[&]
    {
        if (Current()) return true;
        if (!bFinished && !bRenderedRetiring) Finish(false,TEXT("Rendered owner scope changed during equipment preparation"));
        return false;
    };
    if (!RequireCurrent()) return;
    const TStrongObjectPtr<UProject_JEquipmentItemDefinition> Definition(LoadObject<UProject_JEquipmentItemDefinition>(nullptr,TEXT("/Game/DataAssetSets/Animation_Profiles/Equip/DA_Greatsword_Equip.DA_Greatsword_Equip")));
    if (!RequireCurrent()) return;
    if (!Definition.IsValid()) { Finish(false,TEXT("Rendered owner equipment definition unavailable")); return; }
    for (int32 I=0; I<2; ++I)
    {
        auto* Player=Avatars[I].Get(); auto* State=States[I].Get(); auto* ASC=ASCs[I].Get();
        const auto Item=State->GetInventoryComponent()->AddItemDefinition(Definition.Get());
        if (!RequireCurrent()) return;
        if (!Item.InstanceId.IsValid()) { Finish(false,TEXT("Rendered owner canonical inventory add failed")); return; }
        const auto Equipped=State->GetEquipmentManagerComponent()->TryEquipItemInstanceById(Item.InstanceId);
        if (!RequireCurrent()) return;
        if (!Equipped.bSucceeded)
        { Finish(false,TEXT("Rendered owner canonical inventory equip failed")); return; }
        Items[I]=Item.InstanceId;
        ASC->AddProjectJLooseGameplayTag(FProject_JGameplayTags::Get().State_CombatMode);
        if (!RequireCurrent()) return;
        Player->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn,ECR_Ignore);
        if (!RequireCurrent()) return;
        auto Teleport=MakeShared<FTeleportEffect>(); Teleport->TargetLocation=RenderedGrid(I); Teleport->bUseActorRotation=false; Teleport->TargetRotation=FRotator::ZeroRotator;
        Player->GetMover()->QueueInstantMovementEffect(Teleport);
        if (!RequireCurrent()) return;
    }
}

#if !UE_BUILD_SHIPPING
// Local-only comparison. The roster, generation and origin are fixed for this
// fixture. Never register a second replication path or touch a client Pawn.
struct FProjectJPublicMotionProbe
{
    struct FSample
    {
        TWeakObjectPtr<AProject_JPlayerCharacter> Identity;
        FVector Source = FVector::ZeroVector;
        FProjectJPublicMotionRow Current, Held;
        double RefreshedAt = 0.;
    };
    FSample Samples[RenderedPopulation];
    TArray<TWeakObjectPtr<const UAnimMontage>> Actions;
    FString Rows = TEXT("phase,tick,clock_s,encode_us,rows,body_bytes,ready,quantization_cm,held_cm,gap_ms,airborne_mismatch,action_mismatch,attacking,active_montages\n");
    int32 TickIndex = 0;

    bool Observe(int32 Phase, TConstArrayView<TObjectPtr<AProject_JPlayerCharacter>> Players)
    {
        if (Players.Num() != RenderedPopulation || TickIndex >= 8192) return false;
        const double Now = FPlatformTime::Seconds();
        // Encode once for the whole field, including the two human-owned slots.
        for (int32 I = 0; I < RenderedPopulation; ++I)
        {
            auto* Player = Players[I].Get();
            FSample& Sample = Samples[I];
            if (!IsValid(Player) || !Player->HasAuthority() || !Player->GetMover() || !Player->GetMesh()) return false;
            if (!TickIndex) Sample.Identity = Player;
            if (Sample.Identity.Get() != Player) return false;
            const auto* Anim = Player->GetMesh()->GetAnimInstance();
            const auto* ASC = Player->GetAbilitySystemComponent();
            if (!Anim || !ASC) return false;
            const auto* Montage = Anim->GetCurrentActiveMontage();
            uint16 Action = 0;
            uint8 Progress = 0;
            if (Montage)
            {
                const float Length = Montage->GetPlayLength();
                const float Position = Anim->Montage_GetPosition(Montage);
                if (!FMath::IsFinite(Length) || Length <= 0.f || !FMath::IsFinite(Position)) return false;
                // Capture-local dictionary only. Production needs negotiated action IDs.
                const int32 Code = Actions.AddUnique(TWeakObjectPtr<const UAnimMontage>(Montage)) + 1;
                if (Code > MAX_uint16) return false;
                Action = uint16(Code);
                Progress = uint8(FMath::RoundToInt(FMath::Clamp(Position / Length, 0.f, 1.f) * 255.f));
            }
            Sample.Source = Player->GetActorLocation();
            if (!Sample.Current.Encode(uint32(I + 1), 1, Sample.Source, Player->GetActorRotation().Yaw,
                Player->GetMover()->IsAirborne(), Action, Progress, ASC->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Attacking)))
                return false;
        }
        const double EncodeUs = (FPlatformTime::Seconds() - Now) * 1.e6;
        int32 Sent = 0, Ready = 0, AirMismatch = 0, ActionMismatch = 0, Attacking = 0, Playing = 0;
        double Quantization = 0., HeldError = 0., Gap = 0.;
        // Viewer in slot one. Stable tiers isolate cadence from AOI or priority
        // changes. Compare holding the last row with instant loss-free delivery.
        for (int32 I = 1; I < RenderedPopulation; ++I)
        {
            FSample& S = Samples[I];
            const int32 Period = I <= 24 ? 2 : 5;
            Quantization = FMath::Max(Quantization, FVector::Dist(S.Source, S.Current.PositionCm()));
            if (S.RefreshedAt > 0.) Gap = FMath::Max(Gap, (Now - S.RefreshedAt) * 1000.);
            if (TickIndex % Period == (I - 1) % Period)
            {
                S.Held = S.Current;
                S.RefreshedAt = Now;
                ++Sent;
            }
            if (!S.RefreshedAt) continue;
            if (!S.Held.Matches(uint32(I + 1), 1)) return false;
            ++Ready;
            HeldError = FMath::Max(HeldError, FVector::Dist(S.Source, S.Held.PositionCm()));
            AirMismatch += S.Held.MotionFlags() != S.Current.MotionFlags();
            ActionMismatch += S.Held.ActionId() != S.Current.ActionId() || S.Held.PublicStatus() != S.Current.PublicStatus();
            Attacking += S.Current.PublicStatus() != 0;
            Playing += S.Current.ActionId() != 0;
        }
        if (Sent != 47 || Quantization > .867 || (TickIndex >= 4 && Ready != 199)) return false;
        Rows += FString::Printf(TEXT("%d,%d,%.9f,%.3f,%d,%d,%d,%.6f,%.6f,%.6f,%d,%d,%d,%d\n"),
            Phase, TickIndex++, Now, EncodeUs, Sent, int32(sizeof(FProjectJPublicMotionRow)) * Sent, Ready,
            Quantization, HeldError, Gap, AirMismatch, ActionMismatch, Attacking, Playing);
        return true;
    }
};
#endif

bool AProject_JNetworkLoadGameMode::AreRenderedOwnersCurrent() const
{
    if (Clients.Num()!=2 || RenderedPlayers.Num()<2 || !RenderedPreparationOwner.IsValid() ||
        !IsValid(Clients[0].Get()) || Clients[0]->GetRootComponent()!=RenderedPreparationOwner.Get()) return false;
    for (int32 I=0; I<2; ++I)
    {
        const auto* PC=Clients[I].Get(); const auto* Player=RenderedPlayers[I].Get();
        const auto* State=IsValid(PC) ? PC->GetPlayerState<AProject_JPlayerState>():nullptr;
        if (!IsValid(PC) || PC->IsActorBeingDestroyed() || !IsValid(Player) || !IsValid(State) ||
            PC->GetPawn()!=Player || Player->GetController()!=PC || Player->GetPlayerState()!=State || State->GetOwner()!=PC) return false;
    }
    return true;
}

void AProject_JNetworkLoadGameMode::UpdateRenderedCrowd()
{
    if (bRenderedRetiring || bFinished) return;
    if (!AreRenderedOwnersCurrent()) { Finish(false,TEXT("Rendered actual owner/PS/Avatar scope changed")); return; }
    if (Stage==39)
    {
        auto* Registry=GetWorld()->GetSubsystem<UProject_JWorldEventRegistry>();
        if (!Registry || !RenderedPreparationOwner.IsValid() || RenderedPreparationOwner->GetOwner()!=Clients[0])
        { Finish(false,TEXT("Rendered preparation owner retired")); return; }
        if (RenderedPlayers.Num()<RenderedPopulation)
        {
            if (RenderedPreparationToken) return;
            const uint64 Revision=RenderedRevision;
            const TWeakObjectPtr<AProject_JNetworkLoadGameMode> WeakThis(this);
            RenderedPreparationToken=Registry->RequestComponentPreparation(RenderedPreparationOwner.Get(),FSoftObjectPath(ProjectJAuthoredAnimationFixture::AvatarClassPath()),
                [WeakThis,Revision](uint64 Token,bool bLoaded)
                {
                    auto* Self=WeakThis.Get();
                    if (!Self || Self->bFinished || Self->bRenderedRetiring || Self->RenderedRevision!=Revision ||
                        Self->RenderedPreparationToken!=Token || Self->Stage!=39 || Self->GetWorld()->bIsTearingDown) return;
                    const TStrongObjectPtr<AProject_JNetworkLoadGameMode> KeepSelf(Self);
                    const auto Current=[Self,Revision]
                    {
                        return !Self->bFinished && !Self->bRenderedRetiring && Self->RenderedRevision==Revision && Self->Stage==39 &&
                            !Self->GetWorld()->bIsTearingDown && Self->AreRenderedOwnersCurrent();
                    };
                    Self->RenderedPreparationToken=0;
                    if (!Current()) return;
                    if (!bLoaded) { Self->Finish(false,TEXT("Rendered bounded preparation failed")); return; }
                    // One logical Avatar bundle per existing bounded completion;
                    // it contains controller+PS+Avatar, not one physical Actor.
                    FActorSpawnParameters Params; Params.ObjectFlags|=RF_Transient;
                    Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                    auto* Controller=Self->GetWorld()->SpawnActor<AAIController>(Params);
                    if (!Controller) { Self->Finish(false,TEXT("Rendered AI controller spawn failed")); return; }
                    const TStrongObjectPtr<AAIController> KeepController(Controller);
                    if (!Current() || !IsValid(Controller) || Controller->IsActorBeingDestroyed())
                    { if (IsValid(Controller)) Controller->Destroy(); return; }
                    Self->RenderedControllers.Add(Controller);
                    auto* State=Self->GetWorld()->SpawnActor<AProject_JPlayerState>(Params);
                    if (!State) { Self->Finish(false,TEXT("Rendered AI PlayerState spawn failed")); return; }
                    const TStrongObjectPtr<AProject_JPlayerState> KeepState(State);
                    if (!Current() || !IsValid(State))
                    { if (IsValid(State)) State->Destroy(); return; }
                    Self->RenderedStates.Add(State);
                    if (!IsValid(Controller) || Controller->IsActorBeingDestroyed())
                    { Self->Finish(false,TEXT("Rendered AI controller retired during PlayerState spawn")); return; }
                    const int32 Index=Self->RenderedPlayers.Num();
                    Controller->SetPlayerState(State);
                    if (!Current()) return;
                    if (!IsValid(Controller) || !IsValid(State) || Controller->IsActorBeingDestroyed() || Controller->GetPlayerState<AProject_JPlayerState>()!=State)
                    { Self->Finish(false,TEXT("Rendered AI scope changed during PlayerState assignment")); return; }
                    State->SetOwner(Controller);
                    if (!Current()) return;
                    if (!IsValid(Controller) || !IsValid(State) || Controller->GetPlayerState<AProject_JPlayerState>()!=State || State->GetOwner()!=Controller)
                    { Self->Finish(false,TEXT("Rendered AI controller/PS scope changed")); return; }
                    auto* Player=ProjectJAuthoredAnimationFixture::Spawn(Self->GetWorld(),Controller,State,RenderedGrid(Index),true);
                    if (!Player) { Self->Finish(false,TEXT("Rendered authored AI Avatar spawn failed")); return; }
                    const TStrongObjectPtr<AProject_JPlayerCharacter> KeepPlayer(Player);
                    // Construction/Possess/gear callbacks can retire this cohort.
                    if (!Current() || !IsValid(Controller) || !IsValid(State) ||
                        Player->IsActorBeingDestroyed() || Player->GetController()!=Controller || Player->GetPlayerState()!=State)
                    { if (IsValid(Player)) Player->Destroy(); return; }
                    Self->RenderedPlayers.Add(Player);
                    auto* ASC=Cast<UProject_JAbilitySystemComponent>(Player->GetAbilitySystemComponent());
                    if (!ASC || ASC->GetOwnerActor()!=State || ASC->GetAvatarActor()!=Player || Player->GetNetConnection() || Player->GetNetOwningPlayer() ||
                        (ASC->AbilityActorInfo.IsValid() && ASC->AbilityActorInfo->PlayerController.IsValid()))
                    { Self->Finish(false,TEXT("Rendered AI acquired invalid ASC/owning connection")); return; }
                    const TStrongObjectPtr<UProject_JAbilitySystemComponent> KeepASC(ASC);
                    const auto BindingCurrent=[&]
                    {
                        return IsValid(Controller) && !Controller->IsActorBeingDestroyed() && IsValid(State) && !State->IsActorBeingDestroyed() &&
                            IsValid(Player) && !Player->IsActorBeingDestroyed() && Controller->GetPawn()==Player &&
                            Controller->GetPlayerState<AProject_JPlayerState>()==State && State->GetOwner()==Controller &&
                            Player->GetController()==Controller && Player->GetPlayerState()==State && State->GetAbilitySystemComponent()==ASC &&
                            Player->GetAbilitySystemComponent()==ASC && IsValid(ASC) && ASC->GetOwnerActor()==State && ASC->GetAvatarActor()==Player;
                    };
                    // Keep the real progression class. Use the existing replicated
                    // player identity for this fixture's AI roster, after spawn.
                    State->SetPlayerId(RenderedAIPlayerIdBase+Index);
                    if (!Current()) return;
                    if (!BindingCurrent()) { Self->Finish(false,TEXT("Rendered AI scope changed during roster identity assignment")); return; }
                    Player->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn,ECR_Ignore);
                    if (!Current()) return;
                    if (!BindingCurrent()) { Self->Finish(false,TEXT("Rendered AI scope changed during collision preparation")); return; }
                    ASC->AddProjectJLooseGameplayTag(FProject_JGameplayTags::Get().State_CombatMode);
                    if (!Current()) return;
                    if (!BindingCurrent()) { Self->Finish(false,TEXT("Rendered AI scope changed during combat tag preparation")); return; }
                    State->ForceNetUpdate(); Player->ForceNetUpdate();
                });
            return; // Admission rejection retries only on the next existing tick, under the same stage deadline.
        }
        FString Roster=TEXT("actor_index,class_id,actor_id,role,local,foreign_private_empty,public_equipment,presented,health,passed,ps_actor_id,player_id\n");
        int32 ServerWeapons=0, ServerMeshParts=0, ServerClothParts=0, ServerClothTickParts=0, ServerClothSimulationInstances=0;
        for (int32 I=0; I<RenderedPlayers.Num(); ++I)
        {
            auto* Player=RenderedPlayers[I].Get(); const auto Physical=Project_J::Movement::ReadPhysicalFrame(Player);
            const auto* State=Player ? Player->GetPlayerState<AProject_JPlayerState>():nullptr;
            const auto* ASC=State ? State->GetAbilitySystemComponent():nullptr;
            const uint64 Id=RenderedPublicId(Player);
            if (!Player || !State || !ASC || !Id || !Physical.bValid || !Physical.bGrounded || Player->GetLocomotionAnimStateComponent()->bIsLanding ||
                FVector::DistSquared2D(Player->GetActorLocation(),RenderedGrid(I))>25.) return;
            if (Player->GetLocalRole()!=ROLE_Authority || ASC->GetOwnerActor()!=State || ASC->GetAvatarActor()!=Player || (I>=2 &&
                (Player->GetController()!=RenderedControllers[I-2] || State!=RenderedStates[I-2] || State->GetOwner()!=RenderedControllers[I-2] ||
                    Player->GetNetConnection() || Player->GetNetOwningPlayer())))
            { Finish(false,TEXT("Rendered server authority/AI ownership changed")); return; }
            const float Health=ASC->GetNumericAttribute(UProject_JAttributeSet::GetHealthAttribute());
            if (!FMath::IsFinite(Health) || Health<=0) { Finish(false,TEXT("Rendered server Avatar not alive")); return; }
            const auto* Runtime=Player->FindComponentByClass<UProject_JEquipmentRuntimeComponent>();
            if (!Runtime || Runtime->GetPublicEquipment().Items.Num()!=1) return;
            const auto* Presentation=Player->FindComponentByClass<UProject_JWeaponPresentationComponent>();
            ServerWeapons+=Presentation && IsValid(Presentation->GetSpawnedWeapon());
            TInlineComponentArray<USkeletalMeshComponent*> Meshes(Player); ServerMeshParts+=Meshes.Num();
            for (const auto* Mesh:Meshes)
            {
                // Actual allocated simulation groups, separate from asset metadata and tick policy.
                ServerClothSimulationInstances+=Mesh->GetClothingSimulationInstances().Num();
                if (const auto* Asset=Mesh->GetSkeletalMeshAsset(); Asset && Asset->HasActiveClothingAssets())
                { ++ServerClothParts; ServerClothTickParts+=Mesh->IsComponentTickEnabled() && !Mesh->bDisableClothSimulation && !Mesh->IsClothingSimulationSuspended(); }
            }
            Roster+=FString::Printf(TEXT("%d,%s,%llu,3,0,1,1,1,%.9g,1,%llu,%d\n"),I,*State->GetPublicClassId().ToString(),Id,Health,RenderedPublicId(State),State->GetPlayerId());
        }
        const auto* Driver=GetWorld()->GetNetDriver();
        if (!Driver) return;
        FString ConnectionPolicies=TEXT("[");
        for (int32 Slot=0; Slot<2; ++Slot)
        {
            const auto* PC=Clients[Slot].Get();
            const auto* Connection=IsValid(PC) ? PC->GetNetConnection():nullptr;
            if (!IsValid(Connection) || Connection->GetDriver()!=Driver || !Driver->ClientConnections.Contains(Connection)) return;
            if (Slot) ConnectionPolicies+=TEXT(",");
            // Preparation-time policy inputs only, not remaining send/packet allowance.
            ConnectionPolicies+=FString::Printf(TEXT("{\"fixture_slot\":%d,\"current_net_speed_bytes_per_second\":%d,\"max_packet_bytes\":%d}"),
                PC->FixtureSlot,Connection->CurrentNetSpeed,Connection->MaxPacket);
        }
        ConnectionPolicies+=TEXT("]");
        const auto Stats=Registry->GetStats();
        const bool bObservedDedicatedProcess=IsRunningDedicatedServer();
        const bool bObservedPerformanceThreads=FApp::ShouldUseThreadingForPerformance();
        const bool bRequestedPerformanceThreads=FParse::Param(FCommandLine::Get(),TEXT("useperfthreads"));
        UE_LOG(LogProjectJDNetwork,Display,TEXT("RENDERED_SERVER_PERF_THREADS dedicated_process=%d netmode=%d requested=%d should_use_threading_for_performance=%d"),
            bObservedDedicatedProcess,int32(GetNetMode()),bRequestedPerformanceThreads,bObservedPerformanceThreads);
        const FString Preparation=FString::Printf(TEXT("{\"actors\":200,\"human_avatars\":2,\"ai_bundles\":198,\"created_physical_actors\":594,\"creation_wall_s\":%.9f,\"shared_preparations_peak\":%d,\"shared_last_applications\":%d,\"server_net_mode\":%d,\"server_is_dedicated_process\":%s,\"server_should_use_threading_for_performance\":%s,\"server_perf_threads_requested\":%s,\"server_weapon_actors\":%d,\"server_mesh_parts\":%d,\"server_cloth_parts\":%d,\"server_cloth_tick_parts\":%d,\"server_cloth_simulation_instances\":%d,\"server_connection_policies\":%s}"),
            FPlatformTime::Seconds()-RenderedCreationStarted,Stats.PeakPreparations,Stats.LastTickSpawns,int32(GetNetMode()),
            bObservedDedicatedProcess?TEXT("true"):TEXT("false"),bObservedPerformanceThreads?TEXT("true"):TEXT("false"),bRequestedPerformanceThreads?TEXT("true"):TEXT("false"),ServerWeapons,ServerMeshParts,ServerClothParts,ServerClothTickParts,ServerClothSimulationInstances,*ConnectionPolicies);
        if (!FFileHelper::SaveStringToFile(Roster,*(OutputRoot()/TEXT("rendered-roster.csv"))) ||
            !FFileHelper::SaveStringToFile(Preparation,*(OutputRoot()/TEXT("rendered-preparation.json"))))
        { Finish(false,TEXT("Rendered server roster evidence write failed")); return; }
        Rows+=FString::Printf(TEXT("39,%.3f,%d,%u\n"),FPlatformTime::Seconds()-StageStarted,Driver->ClientConnections.Num(),Driver->OutTotalBytes-StageOutBytes);
#if !UE_BUILD_SHIPPING
        if (FParse::Param(FCommandLine::Get(), TEXT("ProjectJPublicMotionProbe")))
            PublicMotionProbe = MakeShared<FProjectJPublicMotionProbe>();
#endif
        if (FParse::Param(FCommandLine::Get(), TEXT("ProjectJNetworkMixedCombat")) && !PrepareMixedNPCs())
        { Finish(false, TEXT("Could not prepare replicated mixed casters")); return; }
        StartRenderedStage(40); return;
    }
    const int32 Phase=Stage-39;
#if !UE_BUILD_SHIPPING
    // Observe the real filter during admission. Only this isolated server then
    // switches to the usual stress policy. Stage 40 still requires both full
    // rosters, private-state isolation, correct equipment and presentation.
    if (Stage == 40 && FPlatformTime::Seconds() - StageStarted >= 4.0 &&
        FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCapRecovery")) &&
        UProject_JCrowdDensityNetObjectFilter::GetConfiguredBaseCrowdCap() > 0)
    {
        const auto Crowd = UProject_JCrowdDensityNetObjectFilter::GetLatestStats(GetWorld());
        auto* Cap = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectJ.Net.MaxVisibleRemoteActors"));
        if (!Cap || Crowd.TrackedObjects < RenderedPopulation || Crowd.EffectiveCap <= 0 ||
            Crowd.LastPassOverCapPairs <= 0 || Crowd.LastPassAllowedPairs <= Crowd.LastPassExemptPairs)
        {
            Finish(false, TEXT("No capped admission evidence before full-roster recovery"));
            return;
        }
        UE_LOG(LogProjectJDNetwork, Display,
            TEXT("RENDERED_CAPPED_ADMISSION base=%d cap=%d tracked=%d allowed=%lld exempt=%lld over=%lld culled=%lld"),
            Cap->GetInt(), Crowd.EffectiveCap, Crowd.TrackedObjects, Crowd.LastPassAllowedPairs,
            Crowd.LastPassExemptPairs, Crowd.LastPassOverCapPairs, Crowd.LastPassCulledPairs);
        Cap->Set(0, ECVF_SetByCode);
        if (Cap->GetInt() != 0) { Finish(false, TEXT("Could not start full-roster recovery")); return; }
    }
    if (PublicMotionProbe && !PublicMotionProbe->Observe(Phase, RenderedPlayers))
    { Finish(false, TEXT("Public motion probe lost its fixed roster or encoding contract")); return; }
#endif
    // Same-machine PlatformTime only. No marks on the wire or per-pawn IO.
    if (Stage == 44)
    {
        CSV_EVENT_GLOBAL_NOLOG(TEXT("ProjectJAttackTick=%.9f"), FPlatformTime::Seconds());
    }
    const uint64 Revision=RenderedRevision;
    auto* MotionCollector=GetGameInstance()->GetSubsystem<UProject_JRenderedCrowdFixture>();
    const double MotionPhaseAge=GetWorld()->GetTimeSeconds()-RenderedPhaseAt;
#if !UE_BUILD_SHIPPING
    if (DeliveryFlushHandle.IsValid() && Phase == 5 && !bRenderedAttack)
    {
        AttackTimings.SetNum(ProjectJAuthoredAnimationFixture::NetworkAttackers());
        for (int32 I = 0; I < AttackTimings.Num(); ++I)
        {
            const auto* Participant = RenderedPlayers[I].Get();
            if (!IsValid(Participant)) { Finish(false, TEXT("Lost attack timing participant")); return; }
            auto& Timing = AttackTimings[I];
            Timing.ActorId = RenderedPublicId(Participant);
            for (int32 Slot = 0; Slot < 2; ++Slot)
                Timing.Distance[Slot] = FVector::Dist(Participant->GetActorLocation(), RenderedPlayers[Slot]->GetActorLocation());
        }
    }
#endif
    for (int32 I=2; I<RenderedPlayers.Num(); ++I)
    {
        auto* Player=RenderedPlayers[I].Get();
        if (!IsValid(Player) || Player->GetController()!=RenderedControllers[I-2] || Player->GetPlayerState()!=RenderedStates[I-2] || !Player->HasAuthority())
        { Finish(false,TEXT("Rendered AI input authority retired")); return; }
        const TStrongObjectPtr<AProject_JPlayerCharacter> KeepPlayer(Player);
        if (MotionCollector && (Phase==3 || Phase==4))
            MotionCollector->ObserveNetworkMotion(Phase,I,Player,Player->GetActorLocation(),Player->GetVelocity(),MotionPhaseAge);
        // Keep bystanders moving and pivoting during the combat wave.
        const bool bBystander = Phase == 5 && I >= ProjectJAuthoredAnimationFixture::NetworkAttackers();
#if !UE_BUILD_SHIPPING
        if (Phase == 5 && !bRenderedAttack && AttackTimings.IsValidIndex(I)) AttackTimings[I].Input = FPlatformTime::Seconds();
#endif
        DriveRenderedInput(Player,bBystander ? 3 : Phase,MotionPhaseAge,bRenderedJump,bRenderedAttack);
        if (bFinished || bRenderedRetiring || RenderedRevision!=Revision) return;
    }
    if (MotionCollector && (Phase==3 || Phase==4))
        for (int32 I=0; I<2; ++I)
            if (const auto* ObservedAvatar=RenderedPlayers[I].Get(); IsValid(ObservedAvatar))
                MotionCollector->ObserveNetworkMotion(Phase,I,ObservedAvatar,ObservedAvatar->GetActorLocation(),ObservedAvatar->GetVelocity(),MotionPhaseAge);
    bRenderedJump|=Phase==4; bRenderedAttack|=Phase==5;
    if (GetWorld()->GetTimeSeconds()-RenderedPhaseAt>=8 &&
        !Clients.ContainsByPredicate([this](const auto& PC){return !IsValid(PC) || PC->ConfirmedStage!=Stage;}))
    {
        const auto* Driver=GetWorld()->GetNetDriver();
        Rows+=FString::Printf(TEXT("%d,%.3f,%d,%u\n"),Stage,FPlatformTime::Seconds()-StageStarted,Driver->ClientConnections.Num(),Driver->OutTotalBytes-StageOutBytes);
        if (MotionCollector) MotionCollector->WriteNetworkMotionWitness(Phase,OutputRoot()/FString::Printf(TEXT("motion-authority-phase%d.csv"),Phase));
        if (Stage==43) ProbeRenderedIrisSelection(GetWorld(),OutputRoot(),RenderedPlayers,Clients,RenderedRevision,false);
        if (Stage<45) StartRenderedStage(Stage+1);
        else
        {
#if !UE_BUILD_SHIPPING
            if (PublicMotionProbe && !FFileHelper::SaveStringToFile(PublicMotionProbe->Rows, *(OutputRoot()/TEXT("public-motion.csv")),
                FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
            { Finish(false, TEXT("Failed to save public motion observations")); return; }
            if (!AttackTimings.IsEmpty())
            {
                FString Data = TEXT("index,actor_id,input_s,active_s,d0_cm,d1_cm\n");
                for (int32 I = 0; I < AttackTimings.Num(); ++I)
                {
                    const auto& Row = AttackTimings[I];
                    Data.Appendf(TEXT("%d,%llu,%.9f,%.9f,%.4f,%.4f\n"), I, Row.ActorId, Row.Input, Row.Active, Row.Distance[0], Row.Distance[1]);
                }
                if (!FFileHelper::SaveStringToFile(Data, *(OutputRoot()/TEXT("engagement.csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
                { Finish(false, TEXT("Failed to save engagement timing")); return; }
            }
            if (DeliveryFlushHandle.IsValid() && !FFileHelper::SaveStringToFile(DeliveryFlushRows,
                *(OutputRoot()/TEXT("delivery-flush.csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
            { Finish(false, TEXT("Failed to save delivery timing")); return; }
#endif
            CleanupRenderedCrowd(); Stage=6; StageStarted=FPlatformTime::Seconds(); Clients[1]->ClientFinish(true);
        }
    }
}

bool AProject_JNetworkLoadGameMode::PrepareMixedNPCs()
{
    UWorld* World = GetWorld();
    auto* Decisions = World ? World->GetSubsystem<UProject_JNPCDecisionSubsystem>() : nullptr;
    if (!Decisions || World->GetNetMode() != NM_DedicatedServer || !RenderedGroundCombat() ||
        !MixedCasters.IsEmpty() || !MixedTargets.IsEmpty()) return false;
    auto* Instance = World->GetGameInstance();
    const auto* Assets = Instance ? Instance->GetSubsystem<UProject_JNetworkFixtureLifetime>() : nullptr;
    if (!Assets) return false;
    MixedDefinition = Assets->MixedNPCDefinition;
    UClass* Class = Assets->MixedNPCClass;
    if (!Class || !MixedDefinition || !MixedDefinition->AttackDefinitionOverride || bRenderedRetiring) return false;
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    for (int32 I = 0; I < 32; ++I)
    {
        const FVector At(-390 + I%8*600, 2300 + I/8*450, 100);
        auto* NPC = World->SpawnActor<AProject_JNPCCharacter>(Class, At, FRotator::ZeroRotator, Params);
        if (!IsValid(NPC)) return false;
        if (bRenderedRetiring) { NPC->Destroy(); return false; }
        MixedCasters.Add(NPC);
        if (!NPC->GetIsReplicated() || !NPC->HasAuthority()) return false;
        auto* Target = World->SpawnActor<AProject_JNPCCharacter>(AProject_JNPCCharacter::StaticClass(),
            At + FVector(120,0,0), FRotator::ZeroRotator, Params);
        if (!IsValid(Target)) return false;
        if (bRenderedRetiring) { Target->Destroy(); return false; }
        MixedTargets.Add(Target);
        auto* ASC = Target->GetAbilitySystemComponent();
        if (!ASC || ASC->GetAvatarActor() != Target) return false;
        ASC->SetNumericAttributeBase(UProject_JAttributeSet::GetMaxHealthAttribute(), 1000.f);
        if (bRenderedRetiring || !IsValid(Target)) return false;
        ASC->SetNumericAttributeBase(UProject_JAttributeSet::GetHealthAttribute(), 1000.f);
        if (bRenderedRetiring || !IsValid(Target) || !Decisions->RegisterTarget(Target, 2)) return false;
    }
    return true;
}

bool AProject_JNetworkLoadGameMode::BeginMixedAttacks()
{
    if (MixedCasters.Num() != 32 || MixedTargets.Num() != 32 || !MixedDefinition) return false;
    for (int32 I = 0; I < 32; ++I)
    {
        auto* Target = MixedTargets[I].Get();
        auto* ASC = IsValid(Target) ? Target->GetAbilitySystemComponent() : nullptr;
        auto* NPC = MixedCasters[I].Get();
        if (!ASC || ASC->GetNumericAttribute(UProject_JAttributeSet::GetHealthAttribute()) != 1000.f ||
            !IsValid(NPC) || !NPC->StartCombatActions(MixedDefinition.Get(), 1) || bRenderedRetiring) return false;
    }
    return true;
}

bool AProject_JNetworkLoadGameMode::VerifyMixedHits() const
{
    int32 Damaged = 0;
    for (const auto& Target : MixedTargets)
    {
        auto* ASC = IsValid(Target.Get()) ? Target->GetAbilitySystemComponent() : nullptr;
        if (ASC && ASC->GetNumericAttribute(UProject_JAttributeSet::GetHealthAttribute()) < 1000.f) ++Damaged;
    }
    UE_LOG(LogProjectJDNetwork, Display, TEXT("MIXED_AUTHORITY casters=%d damaged=%d"), MixedCasters.Num(), Damaged);
    return Damaged == 32 && MixedCasters.Num() == 32;
}

void AProject_JNetworkLoadGameMode::StartRenderedStage(int32 InStage)
{
    if (InStage == 41 && FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCapRecovery")))
    {
        const auto Crowd = UProject_JCrowdDensityNetObjectFilter::GetLatestStats(GetWorld());
        if (Crowd.EffectiveCap != 0 || Crowd.LastPassOverCapPairs != 0 ||
            Crowd.TrackedObjects < RenderedPopulation || Crowd.LastPassAllowedPairs < 2 * RenderedPopulation)
        {
            Finish(false, TEXT("Full-roster filter did not recover"));
            return;
        }
        UE_LOG(LogProjectJDNetwork, Display, TEXT("RENDERED_RECOVERED_ADMISSION cap=0 tracked=%d allowed=%lld"),
            Crowd.TrackedObjects, Crowd.LastPassAllowedPairs);
    }
    Stage=InStage; StageStarted=FPlatformTime::Seconds(); RenderedPhaseAt=GetWorld()->GetTimeSeconds();
    StageOutBytes=GetWorld()->GetNetDriver()->OutTotalBytes;
    bRenderedJump=bRenderedAttack=false; RequiredPulse=Pulse+1;
    if (MixedDefinition && ((InStage == 44 && !BeginMixedAttacks()) || (InStage == 45 && !VerifyMixedHits())))
    { Finish(false, TEXT("Mixed NPC action or damage verification failed")); return; }
    if (InStage == 45)
        for (const auto& NPC : MixedCasters) if (IsValid(NPC.Get())) NPC->StopCombatActions();
#if !UE_BUILD_SHIPPING
    if (InStage==42 && FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedDeliveryTiming")))
    {
        DeliveryFlushRows = TEXT("slot,server_ms,flush_s,last_packet,send_s\n");
        DeliveryFlushRows.Reserve(160000);
        DeliveryFlushHandle = GetWorld()->OnPostTickFlush().AddWeakLambda(this, [this]()
        {
            if (bFinished || bRenderedRetiring || Stage < 42 || Stage > 44 || DeliveryFlushRows.Len() > 512000) return;
            if (Stage == 44)
            {
                static const FName ActiveTier(TEXT("ProjectJCombatActive"));
                const double Now = FPlatformTime::Seconds();
                for (int32 I = 0; I < AttackTimings.Num(); ++I)
                    if (!AttackTimings[I].Active && IsValid(RenderedPlayers[I].Get()) && RenderedPlayers[I]->GetAppliedIrisPrioritizerName() == ActiveTier)
                        AttackTimings[I].Active = Now;
            }
            const auto* Manager = GetWorld()->GetSubsystem<UNetworkPredictionWorldManager>();
            if (!Manager) return;
            const auto& State = Manager->GetVariableTickState();
            const int32 ServerMS = State.Frames[State.PendingFrame].TotalMS;
            const double Flush = FPlatformTime::Seconds();
            for (const auto& PC : Clients)
            {
                const auto* Connection = IsValid(PC) ? PC->GetNetConnection() : nullptr;
                if (!Connection || Connection->OutPacketId <= 0) continue;
                // UNetConnection advances OutPacketId after writing the lag ring.
                // This is a batch boundary, not a particular actor's packet.
                const int32 Last = Connection->OutPacketId - 1;
                const int32 Slot = Last & (UE_ARRAY_COUNT(Connection->OutLagPacketId)-1);
                const double Sent = Connection->OutLagPacketId[Slot] == Last ? Connection->OutLagTime[Slot] : 0.;
                DeliveryFlushRows.Appendf(TEXT("%d,%d,%.9f,%d,%.9f\n"), PC->FixtureSlot, ServerMS, Flush, Last, Sent);
            }
        });
    }
#endif
    if (InStage==43) ProbeRenderedIrisSelection(GetWorld(),OutputRoot(),RenderedPlayers,Clients,RenderedRevision,true);
    for (AProject_JNetworkLoadController* PC:Clients)
    {
        PC->ConfirmedStage=INDEX_NONE;
        PC->ClientConfigure(Stage,PC->FixtureSlot,ExpectedIds(PC->FixtureSlot),Items[PC->FixtureSlot],true,RequiredPulse);
    }
    UE_LOG(LogProjectJDNetwork,Display,TEXT("RENDERED_PHASE stage=%d actors=200 ai=198 humanOwners=2 realConnections=2"),Stage);
}

void AProject_JNetworkLoadGameMode::CleanupRenderedCrowd()
{
    if (bRenderedRetiring) return;
    const TStrongObjectPtr<AProject_JNetworkLoadGameMode> KeepSelf(this);
    bRenderedRetiring=true; ++RenderedRevision;
    for (const auto& NPC : MixedCasters)
        if (IsValid(NPC.Get())) { NPC->StopCombatActions(); if (IsValid(NPC.Get())) NPC->Destroy(); }
    auto* Decisions = GetWorld() ? GetWorld()->GetSubsystem<UProject_JNPCDecisionSubsystem>() : nullptr;
    for (const auto& Target : MixedTargets)
        if (IsValid(Target.Get()))
        {
            if (Decisions) Decisions->UnregisterTarget(Target.Get());
            if (IsValid(Target.Get())) Target->Destroy();
        }
    MixedCasters.Reset(); MixedTargets.Reset(); MixedDefinition = nullptr;
#if !UE_BUILD_SHIPPING
    PublicMotionProbe.Reset();
    if (DeliveryFlushHandle.IsValid())
    {
        if (UWorld* World = GetWorld()) World->OnPostTickFlush().Remove(DeliveryFlushHandle);
        DeliveryFlushHandle.Reset();
        DeliveryFlushRows.Empty();
        AttackTimings.Empty();
    }
#endif
    const uint64 Token=RenderedPreparationToken; RenderedPreparationToken=0;
    const TStrongObjectPtr<UActorComponent> LeaseOwner(RenderedPreparationOwner.Get()); RenderedPreparationOwner.Reset();
    if (auto* Registry=GetWorld()->GetSubsystem<UProject_JWorldEventRegistry>())
        if (Token && LeaseOwner.IsValid()) Registry->ReleasePreparation(Token,LeaseOwner.Get());
    // Close lease/revision before callbacks; UPROPERTY arrays remain pinned by
    // this Mode until all reentrant input/ability/Destroy callbacks have returned.
    for (int32 I=0; I<RenderedPlayers.Num(); ++I)
        if (auto* Player=RenderedPlayers[I].Get(); IsValid(Player))
        {
            const TStrongObjectPtr<AProject_JPlayerCharacter> KeepPlayer(Player);
            Player->GetLocomotionAnimStateComponent()->SetMoveInput(FVector2D::ZeroVector); Player->StopJumping();
            if (auto* ASC=Player->GetAbilitySystemComponent()) ASC->CancelAllAbilities();
            if (I>=2 && IsValid(Player)) Player->Destroy();
        }
    for (const auto& Controller:RenderedControllers) if (IsValid(Controller.Get())) Controller->Destroy();
    for (const auto& State:RenderedStates) if (IsValid(State.Get())) State->Destroy();
    RenderedPlayers.Reset(); RenderedControllers.Reset(); RenderedStates.Reset();
}
