#include "Testing/Project_JOnlineLoginFixture.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Network/Project_JRegionBoundarySubsystem.h"
#include "Components/BoxComponent.h"

#include "Backend/Project_JOnlineWorldSubsystem.h"
#include "Backend/Project_JServerDrainSubsystem.h"
#include "AbilitySystemComponent.h"
#include "GameplayEffect.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "CharacterClass/Project_JCharacterClassDefinition.h"
#include "CharacterClass/Project_JCharacterDataSubsystem.h"
#include "CharacterClass/Project_JProgressionComponent.h"
#include "Components/Project_JInventoryComponent.h"
#include "Containers/Ticker.h"
#include "Crafting/Project_JCraftingStation.h"
#include "Engine/GameInstance.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "UnrealClient.h"
#include "EngineUtils.h"
#include "Game/Project_JPlayerState.h"
#include "Social/Project_JSocialSubsystem.h"
#include "Game/Project_JQuestComponent.h"
#include "Gathering/Project_JGatheringNode.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerStart.h"
#include "HAL/PlatformMisc.h"
#include "Inventory/Project_JItemDefinition.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Movement/Project_JMoverComponent.h"
#include "Project_JPlayerCharacter.h"
#include "Project_JAttributeSet.h"
#include "Project_JNPCCharacter.h"
#include "UI/Project_JPlayerHUDWidget.h"
#include "World/Project_JWorldEncounter.h"
#include "World/Project_JWorldPortal.h"
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "UObject/UObjectGlobals.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogProjectJOnlineLoginFixture, Log, All);

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
// Client success may be reported from an RPC, a ticker after disconnect,
// or a map transition. The last world can already be gone. Let the normal
// editor pump finish package callbacks and dependent animation compilation
// before shutdown starts flushing packages. Never turn an error into success.
static void FinishOnlineFixtureClient(FString IdleMarker = TEXT("ONLINE_FIXTURE_CLIENT_IDLE"))
{
	const double Deadline = FPlatformTime::Seconds() + 45.;
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
		[Marker = MoveTemp(IdleMarker), Deadline, IdleFrame = MAX_uint64](float) mutable
	{
		if (IsEngineExitRequested()) return false;
		if (FPlatformTime::Seconds() >= Deadline)
		{
			UE_LOG(LogProjectJOnlineLoginFixture, Error, TEXT("ONLINE_FIXTURE_LOADER_TIMEOUT %s"), *Marker);
			FPlatformMisc::RequestExitWithStatus(false, 24);
			return false;
		}
		if (IsAsyncLoading() || FAssetCompilingManager::Get().GetNumRemainingAssets() != 0)
		{
			IdleFrame = MAX_uint64;
			return true;
		}
		// Completion delegates can enqueue another package later in this frame.
		if (IdleFrame == MAX_uint64 || IdleFrame == GFrameCounter)
		{
			IdleFrame = GFrameCounter;
			return true;
		}
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("%s"), *Marker);
		FPlatformMisc::RequestExit(false);
		return false;
	}));
}

static const FName OnlineDungeonFixtureId(TEXT("LocalOnlineDungeon"));
static const FName DungeonAdvancementIds[] = {TEXT("DungeonAdvancementOne"), TEXT("DungeonAdvancementTwo"), TEXT("DungeonAdvancementReplace")};
static const FName OnlineQuestFixtureId(TEXT("Native.OnlineReward"));
static const FName PriorQuestFixtureId(TEXT("native.quest.ownerhistory"));
static const FName OnlineQuestFixtureEvent(TEXT("Native.OnlineReward.Event"));
static constexpr int32 DrainFixtureChannel = 4;
static constexpr int32 ChatFixtureChannel = 5;

static bool IsRegionBoundaryFixture()
{
	return FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineLoginFixture")) &&
		FParse::Param(FCommandLine::Get(), TEXT("ProjectJBoundaryFixture"));
}

static bool IsBoundaryContinuityFixture()
{
	return IsRegionBoundaryFixture() && FParse::Param(FCommandLine::Get(), TEXT("ProjectJBoundaryContinuityFixture"));
}

static bool IsRollingRegionFixture()
{
	return IsBoundaryContinuityFixture() && FParse::Param(FCommandLine::Get(), TEXT("ProjectJRollingRegionFixture"));
}

static bool UsesOnlineEntryFloor()
{
	return FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineChatFixture")) ||
		FParse::Param(FCommandLine::Get(), TEXT("ProjectJVerifyOnlineQuest"));
}

static void InstallFixtureFloor(UWorld* World)
{
	// Entry has no geometry. Match both endpoints, including a spawn the
	// engine resolves near the world origin when another start is occupied.
	if (!World || (!IsBoundaryContinuityFixture() && !UsesOnlineEntryFloor())) return;
	for (TActorIterator<AActor> It(World); It; ++It)
		if (It->ActorHasTag(TEXT("ProjectJBoundaryFloor"))) return;
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	auto* Floor = World->SpawnActor<AActor>(Params);
	if (!Floor) return;
	Floor->Tags.Add(TEXT("ProjectJBoundaryFloor"));
	auto* Box = NewObject<UBoxComponent>(Floor);
	Floor->SetRootComponent(Box);
	Floor->AddInstanceComponent(Box);
	Box->SetMobility(EComponentMobility::Static);
	Box->SetRelativeLocation(FVector(0., 0., IsBoundaryContinuityFixture() ? 4700. : -200.));
	Box->SetBoxExtent(FVector(10000., 5000., 100.));
	Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Box->SetCollisionObjectType(ECC_WorldStatic);
	Box->SetCollisionResponseToAllChannels(ECR_Block);
	Box->RegisterComponent();
}

static bool IsOnlineChatFixture()
{
	return FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineLoginFixture"))
		&& FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineChatFixture"));
}

static bool IsOnlineDrainFixture()
{
	return FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineLoginFixture"))
		&& FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineDrainFixture"));
}
#endif

AProject_JOnlineLoginFixture::AProject_JOnlineLoginFixture()
{
	PlayerControllerClass = AProject_JOnlineLoginFixtureController::StaticClass();
	DefaultPawnClass = ACharacter::StaticClass();
}

void AProject_JOnlineLoginFixture::BeginPlay()
{
	Super::BeginPlay();
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (!FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineLoginFixture"))) return;
	bAuthoredSandbox = FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineAuthoredSandbox"));
	if (GetNetMode() == NM_DedicatedServer)
	{
		FParse::Value(FCommandLine::Get(), TEXT("ProjectJPublicVisits="), RemainingPublicVisits);
		InstallFixtureFloor(GetWorld());
		bDungeonSource = FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineDungeonSource"));
		bDungeonDestination = FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineDungeonDestination"));
		bVerifyDungeonAdvancement = (bDungeonSource || bDungeonDestination)
			&& FParse::Param(FCommandLine::Get(), TEXT("ProjectJVerifyDungeonAdvancement"));
		if (bVerifyDungeonAdvancement)
		{
			auto* Data = GetGameInstance()->GetSubsystem<UProject_JCharacterDataSubsystem>();
			auto* Class = Data && Data->EnsurePrimaryAssetDefinitions() ? Data->GetClassDefinition(FName(TEXT("GreatSword"))) : nullptr;
			if (!Class) { FPlatformMisc::RequestExitWithStatus(false, 16); return; }
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(DungeonAdvancementIds); ++Index)
			{
				auto* Entry = NewObject<UProject_JCharacterAdvancementDefinition>(Data);
				Entry->AdvancementId = DungeonAdvancementIds[Index];
				Entry->BaseClass = Class;
				Entry->RequiredLevel = 1;
				if (Index > 0) Entry->RequiredAdvancementIds.Add(DungeonAdvancementIds[Index - 1]);
				if (Index == 2) Entry->AbilityGrantPolicy = EProject_JAdvancementAbilityGrantPolicy::ReplacePreviousAdvancement;
				Data->AdvancementDefinitions.Add(Entry);
			}
			if (!Data->LoadPrimaryAssetDefinitions()) { FPlatformMisc::RequestExitWithStatus(false, 16); return; }
		}
		if ((bDungeonSource || bDungeonDestination) && !bAuthoredSandbox)
		{
			FixtureDungeon = NewObject<UProject_JDungeonDefinition>(this);
			FixtureDungeon->DungeonId = OnlineDungeonFixtureId;
			GetGameInstance()->GetSubsystem<UProject_JDungeonInstanceSubsystem>()->RegisterDungeonDefinition(FixtureDungeon);
		}
		if (bAuthoredSandbox || (!bDungeonSource && !bDungeonDestination))
		{
			DefaultPawnClass = LoadClass<AProject_JPlayerCharacter>(nullptr, TEXT("/Game/Character_BPs/Spellblade/BP_Spellblade.BP_Spellblade_C"));
			if (!DefaultPawnClass) { FPlatformMisc::RequestExitWithStatus(false, 6); return; }
		}
	}
	if (!bAuthoredSandbox)
	{
		const double SpawnZ = UsesOnlineEntryFloor() ? 0. : 5000.;
		const int32 Count = IsOnlineChatFixture() ? 2 : 1;
		for (int32 I = 0; I < Count; ++I)
		{
			const FVector Point((I - (Count - 1) * .5) * 400., 0., SpawnZ);
			if (!GetWorld()->SpawnActor<APlayerStart>(Point, FRotator::ZeroRotator))
			{
				UE_LOG(LogProjectJOnlineLoginFixture, Error, TEXT("Unable to create fixture start %d"), I);
				FPlatformMisc::RequestExitWithStatus(false, 6);
				return;
			}
		}
	}
	FTimerHandle Timeout;
	// The chat runner supervises startup and exercise separately. Keep its
	// process watchdog beyond both wall-time windows on a loaded local host.
	const float TimeoutSeconds = (IsOnlineChatFixture() || IsRollingRegionFixture()) ? 240.f : IsRegionBoundaryFixture() ? 140.f : 65.f;
	GetWorldTimerManager().SetTimer(Timeout, [] { FPlatformMisc::RequestExitWithStatus(false, 7); }, TimeoutSeconds, false);
	UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_FIXTURE_READY"));
#endif
}

void AProject_JOnlineLoginFixture::HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer)
{
	Super::HandleStartingNewPlayer_Implementation(NewPlayer);
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	const bool bDrain = IsOnlineDrainFixture();
	const bool bVerifyQuest = FParse::Param(FCommandLine::Get(), TEXT("ProjectJVerifyOnlineQuest"));
	if (RemainingPublicVisits > 0)
	{
		const auto* State = NewPlayer ? NewPlayer->GetPlayerState<AProject_JPlayerState>() : nullptr;
		if (State && NewPlayer->GetPawn() && GetOnlineEpoch(State) > 0)
			UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("PUBLIC_REGION_ADMISSION zone=%s epoch=%lld"),
				*GetWorld()->GetMapName(), static_cast<long long>(GetOnlineEpoch(State)));
		return;
	}
	if (!bDungeonSource && !bDungeonDestination && !bDrain && !bVerifyQuest) return;
	auto* PC = Cast<AProject_JOnlineLoginFixtureController>(NewPlayer);
	auto* State = PC ? PC->GetPlayerState<AProject_JPlayerState>() : nullptr;
	if (!PC || GetOnlineEpoch(State) <= 0 || !PC->GetPawn()) return;
	if (bVerifyQuest)
	{
		PrepareOnlineQuest(*State);
		return;
	}
	if (bDrain)
	{
		// Start outside the login stack so the normal join and possession messages are sent.
		GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]
		{
			auto* Drain = GetGameInstance()->GetSubsystem<UProject_JServerDrainSubsystem>();
			if (!Drain || !Drain->BeginGracefulDrain(TEXT("LocalVerification"), 5.f, FString(), true))
				FPlatformMisc::RequestExitWithStatus(false, 15);
		}));
		return;
	}
	if (bVerifyDungeonAdvancement)
	{
		AdvanceDungeonAdvancement(PC, bDungeonOutbound ? 3 : (bDungeonDestination ? 2 : 0));
		return;
	}
	StartDungeonProbe(PC, State);
#endif
}

void AProject_JOnlineLoginFixture::AdvanceDungeonAdvancement(AProject_JOnlineLoginFixtureController* PC, int32 ExpectedHistory)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	auto* State = PC ? PC->GetPlayerState<AProject_JPlayerState>() : nullptr;
	const auto* Progression = State ? State->FindComponentByClass<UProject_JProgressionComponent>() : nullptr;
	if (!Progression || GetOnlineEpoch(State) <= 0)
	{
		FPlatformMisc::RequestExitWithStatus(false, 16);
		return;
	}
	const TArray<FName> Expected(DungeonAdvancementIds, ExpectedHistory);
	const auto& Actual = Progression->GetAcquiredAdvancements();
	const auto& Active = Progression->GetState().ActiveAdvancements;
	if (Actual != Expected || Active.Num() != (ExpectedHistory == 3 ? 1 : ExpectedHistory)
		|| (ExpectedHistory == 3 && (!Active[0] || Active[0]->AdvancementId != DungeonAdvancementIds[2])))
	{
		UE_LOG(LogProjectJOnlineLoginFixture, Error, TEXT("ONLINE_ADVANCEMENT_HISTORY_MISMATCH expected=%d acquired=%d active=%d"),
			ExpectedHistory, Actual.Num(), Active.Num());
		FPlatformMisc::RequestExitWithStatus(false, 16);
		return;
	}
	const int32 TargetHistory = bDungeonDestination || bDungeonOutbound ? 3 : 2;
	if (ExpectedHistory == TargetHistory)
	{
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_ADVANCEMENT_PROJECTION phase=%s history=%d active=%d"),
			bDungeonDestination ? TEXT("dungeon") : (bDungeonOutbound ? TEXT("return") : TEXT("source")), Actual.Num(), Active.Num());
		StartDungeonProbe(PC, State);
		return;
	}
	FProject_JPersistentEdit Edit;
	Edit.Kind = EProject_JPersistentEdit::Advancement;
	Edit.Request = FGuid::NewGuid();
	Edit.ProgressionDefinition = DungeonAdvancementIds[ExpectedHistory];
	if (!SubmitOnlineInventoryEdit(State, Edit,
		[Mode = TWeakObjectPtr<ThisClass>(this), Controller = TWeakObjectPtr<AProject_JOnlineLoginFixtureController>(PC), ExpectedHistory]
		(bool bConfirmed, bool)
		{
			if (!bConfirmed) { FPlatformMisc::RequestExitWithStatus(false, 16); return; }
			if (Mode.IsValid()) Mode->AdvanceDungeonAdvancement(Controller.Get(), ExpectedHistory + 1);
		}))
	{
		FPlatformMisc::RequestExitWithStatus(false, 16);
	}
#endif
}

void AProject_JOnlineLoginFixture::StartDungeonProbe(AProject_JOnlineLoginFixtureController* PC, AProject_JPlayerState* State)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	auto* Dungeon = GetGameInstance()->GetSubsystem<UProject_JDungeonInstanceSubsystem>();
	if (bDungeonSource && bDungeonOutbound)
	{
		if (FVector::DistSquared2D(PC->GetPawn()->GetActorLocation(), FixtureAnchor) > 1.)
		{ FPlatformMisc::RequestExitWithStatus(false, 11); return; }
		bDungeonReturned = true;
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_DUNGEON_RETURNED_AT_ANCHOR"));
		PC->ClientFinishOnlineDungeon();
		return;
	}
	const TWeakObjectPtr<AProject_JOnlineLoginFixtureController> WeakPlayer(PC);
	FTimerHandle Delay;
	if (bDungeonDestination || bAuthoredSandbox)
	{
		DungeonPlayer = PC;
		if (bDungeonDestination)
		{
			if (!bAuthoredSandbox && (!FixtureDungeon || !Dungeon->ResolveFinalBossDefeat(*FixtureDungeon)))
			{ FPlatformMisc::RequestExitWithStatus(false, 12); return; }
			UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_DUNGEON_DESTINATION_JOINED"));
		}
		else
		{
			if (auto* Quests = State->FindComponentByClass<UProject_JQuestComponent>(); !Quests || !Quests->Accept(TEXT("Prototype.GatherAndCraft")))
			{ FPlatformMisc::RequestExitWithStatus(false, 13); return; }
		}
		GetWorldTimerManager().SetTimer(DungeonProbe, this, &ThisClass::AdvanceDungeonProbe, .2f, true);
		return;
	}
	GetWorldTimerManager().SetTimer(Delay, FTimerDelegate::CreateWeakLambda(this, [this, WeakPlayer]
	{
		auto* Player = WeakPlayer.Get();
		if (!Player || !Player->GetPawn()) return;
		FixtureAnchor = Player->GetPawn()->GetActorLocation();
		bDungeonOutbound = UProject_JMMOClientBridgeComponent::DispatchDungeonEntryForPlayer(Player,
			EProject_JDungeonEntrySource::MenuUI, OnlineDungeonFixtureId, true);
		if (!bDungeonOutbound) FPlatformMisc::RequestExitWithStatus(false, 10);
	}), .75f, false);
#endif
}

void AProject_JOnlineLoginFixture::PrepareOnlineQuest(AProject_JPlayerState& State)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	auto* Quests = State.FindComponentByClass<UProject_JQuestComponent>();
	if (!Quests || Quests->FindDefinition(OnlineQuestFixtureId)) return;
	auto* Definition = NewObject<UProject_JQuestDefinition>(Quests);
	Definition->QuestId = OnlineQuestFixtureId;
	Definition->ObjectiveEvent = OnlineQuestFixtureEvent;
	Definition->RewardExperience = 25;
	auto& Item = Definition->RewardItems.AddDefaulted_GetRef();
	Item.Definition = TEXT("ManaPotion");
	Item.Count = 2;
	Quests->Definitions.Add(Definition);
	GetWorldTimerManager().SetTimer(OnlineQuestProbe, FTimerDelegate::CreateWeakLambda(this,
		[this, Player = TWeakObjectPtr<AProject_JPlayerState>(&State), Lease = State.CaptureServerSession()]
		{
			auto* Owner = Player.Get();
			if (!Owner || !Owner->IsServerSessionCurrent(Lease)) { GetWorldTimerManager().ClearTimer(OnlineQuestProbe); return; }
			auto* Quest = Owner->FindComponentByClass<UProject_JQuestComponent>();
			const auto* Inventory = Owner->GetInventoryComponent();
			if (!Quest || !Inventory || Inventory->GetItemInstances().Num() != 2) return;
			const auto* Progress = Quest->States.FindByPredicate([](const auto& Entry) { return Entry.QuestId == OnlineQuestFixtureId; });
			if (!Progress) { Quest->Accept(OnlineQuestFixtureId); return; }
			if (Quest->TryRecordObjective(OnlineQuestFixtureEvent)) GetWorldTimerManager().ClearTimer(OnlineQuestProbe);
		}), .25f, true);
#endif
}

void AProject_JOnlineLoginFixture::AdvanceDungeonProbe()
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	auto* PC = DungeonPlayer.Get();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	auto* State = PC ? PC->GetPlayerState<AProject_JPlayerState>() : nullptr;
	if (!Pawn || GetOnlineEpoch(State) <= 0) return;
	auto* Dungeon = GetGameInstance()->GetSubsystem<UProject_JDungeonInstanceSubsystem>();
	if (bDungeonDestination)
	{
		if (bAuthoredSandbox && !bBossDefeatIssued)
		{
			for (TActorIterator<AProject_JWorldEncounter> It(GetWorld()); It; ++It)
			{
				auto* Boss = It->GetActiveNPC();
				if (!It->bTriggerDungeonClearOnDefeat || !Boss || !Boss->GetAbilitySystemComponent()) continue;
				Boss->GetAbilitySystemComponent()->SetNumericAttributeBase(UProject_JAttributeSet::GetHealthAttribute(), 0.f);
				bBossDefeatIssued = true;
				UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_SANDBOX_BOSS_DEFEATED"));
				break;
			}
		}
		if (!Dungeon->IsDungeonClearedFor(State->GetCharacterId().Value)) return;
		GetWorldTimerManager().ClearTimer(DungeonProbe);
		PC->FindComponentByClass<UProject_JMMOClientBridgeComponent>()->ServerRequestDungeonReturn();
		return;
	}

	auto* Quests = State->FindComponentByClass<UProject_JQuestComponent>();
	FProject_JQuestDefinitionIndex Definitions;
	Quests->BuildDefinitionIndex(Definitions);
	const auto* Definition = Definitions.FindRef(TEXT("Prototype.GatherAndCraft"));
	const auto Snapshot = Quests->CaptureSnapshot();
	const auto* Progress = Snapshot.States.FindByPredicate([](const auto& Quest) { return Quest.QuestId == TEXT("Prototype.GatherAndCraft"); });
	if (!Definition || !Progress) return;
	const auto* Goal = Definition->Objectives.FindByPredicate([](const auto& Value) { return Value.Kind == EProject_JQuestObjectiveKind::CraftRecipe; });
	if (!Goal) return;
	if (Progress->GetObjectiveCount(Goal->ObjectiveId) == 0)
	{
		if (bCraftDispatched) return;
		for (TActorIterator<AProject_JGatheringNode> Node(GetWorld()); Node; ++Node)
			if (Node->YieldItemId == TEXT("HealthPotion") && !HarvestedTestNodes.Contains(Node->NodeId))
			{
				Pawn->SetActorLocation(Node->GetActorLocation() + FVector(100., 0., 50.));
				if (Node->TryGather(Pawn))
				{
					HarvestedTestNodes.Add(Node->NodeId);
					UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_SANDBOX_GATHER_ADMITTED %s"), *Node->NodeId.ToString());
				}
				return;
			}
		for (TActorIterator<AProject_JCraftingStation> It(GetWorld()); It; ++It)
			if (It->RecipeId == Goal->TargetId && It->RecipeVersion == Goal->TargetVersion)
			{
				Pawn->SetActorLocation(It->GetActorLocation() + FVector(120., 0., 75.));
				bCraftDispatched = It->TryCraft(Pawn);
				return;
			}
		return;
	}
	// A deterministic GAS hit exercises the placed encounter's threat and reward paths independently of input timing.
	for (TActorIterator<AProject_JWorldEncounter> It(GetWorld()); It; ++It)
	{
		if (It->EncounterId != TEXT("Sandbox_FieldBoss_01")) continue;
		if (bFieldDefeatIssued && It->Phase == EProject_JEncounterPhase::Cooldown) break;
		if (bFieldDefeatIssued) return;
		if (It->Phase != EProject_JEncounterPhase::Active)
		{
			Pawn->SetActorLocation(It->GetActorLocation() + FVector(250., 0., 100.));
			return;
		}
		if (auto* Boss = It->GetActiveNPC())
		{
			auto* Source = State->GetAbilitySystemComponent();
			auto* Target = Boss->GetAbilitySystemComponent();
			if (!Source || !Target || !It->BossLootTable) return;
			auto* Damage = NewObject<UGameplayEffect>(this);
			auto& Modifier = Damage->Modifiers.AddDefaulted_GetRef();
			Modifier.Attribute = UProject_JAttributeSet::GetHealthAttribute();
			Modifier.ModifierOp = EGameplayModOp::Additive;
			Modifier.ModifierMagnitude = FScalableFloat(-Target->GetNumericAttribute(Modifier.Attribute));
			Target->ApplyGameplayEffectToSelf(Damage, 1.f, Source->MakeEffectContext());
			bFieldDefeatIssued = true;
			UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_SANDBOX_FIELD_HIT hp=%.0f"), Target->GetNumericAttribute(Modifier.Attribute));
		}
		return;
	}
	if (!bFieldDefeatIssued) return;
	UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_SANDBOX_CRAFT_PROGRESS %d"), Progress->GetObjectiveCount(Goal->ObjectiveId));
	for (TActorIterator<AProject_JWorldPortal> It(GetWorld()); It; ++It)
		if (It->DungeonId == TEXT("Dungeon_Starter"))
		{
			Pawn->SetActorLocation(It->GetActorLocation() + FVector(90., 0., 40.));
			FixtureAnchor = Pawn->GetActorLocation();
			bDungeonOutbound = It->CanInteract_Implementation(Pawn);
			if (!bDungeonOutbound) { FPlatformMisc::RequestExitWithStatus(false, 14); return; }
			It->Interact_Implementation(Pawn);
			GetWorldTimerManager().ClearTimer(DungeonProbe);
			return;
		}
#endif
}

void AProject_JOnlineLoginFixture::Logout(AController* Exiting)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	const auto* State = Exiting ? Exiting->GetPlayerState<AProject_JPlayerState>() : nullptr;
	// The transport has already closed when Logout runs. Identity was installed
	// only after PostgreSQL admission and survives long enough to inspect here.
	const bool bVerified = GetNetMode() == NM_DedicatedServer && State && State->GetCharacterId().IsValid()
		&& FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineLoginFixture"));
#endif
	Super::Logout(Exiting);
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	// The source has already revoked its local session before absolute travel.
	if (IsRegionBoundaryFixture() && RemainingPublicVisits > 0)
	{
		if (--RemainingPublicVisits == 0) FPlatformMisc::RequestExit(false);
		return;
	}
	if (bVerified && RemainingPublicVisits > 0)
	{
		if (--RemainingPublicVisits == 0) FPlatformMisc::RequestExit(false);
		return;
	}
	if (bVerified && IsOnlineDrainFixture())
	{
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_DRAIN_AUTHORIZED_LOGOUT"));
		return; // The real drain subsystem owns final shutdown after its outbox check.
	}
	if (bVerified && IsOnlineChatFixture())
	{
		if (ChatFixturePhase != TEXT("Complete")) { FPlatformMisc::RequestExitWithStatus(false, 18); return; }
		if (++ChatFixtureLogouts == 2) FPlatformMisc::RequestExit(false);
		return;
	}
	if (bVerified && (!bDungeonSource || bDungeonReturned)) FPlatformMisc::RequestExit(false);
#endif
}

void AProject_JOnlineLoginFixtureController::ClientFinishOnlineDungeon_Implementation()
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (!FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineLoginFixture"))) return;
	UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_DUNGEON_CLIENT_FINISHED"));
	FinishOnlineFixtureClient();
#endif
}

void AProject_JOnlineLoginFixtureController::BeginPlay()
{
	Super::BeginPlay();
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (!IsLocalController() || GetNetMode() != NM_Standalone || !FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineLoginFixture"))) return;
	FGuid LoginCharacter;
	if (!FGuid::Parse(FPlatformMisc::GetEnvironmentVariable(TEXT("PROJECT_J_TEST_LOGIN_CHARACTER")), LoginCharacter)) return;
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
	{
		FPlatformMisc::RequestExitWithStatus(false, 7);
		return false;
	}), IsOnlineChatFixture() ? 240.f : IsRollingRegionFixture() ? 170.f : IsRegionBoundaryFixture() ? 90.f : 58.f);
	auto* Online = GetGameInstance()->GetSubsystem<UProject_JOnlineWorldSubsystem>();
	const FString Access = FPlatformMisc::GetEnvironmentVariable(TEXT("PROJECT_J_TEST_LOGIN_ACCESS"));
	FString FixtureZone = FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineAuthoredSandbox"))
		? TEXT("Test_MMO_Sandbox") : TEXT("Entry");
	FString Route;
	if (FParse::Value(FCommandLine::Get(), TEXT("ProjectJPublicRoute="), Route, false))
	{
		TArray<FString> Zones;
		Route.ParseIntoArray(Zones, TEXT(","), false);
		if (Zones.Num() != 3 || Zones[0].IsEmpty() || Zones[1].IsEmpty() || Zones[0] == Zones[1] || Zones[0] != Zones[2])
		{ FPlatformMisc::RequestExitWithStatus(false, 4); return; }
		FixtureZone = Zones[0];
		// GameInstance and its real login service survive absolute travel; each controller is reacquired.
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[GI = TWeakObjectPtr<UGameInstance>(GetGameInstance()), Zones, LoginCharacter, Access, Hop = 0](float) mutable
		{
			if (!GI.IsValid()) return false;
			UWorld* World = GI->GetWorld();
			auto* PC = World ? GI->GetFirstLocalPlayerController(World) : nullptr;
			if (!PC || World->GetNetMode() != NM_Client || !PC->GetPawn() || World->GetMapName() != Zones[Hop]) return true;
			UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("PUBLIC_REGION_POSSESSED hop=%d zone=%s"), Hop + 1, *Zones[Hop]);
			if (++Hop == Zones.Num()) { FinishOnlineFixtureClient(); return false; }
			if (GI->GetSubsystem<UProject_JOnlineWorldSubsystem>()->ConnectCharacter(PC, Access, LoginCharacter, Zones[Hop], 1)) return true;
			FPlatformMisc::RequestExitWithStatus(false, 4);
			return false;
		}), .5f);
	}
	Online->OnConnectDispatched.AddUniqueDynamic(this, &ThisClass::ObserveConnection);
	Online->OnLoginQueued.AddUniqueDynamic(this, &ThisClass::ObserveQueuePosition);
	const auto WeakThis = TWeakObjectPtr<ThisClass>(this);
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis, Online, LoginCharacter, Access, FixtureZone](float)
	{
		const int32 Channel = IsOnlineChatFixture() ? ChatFixtureChannel : IsOnlineDrainFixture() ? DrainFixtureChannel : 1;
		if (auto* Controller = WeakThis.Get(); Controller && !Online->ConnectCharacter(Controller, Access, LoginCharacter, FixtureZone, Channel))
			FPlatformMisc::RequestExitWithStatus(false, 4);
		return false;
	}), 1.f);
#endif
}

void AProject_JOnlineLoginFixtureController::ObserveQueuePosition(int32 Position)
{
	UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_FIXTURE_QUEUE_POSITION %d"), Position);
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	FString Output;
	if (FParse::Value(FCommandLine::Get(), TEXT("ProjectJQueueScreenshot="), Output) && !Output.IsEmpty())
		FScreenshotRequest::RequestScreenshot(Output, true, false);
#endif
}

void AProject_JOnlineLoginFixtureController::ObserveConnection(bool bDispatched)
{
	UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_FIXTURE_CONNECTION_REQUEST %d"), bDispatched);
	if (!bDispatched) FPlatformMisc::RequestExitWithStatus(false, 4);
}

void AProject_JOnlineLoginFixtureController::ServerProbeRegionBoundary_Implementation()
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (!IsRegionBoundaryFixture() || bBoundaryProbed || GetNetMode() != NM_DedicatedServer) return;
	bBoundaryProbed = true;
	auto* Mode = GetWorld()->GetAuthGameMode<AProject_JGameMode>();
	const int64 Epoch = Mode ? Mode->GetOnlineEpoch(GetPlayerState<AProject_JPlayerState>()) : 0;
	APawn* Avatar = GetPawn();
	const int32 Channel = Mode ? Mode->GetOnlineChannelId() : 0;
	// The moving boundary ends at X=-100. Returning from X=100 to -350
	// is exactly the inclusive 250 cm shallow grant and does not issue a
	// ticket. Cross strictly beyond that interval to exercise handover.
	const double TransferX = IsRollingRegionFixture() ? 500. : IsBoundaryContinuityFixture() ? 350. : 125.;
	const double InitialX = IsRollingRegionFixture() ? -3000. : -200.;
	const double EastX = IsRollingRegionFixture() ? 1400. : TransferX;
	// An occupied cut must fence the old writer before destination login.
	const int64 EastEpoch = IsRollingRegionFixture() ? 3 : 2;
	if (!Avatar || (Epoch != 1 && Epoch != EastEpoch && Epoch != EastEpoch + 1) ||
		Channel != (Epoch == EastEpoch ? 2 : 1) ||
		!FMath::IsNearlyEqual(Avatar->GetActorLocation().X, Epoch == 1 ? InitialX : Epoch == EastEpoch ? EastX : -TransferX, 5.))
	{
		UE_LOG(LogProjectJOnlineLoginFixture, Error, TEXT("BOUNDARY_ARRIVAL_INVALID channel=%d epoch=%lld"), Channel, Epoch);
		FPlatformMisc::RequestExitWithStatus(false, 19);
		return;
	}
	UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("BOUNDARY_ARRIVAL channel=%d epoch=%lld x=%.1f"),
		Channel, Epoch, Avatar->GetActorLocation().X);
	if (Epoch == EastEpoch + 1) { ClientFinishRegionBoundary(); return; }
	if (IsRollingRegionFixture() && Epoch == 1)
	{
		// Exercise the real measured tick window on the donor. Only a test
		// process opts in. Bound both scene query work and lifetime, and
		// never write a governor sample, a tier or a heartbeat here.
		if (FParse::Param(FCommandLine::Get(), TEXT("ProjectJRegionPressureFixture")))
		{
			const double Until = FPlatformTime::Seconds() + 145.;
			const auto Work = MakeShared<FTimerHandle>();
			const TWeakObjectPtr<APawn> Source(Avatar);
			GetWorldTimerManager().SetTimer(*Work, FTimerDelegate::CreateWeakLambda(this, [this, Until, Work, Source]()
			{
				if (!Source.IsValid() || GetPawn() != Source.Get() || FPlatformTime::Seconds() >= Until)
				{
					GetWorldTimerManager().ClearTimer(*Work);
					return;
				}
				TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_RegionFixture_SceneQueries);
				const double Limit = FPlatformTime::Seconds() + .008;
				const FVector Origin = GetPawn()->GetActorLocation();
				for (int32 Index = 0; Index < 16384; ++Index)
				{
					if (!(Index & 63) && FPlatformTime::Seconds() >= Limit) break;
					const FVector Offset((Index & 127) * 10. - 640., (Index >> 7) * 10. - 640., 0.);
					const FVector P = Origin + Offset;
					GetWorld()->LineTraceTestByChannel(P + FVector(0., 0., 120.), P - FVector(0., 0., 240.), ECC_Visibility);
				}
			}), .033f, FTimerManagerTimerParameters{.bLoop=true, .bMaxOncePerFrame=true});
		}
		// Inject only server-observed motion. No layout commands, acknowledgments
		// or handover APIs here. All three identities must survive the old edge.
		const TWeakObjectPtr<APawn> Initial(Avatar);
		const TWeakObjectPtr<UNetConnection> Link(GetNetConnection());
		const double Deadline = FPlatformTime::Seconds() + 45.;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,
			[this, Initial, Link, Deadline, X = InitialX, EastX](float) mutable
		{
			auto* Server = GetWorld() ? GetWorld()->GetAuthGameMode<AProject_JGameMode>() : nullptr;
			auto* Pawn = Initial.Get();
			auto* Movement = Pawn ? Pawn->FindComponentByClass<UProject_JMoverComponent>() : nullptr;
			const auto Fail = [X, Pawn, Server]()
			{
				UE_LOG(LogProjectJOnlineLoginFixture, Error, TEXT("ROLLING_REGION_WALK_FAILED desired=%.1f actual=%.1f lease=%d pending=%d"),
					X, Pawn ? Pawn->GetActorLocation().X : 0., Server && Server->HasOnlineChannelLease(), Server && Server->IsRegionCutPending());
				FPlatformMisc::RequestExitWithStatus(false, 19);
				return false;
			};
			if (!Movement || GetPawn() != Pawn || !Link.IsValid() || GetNetConnection() != Link.Get() ||
				!Server || Server->GetOnlineChannelId() != 1 || Server->GetOnlineEpoch(GetPlayerState<AProject_JPlayerState>()) != 1 ||
				!FMath::IsNearlyEqual(Pawn->GetActorLocation().X, X, 1.) || FPlatformTime::Seconds() > Deadline) return Fail();
			if (X >= EastX)
			{
				UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ROLLING_REGION_WALK_OK channel=1 epoch=1 x=%.1f"), X);
				return false;
			}
			X = FMath::Min(EastX, X + 16.);
			FVector Target = Pawn->GetActorLocation();
			Target.X = X;
			if (!Server->OwnsEncounterLocation(Target) || !Movement->ApplyAuthorityHandoverTransform(
				FTransform(Pawn->GetActorQuat(), Target))) return Fail();
			return true;
		}), .1f);
		return;
	}
	if (IsRollingRegionFixture() && Epoch == EastEpoch)
	{
		auto* Movement = Avatar->FindComponentByClass<UProject_JMoverComponent>();
		FVector Inside = Avatar->GetActorLocation();
		Inside.X = 100.;
		if (!Movement || !Movement->ApplyAuthorityHandoverTransform(FTransform(Avatar->GetActorQuat(), Inside)))
		{
			FPlatformMisc::RequestExitWithStatus(false, 19);
			return;
		}
	}
	if (IsBoundaryContinuityFixture())
	{
		const auto InitialPawn = TWeakObjectPtr<APawn>(Avatar);
		const auto InitialConnection = TWeakObjectPtr<UNetConnection>(GetNetConnection());
		const auto Deadline = FPlatformTime::Seconds() + 12.;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this,
			[this, InitialPawn, InitialConnection, Deadline, Channel, Epoch, TransferX, EnteredAt = 0.](float) mutable
		{
			auto* Current = InitialPawn.Get();
			auto* Server = GetWorld() ? GetWorld()->GetAuthGameMode<AProject_JGameMode>() : nullptr;
			auto* PS = GetPlayerState<AProject_JPlayerState>();
			const auto Fail = []()
			{
				UE_LOG(LogProjectJOnlineLoginFixture, Error, TEXT("BOUNDARY_CONTINUITY_FAILED"));
				FPlatformMisc::RequestExitWithStatus(false, 19);
				return false;
			};
			const double Now = FPlatformTime::Seconds();
			if (Now >= Deadline || !Server || !Current || GetPawn() != Current || !PS ||
				!InitialConnection.IsValid() || InitialConnection.Get() != GetNetConnection() ||
				Server->GetOnlineChannelId() != Channel || Server->GetOnlineEpoch(PS) != Epoch) return Fail();
			auto* Movement = Current->FindComponentByClass<UProject_JMoverComponent>();
			if (!Movement) return Fail();
			FVector Target = Current->GetActorLocation();
			const double Side = Channel == 1 ? 1. : -1.;
			if (EnteredAt == 0.)
			{
				auto* Bridge = GetWorld()->GetSubsystem<UProject_JRegionBoundarySubsystem>();
				Target.X = Side * 125.;
				if (!Bridge || !Bridge->CanStayConnected(Target, Current->GetActorLocation(),
					PS->GetCharacterId().Value, Epoch)) return true;
				if (!Movement->ApplyAuthorityHandoverTransform(FTransform(Current->GetActorQuat(), Target))) return Fail();
				EnteredAt = Now;
				return true;
			}
			if (!FMath::IsNearlyEqual(Target.X, Side * 125., .04)) return Fail();
			// Stay beyond the edge longer than one grant's entire lifetime.
			if (Now - EnteredAt < 1.1) return true;
			UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("BOUNDARY_CONTINUITY channel=%d epoch=%lld x=%.1f held_s=%.3f"),
				Channel, Epoch, Target.X, Now - EnteredAt);
			Target.X = Side * TransferX;
			if (!Movement->ApplyAuthorityHandoverTransform(FTransform(Current->GetActorQuat(), Target))) return Fail();
			return false;
		}), .1f);
		return;
	}
	// Only inject the physical crossing. Production sampling, reservation,
	// revocation, client travel, redemption and respawn must do the rest.
	auto* Mover = Avatar->FindComponentByClass<UProject_JMoverComponent>();
	FVector Crossing = Avatar->GetActorLocation();
	Crossing.X = Channel == 1 ? 125. : -125.;
	if (!Mover || !Mover->ApplyAuthorityHandoverTransform(FTransform(Avatar->GetActorQuat(), Crossing)))
		FPlatformMisc::RequestExitWithStatus(false, 19);
#endif
}

void AProject_JOnlineLoginFixtureController::ClientFinishRegionBoundary_Implementation()
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (!IsRegionBoundaryFixture()) return;
	UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("BOUNDARY_ROUND_TRIP_COMPLETE"));
	FinishOnlineFixtureClient(TEXT("BOUNDARY_CLIENT_IDLE"));
#endif
}

void AProject_JOnlineLoginFixtureController::AcknowledgePossession(APawn* InPawn)
{
	Super::AcknowledgePossession(InPawn);
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (!InPawn || GetNetMode() != NM_Client || !FParse::Param(FCommandLine::Get(), TEXT("ProjectJOnlineLoginFixture"))) return;
	InstallFixtureFloor(GetWorld());
	if (IsRegionBoundaryFixture())
	{
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("BOUNDARY_POSSESSED"));
		ServerProbeRegionBoundary();
		return;
	}
	if (IsOnlineChatFixture())
	{
		auto* Bridge = FindComponentByClass<UProject_JMMOClientBridgeComponent>();
		FGuid OwnCharacter;
		if (!Bridge || !FGuid::Parse(FPlatformMisc::GetEnvironmentVariable(TEXT("PROJECT_J_TEST_CHAT_SENDER")), ChatFixtureSender)
			|| !FGuid::Parse(FPlatformMisc::GetEnvironmentVariable(TEXT("PROJECT_J_TEST_LOGIN_CHARACTER")), OwnCharacter))
		{
			FPlatformMisc::RequestExitWithStatus(false, 18);
			return;
		}
		bChatFixtureReceiver = OwnCharacter != ChatFixtureSender;
		Bridge->OnChatMessageReceived.AddUniqueDynamic(this, &ThisClass::ObserveChatFixture);
		Bridge->OnMarketPage.AddUniqueDynamic(this, &ThisClass::ObserveMarket);
		Bridge->OnMMOActionResult.AddUniqueDynamic(this, &ThisClass::ObserveAction);
		ServerReportOnlineChatFixture(TEXT("Ready"));
		return;
	}
	if (IsOnlineDrainFixture())
	{
		const auto* Driver = GetWorld()->GetNetDriver();
		auto* Connection = Driver ? Driver->ServerConnection.Get() : nullptr;
		if (!Connection) { FPlatformMisc::RequestExitWithStatus(false, 16); return; }
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_DRAIN_CLIENT_POSSESSED"));
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Peer = TWeakObjectPtr<UNetConnection>(Connection)](float)
		{
			if (const auto* Live = Peer.Get(); Live && Live->GetConnectionState() != USOCK_Closed) return true;
			UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_DRAIN_CLIENT_DISCONNECTED"));
			FinishOnlineFixtureClient(TEXT("ONLINE_DRAIN_CLIENT_IDLE"));
			return false;
		}), 0.05f);
		return;
	}
	if (!FGuid::Parse(FPlatformMisc::GetEnvironmentVariable(TEXT("PROJECT_J_TEST_LOGIN_ITEM")), ExpectedItem)) return;

	if (auto* Bridge = FindComponentByClass<UProject_JMMOClientBridgeComponent>())
	{
		Bridge->OnMailInbox.AddUniqueDynamic(this, &ThisClass::ObserveMailbox);
		Bridge->OnMMOActionResult.AddUniqueDynamic(this, &ThisClass::ObserveAction);
		FTimerHandle Delay;
		GetWorldTimerManager().SetTimer(Delay, this, &ThisClass::OpenMailbox, .5f, false);
	}
	FTimerHandle Timeout;
	GetWorldTimerManager().SetTimer(Timeout, [] { FPlatformMisc::RequestExitWithStatus(false, 7); }, 40.f, false);
#endif
}

void AProject_JOnlineLoginFixtureController::OpenMailbox()
{
	TArray<UUserWidget*> Widgets;
	UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Widgets, UProject_JPlayerHUDWidget::StaticClass(), true);
	for (auto* Widget : Widgets)
	{
		auto* HUDWidget = Cast<UProject_JPlayerHUDWidget>(Widget);
		if (HUDWidget && HUDWidget->GetOwningPlayer() == this)
		{
			TestHUD = HUDWidget;
			HUDWidget->ExecuteCommand(TEXT("Mail"));
			return;
		}
	}
	FPlatformMisc::RequestExitWithStatus(false, 9);
}

void AProject_JOnlineLoginFixtureController::ObserveMailbox(const TArray<FProject_JInboxEntry>& Entries, FGuid, bool bSuccess)
{
	if (bSuccess && Entries.Num() == 1 && Entries[0].Quantity == 3)
	{
		GetWorldTimerManager().SetTimerForNextTick([Widget = TestHUD]
		{
			if (auto* MailHUD = Widget.Get()) MailHUD->ExecuteCommand(TEXT("MailClaim.0"));
		});
	}
}

void AProject_JOnlineLoginFixtureController::ObserveAction(FName Action, bool bSuccess, FName Reason)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (IsOnlineChatFixture())
	{
		if (!bSuccess)
		{
			UE_LOG(LogProjectJOnlineLoginFixture, Error, TEXT("ONLINE_CHAT_ACTION_FAILED %s %s"), *Action.ToString(), *Reason.ToString());
			FPlatformMisc::RequestExitWithStatus(false, 18);
		}
		else if (!bChatFixtureReceiver && Action == TEXT("AuctionBuy"))
		{
			UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_MARKET_UI_PURCHASED"));
			FinishOnlineFixtureClient();
		}
		else if (bChatFixtureReceiver && (Action == TEXT("Block") || Action == TEXT("Unblock")))
		{
			UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_CHAT_ACK %s"), *Action.ToString());
			ServerReportOnlineChatFixture(Action);
		}
		return;
	}
#endif
	auto* Bridge = FindComponentByClass<UProject_JMMOClientBridgeComponent>();
	if (Action == TEXT("MailClaim"))
	{
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_FIXTURE_MAIL_RESULT %s"), *Reason.ToString());
		if (!bSuccess) return;
		if (Bridge && FGuid::Parse(FPlatformMisc::GetEnvironmentVariable(TEXT("PROJECT_J_TEST_CHAT_TARGET")), ChatTestTarget))
		{
			Bridge->ServerBlockCharacter(ChatTestTarget);
			return;
		}
	}
	else if (Bridge && ChatTestTarget.IsValid() && (Action == TEXT("Block") || Action == TEXT("Unblock")))
	{
		if (!bSuccess) { FPlatformMisc::RequestExitWithStatus(false, 17); return; }
		if (Action == TEXT("Unblock"))
		{
			bCompletedUnblock = true;
			Bridge->ServerBlockCharacter(ChatTestTarget);
			return;
		}
		if (!bCompletedUnblock) { Bridge->ServerUnblockCharacter(ChatTestTarget); return; }
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_FIXTURE_CHAT_BLOCK_ROUND_TRIP"));
	}
	else return;
	GetWorldTimerManager().SetTimer(Probe, this, &ThisClass::VerifyInventory, .2f, true);
}

void AProject_JOnlineLoginFixtureController::ServerReportOnlineChatFixture_Implementation(FName Event)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (IsOnlineChatFixture() && GetNetMode() == NM_DedicatedServer)
	{
		if (auto* Mode = GetWorld()->GetAuthGameMode<AProject_JOnlineLoginFixture>()) Mode->AdvanceOnlineChatFixture(*this, Event);
	}
#endif
}

void AProject_JOnlineLoginFixture::AdvanceOnlineChatFixture(AProject_JOnlineLoginFixtureController& Player, FName Event)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	auto* State = Player.GetPlayerState<AProject_JPlayerState>();
	FGuid SenderId, ReceiverId;
	FString SenderText, ReceiverText;
	if (!IsOnlineChatFixture() || GetNetMode() != NM_DedicatedServer || GetOnlineEpoch(State) <= 0 || !Player.GetPawn()
		|| !FParse::Value(FCommandLine::Get(), TEXT("ProjectJChatSender="), SenderText) || !FGuid::Parse(SenderText, SenderId)
		|| !FParse::Value(FCommandLine::Get(), TEXT("ProjectJChatReceiver="), ReceiverText) || !FGuid::Parse(ReceiverText, ReceiverId)
		|| SenderId == ReceiverId) return;
	const FGuid Character = State->GetCharacterId().Value;
	if (Event == TEXT("Ready") && ChatFixturePhase.IsNone())
	{
		if (Character == SenderId) ChatSender = &Player;
		if (Character == ReceiverId) ChatReceiver = &Player;
		if (ChatSender.IsValid() && ChatReceiver.IsValid())
		{
			ChatFixturePhase = TEXT("Before");
			UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_CHAT_SAME_WORLD_STARTED"));
			ChatSender->ClientAdvanceOnlineChatFixture(TEXT("Before"));
		}
		return;
	}
	if (!ChatSender.IsValid() || !ChatReceiver.IsValid()) return;
	if (ChatReceiver.Get() == &Player && (Event == TEXT("Block") && ChatFixturePhase == TEXT("Before")
		|| Event == TEXT("Unblock") && ChatFixturePhase == TEXT("Blocked")))
	{
		ChatFixturePhase = Event == TEXT("Block") ? TEXT("WhileBlocked") : TEXT("After");
		FTimerHandle Delay;
		// Three messages from the same character exercise the real World rate limit.
		GetWorldTimerManager().SetTimer(Delay, FTimerDelegate::CreateWeakLambda(this, [this, Phase = ChatFixturePhase]
		{
			if (ChatFixturePhase == Phase && ChatSender.IsValid() && ChatReceiver.IsValid())
				ChatSender->ClientAdvanceOnlineChatFixture(Phase);
		}), 10.25f, false);
	}
	else if (ChatSender.Get() == &Player && Event == TEXT("MutedEcho") && ChatFixturePhase == TEXT("WhileBlocked"))
	{
		ChatFixturePhase = TEXT("Blocked");
		// The blocked message was already processed by the server. A reliable
		// owner RPC on the same actor follows any delivery to that receiver.
		ChatReceiver->ClientAdvanceOnlineChatFixture(TEXT("CheckMuted"));
	}
	else if (ChatReceiver.Get() == &Player && Event == TEXT("AfterReceived") && ChatFixturePhase == TEXT("After"))
	{
		// Check before party/guild exemptions can make a missing peer reappear.
		for (const auto* Peer : {ChatSender.Get(), ChatReceiver.Get()})
		{
			const APawn* Avatar = Peer->GetPawn();
			if (!Avatar || FMath::Abs(Avatar->GetActorLocation().Z) > 20.)
			{
				UE_LOG(LogProjectJOnlineLoginFixture, Error, TEXT("An online peer left the shared Entry floor"));
				FPlatformMisc::RequestExitWithStatus(false, 18);
				return;
			}
		}
		ChatFixturePhase = TEXT("Whisper");
		ChatReceiver->ClientAdvanceOnlineChatFixture(TEXT("Whisper"));
	}
	else if (ChatSender.Get() == &Player && Event == TEXT("WhisperReceived") && ChatFixturePhase == TEXT("Whisper"))
	{
		auto* Social = GetGameInstance()->GetSubsystem<UProject_JSocialSubsystem>();
		auto* Receiver = ChatReceiver->GetPlayerState<AProject_JPlayerState>();
		if (!Social || !Receiver) { FPlatformMisc::RequestExitWithStatus(false, 18); return; }
		const auto Party = Social->CreateParty(State);
		const auto Guild = Social->CreateGuild(State);
		if (!Party.bSucceeded || !Guild.bSucceeded || !Social->JoinParty(Receiver, Party.GroupId).bSucceeded ||
			!Social->JoinGuild(Receiver, Guild.GroupId).bSucceeded)
		{
			FPlatformMisc::RequestExitWithStatus(false, 18);
			return;
		}
		ChatFixturePhase = TEXT("Party");
		ChatSender->ClientAdvanceOnlineChatFixture(TEXT("Party"));
	}
	else if (ChatReceiver.Get() == &Player && Event == TEXT("PartyReceived") && ChatFixturePhase == TEXT("Party"))
	{
		ChatFixturePhase = TEXT("Guild");
		ChatSender->ClientAdvanceOnlineChatFixture(TEXT("Guild"));
	}
	else if (ChatReceiver.Get() == &Player && Event == TEXT("GuildReceived") && ChatFixturePhase == TEXT("Guild"))
	{
		ChatFixturePhase = TEXT("Complete");
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_CHAT_SAME_WORLD_COMPLETE"));
		ChatSender->ClientAdvanceOnlineChatFixture(TEXT("Finish"));
		ChatReceiver->ClientAdvanceOnlineChatFixture(TEXT("Finish"));
	}
#endif
}

void AProject_JOnlineLoginFixtureController::ClientAdvanceOnlineChatFixture_Implementation(FName Step)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (!IsOnlineChatFixture() || GetNetMode() != NM_Client || !IsLocalController()) return;
	auto* Bridge = FindComponentByClass<UProject_JMMOClientBridgeComponent>();
	if (!Bridge || !ChatFixtureSender.IsValid()) { FPlatformMisc::RequestExitWithStatus(false, 18); return; }
	if (Step == TEXT("Finish"))
	{
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_CHAT_INDEXED_ROUTES commerce=%d"), Bridge->bOnlineCommerceAvailable);
		if (!bChatFixtureReceiver && FParse::Param(FCommandLine::Get(), TEXT("ProjectJMarketFixture")))
		{
			TArray<UUserWidget*> Widgets;
			UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Widgets, UProject_JPlayerHUDWidget::StaticClass(), true);
			for (auto* Widget : Widgets)
			{
				auto* Screen = Cast<UProject_JPlayerHUDWidget>(Widget);
				if (!Screen || Screen->GetOwningPlayer() != this || !Bridge->bMarketAvailable) continue;
				TestHUD = Screen;
				Screen->ExecuteCommand(TEXT("Market"));
				return;
			}
			FPlatformMisc::RequestExitWithStatus(false, 18);
			return;
		}
		if (Bridge->bOnlineCommerceAvailable) FinishOnlineFixtureClient();
		else FPlatformMisc::RequestExitWithStatus(false, 18);
	}
	else if (bChatFixtureReceiver && Step == TEXT("Whisper"))
		Bridge->ServerSendChatMessage(ChatFixtureSender, EProject_JChatChannel::Whisper, Step.ToString());
	else if (!bChatFixtureReceiver && Step == TEXT("Party"))
		Bridge->ServerSendChatMessage({}, EProject_JChatChannel::Party, Step.ToString());
	else if (!bChatFixtureReceiver && Step == TEXT("Guild"))
		Bridge->ServerSendChatMessage({}, EProject_JChatChannel::Guild, Step.ToString());
	else if (bChatFixtureReceiver && Step == TEXT("CheckMuted"))
	{
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_CHAT_MUTED_CHECKPOINT"));
		Bridge->ServerUnblockCharacter(ChatFixtureSender);
	}
	else if (!bChatFixtureReceiver && (Step == TEXT("Before") || Step == TEXT("WhileBlocked") || Step == TEXT("After")))
	{
		Bridge->ServerSendChatMessage({}, EProject_JChatChannel::World, Step.ToString());
	}
#endif
}

void AProject_JOnlineLoginFixtureController::ObserveMarket(FGuid, const TArray<FProject_JMarketEntry>& Entries, bool bMore, bool bSuccess)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (!IsOnlineChatFixture() || !FParse::Param(FCommandLine::Get(), TEXT("ProjectJMarketFixture")) || bChatFixtureReceiver) return;
	FGuid Expected;
	if (!bSuccess || bMore || Entries.Num() != 1 || Entries[0].Price != 10 || Entries[0].bOwn ||
		!FGuid::Parse(FPlatformMisc::GetEnvironmentVariable(TEXT("PROJECT_J_TEST_LISTING")), Expected) || Expected != Entries[0].Id)
	{
		FPlatformMisc::RequestExitWithStatus(false, 18);
		return;
	}
	GetWorldTimerManager().SetTimerForNextTick([Widget = TestHUD]
	{
		if (auto* Screen = Widget.Get())
		{
			Screen->ExecuteCommand(TEXT("MarketPick.0"));
			Screen->ExecuteCommand(TEXT("MarketConfirm"));
		}
	});
#endif
}

void AProject_JOnlineLoginFixtureController::ObserveChatFixture(FGuid SenderId, EProject_JChatChannel Channel, const FString& Message)
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (Channel == EProject_JChatChannel::Whisper && Message == TEXT("RelaySmoke"))
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_CHAT_RELAY_RECEIVED"));
	if (!bChatFixtureReceiver && SenderId != ChatFixtureSender && Channel == EProject_JChatChannel::Whisper && Message == TEXT("Whisper"))
		ServerReportOnlineChatFixture(TEXT("WhisperReceived"));
	if (bChatFixtureReceiver && SenderId == ChatFixtureSender && Channel == EProject_JChatChannel::Party && Message == TEXT("Party"))
		ServerReportOnlineChatFixture(TEXT("PartyReceived"));
	if (bChatFixtureReceiver && SenderId == ChatFixtureSender && Channel == EProject_JChatChannel::Guild && Message == TEXT("Guild"))
		ServerReportOnlineChatFixture(TEXT("GuildReceived"));
	if (SenderId != ChatFixtureSender || Channel != EProject_JChatChannel::World) return;
	UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_CHAT_WORLD_RECEIVED %s"), *Message);
	if (Message == TEXT("After"))
	{
		int32 Local = 0, Remote = 0;
		for (TActorIterator<AProject_JPlayerCharacter> It(GetWorld()); It; ++It)
		{
			if (FMath::Abs(It->GetActorLocation().Z) <= 20.)
			{
				if (It->IsLocallyControlled()) ++Local;
				else if (It->GetLocalRole() == ROLE_SimulatedProxy) ++Remote;
			}
		}
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_CHAT_GROUNDED local=%d remote=%d"), Local, Remote);
		if (Local != 1 || Remote != 1) { FPlatformMisc::RequestExitWithStatus(false, 18); return; }
	}
	if (!bChatFixtureReceiver)
	{
		if (Message == TEXT("WhileBlocked")) ServerReportOnlineChatFixture(TEXT("MutedEcho"));
		return;
	}
	if (Message == TEXT("WhileBlocked")) { FPlatformMisc::RequestExitWithStatus(false, 18); return; }
	if (Message == TEXT("Before"))
	{
		if (auto* Bridge = FindComponentByClass<UProject_JMMOClientBridgeComponent>()) Bridge->ServerBlockCharacter(SenderId);
	}
	if (Message == TEXT("After")) ServerReportOnlineChatFixture(TEXT("AfterReceived"));
#endif
}

void AProject_JOnlineLoginFixtureController::VerifyInventory()
{
	const auto* State = GetPlayerState<AProject_JPlayerState>();
	auto* Inventory = State ? State->GetInventoryComponent() : nullptr;
	FProject_JItemInstanceData Item;
	if (!Inventory || !Inventory->FindItemInstance(ExpectedItem, Item)) return;
	if (!bSplitRequested && Item.StackCount == 3)
	{
		bSplitRequested = true;
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_FIXTURE_SPLIT_REQUESTED"));
		FProject_JBagRequest Request;
		Request.Source = ExpectedItem;
		Request.Count = 1;
		Request.ExpectedSourceCount = Item.StackCount;
		Request.ExpectedSourceOrder = Item.BagOrder;
		Inventory->RequestBagChange(Inventory->NewRequestId(), Request);
		return;
	}
	if (bSplitRequested && Item.StackCount == 2 && Inventory->GetItemInstances().ContainsByPredicate([&](const auto& Other)
		{ return Other.InstanceId != Item.InstanceId && Other.ItemDef == Item.ItemDef && Other.StackCount == 1; }))
	{
		if (!VerifyQuestReward()) return;
		GetWorldTimerManager().ClearTimer(Probe);
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_FIXTURE_INVENTORY_REPLICATED"));
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
		FinishOnlineFixtureClient();
#endif
	}
}

bool AProject_JOnlineLoginFixtureController::VerifyQuestReward()
{
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (!FParse::Param(FCommandLine::Get(), TEXT("ProjectJVerifyOnlineQuest"))) return true;
	const auto* State = GetPlayerState<AProject_JPlayerState>();
	auto* Quest = State ? State->FindComponentByClass<UProject_JQuestComponent>() : nullptr;
	if (!Quest) return false;
	if (!bQuestClaimRequested)
	{
		if (Quest->GetHistorySummary().Count != 1) return false;
		const auto* Entry = Quest->States.FindByPredicate([](const auto& Value) { return Value.QuestId == OnlineQuestFixtureId; });
		if (Entry && Entry->Count == 1)
		{
			bQuestClaimRequested = true;
			UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_FIXTURE_QUEST_REQUESTED"));
			Quest->RequestClaim(OnlineQuestFixtureId);
		}
		return false;
	}
	const auto* Progression = State->FindComponentByClass<UProject_JProgressionComponent>();
	const auto* Inventory = State->GetInventoryComponent();
	if (!Progression || Progression->GetExperience() != 40 || !Inventory
		|| !Inventory->GetItemInstances().ContainsByPredicate([](const auto& Item)
			{ return Item.ItemDef && Item.ItemDef->ItemId == TEXT("ManaPotion") && Item.StackCount == 2; })
		|| Quest->GetHistorySummary().Count != 2) return false;
	if (!QuestHistoryRequest.IsValid())
	{
		QuestHistoryRequest = Quest->RequestCompletedPage(0);
		UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_FIXTURE_HISTORY_REQUESTED valid=%d"), QuestHistoryRequest.IsValid());
		return false;
	}
	const auto Page = Quest->GetHistoryPage();
	if (Page.Status != EProject_JQuestHistoryPageStatus::Fresh || Page.Request != QuestHistoryRequest
		|| Page.Ids.Num() != 2 || Page.Ids[0] != OnlineQuestFixtureId || Page.Ids[1] != PriorQuestFixtureId) return false;
	UE_LOG(LogProjectJOnlineLoginFixture, Display, TEXT("ONLINE_FIXTURE_QUEST_REWARD_AND_HISTORY_REPLICATED"));
#endif
	return true;
}
