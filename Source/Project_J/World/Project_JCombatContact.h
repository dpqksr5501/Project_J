#pragma once

#include "CoreMinimal.h"

class AActor;
class UNiagaraSystem;

namespace Project_J::CombatContact
{
	/** Viewer-local pooled burst at an already confirmed contact. */
	void Play(AActor& Owner, UNiagaraSystem* System, const FVector& Location, float LegacyFlareScale = 1.f);
}
