#pragma once

#include "Combat/Project_JGameplayCue_PersistentAura.h"
#include "Project_JSpellbladeBuffCue.generated.h"

/**
 * Legacy compatibility subclass for existing GC_Spellblade_BuffTrail asset.
 * New classes and advancements should inherit AProject_JGameplayCue_PersistentAura directly.
 */
UCLASS(Blueprintable)
class PROJECT_JCHARACTER_API AProject_JSpellbladeBuffCue : public AProject_JGameplayCue_PersistentAura
{
	GENERATED_BODY()

public:
	AProject_JSpellbladeBuffCue();
};
