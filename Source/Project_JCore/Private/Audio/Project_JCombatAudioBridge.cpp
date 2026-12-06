#include "Audio/Project_JCombatAudioBridge.h"

#include "Components/AudioComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Project_JSocialStateInterface.h"

namespace Project_J::Audio
{
namespace
{
	TMap<TWeakObjectPtr<UGameInstance>, IProject_JCombatAudioBudgetService*>& GetRegistry()
	{
		static TMap<TWeakObjectPtr<UGameInstance>, IProject_JCombatAudioBudgetService*> Registry;
		return Registry;
	}

	void PruneStaleEntries(TMap<TWeakObjectPtr<UGameInstance>, IProject_JCombatAudioBudgetService*>& Registry)
	{
		for (auto It = Registry.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid() || !It.Value())
			{
				It.RemoveCurrent();
			}
		}
	}

	UWorld* ResolveWorld(const UObject* WorldContextObject)
	{
		if (!WorldContextObject) { return nullptr; }
		if (GEngine)
		{
			if (UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull))
			{
				return World;
			}
		}
		return WorldContextObject->GetWorld();
	}
}

void RegisterBudgetService(UGameInstance* GameInstance, IProject_JCombatAudioBudgetService* Service)
{
	check(IsInGameThread());
	auto& Registry = GetRegistry();
	PruneStaleEntries(Registry);
	if (IsValid(GameInstance) && Service)
	{
		Registry.Add(GameInstance, Service);
	}
}

void UnregisterBudgetService(UGameInstance* GameInstance, IProject_JCombatAudioBudgetService* Service)
{
	check(IsInGameThread());
	auto& Registry = GetRegistry();
	if (GameInstance)
	{
		if (auto* Found = Registry.Find(GameInstance); Found && *Found == Service)
		{
			Registry.Remove(GameInstance);
		}
	}
	else if (Service)
	{
		for (auto It = Registry.CreateIterator(); It; ++It)
		{
			if (It.Value() == Service) { It.RemoveCurrent(); }
		}
	}
	PruneStaleEntries(Registry);
}

IProject_JCombatAudioBudgetService* FindBudgetService(const UObject* WorldContextObject)
{
	check(IsInGameThread());
	const UWorld* World = ResolveWorld(WorldContextObject);
	UGameInstance* GI = World ? World->GetGameInstance() : nullptr;
	if (!IsValid(GI)) { return nullptr; }
	auto& Registry = GetRegistry();
	if (IProject_JCombatAudioBudgetService** Found = Registry.Find(GI))
	{
		return *Found;
	}
	return nullptr;
}

EProject_JCombatAudioGroup ClassifyActorAudioGroup(const AActor* SourceActor, bool bIsGameplayWarning)
{
	if (bIsGameplayWarning)
	{
		return EProject_JCombatAudioGroup::UIAndBossWarning;
	}
	if (!IsValid(SourceActor))
	{
		return EProject_JCombatAudioGroup::OtherPlayerSFX;
	}

	const APawn* SourcePawn = Cast<APawn>(SourceActor);
	const APawn* InstigatorPawn = SourcePawn ? SourcePawn : SourceActor->GetInstigator();
	if ((SourcePawn && (SourcePawn->IsLocallyControlled() || SourcePawn->IsLocallyViewed()))
		|| (IsValid(InstigatorPawn) && (InstigatorPawn->IsLocallyControlled() || InstigatorPawn->IsLocallyViewed())))
	{
		return EProject_JCombatAudioGroup::LocalPlayer;
	}

	const APlayerState* SourceState = InstigatorPawn ? InstigatorPawn->GetPlayerState() : nullptr;
	if (!SourceState)
	{
		// Non-player actors (NPCs, field bosses, world hazards) use BossSFX budget.
		return EProject_JCombatAudioGroup::BossSFX;
	}

	const UWorld* World = SourceActor->GetWorld();
	const IProject_JSocialStateInterface* SourceSocial = Cast<IProject_JSocialStateInterface>(SourceState);
	const FName SourceParty = SourceSocial ? IProject_JSocialStateInterface::Execute_GetPartyId(SourceState) : NAME_None;
	if (const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		GameInstance && !SourceParty.IsNone())
	{
		for (const ULocalPlayer* LocalPlayer : GameInstance->GetLocalPlayers())
		{
			const APlayerController* PC = LocalPlayer ? LocalPlayer->GetPlayerController(World) : nullptr;
			if (!IsValid(PC) || PC->GetWorld() != World) { continue; }
			const APlayerState* ListenerState = PC->PlayerState;
			if (ListenerState && ListenerState->Implements<UProject_JSocialStateInterface>())
			{
				if (IProject_JSocialStateInterface::Execute_GetPartyId(ListenerState) == SourceParty)
				{
					return EProject_JCombatAudioGroup::PartySFX;
				}
			}
		}
	}

	return EProject_JCombatAudioGroup::OtherPlayerSFX;
}

UAudioComponent* PlayBudgetedAtLocation(
	UObject* WorldContextObject,
	USoundBase* Sound,
	const FVector& Location,
	EProject_JCombatAudioGroup Group,
	float BaseVolumeMultiplier,
	float PitchMultiplier)
{
	if (auto* Service = FindBudgetService(WorldContextObject))
	{
		return Service->PlayBudgetedSoundAtLocationEx(WorldContextObject, Sound, Location, Group, BaseVolumeMultiplier, PitchMultiplier);
	}
	return nullptr;
}

UAudioComponent* PlayBudgetedAttached(
	USceneComponent* AttachToComponent,
	FName AttachPointName,
	USoundBase* Sound,
	const FVector& RelativeLocation,
	EProject_JCombatAudioGroup Group,
	float BaseVolumeMultiplier,
	float PitchMultiplier)
{
	if (!IsValid(AttachToComponent)) { return nullptr; }
	if (auto* Service = FindBudgetService(AttachToComponent))
	{
		return Service->PlayBudgetedSoundAttachedEx(AttachToComponent, AttachPointName, Sound, RelativeLocation, Group, BaseVolumeMultiplier, PitchMultiplier);
	}
	return nullptr;
}

void StopBudgetedSound(const UObject* WorldContextObject, UAudioComponent* Component)
{
	if (!IsValid(Component)) { return; }
	if (auto* Service = FindBudgetService(WorldContextObject ? WorldContextObject : static_cast<const UObject*>(Component)))
	{
		Service->StopTrackedAudioComponent(Component);
		return;
	}
	Component->Stop();
}
}
