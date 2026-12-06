#pragma once

#include "CoreMinimal.h"
#include "BoneControllers/AnimNode_SkeletalControlBase.h"
#include "Animation/Project_JHandGripProfile.h"
#include "Project_JAnimNode_HandContactGoals.generated.h"

struct FProject_JRetargetAnimInstanceProxy;

/** Publish calibrated, alpha-blended wrist goals from this input pose. Does not solve or move the body. */
USTRUCT(BlueprintInternalUseOnly)
struct PROJECT_JCHARACTER_API FProject_JAnimNode_HandContactGoals : public FAnimNode_SkeletalControlBase
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category="Goals")
	FBoneReference PrimaryGoalBone;
	UPROPERTY(EditAnywhere, Category="Goals")
	FBoneReference SecondaryGoalBone;
	virtual bool HasPreUpdate() const override { return true; }
	virtual void PreUpdate(const UAnimInstance* Instance) override;
	virtual void Initialize_AnyThread(const FAnimationInitializeContext& Context) override;
	virtual void UpdateInternal(const FAnimationUpdateContext& Context) override;
	virtual void InitializeBoneReferences(const FBoneContainer& Bones) override;
	virtual bool IsValidToEvaluate(const USkeleton*, const FBoneContainer& Bones) override;
	virtual void EvaluateSkeletalControl_AnyThread(FComponentSpacePoseContext& Output, TArray<FBoneTransform>& Transforms) override;
private:
	const FProject_JRetargetAnimInstanceProxy* ContactProxy = nullptr;
	struct FTarget
	{
		FProject_JInputPoseContact Relative;
		FTransform Component = FTransform::Identity;
		float Alpha = 0.f;
	};
	FTarget Targets[2];
	FName Hands[2], CachedHands[2], CachedGoals[2], CachedReferences[2];
	FCompactPoseBoneIndex HandIndices[2] = {FCompactPoseBoneIndex(INDEX_NONE),FCompactPoseBoneIndex(INDEX_NONE)};
	FCompactPoseBoneIndex GoalIndices[2] = {FCompactPoseBoneIndex(INDEX_NONE),FCompactPoseBoneIndex(INDEX_NONE)};
	FCompactPoseBoneIndex ReferenceIndices[2] = {FCompactPoseBoneIndex(INDEX_NONE),FCompactPoseBoneIndex(INDEX_NONE)};
	bool bFollowPublishedPrimary = false;
	bool bKeepSecondaryRotation = false;
	bool bLimitSecondaryCarryReach = false;
	FVector SecondaryPalmInHand = FVector::ZeroVector;
	bool bBonesValid = false;
	// Data-driven off-hand anatomical reachability & hysteresis state (zero heap allocations)
	FProject_JOffHandReachabilitySettings OffHandReachSettings;
	EProject_JOffHandReachMode OffHandReachMode = EProject_JOffHandReachMode::UseProfileDefault;
	FCompactPoseBoneIndex SecondaryUpperIndex = FCompactPoseBoneIndex(INDEX_NONE);
	FCompactPoseBoneIndex SecondaryForearmIndex = FCompactPoseBoneIndex(INDEX_NONE);
	FCompactPoseBoneIndex PrimaryUpperIndex = FCompactPoseBoneIndex(INDEX_NONE);
	FCompactPoseBoneIndex PelvisIndex = FCompactPoseBoneIndex(INDEX_NONE);
	FCompactPoseBoneIndex SpineTopIndex = FCompactPoseBoneIndex(INDEX_NONE);
	FVector RefForwardAxis = FVector(0.0, 1.0, 0.0);
	float PendingDeltaTime = 0.0f;
	float OffHandReachGateAlpha = 1.0f;
	float OffHandReattachTimer = 0.0f;
	bool bOffHandDetached = false;
	bool bOffHandReachInit = false;
	FName ReferenceName(int32 Side) const;
};
