#include "Combat/Project_JGameplayCue_PersistentAura.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Audio/Project_JCombatAudioBridge.h"
#include "Components/AudioComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Movement/Project_JMovementQueries.h"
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
		static const IConsoleVariable* Var = nullptr;
		if (!Var) { Var = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectJ.Combat.Presentation.Pool")); }
		return Var ? (Var->GetInt() != 0) : true;
	}

	float GetRemoteAuraOpacityScale(const AActor* Target)
	{
		const auto* Player = Cast<AProject_JPlayerCharacter>(Target);
		if (!Player || Player->IsLocallyViewed() || Player->IsLocallyControlled())
		{
			return 1.0f;
		}
		static const IConsoleVariable* Var = nullptr;
		if (!Var) { Var = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectJ.Combat.Presentation.OtherPlayerOpacityScale")); }
		return Var ? FMath::Clamp(Var->GetFloat(), 0.0f, 1.0f) : 1.0f;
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
		if (USkeletalMeshComponent* Mesh = Project_J::Movement::FindPoseSource(Cast<APawn>(Target));
			IsValid(Mesh) && Mesh->DoesSocketExist(AttachSocketName))
		{
			OutSocket = AttachSocketName;
			return Mesh;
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
	// Pool reuse does not reset User.OpacityScale; always write both directions before activation.
	static const FNiagaraVariableBase OpacityParam(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.OpacityScale"));
	const auto AuthoredOpacity = System->GetExposedParameters().GetParameterOptionalValue<float>(OpacityParam);
	if (AuthoredOpacity.IsSet())
	{
		const float OpacityScale = bApplyOtherPlayerOpacityScale ? GetRemoteAuraOpacityScale(Target) : 1.0f;
		ActiveEffect->SetVariableFloat(OpacityParam.GetName(), AuthoredOpacity.GetValue() * OpacityScale);
	}
	if (bRestartWhenFinished)
	{
		ActiveEffect->OnSystemFinished.AddDynamic(this, &ThisClass::OnEffectFinished);
	}
	ActiveEffect->Activate(true);
	return true;
}

bool AProject_JGameplayCue_PersistentAura::IsCurrentActivation(const AActor* Target, uint32 Serial) const
{
	const UWorld* World = GetWorld();
	const auto* ASC = BoundASC.Get();
	return ActivationSerial == Serial && World && !World->bIsTearingDown && IsValid(Target)
		&& BoundTarget.Get() == Target && Target->GetWorld() == World && !Target->IsActorBeingDestroyed()
		&& (!ASC || !ASC->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Dead));
}

bool AProject_JGameplayCue_PersistentAura::SpawnAuraSound(AActor* Target, USoundBase* Sound, bool bLoop, uint32 Serial)
{
	if (!IsValid(Sound) || !IsCurrentActivation(Target, Serial) || (bLoop && ActiveLoopAudio.IsValid())) { return false; }
	FName Socket;
	USceneComponent* Attach = ResolveAttachComponent(Target, Socket);
	if (!IsValid(Attach)) { return false; }
	UAudioComponent* Audio = Project_J::Audio::PlayBudgetedAttached(Attach, Socket, Sound, ResolveAttachOffset(Target),
		Project_J::Audio::ClassifyActorAudioGroup(Target, false), SoundVolumeMultiplier, SoundPitchMultiplier);
	if (bLoop && IsValid(Audio))
	{
		if (!IsCurrentActivation(Target, Serial))
		{
			Project_J::Audio::StopBudgetedSound(Target, Audio);
			return false;
		}
		ActiveLoopAudio = Audio;
	}
	return IsValid(Audio);
}

bool AProject_JGameplayCue_PersistentAura::WhileActive_Implementation(AActor* MyTarget, const FGameplayCueParameters& Parameters)
{
	UWorld* World = GetWorld();
	if (!World || World->bIsTearingDown || World->GetNetMode() == NM_DedicatedServer
		|| !IsValid(MyTarget) || MyTarget->IsActorBeingDestroyed() || MyTarget->GetWorld() != World)
	{
		return false;
	}
	if (IsCurrentActivation(MyTarget, ActivationSerial)) { return true; }
	auto* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(MyTarget);
	const FGameplayTag DeadTag = FProject_JGameplayTags::Get().State_Dead;
	if (ASC && ASC->HasMatchingGameplayTag(DeadTag)) { return false; }

	if (!BoundTarget.IsExplicitlyNull()) { StopEffect(); }
	const uint32 Serial = ++ActivationSerial;
	BoundTarget = MyTarget;
	if (ASC)
	{
		BoundASC = ASC;
		DeathHandle = ASC->RegisterGameplayTagEvent(DeadTag, EGameplayTagEventType::NewOrRemoved)
			.AddUObject(this, &ThisClass::OnDeathChanged);
	}
	auto* VisualAssets = World->GetSubsystem<UProject_JVisualAssetSubsystem>();
	const TWeakObjectPtr<ThisClass> WeakThis(this);
	const TWeakObjectPtr<AActor> WeakTarget(MyTarget);
	bool bStartedAny = false;

	enum class EPayload : uint8 { Effect, OneShot, Loop };
	const auto Request = [&](const FSoftObjectPath& Path, EPayload Payload)
	{
		if (!VisualAssets) { return; }
		// Request never delivers inline. Keep pending slot indices stable:
		// a sound can finish loading before a previously requested Niagara system.
		const uint8 Slot = static_cast<uint8>(AssetLeases.Num()); // At most three payloads per activation.
		const uint64 Token = VisualAssets->Request(this, Path,
			[WeakThis, WeakTarget, WeakAssets = TWeakObjectPtr<UProject_JVisualAssetSubsystem>(VisualAssets),
				Serial, Slot, Payload](UObject* Loaded)
			{
				auto* Self = WeakThis.Get();
				if (!Self || Self->ActivationSerial != Serial || !Self->AssetLeases.IsValidIndex(Slot)) { return; }
				// Tick pins Loaded throughout this callback. From activation onward the
				// Niagara/audio component owns its asset, exactly as on the warm path.
				// Retire before external callbacks can remove or recycle this cue.
				const uint64 Delivered = Self->AssetLeases[Slot];
				if (!Delivered) { return; }
				Self->AssetLeases[Slot] = 0;
				while (!Self->AssetLeases.IsEmpty() && !Self->AssetLeases.Last())
				{
					Self->AssetLeases.Pop(EAllowShrinking::No);
				}
				if (auto* Assets = WeakAssets.Get()) { Assets->Release(Delivered); }
				auto* Target = WeakTarget.Get();
				if (!Loaded) { return; }
				if (Payload == EPayload::Effect)
				{
					if (Self->IsCurrentActivation(Target, Serial)) Self->SpawnAuraEffect(Target, Cast<UNiagaraSystem>(Loaded));
				}
				else Self->SpawnAuraSound(Target, Cast<USoundBase>(Loaded), Payload == EPayload::Loop, Serial);
			});
		if (Token)
		{
			AssetLeases.Add(Token);
			bStartedAny = true;
		}
	};

	if (FApp::CanEverRender())
	{
		UNiagaraSystem* ImmediateSystem = BuffEffect ? BuffEffect.Get() : SoftBuffEffect.Get();
		if (ImmediateSystem)
		{
			bStartedAny |= SpawnAuraEffect(MyTarget, ImmediateSystem);
		}
		else if (!SoftBuffEffect.IsNull())
		{
			Request(SoftBuffEffect.ToSoftObjectPath(), EPayload::Effect);
		}
	}

	const auto PlaySound = [&](const TSoftObjectPtr<USoundBase>& Asset, bool bLoop)
	{
		if (Asset.IsNull() || !IsCurrentActivation(MyTarget, Serial)) { return; }
		if (USoundBase* Sound = Asset.Get())
		{
			bStartedAny |= SpawnAuraSound(MyTarget, Sound, bLoop, Serial);
		}
		else
		{
			Request(Asset.ToSoftObjectPath(), bLoop ? EPayload::Loop : EPayload::OneShot);
		}
	};
	if ((!StartSound.IsNull() || !LoopSound.IsNull()) && Project_J::Audio::FindBudgetService(MyTarget))
	{
		PlaySound(StartSound, false);
		PlaySound(LoopSound, true);
	}

	if (!bStartedAny && ActivationSerial == Serial)
	{
		StopEffect();
	}
	return bStartedAny && IsCurrentActivation(MyTarget, Serial);
}

bool AProject_JGameplayCue_PersistentAura::OnRemove_Implementation(AActor* MyTarget, const FGameplayCueParameters& Parameters)
{
	StopEffect();
	return true;
}

bool AProject_JGameplayCue_PersistentAura::Recycle()
{
	StopEffect();
	return Super::Recycle();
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
				if (Token) { VisualAssets->Release(Token); }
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
