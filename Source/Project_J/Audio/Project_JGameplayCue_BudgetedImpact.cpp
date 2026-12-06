#include "Audio/Project_JGameplayCue_BudgetedImpact.h"
#include "Audio/Project_JCombatAudioBridge.h"
#include "Engine/World.h"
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
	if (!World || World->bIsTearingDown || World->GetNetMode() == NM_DedicatedServer || Parameters.Location.ContainsNaN()) return false;
	const AActor* InstigatorActor = Parameters.Instigator.Get();
	const EProject_JCombatAudioGroup Group = Project_J::Audio::ClassifyActorAudioGroup(InstigatorActor, false);
	bool bShown = false;
	if (ImpactEffect && FApp::CanEverRender() && !Parameters.Normal.ContainsNaN() && FMath::IsFinite(EffectScale))
	{
		auto* FXBudget = World->GetSubsystem<UProject_JPresentationBudgetSubsystem>();
		auto* Presentation = InstigatorActor ? InstigatorActor->FindComponentByClass<UProject_JCombatPresentationComponent>() : nullptr;
		const bool bDirectAdmit = (Group == EProject_JCombatAudioGroup::LocalPlayer || Group == EProject_JCombatAudioGroup::BossSFX);
		if (bDirectAdmit || (FXBudget && Presentation && FXBudget->TryAcquireOneShot(Presentation)))
		{
			const FRotator Orientation = Parameters.Normal.IsNearlyZero() ? FRotator::ZeroRotator :
				FRotationMatrix::MakeFromZ(Parameters.Normal).Rotator();
			const bool bApplyRemoteOpacity = (Group == EProject_JCombatAudioGroup::OtherPlayerSFX);
			static const FNiagaraVariableBase OpacityParam(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.OpacityScale"));
			// Pool reuse does not reset User.OpacityScale; always restore authored opacity for local/boss impacts.
			const auto AuthoredOpacity = ImpactEffect->GetExposedParameters().GetParameterOptionalValue<float>(OpacityParam);
			UNiagaraComponent* Spawned = UNiagaraFunctionLibrary::SpawnSystemAtLocation(Target, ImpactEffect, Parameters.Location,
				Orientation, FVector(EffectScale), true, !AuthoredOpacity.IsSet(), ResolveImpactPoolMethod(), true);
			if (IsValid(Spawned))
			{
				if (AuthoredOpacity.IsSet())
				{
					const float OpacityScale = bApplyRemoteOpacity ? ResolveRemoteImpactOpacityScale() : 1.0f;
					Spawned->SetVariableFloat(OpacityParam.GetName(), AuthoredOpacity.GetValue() * OpacityScale);
					Spawned->Activate(true);
				}
				bShown = true;
			}
		}
	}
	const bool bPlayed = ImpactSound && Project_J::Audio::PlayBudgetedAtLocation(Target, ImpactSound, Parameters.Location, Group);
	UE_LOG(LogAudio, Verbose, TEXT("ProjectJ impact cue=%s sound=%s group=%d admitted=%d"), *GameplayCueTag.ToString(),
		*GetNameSafe(ImpactSound), static_cast<int32>(Group), bPlayed);
	return bPlayed || bShown;
}
