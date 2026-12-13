#include "Audio/Project_JAudioBudgetSubsystem.h"
#include "AudioDeviceHandle.h"
#include "Components/AudioComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "ProfilingDebugging/CountersTrace.h"

TRACE_DECLARE_INT_COUNTER(ProjectJAudioPlaybackChecks, TEXT("ProjectJ/Audio/PlaybackChecks"));
TRACE_DECLARE_INT_COUNTER(ProjectJAudioTrackedStarts, TEXT("ProjectJ/Audio/TrackedStarts"));
TRACE_DECLARE_INT_COUNTER(ProjectJAudioVoiceDenied, TEXT("ProjectJ/Audio/VoiceDenied"));
TRACE_DECLARE_INT_COUNTER(ProjectJAudioDistanceDenied, TEXT("ProjectJ/Audio/DistanceDenied"));

namespace
{
	EProject_JAudioGroup ToAudioGroup(EProject_JCombatAudioGroup Group)
	{
		switch (Group)
		{
		case EProject_JCombatAudioGroup::UIAndBossWarning: return EProject_JAudioGroup::UIAndBossWarning;
		case EProject_JCombatAudioGroup::LocalPlayer:      return EProject_JAudioGroup::LocalPlayer;
		case EProject_JCombatAudioGroup::BossSFX:          return EProject_JAudioGroup::BossSFX;
		case EProject_JCombatAudioGroup::PartySFX:         return EProject_JAudioGroup::PartySFX;
		case EProject_JCombatAudioGroup::OtherPlayerSFX:   return EProject_JAudioGroup::OtherPlayerSFX;
		case EProject_JCombatAudioGroup::AmbienceAndMusic: return EProject_JAudioGroup::AmbienceAndMusic;
		default:                                           return EProject_JAudioGroup::OtherPlayerSFX;
		}
	}
}

void UProject_JAudioBudgetSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddUObject(this, &ThisClass::OnWorldCleanup);
	Project_J::Audio::RegisterBudgetService(GetGameInstance(), this);
}

void UProject_JAudioBudgetSubsystem::Deinitialize()
{
	Project_J::Audio::UnregisterBudgetService(GetGameInstance(), this);
	if (WorldCleanupHandle.IsValid())
	{
		FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
		WorldCleanupHandle.Reset();
	}
	CachedListenerFrame = MAX_uint64;
	CachedListenerWorld.Reset();
	CachedListenerPositions.Reset();
	LastPruneFrame = MAX_uint64;
	ResetAllVoices();
	Super::Deinitialize();
}

void UProject_JAudioBudgetSubsystem::OnWorldCleanup(UWorld* World, bool, bool)
{
	if (World && World->GetGameInstance() == GetGameInstance())
	{
		if (CachedListenerWorld.Get() == World)
		{
			CachedListenerFrame = MAX_uint64;
			CachedListenerWorld.Reset();
			CachedListenerPositions.Reset();
		}
		ActiveCounts.Reset(); // Compatibility for native callers with unscoped manual reservations.
		TArray<FVoiceKey, TInlineAllocator<TotalVoiceHardCap>> Retired;
		for (const auto& Pair : ActivePlayback)
			if (Pair.Value.World.Get() == World) Retired.Add(Pair.Key);
		for (const auto& Component : Retired) RetirePlayback(Component, true);
	}
}

int32 UProject_JAudioBudgetSubsystem::GetGroupVoiceCap(EProject_JAudioGroup Group)
{
	switch (Group)
	{
	case EProject_JAudioGroup::UIAndBossWarning: return 8;
	case EProject_JAudioGroup::LocalPlayer:      return 12;
	case EProject_JAudioGroup::BossSFX:          return 8;
	case EProject_JAudioGroup::PartySFX:         return 8;
	case EProject_JAudioGroup::OtherPlayerSFX:   return 6;
	case EProject_JAudioGroup::AmbienceAndMusic: return 6;
	default:                                     return 4;
	}
}

float UProject_JAudioBudgetSubsystem::GetGroupDuckingMultiplier(EProject_JAudioGroup Group)
{
	switch (Group)
	{
	case EProject_JAudioGroup::PartySFX:       return 0.707f; // ~ -3 dB
	case EProject_JAudioGroup::OtherPlayerSFX: return 0.354f; // ~ -9 dB
	default:                                   return 1.0f;
	}
}

FProject_JAudioAdmissionResult UProject_JAudioBudgetSubsystem::GetAdmission(EProject_JAudioGroup Group, double DistanceToListenerCm) const
{
	FProject_JAudioAdmissionResult Res;
	if (Group == EProject_JAudioGroup::OtherPlayerSFX && DistanceToListenerCm > OtherPlayerCullDistanceCm)
	{
		return Res;
	}
	const int32 GroupCount = GetActiveGroupVoices(Group);
	if (GroupCount >= GetGroupVoiceCap(Group) || GetActiveTotalVoices() >= TotalVoiceHardCap)
	{
		return Res;
	}
	Res.bAdmitted = true;
	Res.VolumeMultiplier = GetGroupDuckingMultiplier(Group);
	return Res;
}

FProject_JAudioAdmissionResult UProject_JAudioBudgetSubsystem::RequestVoice(EProject_JAudioGroup Group, double DistanceToListenerCm)
{
	PrunePlayback();
	const auto Admission = GetAdmission(Group, DistanceToListenerCm);
	if (Admission.bAdmitted) ++ActiveCounts.FindOrAdd(Group);
	return Admission;
}

void UProject_JAudioBudgetSubsystem::ReleaseVoice(EProject_JAudioGroup Group)
{
	if (int32* Count = ActiveCounts.Find(Group))
	{
		*Count = FMath::Max(0, *Count - 1);
	}
}

FProject_JAudioAdmissionResult UProject_JAudioBudgetSubsystem::EvaluateRuntimeAdmission(
	UWorld* World, const FVector& Location, EProject_JAudioGroup Group)
{
	FProject_JAudioAdmissionResult Denied;
	if (!World || World->GetGameInstance() != GetGameInstance() || World->GetNetMode() == NM_DedicatedServer
		|| World->bIsTearingDown || !World->AllowAudioPlayback() || !World->GetAudioDevice() || Location.ContainsNaN())
	{
		return Denied;
	}

	// Only remote players use a distance gate. Keep authoritative warning,
	// local, party and boss voices independent of listener availability.
	if (Group == EProject_JAudioGroup::OtherPlayerSFX)
	{
		if (CachedListenerFrame != GFrameCounter || CachedListenerWorld.Get() != World)
		{
			CachedListenerFrame = GFrameCounter;
			CachedListenerWorld = World;
			CachedListenerPositions.Reset();
			for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
			{
				if (const APlayerController* PC = It->Get(); PC && PC->IsLocalController())
				{
					FVector ListenerPos, Front, Right;
					PC->GetAudioListenerPosition(ListenerPos, Front, Right);
					if (!ListenerPos.ContainsNaN())
					{
						CachedListenerPositions.Add(ListenerPos);
					}
				}
			}
		}
		const bool bInRange = CachedListenerPositions.ContainsByPredicate([&Location](const FVector& Listener)
		{
			return FVector::DistSquared(Listener, Location) <= FMath::Square(OtherPlayerCullDistanceCm);
		});
		if (!bInRange)
		{
			TRACE_COUNTER_INCREMENT(ProjectJAudioDistanceDenied);
			return Denied;
		}
	}

	PruneForAdmission(Group);
	const auto Admission = GetAdmission(Group, 0.0); // Listener range was checked above.
	if (!Admission.bAdmitted) { TRACE_COUNTER_INCREMENT(ProjectJAudioVoiceDenied); }
	return Admission;
}

int32 UProject_JAudioBudgetSubsystem::PruneForAdmission(EProject_JAudioGroup Group)
{
	// A missed completion in another group cannot open this group's saturated
	// limit. Continue checking the exact affected voices even within one frame.
	if (LastPruneFrame != GFrameCounter)
	{
		LastPruneFrame = GFrameCounter;
		return PrunePlayback();
	}
	if (GetActiveGroupVoices(Group) >= GetGroupVoiceCap(Group))
	{
		const auto* Members = PlaybackByGroup.Find(Group);
		return Members ? PrunePlayback(Members) : 0;
	}
	return GetActiveTotalVoices() >= TotalVoiceHardCap ? PrunePlayback() : 0;
}

bool UProject_JAudioBudgetSubsystem::TrackSpawnedPlayback(UWorld* World, EProject_JAudioGroup Group, UAudioComponent* Component)
{
	if (!IsValid(Component) || !Component->IsPlaying()) { return false; }
	const FVoiceKey Key(Component);
	if (ActivePlayback.Contains(Key)) return true;
	ActivePlayback.Add(Key, FTrackedVoice{World, Group});
	PlaybackByGroup.FindOrAdd(Group).Add(Key);
	Component->OnAudioFinishedNative.AddUObject(this, &ThisClass::OnPlaybackFinished);
	TRACE_COUNTER_INCREMENT(ProjectJAudioTrackedStarts);
	return true;
}

bool UProject_JAudioBudgetSubsystem::PlayBudgetedSoundAtLocation(
	UObject* WorldContextObject,
	USoundBase* Sound,
	const FVector& Location,
	EProject_JAudioGroup Group,
	float BaseVolumeMultiplier,
	float PitchMultiplier)
{
	return PlayBudgetedSoundAtLocationEx(WorldContextObject, Sound, Location,
		static_cast<EProject_JCombatAudioGroup>(Group), BaseVolumeMultiplier, PitchMultiplier) != nullptr;
}

UAudioComponent* UProject_JAudioBudgetSubsystem::PlayBudgetedSoundAtLocationEx(
	UObject* WorldContextObject,
	USoundBase* Sound,
	const FVector& Location,
	EProject_JCombatAudioGroup Group,
	float BaseVolumeMultiplier,
	float PitchMultiplier)
{
	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	if (!IsValid(Sound) || !FMath::IsFinite(BaseVolumeMultiplier) || !FMath::IsFinite(PitchMultiplier))
	{
		return nullptr;
	}
	const EProject_JAudioGroup AudioGroup = ToAudioGroup(Group);
	const FProject_JAudioAdmissionResult Admission = EvaluateRuntimeAdmission(World, Location, AudioGroup);
	if (!Admission.bAdmitted)
	{
		return nullptr;
	}

	UAudioComponent* Component = UGameplayStatics::SpawnSoundAtLocation(
		World, Sound, Location, FRotator::ZeroRotator,
		FMath::Max(0.0f, BaseVolumeMultiplier) * Admission.VolumeMultiplier,
		FMath::Clamp(PitchMultiplier, 0.1f, 4.0f));
	return TrackSpawnedPlayback(World, AudioGroup, Component) ? Component : nullptr;
}

UAudioComponent* UProject_JAudioBudgetSubsystem::PlayBudgetedSoundAttachedEx(
	USceneComponent* AttachToComponent,
	FName AttachPointName,
	USoundBase* Sound,
	const FVector& RelativeLocation,
	EProject_JCombatAudioGroup Group,
	float BaseVolumeMultiplier,
	float PitchMultiplier)
{
	if (!IsValid(AttachToComponent) || !IsValid(Sound) || RelativeLocation.ContainsNaN()
		|| !FMath::IsFinite(BaseVolumeMultiplier) || !FMath::IsFinite(PitchMultiplier))
	{
		return nullptr;
	}
	UWorld* World = AttachToComponent->GetWorld();
	const FVector WorldLocation = AttachToComponent->GetSocketTransform(AttachPointName).TransformPosition(RelativeLocation);
	const EProject_JAudioGroup AudioGroup = ToAudioGroup(Group);
	const FProject_JAudioAdmissionResult Admission = EvaluateRuntimeAdmission(World, WorldLocation, AudioGroup);
	if (!Admission.bAdmitted)
	{
		return nullptr;
	}

	UAudioComponent* Component = UGameplayStatics::SpawnSoundAttached(
		Sound, AttachToComponent, AttachPointName, RelativeLocation, FRotator::ZeroRotator,
		EAttachLocation::KeepRelativeOffset, true,
		FMath::Max(0.0f, BaseVolumeMultiplier) * Admission.VolumeMultiplier,
		FMath::Clamp(PitchMultiplier, 0.1f, 4.0f));
	return TrackSpawnedPlayback(World, AudioGroup, Component) ? Component : nullptr;
}

void UProject_JAudioBudgetSubsystem::StopTrackedAudioComponent(UAudioComponent* Component)
{
	if (!IsValid(Component)) { return; }
	if (ActivePlayback.Contains(Component))
	{
		RetirePlayback(Component, true);
		return;
	}
	Component->Stop();
}

void UProject_JAudioBudgetSubsystem::OnPlaybackFinished(UAudioComponent* Component)
{
	RetirePlayback(Component, false);
}

void UProject_JAudioBudgetSubsystem::RetirePlayback(FVoiceKey Component, bool bStop)
{
	FTrackedVoice Voice;
	if (!ActivePlayback.RemoveAndCopyValue(Component, Voice)) return;
	PlaybackByGroup.FindChecked(Voice.Group).RemoveSingleSwap(Component, EAllowShrinking::No);
	if (auto* Audio = Component.ResolveObjectPtr())
	{
		Audio->OnAudioFinishedNative.RemoveAll(this);
		if (bStop) Audio->Stop();
	}
}

int32 UProject_JAudioBudgetSubsystem::PrunePlayback(const FPlaybackGroup* OnlyGroup)
{
	// The engine omits the finish delegate when an async playback cannot start.
	// Reclaim those voices on the next admission using the same bounded tracking set.
	const int32 Checks = OnlyGroup ? OnlyGroup->Num() : ActivePlayback.Num();
	if (Checks == 0) return 0;
	TRACE_COUNTER_ADD(ProjectJAudioPlaybackChecks, Checks);
	TArray<FVoiceKey, TInlineAllocator<TotalVoiceHardCap>> Finished;
	const auto Inspect = [&Finished](FVoiceKey Key)
	{
		const auto* Component = Key.ResolveObjectPtr();
		if (!Component || !Component->IsPlaying()) Finished.Add(Key);
	};
	if (OnlyGroup) { for (const auto& Key : *OnlyGroup) Inspect(Key); }
	else { for (const auto& Pair : ActivePlayback) Inspect(Pair.Key); }
	for (const auto& Component : Finished) RetirePlayback(Component, false);
	return Checks;
}

int32 UProject_JAudioBudgetSubsystem::GetActiveTotalVoices() const
{
	int32 Total = 0;
	for (const auto& Pair : ActiveCounts)
	{
		Total += Pair.Value;
	}
	return Total + ActivePlayback.Num();
}

int32 UProject_JAudioBudgetSubsystem::GetActiveGroupVoices(EProject_JAudioGroup Group) const
{
	const auto* Members = PlaybackByGroup.Find(Group);
	return ActiveCounts.FindRef(Group) + (Members ? Members->Num() : 0);
}

void UProject_JAudioBudgetSubsystem::ResetAllVoices()
{
	ActiveCounts.Reset();
	TArray<FVoiceKey> Components;
	ActivePlayback.GenerateKeyArray(Components);
	for (const auto& Component : Components) RetirePlayback(Component, true);
	// RetirePlayback already unlinks both indices before calling Stop. Do not
	// erase newly registered playback if a finish listener reenters here.
	if (ActivePlayback.IsEmpty()) PlaybackByGroup.Reset();
}
