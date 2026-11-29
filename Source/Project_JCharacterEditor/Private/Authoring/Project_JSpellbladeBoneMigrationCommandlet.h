#pragma once

#include "Commandlets/Commandlet.h"
#include "Project_JSpellbladeBoneMigrationCommandlet.generated.h"

/** Stage a same-path Unreal package migration for the Spellblade UE5 auxiliary bones. */
UCLASS()
class UProject_JSpellbladeBoneMigrationCommandlet final : public UCommandlet
{
    GENERATED_BODY()

public:
    virtual int32 Main(const FString& Params) override;
};
