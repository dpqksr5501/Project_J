// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "AbilitySystem/Project_JAbilitySet.h"
#include "ActiveGameplayEffectHandle.h"
#include "Equipment/Project_JEquipmentTypes.h"
#include "Components/Project_JEquipmentManagerComponent.h"
#include "Project_JEquipmentRuntimeComponent.generated.h"

class UProject_JEquipmentItemDefinition;
class APawn;
class UProject_JEquipmentManagerComponent;
class UProject_JModularMeshComponent;
class UProject_JCombatStyleDefinition;
class UProject_JWeaponPresentationProfile;
class UAbilitySystemComponent;
class UProject_JVisualAssetSubsystem;

USTRUCT(BlueprintType)
struct FProject_JEquipmentRuntimeItem
{
	GENERATED_BODY()

	UPROPERTY()
	UProject_JEquipmentItemDefinition* ItemDef = nullptr;

	UPROPERTY()
	UProject_JModularMeshComponent* SpawnedMesh = nullptr;

	/** Granted Ability handles for this item */
	UPROPERTY(Transient)
	FProject_JAbilitySet_GrantedHandles GrantedHandles;

	UPROPERTY(Transient)
	TArray<FActiveGameplayEffectHandle> GrantedEffectHandles;

	/** Grants belong to this ASC even after the avatar loses its PlayerState. */
	UPROPERTY(Transient)
	TWeakObjectPtr<UAbilitySystemComponent> GrantedAbilitySystem;

	// Owned by this equipped slot. Only accessed/cancelled on the Game Thread.
	uint64 VisualLoadToken = 0;
	uint64 VisualRevision = 0;
	uint32 VisualAttempts = 0;
	double NextVisualRetry = 0;
};

/**
 * Handles the visual and runtime representation (Mesh, ASC Grants, Stats) 
 * of equipment on the character. Authority/owner bind the persistent manager;
 * observers consume only this relevant Pawn's complete public FastArray.
 */
UCLASS(ClassGroup=(Equipment), meta=(BlueprintSpawnableComponent))
class PROJECT_JCHARACTER_API UProject_JEquipmentRuntimeComponent : public UActorComponent
{
	GENERATED_BODY()

public:	
	UProject_JEquipmentRuntimeComponent();
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	/** Public item definitions/slots only. Never contains private item instances. */
	const FProject_JPublicEquipmentArray& GetPublicEquipment() const { return PublicEquipment; }
	UFUNCTION(BlueprintPure, Category="Equipment")
	UProject_JEquipmentItemDefinition* GetPresentedItemInSlot(EProject_JEquipmentSlot Slot) const;
	/** FastArray completion; no per-frame polling or visual restart for unchanged slots. */
	void OnPublicEquipmentReceived();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

public:
	/** Binds to a specific equipment manager (usually on PlayerState) */
	UFUNCTION(BlueprintCallable, Category = "Equipment")
	void BindToEquipmentManager(UProject_JEquipmentManagerComponent* InEquipmentManager);
	/** Retry rejected/failed cosmetics only; never repeats gameplay grants or stat changes. */
	UFUNCTION(BlueprintCallable, Category = "Equipment")
	void RetryEquipmentVisuals();

	/** Local GT identity of this equipped weapon. Zero means no usable weapon. */
	uint64 GetWeaponRevision() const;
	DECLARE_EVENT(UProject_JEquipmentRuntimeComponent, FWeaponRevoked);
	FWeaponRevoked& OnWeaponRevoked() { return WeaponRevoked; }

protected:
	UFUNCTION()
	void OnEquipmentEquipped(EProject_JEquipmentSlot Slot, UProject_JEquipmentItemDefinition* ItemDef);

	UFUNCTION()
	void OnEquipmentUnequipped(EProject_JEquipmentSlot Slot, UProject_JEquipmentItemDefinition* ItemDef);

private:
	friend class UProject_JAvatarAppearanceComponent;
	friend class FProjectJAppearanceContract;
	friend class FProjectJEquipmentPrivacyTest;
	friend class FProjectJEquipmentLoadLifecycleTest;
	friend class FProjectJEquipmentRetryTest;
	friend class FProjectJEquipmentGrantOwnershipTest;
	static constexpr uint32 MaxVisualAttempts = 4;
	bool UsesReplicatedPresentation() const;
	void ReconcilePublicEquipment();
	void PublishPublicSlot(EProject_JEquipmentSlot Slot, UProject_JEquipmentItemDefinition* ItemDef);
	UPROPERTY(Replicated) FProject_JPublicEquipmentArray PublicEquipment;
	uint64 PublicEquipmentRevision = 0;
	bool bUsingReplicatedPresentation = false;
	bool CanCreateEquipmentVisuals() const;
	void ScheduleVisualRetry();
	FTimerHandle VisualRetryTimer;

	void ApplyEquipmentGameplay(APawn& OwnerCharacter, const UProject_JEquipmentItemDefinition& ItemDef, FProject_JEquipmentRuntimeItem& RuntimeItem) const;
	void RemoveEquipmentGameplay(FProject_JEquipmentRuntimeItem& RuntimeItem) const;
	void StartLocalSpawnEquipment(EProject_JEquipmentSlot Slot, UProject_JEquipmentItemDefinition* ItemDef);
	void OnEquipmentMeshLoaded(EProject_JEquipmentSlot Slot, UProject_JEquipmentItemDefinition* ItemDef);
	void CancelEquipmentMeshLoad(FProject_JEquipmentRuntimeItem& RuntimeItem) const;
	void DestroyEquipmentVisual(FProject_JEquipmentRuntimeItem& RuntimeItem) const;
	UProject_JCombatStyleDefinition* ResolveCurrentCombatStyle() const;
	UProject_JWeaponPresentationProfile* ResolveCurrentWeaponPresentationProfile() const;
	void ApplyEquipmentEffects(UAbilitySystemComponent& ASC, const UProject_JEquipmentItemDefinition& ItemDef, FProject_JEquipmentRuntimeItem& RuntimeItem) const;
	void RemoveEquipmentEffects(UAbilitySystemComponent& ASC, FProject_JEquipmentRuntimeItem& RuntimeItem) const;
	void ApplyEquipmentStatModifiers(UAbilitySystemComponent& ASC, const UProject_JEquipmentItemDefinition& ItemDef, FProject_JEquipmentRuntimeItem& RuntimeItem) const;
	void RefreshCurrentWeaponConfiguration();

private:
	UPROPERTY(Transient)
	UProject_JEquipmentManagerComponent* BoundEquipmentManager;
	FDelegateHandle ManagerRetiredHandle;
	void OnEquipmentManagerRetired(UProject_JEquipmentManagerComponent* ExpectedManager);

	UPROPERTY(Transient)
	TMap<EProject_JEquipmentSlot, FProject_JEquipmentRuntimeItem> RuntimeItems;

	bool bIsEndingPlay = false;
	FWeaponRevoked WeaponRevoked;
	uint64 NextVisualRevision = 0;
	uint64 BindingRevision = 0;
	TWeakObjectPtr<UProject_JVisualAssetSubsystem> VisualAssets;
};
