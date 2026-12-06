#pragma once

#include "CoreMinimal.h"
#include "GameplayCueNotify_Actor.h"
#include "TimerManager.h"
#include "Project_JGameplayCue_PersistentAura.generated.h"

class UAbilitySystemComponent;
class UAudioComponent;
class UNiagaraComponent;
class UNiagaraSystem;
class USoundBase;

/**
 * Reusable persistent buff/aura GameplayCue for any character class or advancement.
 * Supports configurable socket/capsule-bottom placement, Niagara pooling, remote-player
 * opacity scaling, budgeted start/loop audio, and deterministic cleanup on death/removal.
 */
UCLASS(Blueprintable)
class PROJECT_JCHARACTER_API AProject_JGameplayCue_PersistentAura : public AGameplayCueNotify_Actor
{
	GENERATED_BODY()

public:
	AProject_JGameplayCue_PersistentAura();
	virtual bool WhileActive_Implementation(AActor* MyTarget, const FGameplayCueParameters& Parameters) override;
	virtual bool OnRemove_Implementation(AActor* MyTarget, const FGameplayCueParameters& Parameters) override;
	virtual bool Recycle() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	/** Legacy hard-referenced Niagara effect (kept for GC_Spellblade_BuffTrail compatibility). Prefer SoftBuffEffect for new auras. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff")
	TObjectPtr<UNiagaraSystem> BuffEffect = nullptr;

	/** Client-only soft Niagara effect streamed via UProject_JVisualAssetSubsystem (never loaded on dedicated servers). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff")
	TSoftObjectPtr<UNiagaraSystem> SoftBuffEffect;

	/** Optional socket on the character's mesh (falls back to RootComponent if NAME_None or missing). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff|Transform")
	FName AttachSocketName = NAME_None;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff|Transform")
	FVector RelativeOffset = FVector::ZeroVector;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff|Transform")
	FRotator RelativeRotation = FRotator::ZeroRotator;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff|Transform")
	FVector EffectScale = FVector::OneVector;

	/** Automatically anchors Z to the target actor's collision bottom + RelativeOffset.Z (character-height independent). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff|Transform")
	bool bAnchorToCapsuleBottom = false;

	/** Uses Niagara ManualRelease pooling (respects ProjectJ.Combat.Presentation.Pool). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff|Optimization")
	bool bUseNiagaraPool = true;

	/** Applies ProjectJ.Combat.Presentation.OtherPlayerOpacityScale to User.OpacityScale on remote players. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff|Optimization")
	bool bApplyOtherPlayerOpacityScale = true;

	/** Opt-in restart for legacy finite Niagara systems; never restarts if culled, dead, or detached. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff|Lifetime")
	bool bRestartWhenFinished = false;

	/** Optional budgeted one-shot sound played when the aura activates. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff|Audio")
	TSoftObjectPtr<USoundBase> StartSound;

	/** Optional budgeted looping sound stopped automatically when the aura ends. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff|Audio")
	TSoftObjectPtr<USoundBase> LoopSound;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff|Audio", meta = (ClampMin = "0.0", ClampMax = "4.0"))
	float SoundVolumeMultiplier = 1.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Buff|Audio", meta = (ClampMin = "0.25", ClampMax = "4.0"))
	float SoundPitchMultiplier = 1.0f;

	/** Computes the attach offset for a given target actor (exposed for focused tests). */
	FVector ResolveAttachOffset(const AActor* Target) const;

private:
	UFUNCTION()
	void OnEffectFinished(UNiagaraComponent* Finished);
	void OnDeathChanged(FGameplayTag Tag, int32 Count);
	void StopEffect();
	bool IsCurrentActivation(const AActor* Target, uint32 Serial) const;
	bool SpawnAuraEffect(AActor* Target, UNiagaraSystem* System);
	bool SpawnAuraSound(AActor* Target, USoundBase* Sound, bool bLoop, uint32 Serial);
	USceneComponent* ResolveAttachComponent(AActor* Target, FName& OutSocket) const;

	UPROPERTY(Transient)
	TObjectPtr<UNiagaraComponent> ActiveEffect;
	TWeakObjectPtr<UAudioComponent> ActiveLoopAudio;
	TWeakObjectPtr<AActor> BoundTarget;
	TWeakObjectPtr<UAbilitySystemComponent> BoundASC;
	TArray<uint64, TInlineAllocator<3>> AssetLeases;
	uint32 ActivationSerial = 0;
	FDelegateHandle DeathHandle;
	FTimerHandle RestartTimer;
};
