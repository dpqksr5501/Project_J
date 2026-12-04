#pragma once
#include "CoreMinimal.h"

class UProject_JCombatHitValidationComponent;
struct FProject_JHitQuerySpec;

namespace Project_J::Combat
{
	/** Snapshot eligible bodies in the volume, with deterministic priority when the target cap is reached. */
	int32 CollectAreaContacts(const UProject_JCombatHitValidationComponent& Hit, const FProject_JHitQuerySpec& Query,
		const FVector& Extent, TArray<AActor*>& Targets, TArray<FVector>& Contacts,
		const TSet<TWeakObjectPtr<AActor>>* AlreadyHit = nullptr);
}
