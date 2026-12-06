#include "World/Project_JCombatContact.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"

void Project_J::CombatContact::Play(AActor& Owner, UNiagaraSystem* System, const FVector& Location, float LegacyFlareScale)
{
	const UWorld* World = Owner.GetWorld();
	if (!System || !World || World->bIsTearingDown || World->GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender() || Location.ContainsNaN()) return;

	if (LegacyFlareScale == 1.f)
	{
		UNiagaraFunctionLibrary::SpawnSystemAtLocation(&Owner, System, Location,
			FRotator::ZeroRotator, FVector::OneVector, true, true, ENCPoolMethod::AutoRelease);
		return;
	}

	// Older authored hit systems can expose a scalar or a vec2 flare. Keep that
	// contract without touching secondary debris or the source asset.
	static const FName Flare(TEXT("User.Size_Flare"));
	const auto& Defaults = System->GetExposedParameters();
	const auto Size = Defaults.GetParameterOptionalValue<float>({FNiagaraTypeDefinition::GetFloatDef(), Flare});
	const auto Axes = Defaults.GetParameterOptionalValue<FVector2f>({FNiagaraTypeDefinition::GetVec2Def(), Flare});
	const bool bOverride = Size.IsSet() || Axes.IsSet();
	auto* Contact = UNiagaraFunctionLibrary::SpawnSystemAtLocation(&Owner, System, Location,
		FRotator::ZeroRotator, FVector::OneVector, true, !bOverride, ENCPoolMethod::AutoRelease);
	if (!Contact || !bOverride) return;
	if (Size.IsSet()) Contact->SetVariableFloat(Flare, Size.GetValue() * LegacyFlareScale);
	if (Axes.IsSet()) Contact->SetVariableVec2(Flare, FVector2D(Axes.GetValue()) * LegacyFlareScale);
	Contact->Activate(true);
}
