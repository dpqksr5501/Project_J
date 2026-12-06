#pragma once

#include "CoreMinimal.h"

class AActor;
class UAudioComponent;
class UGameInstance;
class USceneComponent;
class USoundBase;

/** Module-independent mirror of the 48-voice audio concurrency groups. */
enum class EProject_JCombatAudioGroup : uint8
{
	UIAndBossWarning,
	LocalPlayer,
	BossSFX,
	PartySFX,
	OtherPlayerSFX,
	AmbienceAndMusic
};

/**
 * Lightweight bridge allowing lower-layer modules (e.g. Project_JCharacter) to play
 * budgeted combat/skill audio through UProject_JAudioBudgetSubsystem without creating
 * a circular module dependency on Project_J.
 */
class PROJECT_JCORE_API IProject_JCombatAudioBudgetService
{
public:
	virtual ~IProject_JCombatAudioBudgetService() = default;

	virtual UAudioComponent* PlayBudgetedSoundAtLocationEx(
		UObject* WorldContextObject,
		USoundBase* Sound,
		const FVector& Location,
		EProject_JCombatAudioGroup Group,
		float BaseVolumeMultiplier = 1.0f,
		float PitchMultiplier = 1.0f) = 0;

	virtual UAudioComponent* PlayBudgetedSoundAttachedEx(
		USceneComponent* AttachToComponent,
		FName AttachPointName,
		USoundBase* Sound,
		const FVector& RelativeLocation,
		EProject_JCombatAudioGroup Group,
		float BaseVolumeMultiplier = 1.0f,
		float PitchMultiplier = 1.0f) = 0;

	virtual void StopTrackedAudioComponent(UAudioComponent* Component) = 0;
};

namespace Project_J::Audio
{
	/** Registers a per-GameInstance budget service (safe for multi-PIE). */
	PROJECT_JCORE_API void RegisterBudgetService(UGameInstance* GameInstance, IProject_JCombatAudioBudgetService* Service);
	PROJECT_JCORE_API void UnregisterBudgetService(UGameInstance* GameInstance, IProject_JCombatAudioBudgetService* Service);
	PROJECT_JCORE_API IProject_JCombatAudioBudgetService* FindBudgetService(const UObject* WorldContextObject);

	/** Classifies a combat actor into its local listener audio group without depending on game module types. */
	PROJECT_JCORE_API EProject_JCombatAudioGroup ClassifyActorAudioGroup(const AActor* SourceActor, bool bIsGameplayWarning = false);

	/** Plays a budgeted one-shot or tracked sound at a world location. Returns null if culled/denied/headless. */
	PROJECT_JCORE_API UAudioComponent* PlayBudgetedAtLocation(
		UObject* WorldContextObject,
		USoundBase* Sound,
		const FVector& Location,
		EProject_JCombatAudioGroup Group,
		float BaseVolumeMultiplier = 1.0f,
		float PitchMultiplier = 1.0f);

	/** Plays a budgeted sound attached to a scene component/socket. Returns null if culled/denied/headless. */
	PROJECT_JCORE_API UAudioComponent* PlayBudgetedAttached(
		USceneComponent* AttachToComponent,
		FName AttachPointName,
		USoundBase* Sound,
		const FVector& RelativeLocation,
		EProject_JCombatAudioGroup Group,
		float BaseVolumeMultiplier = 1.0f,
		float PitchMultiplier = 1.0f);

	/** Stops a tracked audio component and immediately returns its voice slot to the budget subsystem. */
	PROJECT_JCORE_API void StopBudgetedSound(const UObject* WorldContextObject, UAudioComponent* Component);
}
