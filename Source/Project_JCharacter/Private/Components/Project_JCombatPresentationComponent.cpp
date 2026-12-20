#include "Components/Project_JCombatPresentationComponent.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Audio/Project_JCombatAudioBridge.h"
#include "Animation/Project_JAnimationQualityPolicy.h"
#include "Optimization/Project_JServerLoadGovernorSubsystem.h"

#include "Combat/Project_JCombatPresentationSet.h"
#include "Combat/Project_JGroundPath.h"
#include "Components/AudioComponent.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Sound/SoundBase.h"
#include "Combat/Project_JCombatStyleDefinition.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JCombatSurfaceSubsystem.h"
#include "CharacterClass/Project_JCharacterClassDefinition.h"
#include "Components/Project_JWeaponPresentationComponent.h"
#include "Equipment/Project_JWeaponPresentationProfile.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "TimerManager.h"
#include "System/Project_JVisualAssetSubsystem.h"
#include "System/Project_JPresentationBudgetSubsystem.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraWorldManager.h"
#include "NiagaraComponentPool.h"
#include "NiagaraComponentPoolMethodEnum.h"
#include "Project_JBaseCharacter.h"
#include "Project_JPlayerCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/Project_JGameplayWarningMarkerComponent.h"
#include "HAL/IConsoleManager.h"
#include "Net/UnrealNetwork.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/StrongObjectPtr.h"
#include "Engine/World.h"
#include "Engine/EngineTypes.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameViewportClient.h"
#include "Math/RotationMatrix.h"
#include "SceneView.h"
#include "Misc/App.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJCombatPresentation, Log, All);

namespace
{
	FProject_JCombatCueGroundContact ResolveGroundContact(const AActor& Owner, const FProject_JCombatVFXCueDefinition& Cue)
	{
		return ProjectJGroundPath::Resolve(Owner, Cue.GroundPlacement, Cue.GroundRangeCm, Cue.GroundPathLengthCm);
	}
}

namespace ProjectJCombatPresentationDebug
{
	static TAutoConsoleVariable<int32> CVarPool(
		TEXT("ProjectJ.Combat.Presentation.Pool"), 1,
		TEXT("Use engine Niagara pools for cosmetic cues. 0 restores unpooled creation for comparison."));

	static TAutoConsoleVariable<float> CVarOtherPlayerOpacityScale(
		TEXT("ProjectJ.Combat.Presentation.OtherPlayerOpacityScale"), 1.0f,
		TEXT("Opacity multiplier [0..1] pushed to User.OpacityScale on remote player cosmetic Niagara cues. Never attenuates local player or NPC/Boss cues."),
		ECVF_Scalability);

	static TAutoConsoleVariable<int32> CVarOtherPlayerOptionalEffects(
		TEXT("ProjectJ.Combat.Presentation.OtherPlayerOptionalEffects"), 1,
		TEXT("Allow remote player one-shot cues marked for cosmetic budgeting. Never suppresses warning cues or loops."),
		ECVF_Scalability);

	static TAutoConsoleVariable<float> CVarOtherPlayerMaxCueDistanceCm(
		TEXT("ProjectJ.Combat.Presentation.OtherPlayerMaxCueDistanceCm"), 3500.0f,
		TEXT("Max distance (cm) for remote player optional cosmetic one-shot VFX cues (0 disables culling). Never culls local player, bosses, loops, or warnings."));

	static bool IsWithinLocalViewDistance(const UWorld* World, const FVector& Location, float MaxDistanceCm)
	{
		if (!World || MaxDistanceCm <= 0.0f) { return true; }
		const double MaxDistSq = FMath::Square(static_cast<double>(MaxDistanceCm));
		bool bHasLocalView = false;
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			const APlayerController* PC = It->Get();
			if (!IsValid(PC) || !PC->IsLocalPlayerController()) { continue; }
			FVector ViewLoc;
			FRotator ViewRot;
			PC->GetPlayerViewPoint(ViewLoc, ViewRot);
			if (ViewLoc.ContainsNaN()) { continue; }
			bHasLocalView = true;
			if (FVector::DistSquared(ViewLoc, Location) <= MaxDistSq)
			{
				return true;
			}
		}
		// Preserve cues when no local player controller/camera exists (e.g. headless unit tests).
		return !bHasLocalView;
	}

	// Match Niagara's locally viewed owner/instigator/attachment policy. Its
	// WorldManager helper is not exported by the installed engine module.
	static bool IsLocallyViewedEffect(const USceneComponent* Component)
	{
		for (const USceneComponent* Current = Component; IsValid(Current); Current = Current->GetAttachParent())
		{
			const AActor* Owner = Current->GetOwner();
			if (!IsValid(Owner)) { continue; }
			const APawn* OwnerPawn = Cast<APawn>(Owner);
			const APawn* Instigator = Owner->GetInstigator();
			if ((OwnerPawn && OwnerPawn->IsLocallyViewed()) || (IsValid(Instigator) && Instigator->IsLocallyViewed())) { return true; }
		}
		return false;
	}

	// A locally simulated AI controller is not a local player's camera.
	// Reuse the avatar/rider contract for players. NPCs retain their own
	// authored immediate presentation and local-controller policy.
	static bool HasLocalPresentationOwner(const APawn* Pawn)
	{
		if (const auto* Player = Cast<AProject_JPlayerCharacter>(Pawn))
		{
			return ProjectJ::Animation::IsLocalPlayerAvatar(Player);
		}
		return Pawn && Pawn->IsLocallyControlled();
	}

	static void StopComponent(UNiagaraComponent* Component, bool bImmediate, bool bFinishInPlace)
	{
		if (!IsValid(Component)) { return; }
		if (bFinishInPlace && !bImmediate)
		{
			// Freeze the source before deactivation. Even local-space points and
			// late emitter updates must not read the following swing's socket.
			Component->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
		}
		if (Component->PoolingMethod == ENCPoolMethod::ManualRelease)
		{
			// Manual ownership prevents a completed tracked loop from being recycled
			// under a different attack before this component releases its reference.
			if (bImmediate) { Component->DeactivateImmediate(); }
			Component->ReleaseToPool();
		}
		else if (bImmediate) { Component->DestroyComponent(); }
		else { Component->Deactivate(); }
	}
	static TAutoConsoleVariable<int32> CVarEnabled(
		TEXT("ProjectJ.Combat.Presentation.Debug"),
		0,
		TEXT("Logs the combat VFX cue resolution and Niagara spawn path. 0: off, 1: on."),
		ECVF_Default);

	static bool IsEnabled()
	{
		return CVarEnabled.GetValueOnGameThread() != 0;
	}
}

UProject_JCombatPresentationComponent::UProject_JCombatPresentationComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void UProject_JCombatPresentationComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	// The owning client can lose its predicted attack state before a montage notify
	// runs. It must receive this tiny recovery state too, otherwise a dedicated
	// server has no local viewport in which to play the cue for that client.
	FDoRepLifetimeParams PresentationParams;
	PresentationParams.Condition = COND_None;
	PresentationParams.bIsPushBased = true;
	DOREPLIFETIME_WITH_PARAMS_FAST(UProject_JCombatPresentationComponent, ReplicatedPresentationState, PresentationParams);
}

void UProject_JCombatPresentationComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RetirePresentation();
	Super::EndPlay(EndPlayReason);
}

void UProject_JCombatPresentationComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	RetirePresentation();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void UProject_JCombatPresentationComponent::BeginPlay()
{
	bEndingPresentation = false;
	Super::BeginPlay();
	// Initial replication can already have installed a loop before BeginPlay.
	// Warm current assets without retiring that accepted recovery generation.
	if (CanAcceptPresentation()) { PreloadVisualAssets(); }
}

bool UProject_JCombatPresentationComponent::CanAcceptPresentation() const
{
	return !bEndingPresentation && !IsBeingDestroyed() && IsValid(GetOwner()) && !GetOwner()->IsActorBeingDestroyed()
		&& GetWorld() && !GetWorld()->bIsTearingDown;
}

UProject_JWeaponPresentationComponent* UProject_JCombatPresentationComponent::GetCachedWeaponPresentation()
{
	AActor* Owner = GetOwner();
	if (!IsValid(Owner))
	{
		CachedWeaponPresentation.Reset();
		CachedWeaponPresentationOwner.Reset();
		bWeaponPresentationLookupDone = false;
		return nullptr;
	}
	if (CachedWeaponPresentationOwner.Get() != Owner || !bWeaponPresentationLookupDone || CachedWeaponPresentation.IsStale())
	{
		CachedWeaponPresentationOwner = Owner;
		CachedWeaponPresentation.Reset();
		Owner->ForEachComponent<UProject_JWeaponPresentationComponent>(false,
			[this](UProject_JWeaponPresentationComponent* Candidate)
			{
				if (!CachedWeaponPresentation.IsValid() && Candidate->IsRegistered() && !Candidate->IsBeingDestroyed())
				{
					CachedWeaponPresentation = Candidate;
				}
			});
		bWeaponPresentationLookupDone = true;
	}
	return CachedWeaponPresentation.Get();
}

UProject_JCombatHitValidationComponent* UProject_JCombatPresentationComponent::GetCachedHitValidation() const
{
	AActor* Owner = GetOwner();
	if (!IsValid(Owner))
	{
		CachedHitValidation.Reset();
		CachedHitValidationOwner.Reset();
		bHitValidationLookupDone = false;
		return nullptr;
	}
	if (CachedHitValidationOwner.Get() != Owner || !bHitValidationLookupDone || CachedHitValidation.IsStale())
	{
		CachedHitValidationOwner = Owner;
		CachedHitValidation = Owner->FindComponentByClass<UProject_JCombatHitValidationComponent>();
		bHitValidationLookupDone = true;
	}
	return CachedHitValidation.Get();
}

void UProject_JCombatPresentationComponent::PrepareAttackCues(const FGameplayTag AttackTag)
{
	LockedAttackGrounds.Reset();
	bAttackHasWorldBurst = false;
	if (!AttackTag.IsValid()) { return; }
	FPresentationSets Sets;
	GatherPresentationSets(Sets);
	FGameplayTagContainer SeenCues;
	TArray<FSoftObjectPath, TInlineAllocator<8>> Selected;
	uint32 MeshMask = 0;
	for (int32 Index = Sets.Num() - 1; Index >= 0; --Index)
	{
		const auto* Profile = Sets[Index]->FindProfile(AttackTag);
		if (!Profile) { continue; }
		const bool bPrepare = Sets[Index]->bPrefetchSelectedAttack && FApp::CanEverRender() &&
			GetNetMode() != NM_DedicatedServer && ProjectJCombatPresentationDebug::HasLocalPresentationOwner(Cast<APawn>(GetOwner()));
		for (const auto& Cue : Profile->Cues)
		{
			if (!Cue.CueTag.IsValid() || SeenCues.HasTagExact(Cue.CueTag)) { continue; }
			SeenCues.AddTag(Cue.CueTag);
			bAttackHasWorldBurst |= !Cue.WorldBurstMesh.IsNull();
			if (Cue.GroundPlacement == EProject_JCombatGroundPlacement::LockedCameraCenter)
			{
				LockedAttackGrounds.Emplace(Cue.CueTag, ResolveCueGroundContact(Cue));
			}
			if (bPrepare && Selected.Num() < 8 && Cue.PayloadPath().IsValid())
			{
				const int32 Slot = Selected.AddUnique(Cue.PayloadPath());
				if (Cue.NiagaraSystem.IsNull()) { MeshMask |= 1u << Slot; }
			}
		}
	}
	// Protect this swing's entire set while replacing unused warm leases. No late one-shot replay.
	const uint32 Revision = VisualAssetRevision, Instance = ActiveAttackInstance;
	for (int32 Slot = 0; Slot < Selected.Num(); ++Slot)
	{
		EnsureVisualAsset(Selected[Slot], true, (MeshMask & (1u << Slot)) != 0, false, Selected);
		if (!CanAcceptPresentation() || VisualAssetRevision != Revision || ActiveAttackInstance != Instance) { return; }
	}
}

void UProject_JCombatPresentationComponent::PlayCueAudio(
	const FProject_JCombatVFXCueDefinition& Cue, USceneComponent* AttachComponent, const FVector& WorldLocation)
{
	if (!CanAcceptPresentation() || GetNetMode() == NM_DedicatedServer || Cue.Sound.IsNull()
		|| !Project_J::Audio::FindBudgetService(GetOwner())) { return; }
	USoundBase* Sound = Cue.Sound.Get();
	if (!IsValid(Sound))
	{
		const FSoftObjectPath Path = Cue.SoundPath();
		if (Cue.bLooping)
		{
			if (!PendingLoopingAudio.Contains(Cue.CueTag) && PendingLoopingAudio.Num() < MaxVisualAssetPaths)
			{
				PendingLoopingAudio.Add(Cue.CueTag, { Path, ActiveAttackInstance });
			}
			if (!EnsureVisualAsset(Path, true, false, true)) { PendingLoopingAudio.Remove(Cue.CueTag); }
		}
		else
		{
			EnsureVisualAsset(Path, true, false, true);
		}
		return;
	}
	PendingLoopingAudio.Remove(Cue.CueTag);
	EnsureVisualAsset(Cue.SoundPath(), true, false, true);

	const float Variance = FMath::Clamp(Cue.SoundPitchVariance, 0.0f, 0.5f);
	const float PitchJitter = Variance > 0.0f ? FMath::FRandRange(-Variance, Variance) : 0.0f;
	const float EffectivePitch = FMath::Clamp(Cue.SoundPitchMultiplier + PitchJitter, 0.25f, 4.0f);
	const float EffectiveVolume = FMath::Clamp(Cue.SoundVolumeMultiplier, 0.0f, 4.0f);
	const EProject_JCombatAudioGroup Group = Project_J::Audio::ClassifyActorAudioGroup(
		GetOwner(), ActiveWarningCues.HasTagExact(Cue.CueTag));

	UAudioComponent* SpawnedAudio = nullptr;
	if (Cue.bLooping || (AttachComponent && Cue.AttachmentTarget != EProject_JCombatVFXAttachmentTarget::World))
	{
		USceneComponent* TargetComp = AttachComponent ? AttachComponent : GetOwner()->GetRootComponent();
		const FName SocketName = AttachComponent ? Cue.AttachSocketName : NAME_None;
		const FVector RelLoc = AttachComponent ? Cue.RelativeTransform.GetLocation() : FVector::ZeroVector;
		SpawnedAudio = Project_J::Audio::PlayBudgetedAttached(TargetComp, SocketName, Sound, RelLoc, Group, EffectiveVolume, EffectivePitch);
	}
	else
	{
		SpawnedAudio = Project_J::Audio::PlayBudgetedAtLocation(GetOwner(), Sound, WorldLocation, Group, EffectiveVolume, EffectivePitch);
	}

	if (Cue.bLooping && IsValid(SpawnedAudio))
	{
		StopCueAudio(Cue.CueTag);
		ActiveLoopingAudio.Add(Cue.CueTag, SpawnedAudio);
	}
}

void UProject_JCombatPresentationComponent::StopCueAudio(const FGameplayTag CueTag)
{
	PendingLoopingAudio.Remove(CueTag);
	TWeakObjectPtr<UAudioComponent> Audio;
	if (ActiveLoopingAudio.RemoveAndCopyValue(CueTag, Audio))
	{
		if (UAudioComponent* Component = Audio.Get())
		{
			Project_J::Audio::StopBudgetedSound(GetOwner(), Component);
		}
	}
}

void UProject_JCombatPresentationComponent::StopAllCueAudio()
{
	PendingLoopingAudio.Reset();
	const auto Previous = MoveTemp(ActiveLoopingAudio);
	for (const auto& Pair : Previous)
	{
		if (UAudioComponent* Component = Pair.Value.Get())
		{
			Project_J::Audio::StopBudgetedSound(GetOwner(), Component);
		}
	}
}

void UProject_JCombatPresentationComponent::RetirePresentation()
{
	if (bEndingPresentation) { return; }
	bEndingPresentation = true;
	ResetVisualAssetLeases();
	EndAttackPresentation();
}

void UProject_JCombatPresentationComponent::BeginAttackPresentation(const FGameplayTag AttackTag)
{
	if (!CanAcceptPresentation()) { return; }
    const bool bHadWarning = !ActiveWarningCues.IsEmpty() || !ReplicatedPresentationState.ActiveWarningCueTags.IsEmpty();
	if (!AttackTag.IsValid())
	{
		if (ProjectJCombatPresentationDebug::IsEnabled())
		{
			UE_LOG(LogProjectJCombatPresentation, Warning, TEXT("[CombatVFX] BeginAttack rejected: invalid AttackTag. Owner=%s"), *GetNameSafe(GetOwner()));
		}
		EndAttackPresentation();
		return;
	}

	// Each ability/node begin is a new instance, including repeated attacks with the same tag.
	{
		const uint32 Instance = ++ActiveAttackInstance;
		ActiveAttackTag = AttackTag;
		StopAllCues();
		if (!CanAcceptPresentation() || ActiveAttackInstance != Instance || ActiveAttackTag != AttackTag) { return; }
		PrepareAttackCues(AttackTag);
		if (!CanAcceptPresentation() || ActiveAttackInstance != Instance || ActiveAttackTag != AttackTag) { return; }
		if (UProject_JWeaponPresentationComponent* Weapon = GetCachedWeaponPresentation())
		{
			Weapon->SetActiveAttackPresentation(AttackTag);
		}
		if (ProjectJCombatPresentationDebug::IsEnabled())
		{
			UE_LOG(LogProjectJCombatPresentation, Log, TEXT("[CombatVFX] BeginAttack Owner=%s Attack=%s Authority=%d"),
				*GetNameSafe(GetOwner()), *AttackTag.ToString(), GetOwner() && GetOwner()->HasAuthority() ? 1 : 0);
		}
		if (GetOwner() && GetOwner()->HasAuthority())
		{
			ReplicatedPresentationState.ActiveAttackTag = AttackTag;
			ReplicatedPresentationState.AttackInstance = ActiveAttackInstance;
			ReplicatedPresentationState.ActiveLoopingCueTags.Reset();
			ReplicatedPresentationState.ActiveWarningCueTags.Reset();
			PublishRecoveryState();
            if (bHadWarning) { MulticastWarningPresentationState(ReplicatedPresentationState); }
		}
	}
}

void UProject_JCombatPresentationComponent::EndAttackPresentation()
{
    const bool bHadWarning = !ActiveWarningCues.IsEmpty() || !ReplicatedPresentationState.ActiveWarningCueTags.IsEmpty();
	const bool bHadAttack = ActiveAttackTag.IsValid() || !ActiveLoopingCues.IsEmpty()
		|| ReplicatedPresentationState.ActiveAttackTag.IsValid();
	const uint32 Instance = ++ActiveAttackInstance;
	if (ProjectJCombatPresentationDebug::IsEnabled())
	{
		UE_LOG(LogProjectJCombatPresentation, Log, TEXT("[CombatVFX] EndAttack Owner=%s PreviousAttack=%s Authority=%d"),
			*GetNameSafe(GetOwner()), *ActiveAttackTag.ToString(), GetOwner() && GetOwner()->HasAuthority() ? 1 : 0);
	}
	ActiveAttackTag = FGameplayTag();
	bAttackHasWorldBurst = false;
	LockedAttackGrounds.Reset();
	StopAllCues();
	if (ActiveAttackInstance != Instance || ActiveAttackTag.IsValid()) { return; }
	if (UProject_JWeaponPresentationComponent* Weapon = GetCachedWeaponPresentation())
	{
		Weapon->SetActiveAttackPresentation(FGameplayTag());
	}
	ReplicatedPresentationState.ActiveAttackTag = FGameplayTag();
	ReplicatedPresentationState.ActiveLoopingCueTags.Reset();
	ReplicatedPresentationState.ActiveWarningCueTags.Reset();
	if (bHadAttack && CanAcceptPresentation() && GetOwner()->HasAuthority())
	{
		PublishRecoveryState();
        if (bHadWarning) { MulticastWarningPresentationState(ReplicatedPresentationState); }
		MulticastEndAttackPresentation(++NextPresentationEventOrder);
	}
}

void UProject_JCombatPresentationComponent::PlayCue(const FGameplayTag CueTag)
{
	if (!CanAcceptPresentation()) { return; }
	if (!ActiveAttackTag.IsValid())
	{
		if (ProjectJCombatPresentationDebug::IsEnabled())
		{
			UE_LOG(LogProjectJCombatPresentation, Warning, TEXT("[CombatVFX] PlayCue rejected: no active attack. Owner=%s Cue=%s"),
				*GetNameSafe(GetOwner()), *CueTag.ToString());
		}
		return;
	}

	const FProject_JCombatVFXCueDefinition* Cue = ResolveCue(CueTag);
	const bool bWarning = ActiveWarningCues.HasTagExact(CueTag);
	if ((!Cue || !Cue->HasAnyPayload()) && !bWarning)
	{
		if (ProjectJCombatPresentationDebug::IsEnabled())
		{
			UE_LOG(LogProjectJCombatPresentation, Warning, TEXT("[CombatVFX] Cue resolution failed. Owner=%s Attack=%s Cue=%s"),
				*GetNameSafe(GetOwner()), *ActiveAttackTag.ToString(), *CueTag.ToString());
		}
		return;
	}
	if (Cue && Cue->GroundPlacement != EProject_JCombatGroundPlacement::None && !GetOwner()->HasAuthority())
	{
		// A replicated montage can reach the notify before the cue event.
		// Only the latter carries the authority's already resolved position.
		return;
	}
	if (ProjectJCombatPresentationDebug::IsEnabled())
	{
		UE_LOG(LogProjectJCombatPresentation, Log, TEXT("[CombatVFX] PlayCue Owner=%s Attack=%s Cue=%s System=%s Authority=%d"),
			*GetNameSafe(GetOwner()), *ActiveAttackTag.ToString(), *CueTag.ToString(), *(Cue ? Cue->PayloadPath().ToString() : FString()),
			GetOwner() && GetOwner()->HasAuthority() ? 1 : 0);
	}

	if (GetOwner() && GetOwner()->HasAuthority())
	{
		const TStrongObjectPtr<ThisClass> Self(this);
		const TStrongObjectPtr<AActor> Owner(GetOwner());
		const uint32 Instance = ActiveAttackInstance;
		const FGameplayTag Attack = ActiveAttackTag;
		bool bRecoveryChanged = false;
        bool bWarningChanged = false;
		if (Cue && Cue->bLooping)
		{
			if (!ReplicatedPresentationState.ActiveLoopingCueTags.HasTagExact(CueTag))
			{
				ReplicatedPresentationState.ActiveLoopingCueTags.AddTag(CueTag);
				bRecoveryChanged = true;
			}
		}

        if (bWarning && !ReplicatedPresentationState.ActiveWarningCueTags.HasTagExact(CueTag))
        {
            ReplicatedPresentationState.ActiveWarningCueTags.AddTag(CueTag);
            bRecoveryChanged = bWarningChanged = true;
        }
        if (bRecoveryChanged) { PublishRecoveryState(); }
		const int32 Revision = ReplicatedPresentationState.Revision;
        if (bWarningChanged) { MulticastWarningPresentationState(ReplicatedPresentationState); }

		// A listen server is both the authority and a local viewer.  The multicast
		// handler deliberately skips authority to avoid duplicate effects, so play
		// the cosmetic locally before notifying remote clients.
		const FProject_JCombatCueGroundContact Ground = Cue ? ResolveCueGroundContact(*Cue) : FProject_JCombatCueGroundContact{};
		const bool bOptionalBroadcast = !bWarning && Cue && !Cue->bLooping &&
			(Ground.State == FProject_JCombatCueGroundContact::Unset || Ground.State == FProject_JCombatCueGroundContact::ContactFrame);
		PlayCueLocal(CueTag, false, &Ground);
		// A Niagara activation callback can end or replace the attack. Do not
		// stamp the outgoing cue with the new attack or a newer recovery state.
		if (CanAcceptPresentation() && GetOwner() == Owner.Get() && Owner->HasAuthority() &&
			ActiveAttackInstance == Instance && ActiveAttackTag == Attack && ReplicatedPresentationState.Revision == Revision)
		{
			// Ground strikes replace the weapon contact. The caster needs the server's
			// impact point even under load. Remote render budgets still apply.
			if (bOptionalBroadcast && GetNetMode() != NM_Standalone)
			{
				auto* GI = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
				auto* Gov = GI ? GI->GetSubsystem<UProject_JServerLoadGovernorSubsystem>() : nullptr;
				if (Gov && !Gov->TryAdmitOptionalCueBroadcast()) return;
			}
			MulticastPlayPresentationCue(Attack, CueTag, true, ++NextPresentationEventOrder, Instance, ReplicatedPresentationState, Ground);
		}
		return;
	}

	PlayCueLocal(CueTag);
}

bool UProject_JCombatPresentationComponent::ShouldBudgetRemoteSpawn(const FProject_JCombatVFXCueDefinition& Cue) const
{
	const auto* World = GetWorld(); const auto* Owner = GetOwner(); const auto* Pawn = Cast<APawn>(Owner);
	// Preview/editor worlds have no game-world budget. Preserve their immediate authoring path.
	return !ActiveWarningCues.HasTagExact(Cue.CueTag) && Cue.bUseRemoteSpawnBudget
		&& World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE)
		&& IsValid(Owner) && !ProjectJCombatPresentationDebug::HasLocalPresentationOwner(Pawn)
		&& !ProjectJCombatPresentationDebug::IsLocallyViewedEffect(Owner->GetRootComponent());
}

float UProject_JCombatPresentationComponent::GetCueOpacityMultiplier(FGameplayTag CueTag) const
{
	const auto* Player = Cast<AProject_JPlayerCharacter>(GetOwner());
	if (!Player || ActiveWarningCues.HasTagExact(CueTag) || ProjectJ::Animation::IsLocalPlayerAvatar(Player) ||
		ProjectJCombatPresentationDebug::IsLocallyViewedEffect(Player->GetRootComponent())) return 1.f;
	return FMath::Clamp(ProjectJCombatPresentationDebug::CVarOtherPlayerOpacityScale.GetValueOnGameThread(), 0.f, 1.f);
}

void UProject_JCombatPresentationComponent::PlayCueLocal(const FGameplayTag CueTag, bool bBudgetGranted,
	const FProject_JCombatCueGroundContact* GroundContact)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CombatPresentation_Spawn);
	if (!CanAcceptPresentation()) { return; }
	// Match Niagara creation admission before requesting a purely visual payload.
	// Authority loop/notify ownership and remote delivery remain in PlayCue.
	if (GetNetMode() == NM_DedicatedServer)
	{
		if (ProjectJCombatPresentationDebug::IsEnabled())
		{
			UE_LOG(LogProjectJCombatPresentation, Log, TEXT("[CombatVFX] Local spawn skipped: dedicated server. Cue=%s"), *CueTag.ToString());
		}
		return;
	}
	const bool bCanRenderVisuals = FApp::CanEverRender();
	if (!ActiveAttackTag.IsValid())
	{
		if (ProjectJCombatPresentationDebug::IsEnabled())
		{
			UE_LOG(LogProjectJCombatPresentation, Warning, TEXT("[CombatVFX] Local spawn skipped: no active attack. Cue=%s"), *CueTag.ToString());
		}
		return;
	}
	// Core attention is independent of optional profile/NS load, queue credits and Niagara scalability.
    if (ActiveWarningCues.HasTagExact(CueTag))
    {
        const uint32 Instance = ActiveAttackInstance;
        UpdateWarningMarker();
        if (!CanAcceptPresentation() || ActiveAttackInstance != Instance) { return; }
    }
	if (StartedCueTags.HasTagExact(CueTag) || ActiveLoopingCues.Contains(CueTag) || ActiveLoopingAudio.Contains(CueTag))
	{
		if (ProjectJCombatPresentationDebug::IsEnabled())
		{
			UE_LOG(LogProjectJCombatPresentation, Log, TEXT("[CombatVFX] Local spawn skipped: cue already started for this attack. Cue=%s"), *CueTag.ToString());
		}
		return;
	}

	const FProject_JCombatVFXCueDefinition* Cue = ResolveCue(CueTag);
	if (!Cue || !Cue->HasAnyPayload())
	{
		if (!ActiveWarningCues.HasTagExact(CueTag) && ProjectJCombatPresentationDebug::IsEnabled())
		{
			UE_LOG(LogProjectJCombatPresentation, Warning, TEXT("[CombatVFX] Local spawn failed: cue could not be resolved. Attack=%s Cue=%s"),
				*ActiveAttackTag.ToString(), *CueTag.ToString());
		}
		return;
	}


	// Copy authored values before async admission or Niagara callbacks. The array
	// storage and currently selected profile may be replaced by reentrant code.
	FProject_JCombatVFXCueDefinition CueValues = *Cue;
	const bool bHasVisual = bCanRenderVisuals && CueValues.HasVisualPayload();
	if (!bHasVisual && !CueValues.HasAudioPayload())
	{
		if (ProjectJCombatPresentationDebug::IsEnabled())
		{
			UE_LOG(LogProjectJCombatPresentation, Log, TEXT("[CombatVFX] Local spawn skipped: rendering unavailable and cue has no audio. Cue=%s"), *CueTag.ToString());
		}
		return;
	}
	const FSoftObjectPath SystemPath = CueValues.PayloadPath();
	const bool bMeshBurst = bHasVisual && CueValues.NiagaraSystem.IsNull();
	if (bMeshBurst && (CueValues.bLooping || CueValues.AttachmentTarget != EProject_JCombatVFXAttachmentTarget::World)) { return; }
	// Resolve a ground strike at most once, including when only its sound is resident.
	// A replicated miss is authoritative and must not fall back to the caster.
	const bool bGround = CueValues.AttachmentTarget == EProject_JCombatVFXAttachmentTarget::World
		&& CueValues.GroundPlacement != EProject_JCombatGroundPlacement::None;
	FProject_JCombatCueGroundContact Contact;
	if (CueValues.bUseContactFrame)
	{
		Contact = GroundContact ? *GroundContact : ResolveCueGroundContact(CueValues);
		if (Contact.State != FProject_JCombatCueGroundContact::ContactFrame) return;
		const FTransform Frame(Contact.Normal.Rotation(), Contact.Point);
		auto Scale = CueValues.RelativeTransform.GetScale3D();
		Scale.X *= Contact.HeadingYaw / 1024.;
		CueValues.RelativeTransform = Frame.GetRelativeTransform(GetOwner()->GetActorTransform());
		CueValues.RelativeTransform.SetScale3D(Scale);
	}
	if (bGround)
	{
		Contact = GroundContact && GroundContact->State != FProject_JCombatCueGroundContact::Unset
			? *GroundContact : ResolveCueGroundContact(CueValues);
		if (Contact.State != FProject_JCombatCueGroundContact::HasSurface)
		{
			if (ProjectJCombatPresentationDebug::IsEnabled())
			{
				UE_LOG(LogProjectJCombatPresentation, Log, TEXT("[CombatVFX] No ground contact. Owner=%s Attack=%s Cue=%s Placement=%d State=%d"),
					*GetNameSafe(GetOwner()), *ActiveAttackTag.ToString(), *CueTag.ToString(), int32(CueValues.GroundPlacement), int32(Contact.State));
			}
			return;
		}
	}
	// Sound-only cues play through the budgeted audio bridge without occupying Niagara/mesh slots.
	if (!bHasVisual)
	{
		FVector AudioLoc = (CueValues.RelativeTransform * GetOwner()->GetActorTransform()).GetLocation();
		if (bGround) { AudioLoc = Contact.Point; }
		if (!CueValues.bLooping) { StartedCueTags.AddTag(CueTag); }
		USceneComponent* AudioAttach = nullptr;
		if (const AProject_JBaseCharacter* Character = Cast<AProject_JBaseCharacter>(GetOwner()))
		{
			if (CueValues.AttachmentTarget == EProject_JCombatVFXAttachmentTarget::Weapon)
			{
				if (UProject_JWeaponPresentationComponent* WeaponPresentation = GetCachedWeaponPresentation())
				{
					AudioAttach = WeaponPresentation->GetWeaponVFXAttachmentComponent(CueValues.AttachSocketName);
				}
			}
			else if (CueValues.AttachmentTarget == EProject_JCombatVFXAttachmentTarget::CharacterMesh)
			{
				AudioAttach = Character->GetMesh();
			}
		}
		PlayCueAudio(CueValues, AudioAttach, AudioLoc);
		return;
	}
	// GameplayWarning cues (boss telegraphs, danger zones) are never subject to remote cosmetic drop queues.
	const bool bRemoteBudget = ShouldBudgetRemoteSpawn(CueValues);
	if (bRemoteBudget && !CueValues.bLooping && Cast<AProject_JPlayerCharacter>(GetOwner()))
	{
		if (ProjectJCombatPresentationDebug::CVarOtherPlayerOptionalEffects.GetValueOnGameThread() == 0)
		{
			return;
		}
		const float MaxDistCm = ProjectJCombatPresentationDebug::CVarOtherPlayerMaxCueDistanceCm.GetValueOnGameThread();
		if (MaxDistCm > 0.0f && !ProjectJCombatPresentationDebug::IsWithinLocalViewDistance(GetWorld(), GetOwner()->GetActorLocation(), MaxDistCm))
		{
			StartedCueTags.AddTag(CueTag);
			return;
		}
	}
	if (const auto* Deferred = PendingLoopingCues.Find(CueTag);
		bRemoteBudget && !bBudgetGranted && Deferred && Deferred->bReadyForBudget && Deferred->AttackInstance == ActiveAttackInstance && Deferred->SystemPath == SystemPath)
	{
		// Recovery of this same desired loop cannot turn an admitted continuation
		// into an immediate warm spawn. Its one queued application consumes this flag.
		return;
	}
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TStrongObjectPtr<AActor> PinnedOwner(GetOwner());
	TStrongObjectPtr<UWorld> PinnedWorld(GetWorld());
	TStrongObjectPtr<UNiagaraSystem> PinnedSystem(CueValues.NiagaraSystem.Get());
	if (bMeshBurst ? !CueValues.WorldBurstMesh.IsValid() : !PinnedSystem.IsValid())
	{
		if (CueValues.bLooping)
		{
			if (!PendingLoopingCues.Contains(CueTag) && PendingLoopingCues.Num() >= MaxVisualAssetPaths) { return; }
			PendingLoopingCues.Add(CueTag, { SystemPath, ActiveAttackInstance });
			if (!EnsureVisualAsset(SystemPath, true)) { PendingLoopingCues.Remove(CueTag); }
		}
		else
		{
			// The authored instant has passed. Warm subsequent uses, never replay
			// this one-shot late or once more when prediction meets the multicast.
			StartedCueTags.AddTag(CueTag);
			EnsureVisualAsset(SystemPath, true, bMeshBurst);
			// Still play one-shot audio (or warm it) if the visual asset was cold on first cast.
			if (CueValues.HasAudioPayload() && CanAcceptPresentation())
			{
				FVector AudioLoc = (CueValues.RelativeTransform * PinnedOwner->GetActorTransform()).GetLocation();
				if (bGround) { AudioLoc = Contact.Point; }
				PlayCueAudio(CueValues, nullptr, AudioLoc);
			}
		}
		return;
	}
	if (CueValues.bLooping)
	{
		if (!PendingLoopingCues.Contains(CueTag) && PendingLoopingCues.Num() >= MaxVisualAssetPaths) { return; }
		// Keep the desired loop until spawn commits. StopCue called by a Niagara
		// callback can remove it and prevent this spawn from being published.
		PendingLoopingCues.Add(CueTag, { SystemPath, ActiveAttackInstance });
	}
	EnsureVisualAsset(SystemPath, true, bMeshBurst); // Cue demand may replace an unused warm lease.
	if (bRemoteBudget && !bBudgetGranted)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CombatPresentation_RemoteAdmission);
		if (CueValues.bLooping)
		{
			PendingLoopingCues.FindChecked(CueTag).bReadyForBudget = true;
			QueueReadyLoopApplications(); return;
		}
		// The instant is consumed even when denied. A later multicast/recovery must
		// not replay this one-shot once a new frame has replenished the world's credits.
		StartedCueTags.AddTag(CueTag);
		auto* Budget = GetWorld()->GetSubsystem<UProject_JPresentationBudgetSubsystem>();
		// Only subordinate one-shots compete for spare capacity. A particle-only
		// attack, a targeted ground cue or a sound must retain ordinary admission.
		const bool bSupporting = bAttackHasWorldBurst && !bMeshBurst && !bGround
			&& !CueValues.HasAudioPayload() && Cast<AProject_JPlayerCharacter>(GetOwner());
		if (!Budget || !Budget->TryAcquireOneShot(this, bSupporting)) { return; }
	}
	if (bMeshBurst)
	{
		StartedCueTags.AddTag(CueTag);
		ShowWorldBurst(CueValues);
		if (CueValues.HasAudioPayload())
		{
			PlayCueAudio(CueValues, nullptr, (CueValues.RelativeTransform * GetOwner()->GetActorTransform()).GetLocation());
		}
		return;
	}
	const uint32 SpawnRevision = VisualAssetRevision;
	const uint32 SpawnInstance = ActiveAttackInstance;
	const FGameplayTag SpawnAttack = ActiveAttackTag;
	USceneComponent* AttachComponent = nullptr;
	if (AProject_JBaseCharacter* Character = Cast<AProject_JBaseCharacter>(GetOwner()))
	{
		if (CueValues.AttachmentTarget == EProject_JCombatVFXAttachmentTarget::Weapon)
		{
			if (UProject_JWeaponPresentationComponent* WeaponPresentation = GetCachedWeaponPresentation())
			{
				AttachComponent = WeaponPresentation->GetWeaponVFXAttachmentComponent(CueValues.AttachSocketName);
			}
		}
		else if (CueValues.AttachmentTarget == EProject_JCombatVFXAttachmentTarget::CharacterMesh)
		{
			AttachComponent = Character->GetMesh();
		}
	}
	else if (ProjectJCombatPresentationDebug::IsEnabled())
	{
		UE_LOG(LogProjectJCombatPresentation, Warning, TEXT("[CombatVFX] Local spawn failed: owner is not AProject_JBaseCharacter. Owner=%s"), *GetNameSafe(GetOwner()));
	}


	TStrongObjectPtr<USceneComponent> PinnedAttachment(AttachComponent);
	// Claim before invoking Niagara, so a callback cannot recursively spawn the
	// same cue. A replaced generation is responsible for its own new claim.
	StartedCueTags.AddTag(CueTag);
	UNiagaraComponent* NiagaraComponent = nullptr;
	const ENCPoolMethod Pool = ProjectJCombatPresentationDebug::CVarPool.GetValueOnGameThread()
		? (CueValues.bLooping ? ENCPoolMethod::ManualRelease : ENCPoolMethod::AutoRelease) : ENCPoolMethod::None;
	// World cues have no live attachment from which Niagara can infer linkage.
	// Attached cues retain Niagara's dynamic linkage when the view target changes.
	const bool bForceLocalPlayerEffect = CueValues.AttachmentTarget == EProject_JCombatVFXAttachmentTarget::World
		&& ProjectJCombatPresentationDebug::IsLocallyViewedEffect(PinnedOwner->GetRootComponent());
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CombatPresentation_NiagaraAttempt);
	FFXSystemSpawnParameters SpawnParams;
	SpawnParams.WorldContextObject = PinnedWorld.Get();
	SpawnParams.SystemTemplate = PinnedSystem.Get();
	SpawnParams.bAutoDestroy = true;
	SpawnParams.bAutoActivate = false;
	SpawnParams.PoolingMethod = ToPSCPoolMethod(Pool);
	SpawnParams.bPreCullCheck = true;
	SpawnParams.bIsPlayerEffect = bForceLocalPlayerEffect;
	if (CueValues.AttachmentTarget == EProject_JCombatVFXAttachmentTarget::World)
	{
		FTransform SpawnTransform = CueValues.RelativeTransform * PinnedOwner->GetActorTransform();
		if (bGround)
		{
			SpawnTransform.SetLocation(Contact.Point);
			const FVector Heading = FRotator(0., FRotator::DecompressAxisFromShort(Contact.HeadingYaw), 0.).Vector();
			SpawnTransform.SetRotation(CueValues.GroundPathLengthCm > 0.f ? Heading.ToOrientationQuat() :
				FRotationMatrix::MakeFromZX(Contact.Normal, Heading).ToQuat());
		}
		SpawnParams.Location = SpawnTransform.GetLocation();
		SpawnParams.Rotation = SpawnTransform.Rotator();
		SpawnParams.Scale = SpawnTransform.GetScale3D();
		NiagaraComponent = UNiagaraFunctionLibrary::SpawnSystemAtLocationWithParams(SpawnParams);
	}
	else if (AttachComponent)
	{
		SpawnParams.AttachToComponent = AttachComponent;
		SpawnParams.AttachPointName = CueValues.AttachSocketName;
		SpawnParams.Location = CueValues.RelativeTransform.GetLocation();
		if (!CueValues.BladeBaseSocket.IsNone() && PinnedAttachment->DoesSocketExist(CueValues.BladeBaseSocket)
			&& PinnedAttachment->DoesSocketExist(CueValues.AttachSocketName))
		{
			const auto* Player = Cast<AProject_JPlayerCharacter>(PinnedOwner.Get());
			const auto* Style = Player ? Player->GetCombatStyleDefinition() : nullptr;
			const auto* Set = Style ? Style->GetRuntimeAttackSet() : nullptr;
			const auto* Attack = Set ? Set->FindAttack(SpawnAttack) : nullptr;
			if (Attack && Attack->HitSpec.SlashReachCm > 0.f)
			{
				const FTransform Tip = PinnedAttachment->GetSocketTransform(CueValues.AttachSocketName);
				const FVector Axis = (Tip.GetLocation() - PinnedAttachment->GetSocketLocation(CueValues.BladeBaseSocket)).GetSafeNormal();
				SpawnParams.Location += Tip.InverseTransformVector(Axis * Attack->HitSpec.SlashReachCm);
			}
		}
		SpawnParams.Rotation = CueValues.RelativeTransform.Rotator();
		SpawnParams.Scale = CueValues.RelativeTransform.GetScale3D();
		SpawnParams.LocationType = EAttachLocation::KeepRelativeOffset;
		NiagaraComponent = UNiagaraFunctionLibrary::SpawnSystemAttachedWithParams(SpawnParams);
	}
	else if (ProjectJCombatPresentationDebug::IsEnabled())
	{
		UE_LOG(LogProjectJCombatPresentation, Warning, TEXT("[CombatVFX] Local spawn failed: no attachment component. Target=%d Socket=%s Owner=%s"),
			static_cast<int32>(CueValues.AttachmentTarget), *CueValues.AttachSocketName.ToString(), *GetNameSafe(GetOwner()));
	}

	TStrongObjectPtr<UNiagaraComponent> PinnedCue(NiagaraComponent);
	const auto IsCurrentSpawn = [&]()
	{
		const FPendingLoop* Desired = PendingLoopingCues.Find(CueTag);
		return CanAcceptPresentation() && GetOwner() == PinnedOwner.Get() && GetWorld() == PinnedWorld.Get()
			&& VisualAssetRevision == SpawnRevision && ActiveAttackInstance == SpawnInstance && ActiveAttackTag == SpawnAttack
			&& (!CueValues.bLooping || (Desired && Desired->AttackInstance == SpawnInstance && Desired->SystemPath == SystemPath));
	};
	bool bActivationAttempted = false;
	if (IsValid(NiagaraComponent) && IsCurrentSpawn())
	{
		// Pool reuse does not reset this flag or User.OpacityScale. Set both directions before any
		// activation; attached cues always clear force and use live attachment linkage.
		NiagaraComponent->SetForceLocalPlayerEffect(bForceLocalPlayerEffect);
		ProjectJGroundPath::ResetIfUsed(*NiagaraComponent);
		if (bGround)
		{
			auto* Hit = GetCachedHitValidation();
			const auto* Attack = Hit ? Hit->GetActiveAttackDefinition() : nullptr;
			const bool bCurrentAttack = Attack && Attack->AttackTag == SpawnAttack;
			// Remote presentation may arrive without a local validation window.
			if (!bCurrentAttack)
			{
				const auto* Player = Cast<AProject_JPlayerCharacter>(PinnedOwner.Get());
				const auto* Style = Player ? Player->GetCombatStyleDefinition() : nullptr;
				const auto* Set = Style ? Style->GetRuntimeAttackSet() : nullptr;
				Attack = Set ? Set->FindAttack(SpawnAttack) : nullptr;
			}
			const auto* Spec = Attack && Attack->GroundStrike.Placement != EProject_JCombatGroundPlacement::None
				? &Attack->GroundStrike : nullptr;
			auto* Surface = CueValues.SurfaceRadiance.A > 0.f && !CueValues.bLooping && !ActiveWarningCues.HasTagExact(CueTag) &&
				ProjectJCombatPresentationDebug::IsWithinLocalViewDistance(PinnedWorld.Get(), SpawnParams.Location, 1500.f)
				? PinnedWorld->GetSubsystem<UProject_JCombatSurfaceSubsystem>() : nullptr;
			FLinearColor Response = CueValues.SurfaceRadiance;
			Response.A *= GetCueOpacityMultiplier(CueTag);
			if (CueValues.GroundPathLengthCm > 0.f)
			{
				const FVector Heading = SpawnParams.Rotation.Vector();
				const auto* Cached = bCurrentAttack && Spec && PinnedOwner->HasAuthority() ? Hit->GetGroundPath() : nullptr;
				const auto Local = Cached ? ProjectJGroundPath::FSurfacePath{} :
					ProjectJGroundPath::Sample(*PinnedOwner, SpawnParams.Location, Heading, CueValues.GroundPathLengthCm);
				const auto& Path = Cached ? *Cached : Local;
				ProjectJGroundPath::Apply(*NiagaraComponent, SpawnParams.Location, Heading, Path);
				if (Surface) Surface->Wave(*PinnedOwner, *NiagaraComponent, Path, Spec ? Spec->RadiusCm : 74.f, Response);
			}
			else if (Surface)
			{
				Surface->Burst(*PinnedOwner, *NiagaraComponent, SpawnParams.Location, Contact.Normal,
					Spec ? Spec->RadiusCm : FMath::Clamp(float(SpawnParams.Scale.X)*210.f,60.f,360.f),
					Spec ? Spec->SpreadSeconds : .42f, Response);
			}
		}
		// Some authored ribbons expose RGB as a Niagara vec3. A LinearColor of
		// the same name creates a different parameter and leaves the source tint in use.
		const auto& Exposed = PinnedSystem->GetExposedParameters();
		for (const auto& Entry : CueValues.ColorOverrides)
		{
			if (Exposed.IndexOf(FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), Entry.Key)) != INDEX_NONE)
				NiagaraComponent->SetVariableLinearColor(Entry.Key, Entry.Value);
			else if (Exposed.IndexOf(FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), Entry.Key)) != INDEX_NONE)
				NiagaraComponent->SetVariableVec3(Entry.Key, FVector(Entry.Value.R, Entry.Value.G, Entry.Value.B));
		}
		for (const auto& Entry : CueValues.FloatOverrides)
			NiagaraComponent->SetVariableFloat(Entry.Key, Entry.Value);
		static const FNiagaraVariableBase OpacityParameter(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.OpacityScale"));
		const auto AuthoredOpacity = PinnedSystem->GetExposedParameters().GetParameterOptionalValue<float>(OpacityParameter);
		if (AuthoredOpacity.IsSet())
		{
			NiagaraComponent->SetVariableFloat(OpacityParameter.GetName(), AuthoredOpacity.GetValue() * GetCueOpacityMultiplier(CueTag));
		}
		if (IsValid(NiagaraComponent) && IsCurrentSpawn())
		{
			bActivationAttempted = true;
			NiagaraComponent->Activate(true);
		}
	}

	if (!IsCurrentSpawn() || (NiagaraComponent && !IsValid(NiagaraComponent)))
	{
		if (CueValues.bLooping && VisualAssetRevision == SpawnRevision && ActiveAttackInstance == SpawnInstance)
		{
			StartedCueTags.RemoveTag(CueTag);
		}
		if (!bActivationAttempted && IsValid(NiagaraComponent) && !NiagaraComponent->IsActive()
			&& NiagaraComponent->PoolingMethod == ENCPoolMethod::AutoRelease)
		{
			// An unactivated AutoRelease cue is already fully complete, so
			// Deactivate cannot trigger its normal completion-based pool return.
			if (FNiagaraWorldManager* Manager = FNiagaraWorldManager::Get(PinnedWorld.Get()))
			{
				Manager->GetComponentPool()->ReclaimWorldParticleSystem(NiagaraComponent);
			}
			else { NiagaraComponent->DestroyComponent(); }
		}
		else if (IsValid(NiagaraComponent) && NiagaraComponent->PoolingMethod != ENCPoolMethod::FreeInPool)
		{
			// Activate can synchronously retire this cue before it is registered.
			// Keep the last trail points at the strike even on that cancellation path.
			ProjectJCombatPresentationDebug::StopComponent(NiagaraComponent,
				CueValues.bDestroyImmediatelyOnStop, CueValues.bFinishTrailInPlace);
		}
		return;
	}
	if (CueValues.bLooping)
	{
		PendingLoopingCues.Remove(CueTag); StartedCueTags.RemoveTag(CueTag);
		if (PendingLoopingCues.IsEmpty()) { CancelReadyLoopApplications(); }
	}

	if (ProjectJCombatPresentationDebug::IsEnabled())
	{
		if (NiagaraComponent)
		{
			UE_LOG(LogProjectJCombatPresentation, Log,
				TEXT("[CombatVFX] Niagara spawned. System=%s Target=%d Socket=%s AttachComponent=%s"),
				*CueValues.NiagaraSystem.ToSoftObjectPath().ToString(), static_cast<int32>(CueValues.AttachmentTarget),
				*CueValues.AttachSocketName.ToString(), *GetNameSafe(AttachComponent));
		}
		else
		{
			UE_LOG(LogProjectJCombatPresentation, Warning,
				TEXT("[CombatVFX] Niagara spawn returned null. System=%s Target=%d Socket=%s AttachComponent=%s"),
				*CueValues.NiagaraSystem.ToSoftObjectPath().ToString(), static_cast<int32>(CueValues.AttachmentTarget),
				*CueValues.AttachSocketName.ToString(), *GetNameSafe(AttachComponent));
		}
	}

	if (CueValues.bLooping && NiagaraComponent)
	{
		ActiveLoopingCues.Add(CueTag, NiagaraComponent);
		if (CueValues.bFinishTrailInPlace)
		{
			AttachedTrailTags.AddTag(CueTag);
			WatchTrailMotion();
		}
		if (CueValues.bDestroyImmediatelyOnStop)
		{
			ImmediateDestroyCueTags.AddTag(CueTag);
		}
	}
	if (NiagaraComponent && !CueValues.bLooping)
	{
		StartedCueTags.AddTag(CueTag);
	}
	// A successful loop has already moved from PendingLoopingCues to the live map.
	// IsCurrentSpawn checks the pending lease and is only valid before that handoff.
	if (NiagaraComponent && (CueValues.EchoSpacingCm > 0.f || CueValues.EnergyRadiusCm > 0.f) &&
		!ActiveWarningCues.HasTagExact(CueTag) &&
		(!CueValues.bLooping || ActiveLoopingCues.FindRef(CueTag) == NiagaraComponent))
	{
		if (auto* Details = PinnedWorld->GetSubsystem<UProject_JCombatSurfaceSubsystem>())
		{
			FLinearColor Color = CueValues.SurfaceRadiance;
			Color.A *= GetCueOpacityMultiplier(CueTag);
			if (CueValues.EchoSpacingCm > 0.f)
				Details->Follow(*PinnedOwner, *NiagaraComponent, CueValues.EchoSpacingCm, Color, CueValues.VanishSpeedCmPerSec, CueValues.bDirectionalWake);
			else
				Details->Release(*PinnedOwner, NiagaraComponent->GetComponentLocation(), CueValues.EnergyRadiusCm, Color,
					bGround ? &Contact.Normal : nullptr, CueValues.bSurfaceOnlyRelease);
		}
	}
	const bool bAudioStillCurrent = CanAcceptPresentation() && GetOwner() == PinnedOwner.Get() && GetWorld() == PinnedWorld.Get()
		&& VisualAssetRevision == SpawnRevision && ActiveAttackInstance == SpawnInstance && ActiveAttackTag == SpawnAttack;
	if (CueValues.HasAudioPayload() && bAudioStillCurrent)
	{
		const FVector AudioLoc = CueValues.AttachmentTarget == EProject_JCombatVFXAttachmentTarget::World
			? SpawnParams.Location
			: (PinnedAttachment.IsValid() ? PinnedAttachment->GetSocketLocation(CueValues.AttachSocketName) : PinnedOwner->GetActorLocation());
		PlayCueAudio(CueValues, PinnedAttachment.Get(), AudioLoc);
	}
}

namespace
{
	TAutoConsoleVariable<int32> CVarGPUWorldBursts(TEXT("ProjectJ.Combat.Presentation.GPUWorldBursts"), 0,
		TEXT("Group distant, admitted player mesh bursts by cell and exact material parameters."));

	UStaticMeshComponent* MakeWorldBurst(AActor* Owner)
	{
		auto* Burst = NewObject<UStaticMeshComponent>(Owner, NAME_None, RF_Transient);
		Burst->SetMobility(EComponentMobility::Movable);
		Burst->SetCanEverAffectNavigation(false);
		Burst->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Burst->SetGenerateOverlapEvents(false);
		Burst->SetCastShadow(false);
		Burst->SetAbsolute(true, true, true);
		Burst->SetVisibility(false);
		return Burst;
	}
}

void UProject_JCombatPresentationComponent::ShowWorldBurst(const FProject_JCombatVFXCueDefinition& Cue)
{
	UStaticMesh* Mesh = Cue.WorldBurstMesh.Get();
	if (!Mesh || !CanAcceptPresentation() || !FMath::IsFinite(Cue.BurstSeconds)) { return; }
	FTransform Frame = GetOwner()->GetActorTransform();
	FTransform Stroke = Cue.RelativeTransform;
	if (Cue.SampledBladeLengthCm > 0.f)
	{
		const auto* Character = Cast<AProject_JBaseCharacter>(GetOwner());
		if (!Character || !IsValid(Character->GetMesh())) { return; }
		// Snapshot the displayed frame, including proxy smoothing. The sampled stroke
		// owns its direction even when a remote montage or an LOD pose is late.
		Frame = Character->GetMesh()->GetComponentTransform();
		// A detached stroke keeps the authored contact envelope across cosmetic weapon skins.
	}
	int32 Slot = 0;
	const auto Active = [this](int32 Index)
	{
		return BurstGroups[Index].IsValid() || (IsValid(WorldBursts[Index]) && WorldBursts[Index]->IsRegistered());
	};
	if (Active(0) || Active(1))
	{
		const APawn* Pawn = Cast<APawn>(GetOwner());
		if ((Pawn && Pawn->IsLocallyViewed()) || ProjectJCombatPresentationDebug::IsWithinLocalViewDistance(
			GetWorld(), Frame.GetLocation(), 1500.f))
		{
			// Prefer an idle slot. With three overlapping swings replace the oldest.
			Slot = !Active(0) ? 0 : (!Active(1) ? 1 : 1 - LatestWorldBurst);
		}
		else if (Active(1))
		{
			GetWorld()->GetTimerManager().ClearTimer(WorldBurstExpiry[1]);
			HideWorldBurst(1);
		}
	}
	LatestWorldBurst = Slot;
	const float Duration = FMath::Clamp(Cue.BurstSeconds, .05f, FProject_JCombatVFXCueDefinition::MaxBurstSeconds);
	FTransform Released = Stroke * Frame;
	const float Opacity = GetCueOpacityMultiplier(Cue.CueTag);
	const bool bTryGroup = CVarGPUWorldBursts.GetValueOnGameThread() != 0 && GetNetMode() == NM_Client &&
		GetOwner()->IsA<AProject_JPlayerCharacter>() && GetOwner()->GetLocalRole() == ROLE_SimulatedProxy &&
		ShouldBudgetRemoteSpawn(Cue);
	const bool bNear = (Cue.SampledBladeLengthCm > 0.f || bTryGroup) &&
		ProjectJCombatPresentationDebug::IsWithinLocalViewDistance(GetWorld(), Released.GetLocation(), 1500.f);
	if (Cue.SampledBladeLengthCm > 0.f && bNear)
		Released.AddToTranslation(FVector(0,0,ProjectJGroundPath::BladeClearance(*GetOwner(), *Mesh, Released)));
	if (BurstInstances[Slot].IsValid()) HideWorldBurst(Slot);
	auto* Budget = bTryGroup && !bNear ? GetWorld()->GetSubsystem<UProject_JPresentationBudgetSubsystem>() : nullptr;
	auto& WorldBurst = WorldBursts[Slot];
	if (Budget && Budget->TryInstanceBurst(Mesh, Released, Duration, Opacity, BurstGroups[Slot], BurstInstances[Slot]))
	{
		if (IsValid(WorldBurst) && WorldBurst->IsRegistered()) WorldBurst->UnregisterComponent();
	}
	else
	{
		if (!IsValid(WorldBurst)) WorldBurst = MakeWorldBurst(GetOwner());
		WorldBurst->SetStaticMesh(Mesh);
		WorldBurst->SetWorldTransform(Released);
		WorldBurst->SetCustomPrimitiveDataVector3(0, FVector(GetWorld()->GetTimeSeconds(), Duration, Opacity));
		WorldBurst->SetVisibility(true);
		if (!WorldBurst->IsRegistered()) WorldBurst->RegisterComponent();
	}
	if (bNear && Cue.SurfaceRadiance.A > 0.f && Cue.SampledBladeLengthCm > 0.f && !ActiveWarningCues.HasTagExact(Cue.CueTag))
	{
		if (auto* Surface = GetWorld()->GetSubsystem<UProject_JCombatSurfaceSubsystem>())
		{
			FLinearColor Response = Cue.SurfaceRadiance;
			Response.A *= Opacity;
			Surface->Sweep(*GetOwner(), *Mesh, Released, Duration, Response);
		}
	}
	GetWorld()->GetTimerManager().SetTimer(WorldBurstExpiry[Slot],
		FTimerDelegate::CreateUObject(this, &ThisClass::HideWorldBurst, Slot), Duration, false);
}

void UProject_JCombatPresentationComponent::HideWorldBurst(int32 Slot)
{
	if (BurstInstances[Slot].IsValid())
	{
		if (auto* Budget = GetWorld() ? GetWorld()->GetSubsystem<UProject_JPresentationBudgetSubsystem>() : nullptr)
			Budget->ReleaseBurst(BurstGroups[Slot], BurstInstances[Slot]);
		BurstInstances[Slot] = {};
		BurstGroups[Slot].Reset();
	}
	auto& WorldBurst = WorldBursts[Slot];
	if (IsValid(WorldBurst))
	{
		WorldBurst->SetVisibility(false);
		// Exclude the old world location from actor bounds after the player moves away.
		WorldBurst->UnregisterComponent();
	}
}

void UProject_JCombatPresentationComponent::StopCue(const FGameplayTag CueTag)
{
	if (!CanAcceptPresentation()) { return; }
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TStrongObjectPtr<AActor> PinnedOwner(GetOwner());
	TWeakObjectPtr<UWorld> OriginalWorld(GetWorld());
	for (auto It = CueLeases.CreateIterator(); It; ++It)
    {
        if (It.Value() == CueTag) { WarningCueLeases.Remove(It.Key()); It.RemoveCurrent(); }
    }
    EndWarningCue(CueTag);
    if (!CanAcceptPresentation()) { return; }
	if (PinnedOwner->HasAuthority())
	{
		const uint32 Instance = ActiveAttackInstance;
		const FGameplayTag Attack = ActiveAttackTag;
		const int32 Revision = ReplicatedPresentationState.Revision;
		// Remove only the old desire before Niagara can reenter. A callback that
		// starts another cue publishes a snapshot already missing this old loop.
		const bool bWasActiveLoop = ReplicatedPresentationState.ActiveLoopingCueTags.HasTagExact(CueTag);
		ReplicatedPresentationState.ActiveLoopingCueTags.RemoveTag(CueTag);
		StopCueLocal(CueTag);
		if (!CanAcceptPresentation() || GetOwner() != PinnedOwner.Get() || GetWorld() != OriginalWorld.Get() ||
			!PinnedOwner->HasAuthority() || ActiveAttackInstance != Instance || ActiveAttackTag != Attack ||
			ReplicatedPresentationState.Revision != Revision) { return; }
		if (bWasActiveLoop)
		{
			PublishRecoveryState();
			MulticastPlayPresentationCue(Attack, CueTag, false, ++NextPresentationEventOrder, Instance, ReplicatedPresentationState, {});
		}
		return;
	}
	StopCueLocal(CueTag);
}

void UProject_JCombatPresentationComponent::WatchTrailMotion()
{
	if (TrailMotionHandle.IsValid()) { return; }
	const auto* Character = Cast<AProject_JBaseCharacter>(GetOwner());
	USceneComponent* Source = Character ? Character->GetMesh() : GetOwner()->GetRootComponent();
	if (!IsValid(Source)) { return; }
	TrailFrame = Source;
	LastTrailFrame = Source->GetComponentTransform();
	LastTrailUpdate = GetWorld()->GetTimeSeconds();
	RapidTurnDegrees = 0.;
	// Observe only the displayed frame during a live trail. Blade animation
	// itself may rotate very fast and must not trip this guard.
	TrailMotionHandle = Source->TransformUpdated.AddWeakLambda(this,
		[this](USceneComponent* Updated, EUpdateTransformFlags, ETeleportType)
		{
			UWorld* World = GetWorld();
			if (!IsValid(Updated) || !World || World->bIsTearingDown) { return; }
			const FTransform Current = Updated->GetComponentTransform();
			const double Now = World->GetTimeSeconds();
			const double Angle = FMath::RadiansToDegrees(Current.GetRotation().AngularDistance(LastTrailFrame.GetRotation()));
			const bool bJump = FVector::DistSquared(Current.GetLocation(), LastTrailFrame.GetLocation()) > 10000.;
			RapidTurnDegrees = FMath::Max(0., RapidTurnDegrees - 720. * FMath::Max(0., Now - LastTrailUpdate)) + Angle;
			LastTrailUpdate = Now;
			LastTrailFrame = Current;
			if (!bJump && RapidTurnDegrees < 55.) { return; }
			// Before child transforms propagate, finish the old line. Do not
			// change replicated cues or melee state for a viewer-local correction.
			const auto Previous = AttachedTrailTags;
			const uint32 Instance = ActiveAttackInstance;
			for (const FGameplayTag Tag : Previous)
			{
				if (Instance != ActiveAttackInstance) { break; }
				StopCueLocal(Tag, bJump);
			}
		});
}

void UProject_JCombatPresentationComponent::UnwatchTrailMotion()
{
	if (TrailFrame.IsValid()) { TrailFrame->TransformUpdated.Remove(TrailMotionHandle); }
	TrailFrame.Reset();
	TrailMotionHandle.Reset();
}

void UProject_JCombatPresentationComponent::StopCueLocal(const FGameplayTag CueTag, bool bForceImmediate)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CombatVFX_StopCueLocal);
	PendingLoopingCues.Remove(CueTag);
	if (PendingLoopingCues.IsEmpty()) { CancelReadyLoopApplications(); }
	StopCueAudio(CueTag);
	if (TObjectPtr<UNiagaraComponent>* ActiveComponent = ActiveLoopingCues.Find(CueTag))
	{
		TStrongObjectPtr<UNiagaraComponent> Previous(ActiveComponent->Get());
		const bool bImmediate = bForceImmediate || ImmediateDestroyCueTags.HasTagExact(CueTag);
		const bool bTrail = AttachedTrailTags.HasTagExact(CueTag);
		AttachedTrailTags.RemoveTag(CueTag);
		if (bTrail && AttachedTrailTags.IsEmpty()) { UnwatchTrailMotion(); }
		ActiveLoopingCues.Remove(CueTag);
		ImmediateDestroyCueTags.RemoveTag(CueTag);
		if (UWorld* World = GetWorld())
			if (auto* Details = World->GetSubsystem<UProject_JCombatSurfaceSubsystem>()) Details->EndFollow(Previous.Get());
		ProjectJCombatPresentationDebug::StopComponent(Previous.Get(), bImmediate, bTrail);
	}
}

void UProject_JCombatPresentationComponent::RefreshPresentation()
{
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	const uint32 Revision = ResetVisualAssetLeases();
	// Sets are resolved on demand, but an equipped visual/style change must never
	// leave a loop attached to a destroyed weapon actor.
	StopAllCues(true); // Optional profile/style arrival cannot erase an active producer-owned warning.
	if (CanAcceptPresentation() && VisualAssetRevision == Revision) { PreloadVisualAssets(); }
}

void UProject_JCombatPresentationComponent::GatherPresentationSets(FPresentationSets& Sets) const
{
	const auto* Character = Cast<AProject_JBaseCharacter>(GetOwner());
	const auto* Player = Cast<AProject_JPlayerCharacter>(Character);
	if (!Character) { return; }
	if (!Player && BasePresentationSet) { Sets.Add(BasePresentationSet); }
	if (const auto* Style = Player ? Player->GetCombatStyleDefinition() : nullptr)
	{
		if (Style->CombatPresentationSet) { Sets.Add(Style->CombatPresentationSet); }
	}
	TArray<const UProject_JCharacterAdvancementDefinition*> ActiveAdvancements;
	Character->GetActiveAdvancementDefinitions(ActiveAdvancements);
	for (const auto* Advancement : ActiveAdvancements)
	{
		if (Advancement && Advancement->CombatPresentationOverrideSet)
		{
			Sets.Add(Advancement->CombatPresentationOverrideSet);
		}
	}
	if (const auto* Weapon = Player ? Player->GetCurrentWeaponPresentationProfile() : nullptr)
	{
		if (Weapon->CosmeticPresentationOverrideSet) { Sets.Add(Weapon->CosmeticPresentationOverrideSet); }
	}
}

const FProject_JCombatVFXCueDefinition* UProject_JCombatPresentationComponent::ResolveCue(const FGameplayTag CueTag) const
{
	return ResolveCueForAttack(ActiveAttackTag, CueTag);
}

FProject_JCombatCueGroundContact UProject_JCombatPresentationComponent::ResolveCueGroundContact(
	const FProject_JCombatVFXCueDefinition& Cue) const
{
	if (Cue.bUseContactFrame)
	{
		FProject_JCombatCueGroundContact Result;
		auto* Hit = GetCachedHitValidation();
		const auto* Attack = Hit ? Hit->GetActiveAttackDefinition() : nullptr;
		if (Attack && Attack->AttackTag == ActiveAttackTag)
		{
			const FTransform World = Cue.RelativeTransform * Hit->GetContactFrame();
			Result.State = FProject_JCombatCueGroundContact::ContactFrame;
			Result.Point = World.GetLocation();
			// ContactFrame uses Normal for heading and the spare 16 bits for longitudinal stretch.
			Result.Normal = World.GetUnitAxis(EAxis::X);
			Result.HeadingYaw = FMath::Clamp(FMath::RoundToInt(Hit->GetContactFrame().GetScale3D().X * 1024.),1,65535);
		}
		return Result;
	}
	if (Cue.GroundPlacement != EProject_JCombatGroundPlacement::None && GetOwner())
	{
		if (auto* Hit = GetCachedHitValidation())
		{
			const auto* Attack = Hit->GetActiveAttackDefinition();
			if (Attack && Attack->AttackTag == ActiveAttackTag && Attack->GroundStrike.Placement == Cue.GroundPlacement)
				return Hit->GetGroundContact();
		}
	}
	if (Cue.GroundPlacement == EProject_JCombatGroundPlacement::LockedCameraCenter)
	{
		for (const auto& Entry : LockedAttackGrounds)
		{
			if (Entry.Key.MatchesTagExact(Cue.CueTag) && Entry.Value.State != FProject_JCombatCueGroundContact::Unset)
			{
				return Entry.Value;
			}
		}
	}
	return GetOwner() ? ResolveGroundContact(*GetOwner(), Cue) : FProject_JCombatCueGroundContact{};
}

const FProject_JCombatVFXCueDefinition* UProject_JCombatPresentationComponent::ResolveCueForAttack(
	const FGameplayTag AttackTag, const FGameplayTag CueTag) const
{
	if (!AttackTag.IsValid()) { return nullptr; }
	FPresentationSets Sets;
	GatherPresentationSets(Sets);
	const FProject_JCombatVFXCueDefinition* Resolved = nullptr;
	for (const auto* Set : Sets)
	{
		if (const auto* Profile = Set->FindProfile(AttackTag))
		{
			if (const auto* Cue = Profile->FindCue(CueTag)) { Resolved = Cue; }
		}
	}
	return Resolved;
}

uint32 UProject_JCombatPresentationComponent::ResetVisualAssetLeases()
{
	for (int32 Slot = 0; Slot < UE_ARRAY_COUNT(WorldBursts); ++Slot)
	{
		if (GetWorld()) { GetWorld()->GetTimerManager().ClearTimer(WorldBurstExpiry[Slot]); }
		if (BurstInstances[Slot].IsValid()) HideWorldBurst(Slot);
		if (IsValid(WorldBursts[Slot])) { WorldBursts[Slot]->DestroyComponent(); }
		WorldBursts[Slot] = nullptr;
	}
	const uint32 Revision = ++VisualAssetRevision;
	CancelReadyLoopApplications();
	const auto Previous = MoveTemp(VisualAssetLeases);
	PrefetchOnlyPaths.Reset();
	PendingLoopingCues.Reset();
	PendingLoopingAudio.Reset();
	if (auto* Assets = GetWorld() ? GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>() : nullptr)
	{
		TStrongObjectPtr<UProject_JVisualAssetSubsystem> PinnedAssets(Assets);
		for (const auto& Pair : Previous) { Assets->Release(Pair.Value); }
	}
	return Revision;
}

bool UProject_JCombatPresentationComponent::EnsureVisualAsset(const FSoftObjectPath& Path, bool bAtCue, bool bExpectMesh, bool bAudio,
	TConstArrayView<FSoftObjectPath> ProtectedPaths)
{
	if (!CanAcceptPresentation() || GetNetMode() == NM_DedicatedServer || !Path.IsValid()
		|| (bAudio ? !Project_J::Audio::FindBudgetService(GetOwner()) : !FApp::CanEverRender())) { return false; }
	if (VisualAssetLeases.Contains(Path))
	{
		if (bAtCue) { PrefetchOnlyPaths.Remove(Path); }
		return true;
	}
	auto* Assets = GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>();
	if (!Assets) { return false; }
	const uint32 Revision = VisualAssetRevision;
	if (VisualAssetLeases.Num() >= MaxVisualAssetPaths)
	{
		if (!bAtCue) { return false; }
		// An actual cue can displace unused prewarming, then an idle earlier cue.
		// Already-playing/pending loops keep their residency and admission priority.
		const auto InUse = [this, ProtectedPaths](const FSoftObjectPath& Candidate)
		{
			if (ProtectedPaths.Contains(Candidate)) { return true; }
			for (const auto& Pending : PendingLoopingCues)
			{
				if (Pending.Value.SystemPath == Candidate) { return true; }
			}
			for (const auto& Pending : PendingLoopingAudio)
			{
				if (Pending.Value.SystemPath == Candidate) { return true; }
			}
			for (const auto& Loop : ActiveLoopingCues)
			{
				if (IsValid(Loop.Value) && FSoftObjectPath(Loop.Value->GetAsset()) == Candidate) { return true; }
			}
			for (const auto& Audio : ActiveLoopingAudio)
			{
				if (UAudioComponent* Comp = Audio.Value.Get(); IsValid(Comp) && FSoftObjectPath(Comp->GetSound()) == Candidate) { return true; }
			}
			return false;
		};
		FSoftObjectPath Victim;
		for (const auto& Candidate : PrefetchOnlyPaths)
		{
			if (!InUse(Candidate)) { Victim = Candidate; break; }
		}
		if (!Victim.IsValid())
		{
			for (const auto& Candidate : VisualAssetLeases)
			{
				if (!InUse(Candidate.Key)) { Victim = Candidate.Key; break; }
			}
		}
		if (!Victim.IsValid()) { return false; }
		uint64 Token = 0;
		VisualAssetLeases.RemoveAndCopyValue(Victim, Token);
		PrefetchOnlyPaths.Remove(Victim);
		TStrongObjectPtr<ThisClass> PinnedThis(this);
		TStrongObjectPtr<UProject_JVisualAssetSubsystem> PinnedAssets(Assets);
		Assets->Release(Token);
		if (!CanAcceptPresentation() || VisualAssetRevision != Revision) { return false; }
	}
	TWeakObjectPtr<ThisClass> WeakThis(this);
	const uint64 Token = Assets->Request(this, Path, [WeakThis, Path, Revision, bExpectMesh](UObject* Asset)
	{
		if (auto* Self = WeakThis.Get()) { Self->OnVisualAssetReady(Path, Revision, Asset, bExpectMesh); }
	});
	// The shared subsystem delivers only from its bounded GT tick, never inline.
	if (Token)
	{
		VisualAssetLeases.Add(Path, Token);
		if (!bAtCue) { PrefetchOnlyPaths.Add(Path); }
	}
	return Token != 0;
}

void UProject_JCombatPresentationComponent::PreloadVisualAssets()
{
	if (!CanAcceptPresentation() || GetNetMode() == NM_DedicatedServer) { return; }
	const bool bPreloadVisuals = FApp::CanEverRender();
	const bool bPreloadAudio = Project_J::Audio::FindBudgetService(GetOwner()) != nullptr;
	if (!bPreloadVisuals && !bPreloadAudio) { return; }
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CombatPresentation_Prefetch);
	const auto* Player = Cast<AProject_JPlayerCharacter>(GetOwner());
	if (Player && bPreloadVisuals)
	{
		// Equipment and effects share one FIFO. Admit the equipped class before
		// speculative cues, without moving the actual swap ahead of cue retirement.
		if (auto* Weapon = GetCachedWeaponPresentation()) { Weapon->PreloadEquippedClass(); }
	}
	const bool bRemote = Player && !Player->IsLocallyViewed() &&
		!ProjectJ::Animation::IsLocalPlayerAvatar(Player);
	auto* Assets = bRemote ? GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>() : nullptr;
	TSet<FSoftObjectPath, DefaultKeyFuncs<FSoftObjectPath>, TInlineSetAllocator<16>> Visited;
	const auto Warm = [&](const FSoftObjectPath& Path, bool bMesh, bool bAudio)
	{
		// Several attacks often resolve to the same payload. Deduplicate even
		// when admission declines it. Live cues still acquire their own lease.
		bool bSeen = false;
		Visited.Add(Path, &bSeen);
		if (!bSeen && (!Assets || Assets->AllowRemotePrefetch(Path)))
			EnsureVisualAsset(Path, false, bMesh, bAudio);
	};
	FPresentationSets Sets;
	GatherPresentationSets(Sets);
	int32 Profiles = 0, Cues = 0;
	TMap<FGameplayTag, FGameplayTagContainer> SeenCuesByAttack;
	// Later overrides get first admission. Limits apply to cosmetic prewarming,
	// not gameplay catalog validity; an unvisited cue can request at use time.
	for (int32 Index = Sets.Num() - 1; Index >= 0; --Index)
	{
		TSet<FGameplayTag> SeenAttacksInSet;
		for (const auto& Entry : Sets[Index]->AttackPresentations)
		{
			if (++Profiles > MaxPrefetchProfiles) { return; }
			// FindProfile selects the first matching entry, including an empty one.
			if (SeenAttacksInSet.Contains(Entry.AttackTag)) { continue; }
			SeenAttacksInSet.Add(Entry.AttackTag);
			if (!Entry.Profile) { continue; }
			auto& SeenCues = SeenCuesByAttack.FindOrAdd(Entry.AttackTag);
			for (const auto& Cue : Entry.Profile->Cues)
			{
				if (++Cues > MaxPrefetchCueVisits || VisualAssetLeases.Num() >= MaxVisualAssetPaths) { return; }
				if (!Cue.CueTag.IsValid() || SeenCues.HasTagExact(Cue.CueTag)) { continue; }
				// A winning empty cue intentionally suppresses a lower set's payload.
				SeenCues.AddTag(Cue.CueTag);
				if (bPreloadVisuals && !Cue.PayloadPath().IsNull())
				{
					Warm(Cue.PayloadPath(), Cue.NiagaraSystem.IsNull(), false);
				}
				if (bPreloadAudio && !Cue.Sound.IsNull() && VisualAssetLeases.Num() < MaxVisualAssetPaths)
				{
					Warm(Cue.SoundPath(), false, true);
				}
			}
		}
	}
}

void UProject_JCombatPresentationComponent::OnVisualAssetReady(const FSoftObjectPath& Path, uint32 Revision, UObject* Asset, bool bExpectMesh)
{
	check(IsInGameThread());
	if (!CanAcceptPresentation() || VisualAssetRevision != Revision || !VisualAssetLeases.Contains(Path)) { return; }
	if (auto* Mesh = Cast<UStaticMesh>(Asset); bExpectMesh && IsValid(Mesh))
	{
		// Precache the shared material before the local player's short first swing.
		auto& WorldBurst = WorldBursts[0];
		const auto* Pawn = Cast<APawn>(GetOwner());
		if (!IsValid(WorldBurst) && ProjectJCombatPresentationDebug::HasLocalPresentationOwner(Pawn))
		{
			WorldBurst = MakeWorldBurst(GetOwner());
			WorldBurst->SetStaticMesh(Mesh);
			WorldBurst->PrecachePSOs();
		}
		return;
	}
	if (Cast<USoundBase>(Asset) != nullptr && IsValid(Asset))
	{
		// Resume any still-active cold looping audio cues that were waiting for this sound asset.
		if (!PendingLoopingAudio.IsEmpty())
		{
			TStrongObjectPtr<ThisClass> PinnedThis(this);
			TArray<FGameplayTag> ReadyTags;
			PendingLoopingAudio.GetKeys(ReadyTags);
			for (const FGameplayTag& Tag : ReadyTags)
			{
				if (!CanAcceptPresentation() || VisualAssetRevision != Revision) { return; }
				const FPendingLoop* Pending = PendingLoopingAudio.Find(Tag);
				if (!Pending || Pending->SystemPath != Path || Pending->AttackInstance != ActiveAttackInstance) { continue; }
				PendingLoopingAudio.Remove(Tag);
				if (ActiveLoopingAudio.Contains(Tag)) { continue; }
				const FProject_JCombatVFXCueDefinition* Cue = ResolveCue(Tag);
				if (!Cue || !Cue->bLooping || Cue->SoundPath() != Path) { continue; }
				USceneComponent* AudioAttach = nullptr;
				if (const AProject_JBaseCharacter* Character = Cast<AProject_JBaseCharacter>(GetOwner()))
				{
					if (Cue->AttachmentTarget == EProject_JCombatVFXAttachmentTarget::Weapon)
					{
						if (UProject_JWeaponPresentationComponent* Weapon = GetCachedWeaponPresentation())
						{
							AudioAttach = Weapon->GetWeaponVFXAttachmentComponent(Cue->AttachSocketName);
						}
					}
					else if (Cue->AttachmentTarget == EProject_JCombatVFXAttachmentTarget::CharacterMesh)
					{
						AudioAttach = Character->GetMesh();
					}
				}
				const FVector AudioLoc = (Cue->RelativeTransform * GetOwner()->GetActorTransform()).GetLocation();
				PlayCueAudio(*Cue, AudioAttach, AudioLoc);
			}
		}
		return;
	}
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TStrongObjectPtr<UNiagaraSystem> PinnedSystem(bExpectMesh ? nullptr : Cast<UNiagaraSystem>(Asset));
	if (!PinnedSystem.IsValid())
	{
		uint64 Token = 0;
		VisualAssetLeases.RemoveAndCopyValue(Path, Token);
		PrefetchOnlyPaths.Remove(Path);
		for (auto* Pending : {&PendingLoopingCues, &PendingLoopingAudio})
		{
			for (auto It = Pending->CreateIterator(); It; ++It)
			{
				if (It.Value().SystemPath == Path) { It.RemoveCurrent(); }
			}
		}
		if (auto* Assets = GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>()) { Assets->Release(Token); }
		return;
	}
	bool bDeferredAny = false;
	const uint32 Instance = ActiveAttackInstance;
	TArray<FGameplayTag> PendingTags;
	PendingLoopingCues.GetKeys(PendingTags);
	for (const auto& Tag : PendingTags)
	{
		if (!CanAcceptPresentation() || VisualAssetRevision != Revision) { return; }
		const auto* Pending = PendingLoopingCues.Find(Tag);
		if (!Pending || Pending->SystemPath != Path || Pending->AttackInstance != ActiveAttackInstance) { continue; }
		const auto* Cue = ResolveCue(Tag);
		if (!Cue || !Cue->bLooping || Cue->NiagaraSystem.ToSoftObjectPath() != Path)
		{
			PendingLoopingCues.Remove(Tag); continue;
		}
		if (ShouldBudgetRemoteSpawn(*Cue))
		{
			// Asset delivery is one loader application, not permission to drain
			// every same-system cue inside that single callback.
			PendingLoopingCues.FindChecked(Tag).bReadyForBudget = true; bDeferredAny = true;
		}
		else { PlayCueLocal(Tag); }
	}
	if (bDeferredAny && CanAcceptPresentation() && VisualAssetRevision == Revision && ActiveAttackInstance == Instance)
	{ QueueReadyLoopApplications(); }
}

void UProject_JCombatPresentationComponent::CancelReadyLoopApplications()
{
	if (auto* Budget = GetWorld() ? GetWorld()->GetSubsystem<UProject_JPresentationBudgetSubsystem>() : nullptr)
	{ Budget->Cancel(this); }
}

void UProject_JCombatPresentationComponent::QueueReadyLoopApplications()
{
	if (!CanAcceptPresentation() || GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender()) { return; }
	const uint32 Revision = VisualAssetRevision, Instance = ActiveAttackInstance;
	bool bHasReady = false;
	for (const auto& Pending : PendingLoopingCues)
	{
		if (Pending.Value.bReadyForBudget && Pending.Value.AttackInstance == Instance) { bHasReady = true; break; }
	}
	if (!bHasReady) { return; }
	auto* Budget = GetWorld()->GetSubsystem<UProject_JPresentationBudgetSubsystem>();
	if (Budget && Budget->Request(this, Revision)) { return; }
	if (!CanAcceptPresentation() || VisualAssetRevision != Revision || ActiveAttackInstance != Instance) { return; }
	// Match existing cosmetic load/spawn failure: terminal for only the ready
	// desires of this incarnation. No synchronous drain, retry timer, or stranded
	// unowned continuation; another path still loading remains untouched.
	for (auto It = PendingLoopingCues.CreateIterator(); It; ++It)
	{
		if (It.Value().bReadyForBudget && It.Value().AttackInstance == Instance)
		{
			// A same-attack recovery snapshot must not silently replay a rejected
			// cosmetic as a new warm cue. StopAll/new attack owns this consumed mark.
			StartedCueTags.AddTag(It.Key());
			++RejectedReadyLoops; It.RemoveCurrent();
		}
	}
}

void UProject_JCombatPresentationComponent::ApplyBudgetedReadyLoop(uint64 Revision)
{
	check(IsInGameThread());
	if (Revision != VisualAssetRevision || !CanAcceptPresentation()
		|| GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender()) { return; }
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	const uint32 Instance = ActiveAttackInstance;
	FGameplayTag NextCue;
	FPendingLoop Desired;
	for (const auto& Pending : PendingLoopingCues)
	{
		if (Pending.Value.bReadyForBudget && Pending.Value.AttackInstance == Instance)
		{ NextCue = Pending.Key; Desired = Pending.Value; break; }
	}
	if (!NextCue.IsValid()) { return; }
	const auto* Cue = ResolveCue(NextCue);
	if (!Cue || !Cue->bLooping || Cue->NiagaraSystem.ToSoftObjectPath() != Desired.SystemPath
		|| ActiveLoopingCues.Contains(NextCue) || StartedCueTags.HasTagExact(NextCue))
	{ PendingLoopingCues.Remove(NextCue); }
	else
	{
		// Only this validated descriptor receives the admitted apply. No callback
		// or wait occurs between consumption and the existing spawn path; all other
		// ready tags still reject immediate recovery/reentrant playback.
		PendingLoopingCues.FindChecked(NextCue).bReadyForBudget = false;
		PlayCueLocal(NextCue, true); // Only this exact validated descriptor owns the already charged apply.
	}
	if (CanAcceptPresentation() && VisualAssetRevision == Revision && ActiveAttackInstance == Instance)
	{ QueueReadyLoopApplications(); } // Tail re-entry shares the same Tick's apply/visit/time limits.
}

void UProject_JCombatPresentationComponent::PublishRecoveryState()
{
	if (!CanAcceptPresentation() || !GetOwner()->HasAuthority())
	{
		return;
	}

	++ReplicatedPresentationState.Revision;
	ReplicatedPresentationState.EventOrder = ++NextPresentationEventOrder;
	MARK_PROPERTY_DIRTY_FROM_NAME(UProject_JCombatPresentationComponent, ReplicatedPresentationState, this);
	GetOwner()->ForceNetUpdate();
}

void UProject_JCombatPresentationComponent::ApplyReplicatedState()
{
	if (!CanAcceptPresentation()) { return; }
	if (ReplicatedPresentationState.Revision <= LastAppliedPresentationRevision
		|| ReplicatedPresentationState.EventOrder <= LastAppliedRecoveryEventOrder)
	{
		return;
	}

	LastAppliedPresentationRevision = ReplicatedPresentationState.Revision;
	LastAppliedRecoveryEventOrder = ReplicatedPresentationState.EventOrder;
	LastAppliedPresentationEventOrder = FMath::Max(LastAppliedPresentationEventOrder, ReplicatedPresentationState.EventOrder);
	if (ActiveAttackInstance != ReplicatedPresentationState.AttackInstance || ActiveAttackTag != ReplicatedPresentationState.ActiveAttackTag)
	{
		StopAllCues();
	}
	else
	{
		TArray<FGameplayTag> Existing;
		ActiveLoopingCues.GetKeys(Existing);
		for (const auto& Pending : PendingLoopingCues) { Existing.AddUnique(Pending.Key); }
		for (const auto& Audio : ActiveLoopingAudio) { Existing.AddUnique(Audio.Key); }
		for (const auto& PendingAudio : PendingLoopingAudio) { Existing.AddUnique(PendingAudio.Key); }
		for (const auto& Tag : Existing)
		{
			if (!ReplicatedPresentationState.ActiveLoopingCueTags.HasTagExact(Tag)) { StopCueLocal(Tag); }
		}
	}
	ActiveAttackInstance = ReplicatedPresentationState.AttackInstance;
	ActiveAttackTag = ReplicatedPresentationState.ActiveAttackTag;
    const uint32 WarningInstance = ActiveAttackInstance;
    const int32 WarningRevision = ReplicatedPresentationState.Revision;
    ActiveWarningCues = ReplicatedPresentationState.ActiveWarningCueTags;
    UpdateWarningMarker();
    if (!CanAcceptPresentation() || ActiveAttackInstance != WarningInstance ||
        ReplicatedPresentationState.Revision != WarningRevision) { return; }
	if (UProject_JWeaponPresentationComponent* Weapon = GetCachedWeaponPresentation())
	{
		Weapon->SetActiveAttackPresentation(ActiveAttackTag);
	}
	for (const FGameplayTag& CueTag : ReplicatedPresentationState.ActiveLoopingCueTags)
	{
		PlayCueLocal(CueTag);
	}
}

void UProject_JCombatPresentationComponent::OnRep_PresentationState(FProject_JReplicatedCombatPresentationState PreviousState)
{
	ApplyReplicatedState();
}

void UProject_JCombatPresentationComponent::MulticastPlayPresentationCue_Implementation(
	const FGameplayTag AttackTag, const FGameplayTag CueTag, const bool bStart, const int32 EventOrder, const uint32 AttackInstance,
	const FProject_JReplicatedCombatPresentationState& RecoveryState,
	const FProject_JCombatCueGroundContact& GroundContact)
{
	if (!CanAcceptPresentation() || GetNetMode() == NM_DedicatedServer || (GetOwner() && GetOwner()->HasAuthority()) ||
		EventOrder <= LastAppliedPresentationEventOrder)
	{
		return;
	}

    // A cue delta cannot certify that every other persistent cue was seen.
    // Carry the existing complete recovery snapshot with the event, so advancing
    // its ordering boundary also recovers lost starts/stops of other cues.
    if (RecoveryState.Revision > LastAppliedPresentationRevision &&
        RecoveryState.EventOrder > LastAppliedRecoveryEventOrder)
    {
        ReplicatedPresentationState = RecoveryState;
        ApplyReplicatedState();
    }
    if (!CanAcceptPresentation()) { return; }
	LastAppliedPresentationEventOrder = FMath::Max(LastAppliedPresentationEventOrder, EventOrder);
	if (bStart)
	{
		if (ActiveAttackTag != AttackTag || ActiveAttackInstance != AttackInstance)
		{
			StopAllCues(); LastAppliedRecoveryEventOrder = EventOrder;
		}
		ActiveAttackTag = AttackTag;
		ActiveAttackInstance = AttackInstance;
		if (UProject_JWeaponPresentationComponent* Weapon = GetCachedWeaponPresentation())
		{
			Weapon->SetActiveAttackPresentation(AttackTag);
		}
		if (const auto* Cue = ResolveCue(CueTag); Cue && Cue->bLooping) { LastAppliedRecoveryEventOrder = EventOrder; }
		PlayCueLocal(CueTag, false, &GroundContact);
	}
	else
	{
		LastAppliedRecoveryEventOrder = EventOrder;
        EndWarningCue(CueTag);
		StopCueLocal(CueTag);
	}
}

void UProject_JCombatPresentationComponent::MulticastWarningPresentationState_Implementation(
    const FProject_JReplicatedCombatPresentationState& RecoveryState)
{
    const bool bEligible = CanAcceptPresentation() && GetNetMode() != NM_DedicatedServer && !GetOwner()->HasAuthority()
        && RecoveryState.Revision > LastAppliedPresentationRevision
        && RecoveryState.EventOrder > LastAppliedRecoveryEventOrder;
    // Opt-in transport evidence includes superseded snapshots. Entry/eligibility
    // is distinct from committing a current warning or rendering it this frame.
    UE_LOG(LogProjectJCombatPresentation, Verbose,
        TEXT("WARNING_RPC owner=%s mode=%d role=%d frame=%llu instance=%u revision=%d order=%d warnings=%d previous_revision=%d previous_order=%d eligible=%d"),
        *GetNameSafe(GetOwner()), GetWorld() ? int32(GetNetMode()) : -1, GetOwner() ? int32(GetOwner()->GetLocalRole()) : 0,
        static_cast<unsigned long long>(GFrameCounter), RecoveryState.AttackInstance, RecoveryState.Revision, RecoveryState.EventOrder,
        RecoveryState.ActiveWarningCueTags.Num(), LastAppliedPresentationRevision, LastAppliedRecoveryEventOrder, bEligible);
    if (!bEligible) { return; }
    // Same monotonic consumer as property recovery: a delayed reliable start cannot resurrect a newer end/attack.
    // Delivery is not a promise to arrive or render before authoritative damage.
    ReplicatedPresentationState = RecoveryState;
    ApplyReplicatedState();
}

void UProject_JCombatPresentationComponent::MulticastEndAttackPresentation_Implementation(const int32 EventOrder)
{
	if (!CanAcceptPresentation() || GetNetMode() == NM_DedicatedServer || (GetOwner() && GetOwner()->HasAuthority()) ||
		EventOrder <= LastAppliedPresentationEventOrder)
	{
		return;
	}

	LastAppliedPresentationEventOrder = EventOrder;
	LastAppliedRecoveryEventOrder = EventOrder;
	EndAttackPresentation();
}

void UProject_JCombatPresentationComponent::StopAllCues(bool bKeepWarnings)
{
	CancelReadyLoopApplications();
    TStrongObjectPtr<ULineBatchComponent> RetiredMarker;
    if (!bKeepWarnings)
    {
        CueLeases.Reset(); WarningCueLeases.Reset(); ActiveWarningCues.Reset();
        RetiredMarker.Reset(WarningMarker.Get()); WarningMarker = nullptr;
    }
    else
    {
        for (auto It = CueLeases.CreateIterator(); It; ++It)
        {
            if (!WarningCueLeases.Contains(It.Key())) { It.RemoveCurrent(); }
        }
    }
	PendingLoopingCues.Reset();
	StopAllCueAudio();
	const auto Previous = MoveTemp(ActiveLoopingCues);
	if (UWorld* World = GetWorld())
		if (auto* Details = World->GetSubsystem<UProject_JCombatSurfaceSubsystem>())
			for (const auto& Pair : Previous) Details->EndFollow(Pair.Value.Get());
	const auto PreviousImmediate = MoveTemp(ImmediateDestroyCueTags);
	const auto PreviousTrails = MoveTemp(AttachedTrailTags);
	UnwatchTrailMotion();
	StartedCueTags.Reset();
	// Niagara stop callbacks may reenter or collect garbage. Detach the whole
	// previous generation and pin it before calling into the engine.
	TArray<TStrongObjectPtr<UNiagaraComponent>> Pins;
	Pins.Reserve(Previous.Num());
	for (const auto& Pair : Previous) { Pins.Emplace(Pair.Value.Get()); }
    if (RetiredMarker.IsValid()) { RetiredMarker->DestroyComponent(); }
	int32 Index = 0;
	for (const auto& Pair : Previous)
	{
		const bool bTrail = PreviousTrails.HasTagExact(Pair.Key);
		const bool bHardReset = bTrail && (bEndingPresentation || bKeepWarnings);
		ProjectJCombatPresentationDebug::StopComponent(Pins[Index++].Get(),
			bHardReset || PreviousImmediate.HasTagExact(Pair.Key), bTrail);
	}
}

uint64 UProject_JCombatPresentationComponent::BeginCueLease(FGameplayTag CueTag, bool bGameplayWarning)
{
	if (!CanAcceptPresentation()) { return 0; }
	const auto* Cue = ResolveCue(CueTag);
	if (!ActiveAttackTag.IsValid() || !CueTag.IsValid() || ((!Cue || !Cue->HasAnyPayload()) && !bGameplayWarning)) { return 0; }
	const uint64 Token = ++NextCueLeaseToken;
	CueLeases.Add(Token, CueTag);
    if (bGameplayWarning) { WarningCueLeases.Add(Token); ActiveWarningCues.AddTag(CueTag); }
	PlayCue(CueTag);
	return Token;
}

TWeakObjectPtr<UNiagaraComponent> UProject_JCombatPresentationComponent::GetCueLeaseComponent(uint64 Token) const
{
	check(IsInGameThread());
	if (!Token || !CanAcceptPresentation()) { return nullptr; }
	const FGameplayTag* CueTag = CueLeases.Find(Token);
	const TObjectPtr<UNiagaraComponent>* Loop = CueTag ? ActiveLoopingCues.Find(*CueTag) : nullptr;
	UNiagaraComponent* Component = Loop ? Loop->Get() : nullptr;
	if (!IsValid(Component) || Component->IsBeingDestroyed() || Component->GetWorld() != GetWorld()) { return nullptr; }
	return Component;
}

void UProject_JCombatPresentationComponent::EndCueLease(uint64 Token)
{
    const TStrongObjectPtr<ThisClass> Self(this);
    const uint32 Instance = ActiveAttackInstance;
	FGameplayTag CueTag;
	if (!Token || !CueLeases.RemoveAndCopyValue(Token, CueTag)) { return; }
    if (WarningCueLeases.Remove(Token))
    {
        bool bHasWarning = false;
        for (uint64 WarningToken : WarningCueLeases)
        {
            const FGameplayTag* Tag = CueLeases.Find(WarningToken);
            if (Tag && *Tag == CueTag) { bHasWarning = true; break; }
        }
        if (!bHasWarning) { EndWarningCue(CueTag); }
        if (!CanAcceptPresentation() || ActiveAttackInstance != Instance) { return; }
    }
	for (const auto& Lease : CueLeases) { if (Lease.Value == CueTag) { return; } }
	StopCue(CueTag);
}

void UProject_JCombatPresentationComponent::EndWarningCue(FGameplayTag CueTag)
{
    if (!ActiveWarningCues.HasTagExact(CueTag)) { return; }
    // A remote snapshot's live warning is not owned by a possibly missing/local cosmetic notify.
    if (GetOwner() && !GetOwner()->HasAuthority() && ReplicatedPresentationState.AttackInstance == ActiveAttackInstance
        && ReplicatedPresentationState.ActiveWarningCueTags.HasTagExact(CueTag)) { return; }
    ActiveWarningCues.RemoveTag(CueTag);
    if (GetOwner() && GetOwner()->HasAuthority() && ReplicatedPresentationState.ActiveWarningCueTags.HasTagExact(CueTag))
    {
        ReplicatedPresentationState.ActiveWarningCueTags.RemoveTag(CueTag);
        PublishRecoveryState();
        if (CanAcceptPresentation()) { MulticastWarningPresentationState(ReplicatedPresentationState); }
    }
    UpdateWarningMarker();
}

void UProject_JCombatPresentationComponent::UpdateWarningMarker()
{
    check(IsInGameThread());
    if (ActiveWarningCues.IsEmpty())
    {
        const TStrongObjectPtr<ULineBatchComponent> Retired(WarningMarker.Get());
        WarningMarker = nullptr;
        if (Retired.IsValid()) { Retired->DestroyComponent(); }
        return;
    }
    if (!CanAcceptPresentation() || GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender()) { return; }
    if (IsValid(WarningMarker) && !WarningMarker->IsBeingDestroyed() && WarningMarker->IsRegistered()
        && WarningMarker->GetAttachParent() == GetOwner()->GetRootComponent()) { return; }
    const TStrongObjectPtr<ThisClass> Self(this);
    const TStrongObjectPtr<AActor> Owner(GetOwner());
    const TStrongObjectPtr<UWorld> World(GetWorld());
    const uint32 Instance = ActiveAttackInstance;
    const TStrongObjectPtr<USceneComponent> Root(Owner->GetRootComponent());
    if (!Root.IsValid() || Root->IsBeingDestroyed() || !Root->IsRegistered() || Root->GetWorld() != World.Get()) { return; }
    const TStrongObjectPtr<ULineBatchComponent> Previous(WarningMarker.Get());
    WarningMarker = nullptr;
    if (Previous.IsValid() && !Previous->IsBeingDestroyed()) { Previous->DestroyComponent(); }
    if (!CanAcceptPresentation() || ActiveAttackInstance != Instance || ActiveWarningCues.IsEmpty()) { return; }
    const TStrongObjectPtr<UProject_JGameplayWarningMarkerComponent> Marker(
        NewObject<UProject_JGameplayWarningMarkerComponent>(Owner.Get(), NAME_None, RF_Transient));
    WarningMarker = Marker.Get(); // Publish ownership before native registration can reenter.
    Marker->SetupAttachment(Root.Get());
    Owner->AddInstanceComponent(Marker.Get());
    Marker->RegisterComponent();
    Marker->SetComponentTickEnabled(false);
    if (!CanAcceptPresentation() || GetOwner() != Owner.Get() || GetWorld() != World.Get() ||
        ActiveAttackInstance != Instance || ActiveWarningCues.IsEmpty() || WarningMarker != Marker.Get()
        || Owner->GetRootComponent() != Root.Get() || Marker->GetAttachParent() != Root.Get())
    {
        if (WarningMarker == Marker.Get()) { WarningMarker = nullptr; }
        if (!Marker->IsBeingDestroyed()) { Marker->DestroyComponent(); }
    }
}
