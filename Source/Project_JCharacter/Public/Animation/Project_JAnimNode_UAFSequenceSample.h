#pragma once

#include "Animation/AnimNodeBase.h"
#include "Project_JAnimNode_UAFSequenceSample.generated.h"

struct FProject_JUAFBlendStackCache;

/** Evaluates supported presentation poses in UAF while the authored node owns animation updates. */
USTRUCT(BlueprintInternalUseOnly)
struct PROJECT_JCHARACTER_API FProject_JAnimNode_UAFSequenceSample : public FAnimNode_Base
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Links)
	FPoseLink Source;

	UPROPERTY()
	bool bBlendStackOutput = false;

	UPROPERTY()
	bool bMontageSlotOutput = false;

	UPROPERTY()
	bool bJobAnimationOutput = false;

	UPROPERTY()
	bool bMeshSpaceAdditiveOutput = false;

	virtual void Initialize_AnyThread(const FAnimationInitializeContext& Context) override;
	virtual void CacheBones_AnyThread(const FAnimationCacheBonesContext& Context) override;
	virtual void Update_AnyThread(const FAnimationUpdateContext& Context) override;
	virtual void Evaluate_AnyThread(FPoseContext& Output) override;
	virtual void GatherDebugData(FNodeDebugData& DebugData) override;

private:
#if PROJECT_J_WITH_UAF_LOCOMOTION
	TSharedPtr<FProject_JUAFBlendStackCache> BlendStackCache;
#endif
};
