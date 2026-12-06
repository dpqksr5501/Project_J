// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Movement/Project_JMoverPawn.h"
#include "AbilitySystemInterface.h"
#include "AbilitySystem/Project_JAbilitySet.h"
#include "Project_JCombatInterface.h"
#include "Project_JBaseCharacter.generated.h"

class UProject_JProgressionComponent;
class UProject_JAbilitySystemComponent;
class UProject_JAttributeSet;
class UProject_JDefaultAttributeSetData;
class UProject_JEquipmentRuntimeComponent;
class UProject_JCharacterClassDefinition;
class UProject_JCharacterAdvancementDefinition;
struct FProject_JProgressionState;
class UProject_JCombatStyleDefinition;
class UProject_JFoleyComponent;
class UProject_JCCResistanceComponent;

UENUM(BlueprintType)
enum class EProject_JRuntimeStateOwnership : uint8
{
	CharacterLocal,
	PlayerStatePreferred
};

UCLASS(Abstract)
class PROJECT_JCHARACTER_API AProject_JBaseCharacter : public AProject_JMoverPawn,
													   public IAbilitySystemInterface,
													   public IProject_JCombatInterface
{
	GENERATED_BODY()
	// Progression publishes first-class attribute initialization only after durable confirmation.
	friend class UProject_JProgressionComponent;

  public:
	// Sets default values for this character's properties
	AProject_JBaseCharacter(const FObjectInitializer &ObjectInitializer = FObjectInitializer::Get());

	// Implement IAbilitySystemInterface
	virtual UAbilitySystemComponent *GetAbilitySystemComponent() const override;

	// IProject_JCombatInterface implementations (can be overridden in BP if NativeEvent is used, or implemented in CPP
	// here)
	virtual int32 GetCharacterLevel_Implementation() const override;
	virtual FVector GetCombatSocketLocation_Implementation(const FName &SocketName) override;
	virtual bool IsDead_Implementation() const override;

	virtual UProject_JAttributeSet *GetAttributeSet() const;

	UFUNCTION(BlueprintPure, Category = "Foley")
	UProject_JFoleyComponent *GetFoleyComponent() const
	{
		return FoleyComponent;
	}

	UFUNCTION(BlueprintPure, Category = "Combat|CC")
	UProject_JCCResistanceComponent *GetCCResistanceComponent() const
	{
		return CCResistanceComponent;
	}

	UFUNCTION(BlueprintPure, Category = "Character Class")
	FName GetCharacterClassId() const;

	UFUNCTION(BlueprintPure, Category = "Character Class")
	FName GetAdvancementId() const;

	UFUNCTION(BlueprintPure, Category = "Character Class")
	const UProject_JCharacterClassDefinition *GetCharacterClassDefinition() const;

	UFUNCTION(BlueprintPure, Category = "Character Class")
	const UProject_JCharacterAdvancementDefinition *GetAdvancementDefinition() const;
	/** Ordered active advancements from earliest to latest (supports stacked additive 1st/2nd/3rd advancements). */
	void GetActiveAdvancementDefinitions(TArray<const UProject_JCharacterAdvancementDefinition *>& OutAdvancements) const;
	const UProject_JCombatStyleDefinition *GetClassCombatStyleDefinition() const;
	UProject_JProgressionComponent *GetProgressionComponent() const;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Character Class")
	bool InitializeCharacterClassDefinition(UProject_JCharacterClassDefinition *NewClassDefinition);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Character Class")
	bool CanApplyAdvancementDefinition(const UProject_JCharacterAdvancementDefinition *NewAdvancementDefinition) const;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Character Class")
	bool ApplyAdvancementDefinition(UProject_JCharacterAdvancementDefinition *NewAdvancementDefinition);

	UFUNCTION(BlueprintPure, Category = "Runtime State")
	EProject_JRuntimeStateOwnership GetRuntimeStateOwnership() const
	{
		return RuntimeStateOwnership;
	}

  protected:
	friend class FProjectJRepossessAttributeDefaultsTest;
	friend class FProjectJPartyRosterExecutionCommand;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Foley")
	TObjectPtr<UProject_JFoleyComponent> FoleyComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Combat|CC")
	TObjectPtr<UProject_JCCResistanceComponent> CCResistanceComponent;

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TeleportSucceeded(bool bIsATest) override;
	/** Successful physical discontinuities retire geometry, not the active ability/window. */
	virtual void ResetCombatSpatialHistory();
	UFUNCTION()
	void OnMoverTeleportSucceeded(const FVector& FromLocation, const FQuat& FromRotation,
		const FVector& ToLocation, const FQuat& ToRotation);
	virtual void PossessedBy(AController *NewController) override;
	virtual void UnPossessed() override;
	virtual void OnRep_PlayerState() override;
	virtual void OnRep_Controller() override;
	virtual void OnRep_Owner() override;

  public:
	UFUNCTION(BlueprintPure, Category = "Significance")
	float GetSignificance() const
	{
		return CurrentSignificance;
	}

	/** Last Iris combat prioritizer tier applied on an authoritative Iris server (NAME_None if unsynced). */
	FName GetAppliedIrisPrioritizerName() const { return AppliedIrisPrioritizerName; }

  protected:
	UPROPERTY(Transient)
	float CurrentSignificance = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Significance")
	float SignificanceNearDistance = 2500.0f;

	UPROPERTY(EditAnywhere, Category = "Significance")
	float SignificanceMidDistance = 6000.0f;

	UPROPERTY(EditAnywhere, Category = "Significance")
	float SignificanceFarDistance = 12000.0f;

	// The Ability System Component for this character
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Abilities", meta = (AllowPrivateAccess = "true"))
	UProject_JAbilitySystemComponent *AbilitySystemComponent;

	// The Attribute Set for this character
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Abilities", meta = (AllowPrivateAccess = "true"))
	UProject_JAttributeSet *AttributeSet;

	// Character-local equipment manager. Created by NPC subclasses; players resolve the PlayerState manager.
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Equipment", meta = (AllowPrivateAccess = "true"))
	class UProject_JEquipmentManagerComponent *EquipmentManager;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Equipment", meta = (AllowPrivateAccess = "true"))
	UProject_JEquipmentRuntimeComponent *EquipmentRuntime;

	// Character Level
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Character Class Defaults")
	int32 CharacterLevel;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character Class Defaults")
	TObjectPtr<UProject_JDefaultAttributeSetData> DefaultAttributeData = nullptr;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character Class Defaults")
	TObjectPtr<UProject_JCharacterClassDefinition> CharacterClassDefinition = nullptr;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character Class Defaults")
	TObjectPtr<UProject_JCharacterAdvancementDefinition> AdvancementDefinition = nullptr;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Abilities")
	TArray<TSubclassOf<class UGameplayAbility>> DefaultAbilities;

	UPROPERTY(Transient)
	bool bDefaultAbilitiesGranted = false;

	TWeakObjectPtr<UProject_JProgressionComponent> BoundProgression;
	const FProject_JProgressionState* GetInitializedProgressionState() const;
	virtual void OnProgressionChanged();

	/**
	 * NPCs own runtime state directly on the character. Player characters resolve
	 * persistent runtime state from PlayerState and do not create local duplicates.
	 */
	UPROPERTY(VisibleDefaultsOnly, BlueprintReadOnly, Category = "Runtime State")
	EProject_JRuntimeStateOwnership RuntimeStateOwnership = EProject_JRuntimeStateOwnership::CharacterLocal;

	// Helper function to initialize attributes (e.g. from a gameplay effect or table)
	virtual void SetCharacterLevel(int32 NewLevel);
	/** Checked mutation for adapters that must acknowledge a current owner. Legacy void API remains. */
	virtual bool TrySetCharacterLevel(int32 NewLevel);
	bool CanApplyCharacterLevelExactly(int32 NewLevel) const;
	virtual void InitializeDefaultAttributes(bool bForceReset = false) const;
	void InitializeAbilitySystem();
	const UProject_JDefaultAttributeSetData *GetEffectiveDefaultAttributeData() const;
	UProject_JEquipmentManagerComponent *ResolveEquipmentManagerForRuntime() const;
	void BindEquipmentRuntimeToResolvedEquipmentManager();
	virtual AActor *GetAbilitySystemOwnerActor() const;
	void SyncIrisCombatPrioritizer(bool bForceMoverTier = false);
#if UE_WITH_IRIS
	virtual void OnReplicationStartedForIris(const FOnReplicationStartedParams& Params) override;
	virtual void OnStopReplicationForIris(const FOnStopReplicationParams& Params) override;
#endif

private:
	friend class UProject_JNetObjectPrioritizer_Combat;
	friend class UProject_JMultiPartHitComponent;
	void BindIrisCombatPrioritizer();
	void UnbindIrisCombatPrioritizer();
	TWeakObjectPtr<UAbilitySystemComponent> BoundIrisPrioritizerASC;
	TArray<TPair<FGameplayTag, FDelegateHandle>, TInlineAllocator<5>> IrisPrioritizerTagHandles;
	FName AppliedIrisPrioritizerName = NAME_None;
};
