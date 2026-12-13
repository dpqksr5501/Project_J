// Fill out your copyright notice in the Description page of Project Settings.

#include "Project_JBaseCharacter.h"
#include "CharacterClass/Project_JProgressionComponent.h"
#include "Project_JAbilitySystemComponent.h"
#include "Project_JAttributeSet.h"
#include "Project_JDefaultAttributeSetData.h"
#include "Components/Project_JEquipmentManagerComponent.h"
#include "Components/Project_JEquipmentRuntimeComponent.h"
#include "CharacterClass/Project_JCharacterClassDefinition.h"
#include "Combat/Project_JCombatStyleDefinition.h"
#include "AbilitySystem/Project_JAbilitySet.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerState.h"
#include "SignificanceManager.h"
#include "Engine/World.h"
#include "Project_JAbilitySystemOwnerInterface.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Components/Project_JFoleyComponent.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Combat/Project_JServerSideRewindComponent.h"
#include "Combat/Project_JMultiPartHitComponent.h"
#include "Network/Project_JNetObjectPrioritizer_Combat.h"
#include "Network/Project_JCrowdDensityNetObjectFilter.h"
#include "Project_JGameplayTags.h"
#include "TimerManager.h"
#include "Project_JCCResistanceComponent.h"
#include "Project_JSocialStateInterface.h"
#include "Engine/GameInstance.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "UObject/StrongObjectPtr.h"

AProject_JBaseCharacter::AProject_JBaseCharacter(const FObjectInitializer &ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UProject_JBudgetedSkeletalMeshComponent>(
		  AProject_JMoverPawn::MeshComponentName))
{
	PrimaryActorTick.bCanEverTick = false;

	CharacterLevel = 1;

	// ASC, AttributeSet, and EquipmentManager are NOT created as default subobjects on the base.
	// Player characters pull these from PlayerState. NPCs will construct them locally.
	AbilitySystemComponent = nullptr;
	AttributeSet = nullptr;
	EquipmentManager = nullptr;

	EquipmentRuntime = CreateDefaultSubobject<UProject_JEquipmentRuntimeComponent>(TEXT("EquipmentRuntime"));
	FoleyComponent = CreateDefaultSubobject<UProject_JFoleyComponent>(TEXT("Foley"));
	CCResistanceComponent = CreateDefaultSubobject<UProject_JCCResistanceComponent>(TEXT("CCResistanceComponent"));
}

UAbilitySystemComponent *AProject_JBaseCharacter::GetAbilitySystemComponent() const
{
	if (AActor *OwnerActor = GetAbilitySystemOwnerActor())
	{
		if (IProject_JAbilitySystemOwnerInterface *OwnerInterface =
				Cast<IProject_JAbilitySystemOwnerInterface>(OwnerActor))
		{
			if (UAbilitySystemComponent *OwnerASC = OwnerInterface->GetProjectJAbilitySystemComponent())
			{
				return OwnerASC;
			}
		}
	}
	return AbilitySystemComponent;
}

UProject_JAttributeSet *AProject_JBaseCharacter::GetAttributeSet() const
{
	if (AActor *OwnerActor = GetAbilitySystemOwnerActor())
	{
		if (IProject_JAbilitySystemOwnerInterface *OwnerInterface =
				Cast<IProject_JAbilitySystemOwnerInterface>(OwnerActor))
		{
			if (UProject_JAttributeSet *OwnerAttr = OwnerInterface->GetProjectJAttributeSet())
			{
				return OwnerAttr;
			}
		}
	}
	return AttributeSet;
}

void AProject_JBaseCharacter::BeginPlay()
{
	Super::BeginPlay();
	GetMover()->OnTeleportSucceeded.AddUniqueDynamic(this, &ThisClass::OnMoverTeleportSucceeded);
	InitializeAbilitySystem();
	InitializeDefaultAttributes();
	BindEquipmentRuntimeToResolvedEquipmentManager();

	if (USignificanceManager *SignificanceManager = USignificanceManager::Get(GetWorld()))
	{
		auto SignificanceFunc = [](USignificanceManager::FManagedObjectInfo *ObjectInfo,
								   const FTransform &Viewpoint) -> float {
			AProject_JBaseCharacter *Character = Cast<AProject_JBaseCharacter>(ObjectInfo->GetObject());
			if (!Character)
				return 0.0f;

			const double DistanceSquared = FVector::DistSquared(Character->GetActorLocation(), Viewpoint.GetLocation());

			if (DistanceSquared < FMath::Square(static_cast<double>(Character->SignificanceNearDistance)))
				return 0.0f;
			if (DistanceSquared < FMath::Square(static_cast<double>(Character->SignificanceMidDistance)))
				return 1.0f;
			if (DistanceSquared < FMath::Square(static_cast<double>(Character->SignificanceFarDistance)))
				return 2.0f;
			return 3.0f;
		};

		auto PostSignificanceFunc = [](USignificanceManager::FManagedObjectInfo *ObjectInfo, float OldSignificance,
									   float Significance, bool bFinal) {
			AProject_JBaseCharacter *Character = Cast<AProject_JBaseCharacter>(ObjectInfo->GetObject());
			if (!Character)
				return;

			Character->CurrentSignificance = Significance;

			// Significance is a measurement, not a safe global actor-tick throttle.
			// Player characters use their tick for input/locomotion and NPCs disable it
			// entirely. Individual consumers (AI, mesh URO, Mass LOD) must opt in to
			// their own budget policy rather than silently slowing every character.
		};

		SignificanceManager->RegisterObject(this, FName("Character"), SignificanceFunc,
											USignificanceManager::EPostSignificanceType::Sequential,
											PostSignificanceFunc);
	}
}

void AProject_JBaseCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UnbindIrisCombatPrioritizer();
	GetMover()->OnTeleportSucceeded.RemoveAll(this);
	if (BoundProgression.IsValid())
		BoundProgression->OnChanged.RemoveAll(this);
	BoundProgression.Reset();
	if (USignificanceManager *SignificanceManager = USignificanceManager::Get(GetWorld()))
	{
		SignificanceManager->UnregisterObject(this);
	}

	Super::EndPlay(EndPlayReason);
}

void AProject_JBaseCharacter::TeleportSucceeded(bool bIsATest)
{
	Super::TeleportSucceeded(bIsATest);
	if (!bIsATest) { ResetCombatSpatialHistory(); }
}

void AProject_JBaseCharacter::OnMoverTeleportSucceeded(const FVector&, const FQuat&, const FVector&, const FQuat&)
{
	// Synchronous FTeleportEffect already calls Actor::TeleportTo, above. Async
	// simulation reports its success on GT instead; consume exactly that boundary.
	if (GetMover()->IsBackendAsync()) { ResetCombatSpatialHistory(); }
}

void AProject_JBaseCharacter::ResetCombatSpatialHistory()
{
	check(IsInGameThread());
	if (auto* Rewind = FindComponentByClass<UProject_JServerSideRewindComponent>()) { Rewind->ResetHistory(); }
	if (auto* MultiPart = FindComponentByClass<UProject_JMultiPartHitComponent>()) { MultiPart->ResetHistory(); }
	if (auto* Hit = FindComponentByClass<UProject_JCombatHitValidationComponent>()) { Hit->ResetSpatialHistory(); }
}

void AProject_JBaseCharacter::PossessedBy(AController *NewController)
{
	Super::PossessedBy(NewController);
	InitializeAbilitySystem();
	InitializeDefaultAttributes();
	BindEquipmentRuntimeToResolvedEquipmentManager();
}

void AProject_JBaseCharacter::UnPossessed()
{
	UnbindIrisCombatPrioritizer();
	if (BoundProgression.IsValid())
		BoundProgression->OnChanged.RemoveAll(this);
	BoundProgression.Reset();
	Super::UnPossessed();
	if (RuntimeStateOwnership == EProject_JRuntimeStateOwnership::PlayerStatePreferred)
	{
		SyncIrisCombatPrioritizer(true);
	}
	else
	{
		BindIrisCombatPrioritizer();
	}
}

void AProject_JBaseCharacter::OnRep_PlayerState()
{
	Super::OnRep_PlayerState();
	InitializeAbilitySystem();
	BindEquipmentRuntimeToResolvedEquipmentManager();
}

void AProject_JBaseCharacter::OnRep_Controller()
{
	Super::OnRep_Controller();
	if (auto *ASC = Cast<UProject_JAbilitySystemComponent>(GetAbilitySystemComponent()))
	{
		ASC->RefreshActorInfoForCurrentActor(this);
	}
	// Ownership may resolve after the public Pawn snapshot or private PlayerState.
	BindEquipmentRuntimeToResolvedEquipmentManager();
}

void AProject_JBaseCharacter::OnRep_Owner()
{
	Super::OnRep_Owner();
	// Owner can resolve after Controller/PlayerState and the complete public delta.
	BindEquipmentRuntimeToResolvedEquipmentManager();
}

int32 AProject_JBaseCharacter::GetCharacterLevel_Implementation() const
{
	if (const auto *Progression = GetProgressionComponent(); Progression && Progression->GetState().Revision > 0)
		return Progression->GetState().Level;
	const auto *Class = GetCharacterClassDefinition();
	return FMath::Max(CharacterLevel, Class ? Class->StartingLevel : 1);
}

FVector AProject_JBaseCharacter::GetCombatSocketLocation_Implementation(const FName &SocketName)
{
	// Default implementation returns the location of the specified socket on the mesh
	if (GetMesh() && GetMesh()->DoesSocketExist(SocketName))
	{
		return GetMesh()->GetSocketLocation(SocketName);
	}
	// Fallback to actor location
	return GetActorLocation();
}

bool AProject_JBaseCharacter::IsDead_Implementation() const
{
	if (const UProject_JAttributeSet *CurrentAttributeSet = GetAttributeSet())
	{
		return CurrentAttributeSet->GetHealth() <= 0.0f;
	}
	return false;
}

UProject_JProgressionComponent *AProject_JBaseCharacter::GetProgressionComponent() const
{
	AActor *StateOwner = GetAbilitySystemOwnerActor();
	if (auto* Bound = BoundProgression.Get(); Bound && Bound->GetOwner() == StateOwner && !Bound->IsBeingDestroyed())
	{
		return Bound;
	}
	return StateOwner ? StateOwner->FindComponentByClass<UProject_JProgressionComponent>() : nullptr;
}

const FProject_JProgressionState* AProject_JBaseCharacter::GetInitializedProgressionState() const
{
	const auto* Progression = GetProgressionComponent();
	return Progression && Progression->GetState().Revision > 0 ? &Progression->GetState() : nullptr;
}

const UProject_JCharacterClassDefinition *AProject_JBaseCharacter::GetCharacterClassDefinition() const
{
	const auto* State = GetInitializedProgressionState();
	return State ? State->ClassDefinition.Get() : CharacterClassDefinition.Get();
}

const UProject_JCharacterAdvancementDefinition *AProject_JBaseCharacter::GetAdvancementDefinition() const
{
	const auto* State = GetInitializedProgressionState();
	return State ? State->Advancement.Get() : AdvancementDefinition.Get();
}

void AProject_JBaseCharacter::GetActiveAdvancementDefinitions(
	TArray<const UProject_JCharacterAdvancementDefinition *>& OutAdvancements) const
{
	OutAdvancements.Reset();
	if (const auto* State = GetInitializedProgressionState(); State && !State->ActiveAdvancements.IsEmpty())
	{
		OutAdvancements.Reserve(State->ActiveAdvancements.Num());
		for (const UProject_JCharacterAdvancementDefinition* Entry : State->ActiveAdvancements)
		{
			if (Entry) { OutAdvancements.Add(Entry); }
		}
	}
	else if (const auto* Entry = State ? State->Advancement.Get() : AdvancementDefinition.Get())
	{
		OutAdvancements.Add(Entry);
	}
}

void AProject_JBaseCharacter::OnProgressionChanged()
{
}

bool AProject_JBaseCharacter::InitializeCharacterClassDefinition(UProject_JCharacterClassDefinition *NewClassDefinition)
{
	if (!HasAuthority() || !NewClassDefinition)
		return false;
	InitializeAbilitySystem();
	auto *Progression = GetProgressionComponent();
	const bool bHadClass = GetCharacterClassDefinition() != nullptr;
	if (!Progression || !Progression->InitializeClass(NewClassDefinition))
		return false;
	if (!bHadClass && !Progression->SubmitPersistentEdit)
		InitializeDefaultAttributes(true);
	return true;
}

FName AProject_JBaseCharacter::GetCharacterClassId() const
{
	const auto *Class = GetCharacterClassDefinition();
	return Class ? Class->ClassId : NAME_None;
}

FName AProject_JBaseCharacter::GetAdvancementId() const
{
	const auto *Advancement = GetAdvancementDefinition();
	return Advancement ? Advancement->AdvancementId : NAME_None;
}

const UProject_JCombatStyleDefinition *AProject_JBaseCharacter::GetClassCombatStyleDefinition() const
{
	TArray<const UProject_JCharacterAdvancementDefinition *> Active;
	GetActiveAdvancementDefinitions(Active);
	for (int32 Index = Active.Num() - 1; Index >= 0; --Index)
	{
		if (Active[Index] && Active[Index]->CombatStyleOverride)
			return Active[Index]->CombatStyleOverride;
	}
	const auto *Class = GetCharacterClassDefinition();
	return Class ? Class->DefaultCombatStyle.Get() : nullptr;
}

bool AProject_JBaseCharacter::CanApplyAdvancementDefinition(
	const UProject_JCharacterAdvancementDefinition *NewAdvancementDefinition) const
{
	const auto *Progression = GetProgressionComponent();
	return HasAuthority() && Progression && Progression->CanApplyAdvancement(NewAdvancementDefinition);
}

bool AProject_JBaseCharacter::ApplyAdvancementDefinition(
	UProject_JCharacterAdvancementDefinition *NewAdvancementDefinition)
{
	auto *Progression = GetProgressionComponent();
	return HasAuthority() && Progression && Progression->ApplyAdvancement(NewAdvancementDefinition);
}

void AProject_JBaseCharacter::InitializeDefaultAttributes(bool bForceReset) const
{
	UProject_JAttributeSet *CurrentAttributeSet = GetAttributeSet();
	if (!HasAuthority() || !CurrentAttributeSet || (!bForceReset && CurrentAttributeSet->HasInitializedDefaults()))
	{
		return;
	}
	CurrentAttributeSet->MarkDefaultsInitialized();

	const UProject_JDefaultAttributeSetData *EffectiveDefaultAttributeData = GetEffectiveDefaultAttributeData();
	const float DefaultMaxHealth = EffectiveDefaultAttributeData ? EffectiveDefaultAttributeData->MaxHealth : 100.0f;
	const float DefaultHealth =
		EffectiveDefaultAttributeData ? EffectiveDefaultAttributeData->Health : DefaultMaxHealth;
	const float DefaultMaxMana = EffectiveDefaultAttributeData ? EffectiveDefaultAttributeData->MaxMana : 100.0f;
	const float DefaultMana = EffectiveDefaultAttributeData ? EffectiveDefaultAttributeData->Mana : DefaultMaxMana;
	const float DefaultAttackPower = EffectiveDefaultAttributeData ? EffectiveDefaultAttributeData->AttackPower : 10.0f;
	const float DefaultDefense = EffectiveDefaultAttributeData ? EffectiveDefaultAttributeData->Defense : 0.0f;

	if (bForceReset || CurrentAttributeSet->GetMaxHealth() <= 0.0f)
	{
		CurrentAttributeSet->InitMaxHealth(FMath::Max(1.0f, DefaultMaxHealth));
	}

	if (bForceReset || CurrentAttributeSet->GetHealth() <= 0.0f)
	{
		CurrentAttributeSet->InitHealth(FMath::Clamp(DefaultHealth, 0.0f, CurrentAttributeSet->GetMaxHealth()));
	}

	if (bForceReset || CurrentAttributeSet->GetMaxMana() <= 0.0f)
	{
		CurrentAttributeSet->InitMaxMana(FMath::Max(1.0f, DefaultMaxMana));
	}

	if (bForceReset || CurrentAttributeSet->GetMana() <= 0.0f)
	{
		CurrentAttributeSet->InitMana(FMath::Clamp(DefaultMana, 0.0f, CurrentAttributeSet->GetMaxMana()));
	}

	if (bForceReset || CurrentAttributeSet->GetAttackPower() <= 0.0f)
	{
		CurrentAttributeSet->InitAttackPower(FMath::Max(0.0f, DefaultAttackPower));
	}

	if (bForceReset || CurrentAttributeSet->GetDefense() <= 0.0f)
	{
		CurrentAttributeSet->InitDefense(FMath::Max(0.0f, DefaultDefense));
	}
	CurrentAttributeSet->PublishInitializedResources();
}

void AProject_JBaseCharacter::InitializeAbilitySystem()
{
	UAbilitySystemComponent *ASC = GetAbilitySystemComponent();
	if (!ASC)
	{
		UnbindIrisCombatPrioritizer();
		// PlayerState can replicate away before the old avatar is destroyed.
		if (BoundProgression.IsValid())
			BoundProgression->OnChanged.RemoveAll(this);
		BoundProgression.Reset();
		return;
	}

	// These lifecycle callers ensure the current runtime connection. Explicit
	// ASC Init/Clear remains the API for starting a new recipient epoch.
	AActor* RuntimeOwner = GetAbilitySystemOwnerActor();
	auto* ProjectASC = Cast<UProject_JAbilitySystemComponent>(ASC);
	const bool bRefreshedCurrentPair = ProjectASC && !ProjectASC->IsActorInfoChanging()
		&& ProjectASC->GetOwnerActor() == RuntimeOwner && ProjectASC->GetAvatarActor() == this
		&& ProjectASC->RefreshActorInfoForCurrentActor(this);
	if (!bRefreshedCurrentPair)
	{
		// A replicated PlayerState ASC publishes its own owner/avatar through GAS.
		// Pawn lifecycle callbacks consume that tuple; they cannot start a client
		// recipient epoch or overwrite a replacement Avatar with a stale callback.
		if (!HasAuthority() && Cast<APlayerState>(RuntimeOwner))
		{
			if (auto* ClientProgression = GetProgressionComponent(); BoundProgression.Get() != ClientProgression)
			{
				if (BoundProgression.IsValid())
					BoundProgression->OnChanged.RemoveAll(this);
				BoundProgression = ClientProgression;
				if (ClientProgression)
					ClientProgression->OnChanged.AddUObject(this, &ThisClass::OnProgressionChanged);
				OnProgressionChanged();
			}
			return;
		}
		ASC->InitAbilityActorInfo(RuntimeOwner, this);
	}
	auto *Progression = GetProgressionComponent();
	if (!Progression && HasAuthority())
	{
		// Compatibility adapter for custom character subclasses with a local ASC.
		Progression = NewObject<UProject_JProgressionComponent>(GetAbilitySystemOwnerActor());
		GetAbilitySystemOwnerActor()->AddInstanceComponent(Progression);
		Progression->RegisterComponent();
	}
	if (BoundProgression.Get() != Progression)
	{
		if (BoundProgression.IsValid())
			BoundProgression->OnChanged.RemoveAll(this);
		BoundProgression = Progression;
		if (Progression)
			Progression->OnChanged.AddUObject(this, &ThisClass::OnProgressionChanged);
	}
	if (Progression)
		Progression->InitializeDefaults(CharacterClassDefinition, AdvancementDefinition, CharacterLevel);
	OnProgressionChanged();

	if (HasAuthority())
	{
		BindIrisCombatPrioritizer();
		UObject *AbilitySourceObject =
			GetAbilitySystemOwnerActor() ? Cast<UObject>(GetAbilitySystemOwnerActor()) : this;
		IProject_JAbilitySystemOwnerInterface *OwnerInterface = nullptr;
		if (AActor *OwnerActor = GetAbilitySystemOwnerActor())
		{
			OwnerInterface = Cast<IProject_JAbilitySystemOwnerInterface>(OwnerActor);
		}

		const bool bAlreadyGranted =
			OwnerInterface ? OwnerInterface->HasGrantedDefaultAbilities() : bDefaultAbilitiesGranted;
		const bool bHasGrantContent = !DefaultAbilities.IsEmpty();
		if (!bAlreadyGranted && bHasGrantContent)
		{
			for (const TSubclassOf<UGameplayAbility> &AbilityClass : DefaultAbilities)
			{
				if (AbilityClass)
				{
					const FName GrantSource(*FString::Printf(TEXT("Default.%s"), *AbilityClass->GetName()));
					if (UProject_JAbilitySystemComponent *ProjectJASC = Cast<UProject_JAbilitySystemComponent>(ASC))
					{
						uint64 GrantGeneration = 0;
						if (!ProjectJASC->ReserveAbilityGrantSource(GrantSource, GrantGeneration))
						{
							continue;
						}
						const FGameplayAbilitySpecHandle Handle =
							ASC->GiveAbility(FGameplayAbilitySpec(AbilityClass, 1, INDEX_NONE, AbilitySourceObject));
						if (!ProjectJASC->RegisterGrantedAbility(GrantSource, GrantGeneration, Handle))
						{
							ASC->CancelAbilityHandle(Handle);
							ASC->ClearAbility(Handle);
						}
					}
					else
					{
						ASC->GiveAbility(FGameplayAbilitySpec(AbilityClass, 1, INDEX_NONE, AbilitySourceObject));
					}
				}
			}

			if (OwnerInterface)
			{
				OwnerInterface->SetHasGrantedDefaultAbilities(true);
			}
			else
			{
				bDefaultAbilitiesGranted = true;
			}
		}
	}
}

const UProject_JDefaultAttributeSetData *AProject_JBaseCharacter::GetEffectiveDefaultAttributeData() const
{
	const auto *Advancement = GetAdvancementDefinition();
	if (Advancement && Advancement->OverrideAttributeData)
		return Advancement->OverrideAttributeData;
	const auto *Class = GetCharacterClassDefinition();
	if (Class && Class->DefaultAttributeData)
		return Class->DefaultAttributeData;
	return DefaultAttributeData;
}

UProject_JEquipmentManagerComponent *AProject_JBaseCharacter::ResolveEquipmentManagerForRuntime() const
{
	if (APlayerState *OwningPlayerState = Cast<APlayerState>(GetAbilitySystemOwnerActor()))
	{
		if (UProject_JEquipmentManagerComponent *PlayerStateEquipmentManager =
				OwningPlayerState->FindComponentByClass<UProject_JEquipmentManagerComponent>())
		{
			return PlayerStateEquipmentManager;
		}
	}

	return EquipmentManager;
}

void AProject_JBaseCharacter::BindEquipmentRuntimeToResolvedEquipmentManager()
{
	if (!EquipmentRuntime)
	{
		return;
	}

	EquipmentRuntime->BindToEquipmentManager(ResolveEquipmentManagerForRuntime());
}

AActor *AProject_JBaseCharacter::GetAbilitySystemOwnerActor() const
{
	return const_cast<AProject_JBaseCharacter *>(this);
}

void AProject_JBaseCharacter::SetCharacterLevel(int32 NewLevel)
{
	TrySetCharacterLevel(NewLevel);
}

bool AProject_JBaseCharacter::CanApplyCharacterLevelExactly(int32 NewLevel) const
{
	if (!HasAuthority() || IsActorBeingDestroyed())
	{
		return false;
	}
	if (const auto *Progression = GetProgressionComponent(); Progression && Progression->GetState().Revision > 0)
	{
		int32 ResolvedLevel;
		return Progression->CanSetLevel(NewLevel, ResolvedLevel) && ResolvedLevel == NewLevel;
	}
	const auto *Class = GetCharacterClassDefinition();
	return NewLevel >= FMath::Max(1, Class ? Class->StartingLevel : 1);
}

bool AProject_JBaseCharacter::TrySetCharacterLevel(int32 NewLevel)
{
	if (!HasAuthority() || IsActorBeingDestroyed())
		return false;
	const TStrongObjectPtr<AProject_JBaseCharacter> PinnedThis(this);
	const TStrongObjectPtr<AActor> StateOwner(GetAbilitySystemOwnerActor());
	const TStrongObjectPtr<UProject_JProgressionComponent> PinnedProgression(GetProgressionComponent());
	const TStrongObjectPtr<UAbilitySystemComponent> PinnedASC(GetAbilitySystemComponent());
	const auto IsCurrent = [&]() {
		return !IsActorBeingDestroyed() && HasAuthority() && IsValid(StateOwner.Get()) &&
			   !StateOwner->IsActorBeingDestroyed() && GetAbilitySystemOwnerActor() == StateOwner.Get() &&
			   GetProgressionComponent() == PinnedProgression.Get() &&
			   (!PinnedProgression.Get() || !PinnedProgression->IsBeingDestroyed()) &&
			   GetAbilitySystemComponent() == PinnedASC.Get();
	};
	const int32 PreviousLevel = GetCharacterLevel_Implementation();
	int32 GuardedLevel = FMath::Max(1, NewLevel);
	if (auto *Progression = PinnedProgression.Get(); Progression && Progression->GetState().Revision > 0)
	{
		if (!Progression->SetLevel(NewLevel) || !IsCurrent())
			return false;
		GuardedLevel = Progression->GetState().Level;
	}
	if (!IsCurrent())
	{
		return false;
	}
	CharacterLevel = GuardedLevel;
	if (PreviousLevel != GuardedLevel)
		InitializeDefaultAttributes(true);
	return IsCurrent();
}

void AProject_JBaseCharacter::BindIrisCombatPrioritizer()
{
	check(IsInGameThread());
	if (!HasAuthority() || IsActorBeingDestroyed())
	{
		return;
	}

	UAbilitySystemComponent *ASC = GetAbilitySystemComponent();
	if (BoundIrisPrioritizerASC.Get() != ASC)
	{
		UnbindIrisCombatPrioritizer();
		BoundIrisPrioritizerASC = ASC;
		if (ASC)
		{
			const FProject_JGameplayTags &GameplayTags = FProject_JGameplayTags::Get();
			const FGameplayTag WatchedTags[] = {
				GameplayTags.State_Dead,
				GameplayTags.State_Attacking,
				GameplayTags.State_Dodging,
				GameplayTags.State_HitReacting,
				GameplayTags.State_CombatMode
			};
			for (const FGameplayTag &Tag : WatchedTags)
			{
				if (!Tag.IsValid())
				{
					continue;
				}
				const FDelegateHandle Handle = ASC->RegisterGameplayTagEvent(Tag, EGameplayTagEventType::NewOrRemoved)
					.AddWeakLambda(this, [this](const FGameplayTag, int32)
					{
						SyncIrisCombatPrioritizer();
					});
				IrisPrioritizerTagHandles.Emplace(Tag, Handle);
			}
		}
	}

	SyncIrisCombatPrioritizer();
}

void AProject_JBaseCharacter::UnbindIrisCombatPrioritizer()
{
	if (UAbilitySystemComponent *ASC = BoundIrisPrioritizerASC.Get())
	{
		for (const TPair<FGameplayTag, FDelegateHandle> &Entry : IrisPrioritizerTagHandles)
		{
			ASC->RegisterGameplayTagEvent(Entry.Key, EGameplayTagEventType::NewOrRemoved).Remove(Entry.Value);
		}
	}
	IrisPrioritizerTagHandles.Reset();
	BoundIrisPrioritizerASC.Reset();
	AppliedIrisPrioritizerName = NAME_None;
}

void AProject_JBaseCharacter::SyncIrisCombatPrioritizer(bool bForceMoverTier)
{
	if (!UProject_JNetObjectPrioritizer_Combat::SyncActorIrisPrioritizer(this, AppliedIrisPrioritizerName, bForceMoverTier))
		AppliedIrisPrioritizerName = NAME_None;
}

#if UE_WITH_IRIS
void AProject_JBaseCharacter::OnReplicationStartedForIris(const FOnReplicationStartedParams& Params)
{
	Super::OnReplicationStartedForIris(Params);
	AppliedIrisPrioritizerName = NAME_None;
	SyncIrisCombatPrioritizer();
	UProject_JCrowdDensityNetObjectFilter::AssignActorToCrowdFilter(this);
}

void AProject_JBaseCharacter::OnStopReplicationForIris(const FOnStopReplicationParams& Params)
{
	AppliedIrisPrioritizerName = NAME_None;
	Super::OnStopReplicationForIris(Params);
}
#endif
