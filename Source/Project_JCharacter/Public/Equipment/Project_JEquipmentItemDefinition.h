#pragma once

#include "CoreMinimal.h"
#include "Equipment/Project_JEquipmentTypes.h"
#include "Inventory/Project_JItemDefinition.h"
#include "Project_JStatTypes.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif
#include "Project_JEquipmentItemDefinition.generated.h"

class USkeletalMesh;
class UGameplayAbility;
class UGameplayEffect;
class UProject_JCombatStyleDefinition;
class UProject_JWeaponPresentationProfile;

UENUM(BlueprintType)
enum class EProject_JEquipmentPoseMode : uint8
{
	LeaderPose,
	/** Copy matching bones, then run the mesh's authored post-process ABP for extra bones. */
	CopyPose
};

UENUM(BlueprintType)
enum class EProject_JEquipmentStatApplicationPolicy : uint8
{
	/** Preferred production path: authored infinite GameplayEffects with explicit source handles. */
	GameplayEffectsThenStatModifiers,
	GameplayEffectsOnly,
	/** Compatibility path for existing data. Migrate new equipment to GameplayEffects. */
	StatModifiersOnly
};

/**
 * Data-driven definition for an equipment piece (Armor, Weapon, Accessory).
 * Allows designers to create equipment items in the editor without writing C++.
 */
UCLASS(BlueprintType, Const)
class PROJECT_JCHARACTER_API UProject_JEquipmentItemDefinition : public UProject_JItemDefinition
{
	GENERATED_BODY()

public:
	// Logical slot used to enforce one equipped item per gameplay slot.
	UPROPERTY(EditDefaultsOnly, Category = "Equipment")
	EProject_JEquipmentSlot EquipmentSlot = EProject_JEquipmentSlot::Weapon;

	// The skeletal mesh representing the equipment.
	UPROPERTY(EditDefaultsOnly, Category = "Equipment|Visual")
	TSoftObjectPtr<USkeletalMesh> EquipmentMesh;

	/** Optional avatar-local section set for fitted clothing baked into the body.
	 * Shared by compatible items. It does not add a second mesh or replication field. */
	UPROPERTY(EditDefaultsOnly, Category="Equipment|Visual")
	FName IntegratedAppearance;

	/** Logical skin or hair regions covered after successful visual registration.
	 * The avatar maps names to parts/material slots. Never affects gameplay bones. */
	UPROPERTY(EditDefaultsOnly, Category="Equipment|Visual")
	TArray<FName> CoveredAppearanceRegions;

	// Socket name to attach to. If empty, it assumes standard body armor attaching (Leader Pose).
	UPROPERTY(EditDefaultsOnly, Category = "Equipment|Visual")
	FName AttachSocketName;

	/** Applies to body-following parts without an attachment socket. */
	UPROPERTY(EditDefaultsOnly, Category="Equipment|Visual")
	EProject_JEquipmentPoseMode PoseMode = EProject_JEquipmentPoseMode::LeaderPose;

	UPROPERTY(EditDefaultsOnly, Category = "Equipment|Visual|Optimization", meta = (ClampMin = "0.0", UIMin = "0.0"))
	float MaxDrawDistance = 0.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Equipment|Visual|Optimization")
	bool bCastDynamicShadow = true;

	// AbilitySet containing skills and passives granted when this equipment is equipped.
	UPROPERTY(EditDefaultsOnly, Category = "Equipment|Abilities")
	TObjectPtr<class UProject_JAbilitySet> AbilitySet;

	// GameplayEffects applied while this item is equipped.
	UPROPERTY(EditDefaultsOnly, Category = "Equipment|Effects")
	TArray<TSubclassOf<UGameplayEffect>> EquipmentEffects;

	UPROPERTY(EditDefaultsOnly, Category = "Equipment|Effects")
	EProject_JEquipmentStatApplicationPolicy StatApplicationPolicy = EProject_JEquipmentStatApplicationPolicy::GameplayEffectsThenStatModifiers;

	// Fixed attribute bonuses applied while this item is equipped.
	UPROPERTY(EditDefaultsOnly, Category = "Equipment|Stats")
	TArray<FProject_JEquipmentStatModifier> StatModifiers;

	/** Gameplay and animation style selected by this weapon. */
	UPROPERTY(EditDefaultsOnly, Category = "Equipment|Combat")
	TObjectPtr<UProject_JCombatStyleDefinition> CombatStyleDefinition = nullptr;

	/** Visual actor and drawn socket. Weapon skins can vary without duplicating combat data. */
	UPROPERTY(EditDefaultsOnly, Category = "Equipment|Visual")
	TObjectPtr<UProject_JWeaponPresentationProfile> WeaponPresentationProfile = nullptr;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
