#pragma once

#include "Commandlets/Commandlet.h"
#include "ProjectJCrowdTraceCommandlet.generated.h"

/** Export the Task Graph records which TimingInsights.ExportTimingEvents does not include. */
UCLASS()
class UProjectJCrowdTraceCommandlet : public UCommandlet
{
	GENERATED_BODY()
public:
	virtual int32 Main(const FString& Params) override;
};
