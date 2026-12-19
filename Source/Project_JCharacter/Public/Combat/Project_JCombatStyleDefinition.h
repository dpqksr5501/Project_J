#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "AbilitySystem/Project_JAbilitySet.h"
#include "Combat/Project_JCombatConfiguration.h"
#include "GameplayTagContainer.h"
#include "Project_JCombatStyleDefinition.generated.h"

class UProject_JAbilitySet;
class UProject_JAttackSet;
class UProject_JAttackDefinition;
class UProject_JCombatCommandSet;
class UProject_JComboDefinition;
class UProject_JWeaponAnimProfile;
class UProject_JCombatPresentationSet;
class UProject_JDodgePresentationProfile;

/**
 * Stable aggregation root for one job/weapon combat style. Gameplay systems
 * depend on this asset rather than on animation profiles or concrete job classes.
 */
UCLASS(BlueprintType, Const)
class PROJECT_JCHARACTER_API UProject_JCombatStyleDefinition : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** Freeze the running combo/commands by default; equipment revocation always cancels. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Combat|Execution")
	EProject_JCombatExecutionChangePolicy ExecutionChangePolicy = EProject_JCombatExecutionChangePolicy::CompleteCurrentExecution;
	/** Sample aim at each accepted attack node and keep camera steering out of that swing. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Combat|Execution")
	bool bLockFacingDuringSwing = false;
	/** Legacy melee defaults remain enabled. GAS-only styles can opt out of each requirement. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Capabilities")
	bool bUsesCombo = true;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Capabilities")
	bool bRequiresWeaponAnimation = true;

	/** Optional local authoring. No separate AbilitySet asset is needed for these entries. */
	UPROPERTY(EditDefaultsOnly, Category="Abilities")
	TArray<FProject_JAbilitySet_GameplayAbility> InlineAbilities;
	UPROPERTY(EditDefaultsOnly, Category="Abilities")
	TArray<FProject_JAbilitySet_GameplayEffect> InlineEffects;

	/** Derive the catalog from ComboDefinition + AdditionalAttacks instead of maintaining an AttackSet. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Combat")
	bool bDeriveAttackCatalog = false;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Combat", meta=(EditCondition="bDeriveAttackCatalog"))
	TArray<TObjectPtr<UProject_JAttackDefinition>> AdditionalAttacks;

	const TArray<TObjectPtr<UProject_JAbilitySet>>& GetRuntimeAbilitySets() const;
	const UProject_JAttackSet* GetRuntimeAttackSet() const;
	/** Pure validation of authored references, usable in shipping code as well as the editor. */
	bool ValidateDefinition(TArray<FText>& Errors) const;
	void InvalidateRuntimeData();
	bool IsRuntimeReady() const;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity")
	FGameplayTag CombatStyleTag;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity", meta = (ClampMin = "1"))
	int32 SchemaVersion = 1;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Animation")
	TObjectPtr<UProject_JWeaponAnimProfile> WeaponAnimationProfile = nullptr;

	/** With an override enabled, an empty list intentionally releases carry for no slots. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Animation|Hand Contact")
	bool bOverridePassiveLeftGripReleaseSlots = false;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Animation|Hand Contact",
		meta = (EditCondition = "bOverridePassiveLeftGripReleaseSlots"))
	TArray<FName> PassiveLeftGripReleaseSlots = { FName(TEXT("DefaultSlot")), FName(TEXT("UpperBody")), FName(TEXT("CastUpperBody")) };

	/**
	 * Maps stable AttackTag identities to cosmetic cue metadata. Authority reads
	 * cue existence and loop lifetime for notify/recovery replication; rendering
	 * clients load and spawn the soft Niagara payloads.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Presentation")
	TObjectPtr<UProject_JCombatPresentationSet> CombatPresentationSet = nullptr;

	/** Optional cosmetics for gameplay dodges using this combat style. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Presentation")
	TObjectPtr<UProject_JDodgePresentationProfile> DodgePresentation = nullptr;

	/** Optional local pose trail, independent of the replicated ground wake. Zero alpha disables it. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Presentation")
	FLinearColor DodgeEchoColor = FLinearColor::Transparent;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Combat")
	TObjectPtr<UProject_JComboDefinition> ComboDefinition = nullptr;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Combat")
	TObjectPtr<UProject_JCombatCommandSet> CommandSet = nullptr;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Combat")
	TObjectPtr<UProject_JAttackSet> AttackSet = nullptr;

	/** Abilities granted while this style is equipped. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Abilities")
	TArray<TObjectPtr<UProject_JAbilitySet>> AbilitySets;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif
private:
	void BuildRuntimeData();
	UPROPERTY(Transient, DuplicateTransient) TArray<TObjectPtr<UProject_JAbilitySet>> RuntimeAbilitySets;
	UPROPERTY(Transient, DuplicateTransient) TObjectPtr<UProject_JAttackSet> RuntimeAttackSet;
	UPROPERTY(Transient, DuplicateTransient) bool bRuntimeDataBuilt = false;
	UPROPERTY(Transient, DuplicateTransient) bool bRuntimeDataValid = false;
};
