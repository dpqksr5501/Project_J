#pragma once
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Project_JAnimNotify_StrikePulse.generated.h"

UCLASS(meta=(DisplayName="Strike Pulse"))
class PROJECT_JCHARACTER_API UProject_JAnimNotify_StrikePulse : public UAnimNotify
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category="Strike", meta=(ClampMin="0", ClampMax="7"))
	uint8 PulseIndex = 0;

	virtual void Notify(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& Event) override;
};
