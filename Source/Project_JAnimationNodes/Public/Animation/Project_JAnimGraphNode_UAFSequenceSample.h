#pragma once

#include "AnimGraphNode_Base.h"
#include "Animation/Project_JAnimNode_UAFSequenceSample.h"
#include "Project_JAnimGraphNode_UAFSequenceSample.generated.h"

UCLASS()
class PROJECT_JANIMATIONNODES_API UProject_JAnimGraphNode_UAFSequenceSample : public UAnimGraphNode_Base
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = Settings)
	FProject_JAnimNode_UAFSequenceSample Node;

	virtual FText GetNodeTitle(ENodeTitleType::Type) const override
	{
		if (Node.bMeshSpaceAdditiveOutput)
		{
			return NSLOCTEXT("ProjectJUAF", "MeshSpaceAdditive", "UAF Mesh Space Additive");
		}
		return NSLOCTEXT("ProjectJUAF", "SequenceSample", "UAF Sequence Sample");
	}
};
