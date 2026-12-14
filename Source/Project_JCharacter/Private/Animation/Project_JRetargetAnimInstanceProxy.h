#pragma once

#include "Animation/AnimInstanceProxy.h"
#include "Animation/Project_JHandGripProfile.h"
#include "Animation/Project_JHandContact.h"

class UIKRetargeter;

/** Installs GT-resolved settings before the engine retarget node captures its source pose. */
struct FProject_JRetargetAnimInstanceProxy : FAnimInstanceProxy
{
	struct FHandContactUpdate
	{
		FProject_JInputPoseContact PoseContacts[2];
		FTransform WristTargets[2] = {FTransform::Identity, FTransform::Identity};
		float Alphas[2] = {};
		FName PrimaryHandBone;
		FTransform LeftWristInPrimaryHand = FTransform::Identity;
		bool bUsePrimaryHandSpace = false;
		bool bUseAuthoredCarryRotation = false;
		bool bLimitCarryReach = false;
		bool bScalePassiveGripFromInputPose = false;
		FProject_JOffHandReachabilitySettings OffHandReachability;
		EProject_JOffHandReachMode SecondaryReachMode = EProject_JOffHandReachMode::UseProfileDefault;
	};
	FHandContactUpdate HandContacts;
	// Valid for this PreUpdate only. No component, profile or socket pointers
	// survive publication. Graph goals and wrist conversion share the same anchors.
	struct FBodyAnchors
	{
		FProject_JHandGripCalibration Calibration;
		Project_J::Animation::FResolvedHandContact Hands[2];
	};
	TOptional<FBodyAnchors> Anchors;
	uint8 ContactMode = 0;
#if !UE_BUILD_SHIPPING
	bool bPreparedFoot = false;
	bool bSharedWrist = false;
#endif
	bool HasHandContactGoals() const { return bHasHandContactGoals; }

	explicit FProject_JRetargetAnimInstanceProxy(UAnimInstance* Instance) : FAnimInstanceProxy(Instance) {}
	virtual void Initialize(UAnimInstance* Instance) override;
	virtual void PreUpdate(UAnimInstance* Instance, float DeltaSeconds) override;
	virtual void PreEvaluateAnimation(UAnimInstance* Instance) override;
	virtual void AddReferencedObjects(UAnimInstance* Instance, FReferenceCollector& Collector) override;
private:
	struct FNodeDefaults
	{
		int32 Index = INDEX_NONE;
		TObjectPtr<UIKRetargeter> Asset = nullptr;
		bool bOverrideSets = false;
		TArray<FName> Sets;
		bool bApplied = false;
	};
	TWeakObjectPtr<UClass> CachedClass;
	TArray<FNodeDefaults> Nodes;
	TArray<int32> FootContactNodes;
	bool bHasHandContactGoals = false;
};
