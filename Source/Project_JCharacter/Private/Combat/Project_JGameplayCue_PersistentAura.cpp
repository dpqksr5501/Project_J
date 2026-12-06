#include "Combat/Project_JGameplayCue_PersistentAura.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Audio/Project_JCombatAudioBridge.h"
#include "Components/AudioComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Project_JGameplayTags.h"
#include "Project_JPlayerCharacter.h"
#include "Sound/SoundBase.h"
#include "System/Project_JVisualAssetSubsystem.h"

namespace
{
	bool IsAuraPoolingEnabled()
	{
		if (const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectJ.Combat.Presentation.Pool")))
		{
			return Var->GetInt() != 0;
		}
		return true;
	}

	float GetRemoteAuraOpacityScale(const AActor* Target)
	{
		const auto* Player = Cast<AProject_JPlayerCharacter>(Target);
		if (!Player || Player->IsLocallyViewed() || Player->IsLocallyControlled())
		{
			return 1.0f;
		}
		if (const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectJ.Combat.Presentation.OtherPlayerOpacityScale")))
		{
			return FMath::Clamp(Var->GetFloat(), 0.0f, 1.0f);
		}
		return 1.0f;
	}
}

AProject_JGameplayCue_PersistentAura::AProject_JGameplayCue_PersistentAura()
{
	PrimaryActorTick.bCanEverTick = false;
	bAutoDestroyOnRemove = true;
}

FVector AProject_JGameplayCue_PersistentAura::ResolveAttachOffset(const AActor* Target) const
{
	FVector Offset = RelativeOffset;
	if (bAnchorToCapsuleBottom && IsValid(Target))
	{
		Offset.Z -= Target->GetSimpleCollisionHalfHeight();
	}
	return Offset;
}

USceneComponent* AProject_JGameplayCue_PersistentAura::ResolveAttachComponent(AActor* Target, FName& OutSocket) const
{
	OutSocket = NAME_None;
	if (!IsValid(Target)) { return nullptr; }
	if (!AttachSocketName.IsNone())
	{
		if (const auto* Character = Cast<ACharacter>(Target))
		{
			if (USkeletalMeshComponent* Mesh = Character->GetMesh(); IsValid(Mesh) && Mesh->DoesSocketExist(AttachSocketName))
			{
				OutSocket = AttachSocketName;
				return Mesh;
			}
		}
		if (USceneComponent* Root = Target->GetRootComponent(); IsValid(Root) && Root->DoesSocketExist(AttachSocketName))
		{
			OutSocket = AttachSocketName;
			return Root;
		}
	}
	return Target->GetRootComponent();
}

bool AProject_JGameplayCue_PersistentAura::SpawnAuraEffect(AActor* Target, UNiagaraSystem* System)
{
	if (ActiveEffect || !IsValid(Target) || Target->IsActorBeingDestroyed() || !IsValid(System)) { return false; }
	FName ResolvedSocket = NAME_None;
	USceneComponent* AttachComp = ResolveAttachComponent(Target, ResolvedSocket);
	if (!IsValid(AttachComp)) { return false; }

	const FVector AttachOffset = ResolveAttachOffset(Target);
	const ENCPoolMethod PoolMethod = (bUseNiagaraPool && IsAuraPoolingEnabled())
		? ENCPoolMethod::ManualRelease
		: ENCPoolMethod::None;

	ActiveEffect = UNiagaraFunctionLibrary::SpawnSystemAttached(
		System, AttachComp, ResolvedSocket, AttachOffset, RelativeRotation, EffectScale,
		EAttachLocation::KeepRelativeOffset, false, PoolMethod, false, true);

	if (!ActiveEffect) { return false; }
	if (bApplyOtherPlayerOpacityScale)
	{
		static const FNiagaraVariableBase OpacityParam(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.OpacityScale"));
		const auto AuthoredOpacity = System->GetExposedParameters().GetParameterOptionalValue<float>(OpacityParam);
		if (AuthoredOpacity.IsSet())
		{
			ActiveEffect->SetVariableFloat(OpacityParam.GetName(), AuthoredOpacity.GetValue() * GetRemoteAuraOpacityScale(Target));
		}
	}
	if (bRestartWhenFinished)
	{
		ActiveEffect->OnSystemFinished.AddDynamic(this, &ThisClass::OnEffectFinished);
	}
	ActiveEffect->Activate(true);
	return true;
}

bool AProject_JGameplayCue_PersistentAura::WhileActive_Implementation(AActor* MyTarget, const FGameplayCueParameters& Parameters)
{
	if (ActiveEffect || ActiveLoopAudio.IsValid() || !AssetLeases.IsEmpty()) { return true; }
	if (!IsValid(MyTarget) || MyTarget->IsActorBeingDestroyed() || GetNetMode() == NM_DedicatedServer)
	{
		return false;
	}
	const bool bCanRenderVisuals = FApp::CanEverRender();
	auto* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(MyTarget);
	const FGameplayTag DeadTag = FProject_JGameplayTags::Get().State_Dead;
	if (ASC && ASC->HasMatchingGameplayTag(DeadTag)) { return false; }

	FName ResolvedSocket = NAME_None;
	USceneComponent* AttachComp = ResolveAttachComponent(MyTarget, ResolvedSocket);
	if (!IsValid(AttachComp)) { return false; }

	const uint32 Serial = ++ActivationSerial;
	const FVector AttachOffset = ResolveAttachOffset(MyTarget);
	auto* VisualAssets = GetWorld() ? GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>() : nullptr;
	bool bStartedAny = false;

	if (bCanRenderVisuals)
	{
		UNiagaraSystem* ImmediateSystem = BuffEffect ? BuffEffect.Get() : SoftBuffEffect.Get();
		if (ImmediateSystem)
		{
			bStartedAny |= SpawnAuraEffect(MyTarget, ImmediateSystem);
		}
		else if (!SoftBuffEffect.IsNull() && VisualAssets)
		{
			TWeakObjectPtr<ThisClass> WeakThis(this);
			TWeakObjectPtr<AActor> WeakTarget(MyTarget);
			const uint64 Token = VisualAssets->Request(this, SoftBuffEffect.ToSoftObjectPath(),
				[WeakThis, WeakTarget, Serial](UObject* Loaded)
				{
					auto* Self = WeakThis.Get();
					AActor* Target = WeakTarget.Get();
					auto* System = Cast<UNiagaraSystem>(Loaded);
					if (!Self || Self->ActivationSerial != Serial || !IsValid(Target) || Target->IsActorBeingDestroyed() || !IsValid(System))
					{
						return;
					}
					if (const auto* Bound = Self->BoundASC.Get(); Bound && Bound->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Dead))
					{
						return;
					}
					Self->SpawnAuraEffect(Target, System);
				});
			if (Token)
			{
				AssetLeases.Add(Token);
				bStartedAny = true;
			}
		}
	}

	const EProject_JCombatAudioGroup AudioGroup = Project_J::Audio::ClassifyActorAudioGroup(MyTarget, false);
	if (!StartSound.IsNull())
	{
		if (USoundBase* LoadedStart = StartSound.Get())
		{
			if (Project_J::Audio::PlayBudgetedAttached(AttachComp, ResolvedSocket, LoadedStart, AttachOffset, AudioGroup,
				SoundVolumeMultiplier, SoundPitchMultiplier))
			{
				bStartedAny = true;
			}
		}
		else if (VisualAssets)
		{
			if (const uint64 Token = VisualAssets->Request(this, StartSound.ToSoftObjectPath()))
			{
				AssetLeases.Add(Token);
			}
		}
	}
	if (!LoopSound.IsNull())
	{
		if (USoundBase* LoadedLoop = LoopSound.Get())
		{
			if (UAudioComponent* SpawnedLoop = Project_J::Audio::PlayBudgetedAttached(AttachComp, ResolvedSocket, LoadedLoop, AttachOffset,
				AudioGroup, SoundVolumeMultiplier, SoundPitchMultiplier))
			{
				ActiveLoopAudio = SpawnedLoop;
				bStartedAny = true;
			}
		}
		else if (VisualAssets)
		{
			TWeakObjectPtr<ThisClass> WeakThis(this);
			TWeakObjectPtr<AActor> WeakTarget(MyTarget);
			const uint64 Token = VisualAssets->Request(this, LoopSound.ToSoftObjectPath(),
				[WeakThis, WeakTarget, Serial, AudioGroup](UObject* Loaded)
				{
					auto* Self = WeakThis.Get();
					AActor* Target = WeakTarget.Get();
					auto* Sound = Cast<USoundBase>(Loaded);
					if (!Self || Self->ActivationSerial != Serial || Self->ActiveLoopAudio.IsValid()
						|| !IsValid(Target) || Target->IsActorBeingDestroyed() || !IsValid(Sound))
					{
						return;
					}
					if (const auto* Bound = Self->BoundASC.Get(); Bound && Bound->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Dead))
					{
						return;
					}
					FName AsyncSocket = NAME_None;
					if (USceneComponent* AsyncAttach = Self->ResolveAttachComponent(Target, AsyncSocket); IsValid(AsyncAttach))
					{
						Self->ActiveLoopAudio = Project_J::Audio::PlayBudgetedAttached(
							AsyncAttach, AsyncSocket, Sound, Self->ResolveAttachOffset(Target),
							AudioGroup, Self->SoundVolumeMultiplier, Self->SoundPitchMultiplier);
					}
				});
			if (Token)
			{
				AssetLeases.Add(Token);
				bStartedAny = true;
			}
		}
	}

	if (!bStartedAny) { return false; }

	BoundTarget = MyTarget;
	if (ASC)
	{
		BoundASC = ASC;
		DeathHandle = ASC->RegisterGameplayTagEvent(DeadTag, EGameplayTagEventType::NewOrRemoved)
			.AddUObject(this, &ThisClass::OnDeathChanged);
	}
	return true;
}

bool AProject_JGameplayCue_PersistentAura::OnRemove_Implementation(AActor* MyTarget, const FGameplayCueParameters& Parameters)
{
	StopEffect();
	return true;
}

void AProject_JGameplayCue_PersistentAura::OnDeathChanged(FGameplayTag Tag, int32 Count)
{
	if (Count > 0) { StopEffect(); }
}

void AProject_JGameplayCue_PersistentAura::OnEffectFinished(UNiagaraComponent* Finished)
{
	if (!bRestartWhenFinished || Finished != ActiveEffect || !GetWorld() || GetWorld()->bIsTearingDown) { return; }
	// Do not fight Niagara scalability culling or restart for dead/destroyed targets.
	const AActor* Target = BoundTarget.Get();
	if (!IsValid(Target) || Target->IsActorBeingDestroyed()) { return; }
	if (const auto* ASC = BoundASC.Get(); ASC && ASC->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Dead)) { return; }
	if (Finished->IsComplete() && !Finished->WasRecentlyRendered(1.0f))
	{
		// Skip spinning up restart timers for off-screen/culled remote auras.
		const auto* Pawn = Cast<APawn>(Target);
		if (!Pawn || !Pawn->IsLocallyViewed()) { return; }
	}
	RestartTimer = GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		if (IsValid(ActiveEffect) && BoundTarget.IsValid() && !BoundTarget->IsActorBeingDestroyed())
		{
			ActiveEffect->Activate(true);
		}
	}));
}

void AProject_JGameplayCue_PersistentAura::StopEffect()
{
	++ActivationSerial;
	if (GetWorld()) { GetWorldTimerManager().ClearTimer(RestartTimer); }
	if (auto* ASC = BoundASC.Get())
	{
		ASC->RegisterGameplayTagEvent(FProject_JGameplayTags::Get().State_Dead, EGameplayTagEventType::NewOrRemoved).Remove(DeathHandle);
	}
	DeathHandle.Reset();
	BoundASC.Reset();

	if (UAudioComponent* Audio = ActiveLoopAudio.Get())
	{
		Project_J::Audio::StopBudgetedSound(BoundTarget.Get(), Audio);
	}
	ActiveLoopAudio.Reset();
	if (!AssetLeases.IsEmpty())
	{
		const auto LeasesToRelease = MoveTemp(AssetLeases);
		if (auto* VisualAssets = GetWorld() ? GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>() : nullptr)
		{
			for (const uint64 Token : LeasesToRelease)
			{
				VisualAssets->Release(Token);
			}
		}
	}
	BoundTarget.Reset();

	auto* Effect = ActiveEffect.Get();
	ActiveEffect = nullptr;
	if (IsValid(Effect))
	{
		Effect->OnSystemFinished.RemoveDynamic(this, &ThisClass::OnEffectFinished);
		if (Effect->PoolingMethod == ENCPoolMethod::ManualRelease)
		{
			Effect->DeactivateImmediate();
			Effect->ReleaseToPool();
		}
		else
		{
			Effect->DestroyComponent();
		}
	}
}

void AProject_JGameplayCue_PersistentAura::EndPlay(const EEndPlayReason::Type Reason)
{
	StopEffect();
	Super::EndPlay(Reason);
}
