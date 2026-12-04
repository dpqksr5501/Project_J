#include "Combat/Project_JSpellbladeBuffCue.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"

namespace
{
	FGameplayTag DeathTag()
	{
		return FGameplayTag::RequestGameplayTag(TEXT("State.Dead"));
	}
}

AProject_JSpellbladeBuffCue::AProject_JSpellbladeBuffCue()
{
	PrimaryActorTick.bCanEverTick = false;
	bAutoDestroyOnRemove = true;
}

bool AProject_JSpellbladeBuffCue::WhileActive_Implementation(AActor* MyTarget, const FGameplayCueParameters& Parameters)
{
	if (ActiveEffect) { return true; }
	if (!IsValid(MyTarget) || !MyTarget->GetRootComponent() || !BuffEffect || GetNetMode() == NM_DedicatedServer) { return false; }
	auto* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(MyTarget);
	if (ASC && ASC->HasMatchingGameplayTag(DeathTag())) { return false; }
	ActiveEffect = UNiagaraFunctionLibrary::SpawnSystemAttached(BuffEffect, MyTarget->GetRootComponent(),
		NAME_None, FVector(0, 0, -70), FRotator::ZeroRotator, FVector(1.10),
		EAttachLocation::KeepRelativeOffset, false, ENCPoolMethod::None, false, false);
	if (!ActiveEffect) { return false; }
	if (ASC)
	{
		BoundASC = ASC;
		DeathHandle = ASC->RegisterGameplayTagEvent(DeathTag(), EGameplayTagEventType::NewOrRemoved)
			.AddUObject(this, &ThisClass::OnDeathChanged);
	}
	ActiveEffect->OnSystemFinished.AddDynamic(this, &ThisClass::OnEffectFinished);
	ActiveEffect->Activate(true);
	return true;
}

bool AProject_JSpellbladeBuffCue::OnRemove_Implementation(AActor* MyTarget, const FGameplayCueParameters& Parameters)
{
	StopEffect();
	return true;
}

void AProject_JSpellbladeBuffCue::OnDeathChanged(FGameplayTag Tag, int32 Count)
{
	if (Count > 0) { StopEffect(); }
}

void AProject_JSpellbladeBuffCue::OnEffectFinished(UNiagaraComponent* Finished)
{
	if (Finished != ActiveEffect || !GetWorld()) { return; }
	RestartTimer = GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		if (IsValid(ActiveEffect)) { ActiveEffect->Activate(true); }
	}));
}

void AProject_JSpellbladeBuffCue::StopEffect()
{
	if (GetWorld()) { GetWorldTimerManager().ClearTimer(RestartTimer); }
	if (auto* ASC = BoundASC.Get())
	{
		ASC->RegisterGameplayTagEvent(DeathTag(), EGameplayTagEventType::NewOrRemoved).Remove(DeathHandle);
	}
	DeathHandle.Reset();
	BoundASC.Reset();
	auto* Effect = ActiveEffect.Get();
	ActiveEffect = nullptr;
	if (IsValid(Effect))
	{
		Effect->OnSystemFinished.RemoveDynamic(this, &ThisClass::OnEffectFinished);
		Effect->DestroyComponent();
	}
}

void AProject_JSpellbladeBuffCue::EndPlay(const EEndPlayReason::Type Reason)
{
	StopEffect();
	Super::EndPlay(Reason);
}
