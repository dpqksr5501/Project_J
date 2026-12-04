#pragma once

#include "GameplayCueNotify_Actor.h"
#include "TimerManager.h"
#include "Project_JSpellbladeBuffCue.generated.h"

class UNiagaraComponent;
class UNiagaraSystem;
class UAbilitySystemComponent;

/** One follower for the shared cue granted by the active Spellblade buffs. */
UCLASS(Blueprintable)
class PROJECT_JCHARACTER_API AProject_JSpellbladeBuffCue : public AGameplayCueNotify_Actor
{
	GENERATED_BODY()

public:
	AProject_JSpellbladeBuffCue();
	virtual bool WhileActive_Implementation(AActor* MyTarget, const FGameplayCueParameters& Parameters) override;
	virtual bool OnRemove_Implementation(AActor* MyTarget, const FGameplayCueParameters& Parameters) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

protected:
	UPROPERTY(EditDefaultsOnly, Category="Buff") TObjectPtr<UNiagaraSystem> BuffEffect;

private:
	UFUNCTION() void OnEffectFinished(UNiagaraComponent* Finished);
	void OnDeathChanged(FGameplayTag Tag, int32 Count);
	void StopEffect();

	UPROPERTY(Transient) TObjectPtr<UNiagaraComponent> ActiveEffect;
	TWeakObjectPtr<UAbilitySystemComponent> BoundASC;
	FDelegateHandle DeathHandle;
	FTimerHandle RestartTimer;
};
