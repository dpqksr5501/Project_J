#pragma once

#include "Animation/AnimNotifies/AnimNotify.h"
#include "Project_JAnimNotify_GroundStrike.generated.h"

UCLASS(meta=(DisplayName="Release Ground Strike"))
class PROJECT_JCHARACTER_API UProject_JAnimNotify_GroundStrike : public UAnimNotify
{
	GENERATED_BODY()
public:
	virtual void Notify(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& Event) override;
};
