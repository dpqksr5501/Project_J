#include "World/Project_JBlackveinMine.h"

#include "AbilitySystemComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Combat/Project_JCombatQueryTypes.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Backend/Project_JOnlineWorldSubsystem.h"
#include "Game/Project_JGameMode.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameStateBase.h"
#include "GameplayEffect.h"
#include "Gameplay/Project_JDeathReviveSubsystem.h"
#include "Movement/Project_JMoverComponent.h"
#include "NativeGameplayTags.h"
#include "Net/UnrealNetwork.h"
#include "Project_JAttributeSet.h"
#include "Project_JNPCCharacter.h"
#include "Project_JPlayerCharacter.h"
#include "World/Project_JWorldEncounter.h"
#include "World/Project_JDungeonInstanceSubsystem.h"
#include "System/Project_JVisualAssetSubsystem.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogProjectJBlackveinMine, Log, All);
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_ArenaBossMovement, "Movement.Boss.Arena");

namespace
{
constexpr int32 LaneCount = 3;
constexpr double LaneSpacing = 540.0;
constexpr double LaneHalfWidth = 180.0;
constexpr double LaneHalfLength = 1410.0;
constexpr double ArenaHalfLength = 1550.0;
constexpr double ArenaHalfWidth = 900.0;
constexpr float PollInterval = 0.10f;
constexpr double WipePause = 2.0;
constexpr double BossSpawnTimeout = 12.0;
constexpr int32 CheckpointColumns = 4;
constexpr int32 CheckpointRows = 6;
constexpr int32 CheckpointSlots = CheckpointColumns * CheckpointRows;
constexpr float StompRadius = 430.f;
constexpr float ChargeHalfWidth = 155.f;
constexpr float ChargeSeconds = 1.05f;
constexpr float ChargeEndDistance = 1330.f;
constexpr double CartSeconds = 2.05;
constexpr double CartHalfLength = 135.0;
constexpr double CartHalfWidth = 145.0;
constexpr int32 CartsPerLane = 2;

float MineMontagePlayRate(float TimelineRate, float AssetScale)
{
	if (!FMath::IsFinite(AssetScale) || AssetScale <= 0.f) return 0.f;
	const float Rate = TimelineRate / AssetScale;
	return FMath::IsFinite(Rate) && Rate > 0.f ? Rate : 0.f;
}

FName CheckpointId(bool bBoss, int32 Slot)
{
	return FName(*FString::Printf(TEXT("Blackvein.%s.%d"), bBoss ? TEXT("Boss") : TEXT("Entry"), Slot));
}

void SetGate(AActor* Gate, bool bClosed)
{
	if (!IsValid(Gate)) return;
	Gate->SetActorHiddenInGame(!bClosed);
	Gate->SetActorEnableCollision(bClosed);
}

void QueueArenaMove(UMoverComponent& Mover, const FVector& Displacement, float Duration)
{
	auto Move = MakeShared<FProject_JArenaBossMove>();
	Move->MixMode = EMoveMixMode::OverrideVelocity;
	Move->Velocity = Displacement / Duration;
	Move->DurationMs = Duration * 1000.f;
	Move->Priority = 90;
	Move->FinishVelocitySettings.FinishVelocityMode = ELayeredMoveFinishVelocityMode::SetVelocity;
	Move->FinishVelocitySettings.SetVelocity = FVector::ZeroVector;
	Mover.QueueLayeredMove(Move);
}
}

void FProject_JArenaBossMove::GetGameplayTags(FGameplayTagContainer& OutTags) const
{
	OutTags.AddTag(TAG_ArenaBossMovement);
}

AProject_JBlackveinMine::AProject_JBlackveinMine()
{
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("ArenaOrigin")));
	SetHidden(false);
	bReplicates = true;
	bAlwaysRelevant = true;
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	CartMesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Game/Scene_OldMine/Assets/Megascans/3D_Assets/Ind_Min_Cart_Metal_Old_01/SM_Ind_Min_Cart_Metal_Old_01.SM_Ind_Min_Cart_Metal_Old_01")));
	CartReleaseMontage = TSoftObjectPtr<UAnimMontage>(FSoftObjectPath(TEXT("/Game/Maps/BlackveinMine/Minotaur/AM_MineMinotaur_CartRelease.AM_MineMinotaur_CartRelease")));
	SetNetUpdateFrequency(10.0f);
	Patterns.AddDefaulted(3);
	Patterns[1].Attack = EProject_JMineAttack::Charge;
	Patterns[1].WarningSeconds = 1.9f;
	Patterns[1].RecoverySeconds = 2.3f;
	Patterns[2].Attack = EProject_JMineAttack::Stomp;
	Patterns[2].WarningSeconds = 1.35f;
	Patterns[2].RecoverySeconds = 2.1f;
}

void AProject_JBlackveinMine::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AProject_JBlackveinMine, State);
}

void AProject_JBlackveinMine::BeginPlay()
{
	Super::BeginPlay();
	auto* Assets = GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>();
	const TWeakObjectPtr<AProject_JBlackveinMine> WeakThis(this);
	if (FindPattern(EProject_JMineAttack::Shockwave) &&
		(!FindPattern(EProject_JMineAttack::RunawayCarts) || !FindPattern(EProject_JMineAttack::CrossingCarts)))
	{
		// The authority needs authored timing before scheduling. Remote clients
		// can join the current montage at server time when it becomes resident.
		if (HasAuthority() || CartReleaseMontage.IsValid())
			InitializeCartPatterns(HasAuthority() ? CartReleaseMontage.LoadSynchronous() : CartReleaseMontage.Get());
		else if (Assets)
			CartMontageLease = Assets->Request(this, CartReleaseMontage.ToSoftObjectPath(), [WeakThis](UObject* Asset)
			{
				auto* Mine = WeakThis.Get();
				auto* Montage = Cast<UAnimMontage>(Asset);
				if (!Mine || !Montage || !Mine->CartMontageLease || Mine->IsActorBeingDestroyed()) return;
				Mine->InitializeCartPatterns(Montage);
				Mine->ApplyMontagePresentation();
			});
	}
	if (GetNetMode() != NM_DedicatedServer && RailMarkerMesh)
	{
		RailMarker = NewObject<UStaticMeshComponent>(this);
		RailMarker->SetStaticMesh(RailMarkerMesh);
		RailMarker->SetupAttachment(GetRootComponent());
		RailMarker->SetMobility(EComponentMobility::Movable);
		RailMarker->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		RailMarker->SetCanEverAffectNavigation(false);
		RailMarker->SetCastShadow(false);
		RailMarker->SetRelativeScale3D(FVector(LaneHalfLength / 50.0, LaneHalfWidth / 50.0, 0.024));
		RailMarker->RegisterComponent();
		CrossingMarker = NewObject<UStaticMeshComponent>(this);
		CrossingMarker->SetupAttachment(GetRootComponent());
		CrossingMarker->SetMobility(EComponentMobility::Movable);
		CrossingMarker->SetStaticMesh(RailMarkerMesh);
		CrossingMarker->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		CrossingMarker->SetCanEverAffectNavigation(false);
		CrossingMarker->SetCastShadow(false);
		CrossingMarker->RegisterComponent();
		if (auto* Mesh = CartMesh.Get()) CreateCarts(Mesh);
		else if (Assets)
			CartMeshLease = Assets->Request(this, CartMesh.ToSoftObjectPath(), [WeakThis](UObject* Asset)
			{
				auto* Mine = WeakThis.Get();
				auto* Loaded = Cast<UStaticMesh>(Asset);
				if (!Mine || !Loaded || !Mine->CartMeshLease || Mine->IsActorBeingDestroyed()) return;
				Mine->CreateCarts(Loaded);
				Mine->SetActorTickEnabled(Mine->IsCartAttack() && Mine->State.Pulse == EProject_JRailPulsePhase::Impact);
				Mine->UpdateCartPresentation();
			});
	}
	ApplyPresentation();
	if (!HasAuthority()) return;

	if (!ensureMsgf(IsValid(BossEncounter) && BossEncounter->bManagedDungeonSpawn && RailDamage && EntryCheckpoint && BossCheckpoint
		&& !WorkshopEncounters.IsEmpty() && !Patterns.IsEmpty(), TEXT("Blackvein Mine is missing required room bindings"))) return;
	for (AProject_JWorldEncounter* Encounter : WorkshopEncounters)
	{
		if (!ensureMsgf(IsValid(Encounter) && Encounter->bManagedDungeonSpawn, TEXT("Invalid Blackvein workshop encounter"))) return;
		Encounter->OnResolved.AddUniqueDynamic(this, &ThisClass::HandleEncounterDefeat);
		Encounter->SetManagedSpawnEnabled(true);
	}
	BossEncounter->OnResolved.AddUniqueDynamic(this, &ThisClass::HandleEncounterDefeat);
	RegisterCheckpoint(*EntryCheckpoint, false);
	GetWorldTimerManager().SetTimer(UpdateTimer, this, &ThisClass::UpdateRun, PollInterval, true);
}

const AProject_JNPCCharacter* AProject_JBlackveinMine::GetActiveBoss() const
{
	return State.Stage == EProject_JMineStage::Boss ? State.ActiveBoss.Get() : nullptr;
}

void AProject_JBlackveinMine::CreateCarts(UStaticMesh* Mesh)
{
	if (!Carts.IsEmpty()) return;
	for (int32 Index = 0; Index < 2 * CartsPerLane; ++Index)
	{
		auto* Cart = NewObject<UStaticMeshComponent>(this);
		Cart->SetupAttachment(GetRootComponent());
		Cart->SetMobility(EComponentMobility::Movable);
		Cart->SetStaticMesh(Mesh);
		Cart->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Cart->SetCanEverAffectNavigation(false);
		Cart->SetVisibility(false);
		Cart->RegisterComponent();
		Carts.Add(Cart);
	}
}

void AProject_JBlackveinMine::InitializeCartPatterns(UAnimMontage* Montage)
{
	const auto* Rail = FindPattern(EProject_JMineAttack::Shockwave);
	if (!Rail) return;
	FProject_JMinePattern Runaway = *Rail;
	Runaway.Attack = EProject_JMineAttack::RunawayCarts;
	Runaway.WarningSeconds = 1.85f;
	Runaway.RecoverySeconds = 1.65f;
	if (Montage)
	{
		Runaway.Montage = Montage;
		Runaway.ContactMontageTime = Montage->GetPlayLength() * .46f;
	}
	FProject_JMinePattern Crossing = Runaway;
	Crossing.Attack = EProject_JMineAttack::CrossingCarts;
	Crossing.WarningSeconds = 2.15f;
	Crossing.RecoverySeconds = 2.2f;
	if (!FindPattern(Runaway.Attack)) Patterns.Insert(Runaway, 1);
	if (!FindPattern(Crossing.Attack)) Patterns.Add(Crossing);
}

void AProject_JBlackveinMine::EndPlay(EEndPlayReason::Type Reason)
{
	if (auto* Assets = GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>())
	{
		if (CartMeshLease) Assets->Release(CartMeshLease);
		if (CartMontageLease) Assets->Release(CartMontageLease);
	}
	CartMeshLease = CartMontageLease = 0;
	GetWorldTimerManager().ClearTimer(UpdateTimer);
	if (HasAuthority())
	{
		ReleaseBossAction(false);
		for (AProject_JWorldEncounter* Encounter : WorkshopEncounters)
			if (IsValid(Encounter)) Encounter->OnResolved.RemoveDynamic(this, &ThisClass::HandleEncounterDefeat);
		if (IsValid(BossEncounter)) BossEncounter->OnResolved.RemoveDynamic(this, &ThisClass::HandleEncounterDefeat);
		SetReviveLock(false);
	}
	State.AttackingBoss = nullptr;
	ApplyChargeCollision();
	Super::EndPlay(Reason);
}

void AProject_JBlackveinMine::RegisterCheckpoint(const AActor& Marker, bool bBoss)
{
	auto* Revive = GetWorld()->GetSubsystem<UProject_JDeathReviveSubsystem>();
	if (!Revive) return;
	for (int32 Slot = 0; Slot < CheckpointSlots; ++Slot)
	{
		FProject_JGraveyardPoint Point;
		Point.GraveyardId = CheckpointId(bBoss, Slot);
		Point.Location = GetCheckpointSlot(Marker, bBoss, Slot);
		Point.Rotation = Marker.GetActorRotation();
		Revive->RegisterGraveyard(Point);
	}
}

FVector AProject_JBlackveinMine::GetCheckpointSlot(const AActor& Marker, bool bBoss, int32 Slot) const
{
	const int32 Row = Slot / CheckpointColumns;
	const double Forward = bBoss ? ((Row + 1) / 2) * (Row % 2 ? -138.0 : 138.0) : Row * 145.0;
	return Marker.GetActorLocation() + Marker.GetActorForwardVector() * Forward
		+ Marker.GetActorRightVector() * ((Slot % CheckpointColumns - 1.5) * 150.0);
}

bool AProject_JBlackveinMine::IsInArena(const FVector& Location) const
{
	const FVector Local = GetActorTransform().InverseTransformPositionNoScale(Location);
	return FMath::Abs(Local.X) <= ArenaHalfLength && FMath::Abs(Local.Y) <= ArenaHalfWidth
		&& Local.Z >= -50.0 && Local.Z <= 600.0;
}

FVector AProject_JBlackveinMine::GetRailLaneCenter(int32 Lane) const
{
	return GetActorLocation() + GetActorRightVector() * ((Lane - 1) * LaneSpacing);
}

void AProject_JBlackveinMine::UpdateRun()
{
	UWorld* World = GetWorld();
	if (!World || World->bIsTearingDown || State.Stage == EProject_JMineStage::Cleared) return;
	TArray<AProject_JPlayerCharacter*, TInlineAllocator<CheckpointSlots>> Players;
	int32 LivingCount = 0;
	int32 LivingInArena = 0;
	for (auto It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const auto* PC = It->Get();
		auto* Player = PC ? Cast<AProject_JPlayerCharacter>(PC->GetPawn()) : nullptr;
		if (!IsValid(Player) || Player->IsActorBeingDestroyed()) continue;
		Players.Add(Player);
		if (!UProject_JDeathReviveSubsystem::CanCharacterPerformAliveAction(Player)) continue;
		++LivingCount;
		LivingInArena += IsInArena(Player->GetActorLocation());
	}

	const double Now = World->GetTimeSeconds();
	switch (State.Stage)
	{
	case EProject_JMineStage::Workshop:
		if (!Players.IsEmpty() && LivingCount == 0) BeginReset(Now);
		break;
	case EProject_JMineStage::Checkpoint:
		if (!Players.IsEmpty() && LivingCount == 0) BeginReset(Now);
		else if (LivingCount > 0 && LivingCount == LivingInArena && IsValid(BossEncounter) && BossEncounter->SetManagedSpawnEnabled(true))
		{
			State.Stage = EProject_JMineStage::Boss;
			++State.BossAttempt;
			NextLane = 0;
			NextPattern = 0;
			bPairFollowup = false;
			PreparedBoss.Reset();
			BossSpawnDeadline = Now + BossSpawnTimeout;
			NextActionTime = Now + 3.0;
			SetReviveLock(true);
			PublishState();
			UE_LOG(LogProjectJBlackveinMine, Display, TEXT("Mine boss attempt %d started"), State.BossAttempt);
		}
		break;
	case EProject_JMineStage::Boss:
	{
		auto* Boss = IsValid(BossEncounter) ? BossEncounter->GetActiveNPC() : nullptr;
		if (Boss && Boss->IsDead_Implementation()) break; // The existing encounter confirms the kill.
		if (LivingInArena == 0) BeginReset(Now);
		else if (Boss)
		{
			if (PreparedBoss.Get() != Boss) PrepareBoss(*Boss, LivingInArena, Now);
			AdvancePattern(*Boss, Now, Players);
		}
		else if (PreparedBoss.IsStale() || State.Pulse != EProject_JRailPulsePhase::Inactive)
		{
			// The encounter may replace an unexpectedly retired pawn. Retire only its old cast.
			ClearPulse();
			PreparedBoss.Reset();
			BossSpawnDeadline = Now + BossSpawnTimeout;
			PublishState();
		}
		else if (Now >= BossSpawnDeadline) BeginReset(Now, true);
		break;
	}
	case EProject_JMineStage::Resetting:
		if (Now >= NextActionTime) TryFinishReset(Now, Players);
		break;
	case EProject_JMineStage::Cleared:
		break;
	}
}

void AProject_JBlackveinMine::HandleEncounterDefeat(FName EncounterId, int32 SpawnRevision)
{
	if (!HasAuthority() || GetWorld()->bIsTearingDown) return;
	if (State.Stage == EProject_JMineStage::Boss && IsValid(BossEncounter) && EncounterId == BossEncounter->EncounterId)
	{
		State.Stage = EProject_JMineStage::Cleared;
		State.ActiveBoss = nullptr;
		ClearPulse();
		SetReviveLock(false);
		GetWorldTimerManager().ClearTimer(UpdateTimer);
		if (UProject_JOnlineWorldSubsystem::UsesOnlineBackend(GetWorld()))
		{
			const auto* Mode = GetWorld()->GetAuthGameMode<AProject_JGameMode>();
			auto* Dungeon = GetGameInstance()->GetSubsystem<UProject_JDungeonInstanceSubsystem>();
			const auto* Definition = Mode && Dungeon ? Dungeon->FindDungeonDefinition(Mode->GetOnlineDungeonId()) : nullptr;
			if (!Definition || Definition->DungeonMap.ToSoftObjectPath().GetLongPackageName() != UWorld::RemovePIEPrefix(GetWorld()->GetOutermost()->GetName())
				|| !Dungeon->ResolveFinalBossDefeat(*Definition))
			{
				UE_LOG(LogProjectJBlackveinMine, Error, TEXT("Cleared Blackvein Mine without a confirmed dungeon admission or completion enqueue"));
			}
		}
		PublishState();
		UE_LOG(LogProjectJBlackveinMine, Display, TEXT("Blackvein Mine cleared on attempt %d"), State.BossAttempt);
	}
	else if (State.Stage == EProject_JMineStage::Workshop)
	{
		DefeatedWorkshopEncounters.Add(EncounterId);
		if (DefeatedWorkshopEncounters.Num() != WorkshopEncounters.Num()) return;
		State.bWorkshopCleared = true;
		State.Stage = EProject_JMineStage::Checkpoint;
		RegisterCheckpoint(*BossCheckpoint, true);
		PublishState();
		UE_LOG(LogProjectJBlackveinMine, Display, TEXT("Mine workshop cleared; boss checkpoint unlocked"));
	}
}

void AProject_JBlackveinMine::BeginReset(double Now, bool bEvacuate)
{
	bEvacuateAfterReset = bEvacuate;
	SetReviveLock(true);
	State.Stage = EProject_JMineStage::Resetting;
	State.ActiveBoss = nullptr;
	ClearPulse();
	NextActionTime = Now + WipePause;
	if (State.bWorkshopCleared)
	{
		if (IsValid(BossEncounter)) BossEncounter->SetManagedSpawnEnabled(false);
	}
	else
	{
		for (AProject_JWorldEncounter* Encounter : WorkshopEncounters)
			if (IsValid(Encounter)) Encounter->SetManagedSpawnEnabled(false);
		DefeatedWorkshopEncounters.Reset();
	}
	PublishState();
	UE_LOG(LogProjectJBlackveinMine, Display, TEXT("Mine %s; returning players to the %s checkpoint"),
		bEvacuate ? TEXT("boss activation failed") : TEXT("wipe"), State.bWorkshopCleared ? TEXT("boss") : TEXT("entry"));
}

void AProject_JBlackveinMine::TryFinishReset(double Now, TConstArrayView<AProject_JPlayerCharacter*> Players)
{
	SetReviveLock(false);
	if (auto* Revive = GetWorld()->GetSubsystem<UProject_JDeathReviveSubsystem>())
	{
		int32 Slot = 0;
		bool bPending = false;
		for (AProject_JPlayerCharacter* Player : Players)
		{
			const int32 PlayerSlot = Slot++ % CheckpointSlots;
			if (!IsValid(Player)) continue;
			if (UProject_JDeathReviveSubsystem::CanCharacterPerformAliveAction(Player))
			{
				if (bEvacuateAfterReset && IsValid(BossCheckpoint) && IsInArena(Player->GetActorLocation()))
				{
					if (Player->TeleportTo(GetCheckpointSlot(*BossCheckpoint, true, PlayerSlot), BossCheckpoint->GetActorRotation()))
					{
						Player->GrantServerMovementIntegrityAllowance(2.5);
					}
					else
					{
						bPending = true;
					}
				}
				continue;
			}
			FVector Location;
			if (Revive->ExecuteRevive(Player, EProject_JRevivePath::Graveyard, Now, Location,
				CheckpointId(State.bWorkshopCleared, PlayerSlot)))
			{
				Player->GrantServerMovementIntegrityAllowance(2.5);
			}
			else
			{
				bPending = true;
			}
		}
		if (bPending) { NextActionTime = Now + 0.5; return; }
	}
	State.Stage = State.bWorkshopCleared ? EProject_JMineStage::Checkpoint : EProject_JMineStage::Workshop;
	if (!State.bWorkshopCleared)
		for (AProject_JWorldEncounter* Encounter : WorkshopEncounters)
			if (IsValid(Encounter)) Encounter->SetManagedSpawnEnabled(true);
	PublishState();
}

void AProject_JBlackveinMine::SetReviveLock(bool bLocked)
{
	if (bOwnsReviveLock == bLocked) return;
	if (auto* Revive = GetWorld()->GetSubsystem<UProject_JDeathReviveSubsystem>())
	{
		bOwnsReviveLock = bLocked;
		Revive->SetDungeonBossFightActive(bLocked);
	}
}

void AProject_JBlackveinMine::PrepareBoss(AProject_JNPCCharacter& Boss, int32 PlayerCount, double Now)
{
	State.ActiveBoss = &Boss;
	PreparedBoss = &Boss;
	NextActionTime = FMath::Max(NextActionTime, Now + 1.8);
	if (auto* ASC = Boss.GetAbilitySystemComponent(); ASC && Boss.GetAttributeSet() && PlayerCount > 1)
	{
		const float Scale = 1.0f + 0.38f * FMath::Clamp(PlayerCount - 1, 0, 17);
		const float MaxHealth = Boss.GetAttributeSet()->GetMaxHealth() * Scale;
		const float CurrentHealth = FMath::Min(MaxHealth, Boss.GetAttributeSet()->GetHealth() * Scale);
		ASC->SetNumericAttributeBase(UProject_JAttributeSet::GetMaxHealthAttribute(), MaxHealth);
		// Preserve early damage if a hit landed before the director first observed this spawn.
		ASC->SetNumericAttributeBase(UProject_JAttributeSet::GetHealthAttribute(), CurrentHealth);
	}
}

const FProject_JMinePattern* AProject_JBlackveinMine::FindPattern(EProject_JMineAttack Attack) const
{
	return Patterns.FindByPredicate([Attack](const FProject_JMinePattern& Pattern) { return Pattern.Attack == Attack; });
}

bool AProject_JBlackveinMine::StartWarning(AProject_JNPCCharacter& Boss, const FProject_JMinePattern& Pattern, double Now, float WarningSeconds)
{
	auto* Actions = Boss.FindComponentByClass<UProject_JNPCActionComponent>();
	const bool bContinuesCast = Actions && Actions == ActionOwner.Get() && State.AttackingBoss == &Boss && SuspendedActions.IsValid();
	if (!Actions || (!bContinuesCast && !Actions->SuspendActions(SuspendedActions))) return false;
	ActionOwner = Actions;
	ResumeActionsTime = 0.0;
	State.AttackingBoss = &Boss;
	State.Attack = Pattern.Attack;
	State.HazardHalfLength = LaneHalfLength;
	State.Lane = INDEX_NONE;
	const FVector BossPosition = Boss.GetActorLocation();
	const FVector BossLocal = GetActorTransform().InverseTransformPositionNoScale(BossPosition);
	if (Pattern.Attack == EProject_JMineAttack::Stomp)
	{
		State.HazardCenter = FVector(BossPosition.X, BossPosition.Y, GetActorLocation().Z);
	}
	else if (Pattern.Attack == EProject_JMineAttack::Charge)
	{
		const int32 Lane = FMath::Clamp(FMath::RoundToInt(BossLocal.Y / LaneSpacing) + 1, 0, LaneCount - 1);
		const double StartX = FMath::Clamp(BossLocal.X, -LaneHalfLength, LaneHalfLength);
		const double EndX = StartX >= 0.0 ? -ChargeEndDistance : ChargeEndDistance;
		const FVector LaneCenter = GetRailLaneCenter(Lane);
		State.Lane = Lane;
		State.HazardCenter = LaneCenter + GetActorForwardVector() * ((StartX + EndX) * 0.5);
		State.HazardHalfLength = FMath::Abs(EndX - StartX) * 0.5;
		ChargeEnd = LaneCenter + GetActorForwardVector() * EndX;
		if (auto* Mover = Cast<UProject_JMoverComponent>(Boss.GetMover()))
		{
			const FVector Lateral = GetActorRightVector() * ((Lane - 1) * LaneSpacing - BossLocal.Y);
			if (!Lateral.IsNearlyZero(5.0)) QueueArenaMove(*Mover, Lateral, 0.55f);
			Mover->QueueGameplayFacing((GetActorForwardVector() * (EndX > StartX ? 1.0 : -1.0)).Rotation());
		}
	}
	else if (Pattern.Attack == EProject_JMineAttack::CrossingCarts)
	{
		State.Lane = 0;
		State.HazardCenter = GetRailLaneCenter(0);
	}
	else
	{
		State.Lane = NextLane;
		NextLane = (NextLane + 1) % LaneCount;
		State.HazardCenter = GetRailLaneCenter(State.Lane);
	}
	WarningSeconds = FMath::Max(0.6f, WarningSeconds);
	State.Pulse = EProject_JRailPulsePhase::Warning;
	State.WarningStart = Now;
	State.MontageRate = FMath::Max(Pattern.ContactMontageTime, 0.1f) / WarningSeconds;
	NextActionTime = Now + WarningSeconds;
	State.PulseDeadline = NextActionTime;
	++State.AttackRevision;
	PublishState();
	return true;
}

bool AProject_JBlackveinMine::BeginCharge(AProject_JNPCCharacter& Boss)
{
	auto* Mover = Cast<UProject_JMoverComponent>(Boss.GetMover());
	const FVector Start = Boss.GetActorLocation();
	const FVector ToEnd = ChargeEnd - Start;
	if (!Mover || !Mover->IsOnGround() || FMath::Abs(FVector::DotProduct(ToEnd, GetActorRightVector())) > 55.0)
		return false;
	LastChargePosition = Start;
	const FVector Rush = GetActorForwardVector() * FVector::DotProduct(ToEnd, GetActorForwardVector());
	QueueArenaMove(*Mover, Rush, ChargeSeconds);
	return true;
}

void AProject_JBlackveinMine::AdvancePattern(AProject_JNPCCharacter& Boss, double Now, TConstArrayView<AProject_JPlayerCharacter*> Players)
{
	if (State.Pulse == EProject_JRailPulsePhase::Impact && State.Attack == EProject_JMineAttack::Charge)
		HitChargePath(Boss, Players);
	else if (State.Pulse == EProject_JRailPulsePhase::Impact && IsCartAttack())
		HitCartPaths(Boss, FMath::Min(Now, State.PulseDeadline), Players);
	if (ResumeActionsTime > 0.0 && Now >= ResumeActionsTime)
	{
		ReleaseBossAction(true);
		ResumeActionsTime = 0.0;
	}
	if (Now < NextActionTime) return;

	if (State.Pulse == EProject_JRailPulsePhase::Warning)
	{
		const bool bCharge = State.Attack == EProject_JMineAttack::Charge;
		if (bCharge && !BeginCharge(Boss))
		{
			// A blocked alignment never moves the hit outside the lane the party was shown.
			ClearPulse();
			bPairFollowup = false;
			NextActionTime = Now + 1.0;
			PublishState();
			return;
		}
		State.Pulse = EProject_JRailPulsePhase::Impact;
		const bool bCarts = IsCartAttack();
		NextActionTime = Now + (bCarts ? CartSeconds : bCharge ? ChargeSeconds : 0.35);
		State.PulseDeadline = NextActionTime;
		if (bCarts) LastCartSample = Now;
		else if (!bCharge) DealDamage(Boss, MakeHazardQuery(), Players, false);
		PublishState();
		return;
	}

	if (State.Pulse == EProject_JRailPulsePhase::Impact)
	{
		const auto* Pattern = FindPattern(State.Attack);
		ChargeVictims.Reset();
		const double Recovery = Pattern ? FMath::Max(0.2f, Pattern->RecoverySeconds) : 2.1;
		NextActionTime = Now + (bPairFollowup ? 0.25 : Recovery);
		if (State.Attack == EProject_JMineAttack::Charge)
		{
			// Cancel the finite movement and restore the pawn response when the rush ends.
			ClearPulse();
		}
		else
		{
			// Hide the expired volume immediately. The boss keeps its follow-through pose.
			State.Pulse = EProject_JRailPulsePhase::Inactive;
			State.Lane = INDEX_NONE;
			State.PulseDeadline = 0.0;
			if (!bPairFollowup)
			{
				const auto* Montage = Pattern ? Pattern->Montage.Get() : nullptr;
				const double EndOfMontage = Montage && MineMontagePlayRate(State.MontageRate, Montage->RateScale) > 0.f
					? State.WarningStart + Montage->GetPlayLength() / State.MontageRate
					: Now;
				ResumeActionsTime = FMath::Clamp(EndOfMontage, Now, NextActionTime);
			}
		}
		PublishState();
		return;
	}

	const bool bFollowup = bPairFollowup;
	const auto* Attrs = Boss.GetAttributeSet();
	const bool bEnraged = Attrs && Attrs->GetHealth() <= 0.5f * Attrs->GetMaxHealth();
	if (!bFollowup && !bEnraged && Patterns[NextPattern].Attack == EProject_JMineAttack::CrossingCarts)
		NextPattern = (NextPattern + 1) % Patterns.Num();
	const auto* Pattern = bFollowup ? FindPattern(EProject_JMineAttack::Shockwave) : &Patterns[NextPattern];
	if (!Pattern || !StartWarning(Boss, *Pattern, Now, bFollowup ? 1.2f : Pattern->WarningSeconds))
	{
		NextActionTime = Now + 0.45;
		return;
	}
	if (!bFollowup) NextPattern = (NextPattern + 1) % Patterns.Num();
	bPairFollowup = !bFollowup && Pattern->Attack == EProject_JMineAttack::Shockwave && bEnraged;
}

bool AProject_JBlackveinMine::IsCartAttack() const
{
	return State.Attack == EProject_JMineAttack::RunawayCarts || State.Attack == EProject_JMineAttack::CrossingCarts;
}

FVector AProject_JBlackveinMine::GetCartLocation(int32 Index, double Now) const
{
	const bool bOpposite = Index >= CartsPerLane;
	const int32 Lane = bOpposite ? LaneCount - 1 : State.Lane;
	const double Alpha = FMath::Clamp(1.0 - (State.PulseDeadline - Now) / CartSeconds, 0.0, 1.0);
	constexpr double Entry = LaneHalfLength + CartHalfLength + 40.0;
	constexpr double Spacing = 360.0;
	const double Offset = Index % CartsPerLane * Spacing;
	const double Along = FMath::Lerp(-Entry, Entry + Spacing, Alpha) - Offset;
	return GetRailLaneCenter(Lane) + GetActorForwardVector() * (bOpposite ? -Along : Along);
}

void AProject_JBlackveinMine::HitCartPaths(AProject_JNPCCharacter& Boss, double Now, TConstArrayView<AProject_JPlayerCharacter*> Players)
{
	const int32 Count = State.Attack == EProject_JMineAttack::CrossingCarts ? 2 * CartsPerLane : CartsPerLane;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FVector A = GetCartLocation(Index, LastCartSample);
		const FVector B = GetCartLocation(Index, Now);
		const FVector Lane = GetRailLaneCenter(Index < CartsPerLane ? State.Lane : LaneCount - 1);
		const FVector Forward = GetActorForwardVector();
		const double AlongA = FVector::DotProduct(A - Lane, Forward);
		const double AlongB = FVector::DotProduct(B - Lane, Forward);
		const double Min = FMath::Max(-LaneHalfLength, FMath::Min(AlongA, AlongB) - CartHalfLength);
		const double Max = FMath::Min(LaneHalfLength, FMath::Max(AlongA, AlongB) + CartHalfLength);
		if (Max <= Min) continue;
		auto Query = MakeHazardQuery();
		Query.Origin = Lane + Forward * ((Min + Max) * .5) + FVector(0, 0, 95);
		Query.HalfExtents = FVector((Max - Min) * .5, CartHalfWidth, 145.0);
		DealDamage(Boss, Query, Players, true);
	}
	LastCartSample = Now;
}

FProject_JHitQuerySpec AProject_JBlackveinMine::MakeHazardQuery() const
{
	FProject_JHitQuerySpec Query;
	const bool bStomp = State.Attack == EProject_JMineAttack::Stomp;
	Query.Kind = bStomp ? EProject_JHitQueryKind::AoECircle : EProject_JHitQueryKind::AoERectangle;
	Query.Origin = State.HazardCenter + FVector(0, 0, 95.0);
	Query.ForwardDir = GetActorForwardVector();
	Query.OuterRadius = StompRadius;
	Query.HalfExtents = FVector(State.HazardHalfLength, State.Attack == EProject_JMineAttack::Charge ? ChargeHalfWidth : LaneHalfWidth, 170.0);
	return Query;
}

void AProject_JBlackveinMine::HitChargePath(AProject_JNPCCharacter& Boss, TConstArrayView<AProject_JPlayerCharacter*> Players)
{
	const FVector Position = Boss.GetActorLocation();
	auto Query = MakeHazardQuery();
	const FVector Forward = Query.ForwardDir;
	const double PreviousAlong = FVector::DotProduct(LastChargePosition - Query.Origin, Forward);
	const double CurrentAlong = FVector::DotProduct(Position - Query.Origin, Forward);
	LastChargePosition = Position;
	const double Limit = State.HazardHalfLength;
	const auto* Capsule = Boss.GetCapsuleComponent();
	const double Reach = Capsule ? Capsule->GetScaledCapsuleRadius() : 0.0;
	const double Min = FMath::Max(-Limit, FMath::Min(PreviousAlong, CurrentAlong) - Reach);
	const double Max = FMath::Min(Limit, FMath::Max(PreviousAlong, CurrentAlong) + Reach);
	if (Max <= Min || FMath::Abs(FVector::DotProduct(Position - Query.Origin, GetActorRightVector())) > 65.0) return;
	Query.Origin += Forward * ((Min + Max) * 0.5);
	Query.HalfExtents.X = (Max - Min) * 0.5;
	DealDamage(Boss, Query, Players, true);
}

void AProject_JBlackveinMine::DealDamage(AProject_JNPCCharacter& Boss, const FProject_JHitQuerySpec& Query,
	TConstArrayView<AProject_JPlayerCharacter*> Players, bool bDuringCharge)
{
	auto* SourceASC = Boss.GetAbilitySystemComponent();
	if (!SourceASC || SourceASC->GetAvatarActor() != &Boss || Boss.IsDead_Implementation()) return;
	const FProject_JMinePattern* Pattern = FindPattern(State.Attack);
	const TSubclassOf<UGameplayEffect> Effect = Pattern && Pattern->Damage ? Pattern->Damage : RailDamage;
	if (!Effect) return;
	for (AProject_JPlayerCharacter* Player : Players)
	{
		if (!IsValid(Player) || (bDuringCharge && ChargeVictims.Contains(Player))) continue;
		const FVector Position = Player->GetActorLocation();
		if (FMath::Abs(Position.Z - Query.Origin.Z) > Query.HalfExtents.Z || !Project_J::Combat::IsPointInsideAoESpec(Query, Position)) continue;
		auto* TargetASC = Player->GetAbilitySystemComponent();
		if (!TargetASC || TargetASC->GetAvatarActor() != Player || !Project_J::Combat::CanAffectCombatTarget(&Boss, Player, TargetASC)) continue;
		auto Context = SourceASC->MakeEffectContext();
		Context.AddHitResult(FHitResult(Player, nullptr, Position, FVector::UpVector));
		const auto Spec = SourceASC->MakeOutgoingSpec(Effect, 1.0f, Context);
		if (!Spec.IsValid()) continue;
		if (bDuringCharge) ChargeVictims.Add(Player);
		const auto Health = UProject_JAttributeSet::GetHealthAttribute();
		const float Before = TargetASC->GetNumericAttribute(Health);
		SourceASC->ApplyGameplayEffectSpecToTarget(*Spec.Data.Get(), TargetASC);
		UE_LOG(LogProjectJBlackveinMine, Verbose, TEXT("Boss hit pattern=%d target=%s health=%.1f->%.1f"),
			static_cast<int32>(State.Attack), *GetNameSafe(Player), Before, TargetASC->GetNumericAttribute(Health));
	}
}

void AProject_JBlackveinMine::ReleaseBossAction(bool bResume)
{
	if (IsValid(State.AttackingBoss) && State.AttackingBoss->GetMover())
		State.AttackingBoss->GetMover()->CancelFeaturesWithTag(TAG_ArenaBossMovement, true);
	auto* Actions = ActionOwner.Get();
	if (bResume && IsValid(Actions) && IsValid(State.AttackingBoss) && !State.AttackingBoss->IsDead_Implementation())
		Actions->ResumeSuspendedActions(SuspendedActions);
	SuspendedActions = {};
	ActionOwner.Reset();
}

void AProject_JBlackveinMine::ClearPulse()
{
	ReleaseBossAction(State.Stage == EProject_JMineStage::Boss);
	ResumeActionsTime = 0.0;
	ChargeVictims.Reset();
	State.AttackingBoss = nullptr;
	State.Pulse = EProject_JRailPulsePhase::Inactive;
	State.Lane = INDEX_NONE;
	State.PulseDeadline = 0.0;
}

void AProject_JBlackveinMine::ApplyMontagePresentation()
{
	auto* Boss = State.AttackingBoss.Get();
	const bool bChargeRunning = State.Attack == EProject_JMineAttack::Charge && State.Pulse == EProject_JRailPulsePhase::Impact;
	if (!IsValid(Boss) || bChargeRunning)
	{
		if (auto* Previous = MontageBoss.Get(); IsValid(Previous) && PlayedMontage.IsValid())
			if (auto* Anim = Previous->GetMesh()->GetAnimInstance()) Anim->Montage_Stop(0.24f, PlayedMontage.Get());
		PlayedMontage.Reset();
		MontageBoss.Reset();
		return;
	}
	if (State.Pulse == EProject_JRailPulsePhase::Inactive || !Boss->GetMesh() || PresentedAttackRevision == State.AttackRevision) return;
	const auto* Pattern = FindPattern(State.Attack);
	auto* Anim = Boss->GetMesh()->GetAnimInstance();
	if (!Anim || !Pattern || !Pattern->Montage) return;
	const auto* GameState = GetWorld()->GetGameState();
	const double ServerNow = GameState ? GameState->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
	const float Offset = FMath::Max(0.0, ServerNow - State.WarningStart) * State.MontageRate;
	const float PlayRate = MineMontagePlayRate(State.MontageRate, Pattern->Montage->RateScale);
	PresentedAttackRevision = State.AttackRevision;
	if (PlayRate > 0.f && Offset < Pattern->Montage->GetPlayLength() &&
		Anim->Montage_Play(Pattern->Montage, PlayRate, EMontagePlayReturnType::MontageLength, Offset) > 0.f)
	{
		PlayedMontage = Pattern->Montage;
		MontageBoss = Boss;
	}
}
void AProject_JBlackveinMine::PublishState()
{
	ApplyPresentation();
	ForceNetUpdate();
}

void AProject_JBlackveinMine::ApplyChargeCollision()
{
	auto* Boss = State.AttackingBoss.Get();
	auto* Desired = State.Attack == EProject_JMineAttack::Charge && State.Pulse == EProject_JRailPulsePhase::Impact
		&& IsValid(Boss) ? Boss->GetCapsuleComponent() : nullptr;
	if (ChargeCapsule.Get() == Desired) return;
	if (auto* Previous = ChargeCapsule.Get()) Previous->SetCollisionResponseToChannel(ECC_Pawn, SavedPawnResponse);
	ChargeCapsule = Desired;
	if (Desired)
	{
		// The charge's swept path resolves hits. A player standing on the rails cannot body-block it.
		SavedPawnResponse = Desired->GetCollisionResponseToChannel(ECC_Pawn);
		Desired->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	}
}

void AProject_JBlackveinMine::ApplyPresentation()
{
	ApplyChargeCollision();
	SetGate(WorkshopGate, !State.bWorkshopCleared);
	SetGate(ArenaGate, State.Stage == EProject_JMineStage::Boss);
	if (IsValid(ClearSign)) ClearSign->SetActorHiddenInGame(State.Stage != EProject_JMineStage::Cleared);
	ApplyMontagePresentation();
	SetActorTickEnabled(!Carts.IsEmpty() && IsCartAttack() && State.Pulse == EProject_JRailPulsePhase::Impact);
	UpdateCartPresentation();
	if (!RailMarker) return;
	const bool bShow = State.Pulse != EProject_JRailPulsePhase::Inactive;
	RailMarker->SetVisibility(bShow);
	const bool bCrossing = bShow && State.Attack == EProject_JMineAttack::CrossingCarts;
	CrossingMarker->SetVisibility(bCrossing);
	if (!bShow) return;
	const bool bStomp = State.Attack == EProject_JMineAttack::Stomp;
	const bool bCharge = State.Attack == EProject_JMineAttack::Charge;
	RailMarker->SetStaticMesh(bStomp ? StompMarkerMesh.Get() : RailMarkerMesh.Get());
	RailMarker->SetRelativeScale3D(FVector(
		(bStomp ? StompRadius : State.HazardHalfLength) / 50.0,
		(bStomp ? StompRadius : bCharge ? ChargeHalfWidth : IsCartAttack() ? CartHalfWidth : LaneHalfWidth) / 50.0, 0.024));
	RailMarker->SetWorldLocation(State.HazardCenter + FVector(0, 0, 4.0));
	RailMarker->SetWorldRotation(GetActorRotation());
	auto* Material = State.Pulse == EProject_JRailPulsePhase::Impact ? ImpactMaterial.Get()
		: (bCharge || IsCartAttack()) && ChargeWarningMaterial ? ChargeWarningMaterial.Get() : WarningMaterial.Get();
	RailMarker->SetMaterial(0, Material);
	if (bCrossing)
	{
		CrossingMarker->SetRelativeScale3D(RailMarker->GetRelativeScale3D());
		CrossingMarker->SetWorldLocationAndRotation(GetRailLaneCenter(LaneCount - 1) + FVector(0, 0, 4), GetActorRotation());
		CrossingMarker->SetMaterial(0, Material);
	}
}

void AProject_JBlackveinMine::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UpdateCartPresentation();
}

void AProject_JBlackveinMine::UpdateCartPresentation()
{
	if (Carts.IsEmpty()) return;
	const auto* GameState = GetWorld()->GetGameState();
	const double Now = GameState ? GameState->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
	const bool bRunning = IsCartAttack() && State.Pulse == EProject_JRailPulsePhase::Impact && Now < State.PulseDeadline;
	const int32 Count = State.Attack == EProject_JMineAttack::CrossingCarts ? 2 * CartsPerLane : CartsPerLane;
	for (int32 Index = 0; Index < Carts.Num(); ++Index)
	{
		auto* Cart = Carts[Index].Get();
		bool bVisible = bRunning && Index < Count;
		if (bVisible)
		{
			const FVector Position = GetCartLocation(Index, Now);
			bVisible = FMath::Abs(FVector::DotProduct(Position - GetActorLocation(), GetActorForwardVector())) <= LaneHalfLength + CartHalfLength;
			if (bVisible)
			{
				const FBox Bounds = Cart->GetStaticMesh()->GetBoundingBox();
				const double Scale = CartHalfLength * 2.0 / FMath::Max(1.0, Bounds.GetSize().X);
				const FRotator Facing = (GetActorForwardVector() * (Index < CartsPerLane ? 1.0 : -1.0)).Rotation();
				const FVector Offset(Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Min.Z);
				Cart->SetRelativeScale3D(FVector(Scale));
				Cart->SetWorldLocationAndRotation(Position - Facing.RotateVector(Offset * Scale), Facing);
			}
		}
		Cart->SetVisibility(bVisible);
	}
	if (!bRunning) SetActorTickEnabled(false);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJMineTimelineTest, "ProjectJ.World.BlackveinMine.MontageTimeline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJMineTimelineTest::RunTest(const FString&)
{
	constexpr float Contact = 0.9f, Warning = 1.8f, Delay = 0.45f;
	constexpr float TimelineRate = Contact / Warning;
	for (float Scale : {0.8f, 1.f, 1.2f})
	{
		const float Effective = MineMontagePlayRate(TimelineRate, Scale) * Scale;
		TestTrue(TEXT("Late viewer reaches contact at warning end"),
			FMath::IsNearlyEqual(Delay * TimelineRate + (Warning - Delay) * Effective, Contact));
		TestTrue(TEXT("Server and animation agree on recovery"), FMath::IsNearlyEqual(2.f / Effective, 2.f / TimelineRate));
	}
	TestEqual(TEXT("Paused asset is not started"), MineMontagePlayRate(TimelineRate, 0.f), 0.f);
	return true;
}
#endif
