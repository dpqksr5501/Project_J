#pragma once

#include "GameplayEffect.h"
#include "Project_JCombatNodeEffects.generated.h"

/** One reusable duration spec. The authority supplies the duration and owned tags per node. */
UCLASS()
class PROJECT_JCHARACTER_API UProject_JCombatNodeTimer : public UGameplayEffect
{
	GENERATED_BODY()
public:
	UProject_JCombatNodeTimer();
};

UCLASS()
class PROJECT_JCHARACTER_API UProject_JCombatNodeDamage : public UGameplayEffect
{
	GENERATED_BODY()
public:
	UProject_JCombatNodeDamage();
};
