#include "Audio/Project_JGameplayCue_BudgetedImpact.h"
#include "Audio/Project_JAudioBudgetSubsystem.h"
#include "Audio/Project_JCombatAudioBridge.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Sound/SoundBase.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Components/Project_JCombatPresentationComponent.h"
#include "System/Project_JPresentationBudgetSubsystem.h"

namespace
{
	EProject_JAudioGroup ToImpactAudioGroup(EProject_JCombatAudioGroup Group)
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

	ENCPoolMethod ResolveImpactPoolMethod()
	{
		if (const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectJ.Combat.Presentation.Pool")))
		{
			return Var->GetInt() != 0 ? ENCPoolMethod::AutoRelease : ENCPoolMethod::None;
		}
		return ENCPoolMethod::AutoRelease;
	}

	float ResolveRemoteImpactOpacityScale()
	{
		if (const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectJ.Combat.Presentation.OtherPlayerOpacityScale")))
		{
			return FMath::Clamp(Var->GetFloat(), 0.0f, 1.0f);
		}
		return 1.0f;
	}
}

bool UProject_JGameplayCue_BudgetedImpact::OnExecute_Implementation(AActor* Target, const FGameplayCueParameters& Parameters) const
{
	UWorld* World = IsValid(Target) ? Target->GetWorld() : nullptr;
	if (!World || World->bIsTearingDown || World->GetNetMode() == NM_DedicatedServer) return false;
	auto* Budget = UGameInstance::GetSubsystem<UProject_JAudioBudgetSubsystem>(World->GetGameInstance());
	const AActor* InstigatorActor = Parameters.Instigator.Get();
	const EProject_JAudioGroup Group = ToImpactAudioGroup(Project_J::Audio::ClassifyActorAudioGroup(InstigatorActor, false));
	bool bShown = false;
	if (ImpactEffect && FApp::CanEverRender() && !Parameters.Location.ContainsNaN())
	{
		auto* FXBudget = World->GetSubsystem<UProject_JPresentationBudgetSubsystem>();
		auto* Presentation = InstigatorActor ? InstigatorActor->FindComponentByClass<UProject_JCombatPresentationComponent>() : nullptr;
		const bool bDirectAdmit = (Group == EProject_JAudioGroup::LocalPlayer || Group == EProject_JAudioGroup::BossSFX);
		if (bDirectAdmit || (FXBudget && Presentation && FXBudget->TryAcquireOneShot(Presentation)))
		{
			const FRotator Orientation = Parameters.Normal.IsNearlyZero() ? FRotator::ZeroRotator :
				FRotationMatrix::MakeFromZ(Parameters.Normal).Rotator();
			const bool bApplyRemoteOpacity = (Group == EProject_JAudioGroup::OtherPlayerSFX);
			static const FNiagaraVariableBase OpacityParam(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.OpacityScale"));
			const auto AuthoredOpacity = bApplyRemoteOpacity
				? ImpactEffect->GetExposedParameters().GetParameterOptionalValue<float>(OpacityParam)
				: TOptional<float>();
			UNiagaraComponent* Spawned = UNiagaraFunctionLibrary::SpawnSystemAtLocation(Target, ImpactEffect, Parameters.Location,
				Orientation, FVector(EffectScale), true, !AuthoredOpacity.IsSet(), ResolveImpactPoolMethod(), true);
			if (IsValid(Spawned))
			{
				if (AuthoredOpacity.IsSet())
				{
					Spawned->SetVariableFloat(OpacityParam.GetName(), AuthoredOpacity.GetValue() * ResolveRemoteImpactOpacityScale());
					Spawned->Activate(true);
				}
				bShown = true;
			}
		}
	}
	const bool bPlayed = Budget && ImpactSound && Budget->PlayBudgetedSoundAtLocation(Target, ImpactSound, Parameters.Location, Group);
	UE_LOG(LogAudio, Verbose, TEXT("ProjectJ impact cue=%s sound=%s group=%d admitted=%d"), *GameplayCueTag.ToString(),
		*GetNameSafe(ImpactSound), static_cast<int32>(Group), bPlayed);
	return bPlayed || bShown;
}
