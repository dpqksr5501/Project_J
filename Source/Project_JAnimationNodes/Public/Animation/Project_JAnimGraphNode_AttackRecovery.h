#pragma once

#include "AnimGraphNode_Base.h"
#include "Animation/Project_JAnimNode_AttackRecovery.h"
#include "Project_JAnimGraphNode_AttackRecovery.generated.h"

UCLASS()
class PROJECT_JANIMATIONNODES_API UProject_JAnimGraphNode_AttackRecovery : public UAnimGraphNode_Base
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="Settings")
	FProject_JAnimNode_AttackRecovery Node;

	virtual FText GetNodeTitle(ENodeTitleType::Type) const override
	{
		return NSLOCTEXT("ProjectJAttackRecovery", "Title", "Project J Attack Recovery");
	}
	virtual FText GetTooltipText() const override
	{
		return NSLOCTEXT("ProjectJAttackRecovery", "Tooltip", "Resolve the remaining upper-body motion and staggered foot support after combat actions.");
	}
	virtual FString GetNodeCategory() const override { return TEXT("Project J|Combat"); }
};
