#pragma once

#include "Animation/AnimNotifies/AnimNotify.h"
#include "Project_JAnimNotify_ReleaseAttack.generated.h"

class UAnimMontage;

/** Completes a grounded attack while its authored recovery pose continues in the montage slot. */
UCLASS(meta=(DisplayName="Release Attack (Visual Recovery)"))
class PROJECT_JCHARACTER_API UProject_JAnimNotify_ReleaseAttack : public UAnimNotify
{
	GENERATED_BODY()

public:
	UProject_JAnimNotify_ReleaseAttack();
	virtual void BranchingPointNotify(FBranchingPointNotifyPayload& Payload) override;

#if WITH_EDITOR
	virtual bool CanBePlaced(UAnimSequenceBase* Animation) const override;
	static bool HasRelease(const UAnimMontage& Montage);
	static FString GetValidationFailure(const UAnimMontage& Montage);
#endif
};
