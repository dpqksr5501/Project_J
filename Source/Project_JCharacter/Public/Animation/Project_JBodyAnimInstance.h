// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "Animation/Project_JAnimationBudgetTypes.h"
#include "Animation/Project_JHandGripProfile.h"
#include "Animation/Project_JHandContact.h"
#include "Project_JBodyAnimInstance.generated.h"

class USceneComponent;
class APawn;
class UProject_JWeaponPresentationComponent;
struct FProject_JBodyAnimInstanceProxy;

/**
 * Contact and secondary-animation controller for the UE5 body post process.
 * Computes deterministic weapon hand-grip IK targets in Component Space with
 * smooth combat-state blending and zero network replication overhead.
 */
UCLASS(Blueprintable, BlueprintType)
class PROJECT_JCHARACTER_API UProject_JBodyAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	const UProject_JHandGripProfile* GetResolvedHandGripProfile() const;
	Project_J::Animation::FResolvedHandContact GetBodyHandContact(bool bPrimary, const FProject_JHandGripCalibration& Calibration) const;

	/** Optional body profile on the visual ABP, shared across jobs using this body. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Project_J|IK|Config")
	TObjectPtr<UProject_JHandGripProfile> HandGripProfile = nullptr;

	/** Game-thread only: visual body override, character shared profile, then legacy inline calibration. */
	FProject_JHandGripCalibration GetHandGripCalibration() const;

	UProject_JBodyAnimInstance() = default;

	virtual void BeginDestroy() override;
	virtual void NativeInitializeAnimation() override;
	virtual void NativeUninitializeAnimation() override;
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;
	virtual void NativeThreadSafeUpdateAnimation(float DeltaSeconds) override;
	virtual void NativePostEvaluateAnimation() override;
	const FProject_JBodyAnimInstanceProxy& GetBodyProxyOnGameThread() const;

	uint64 GetGripTargetSnapshotFrame() const { return GripTargetSnapshotFrame; }
	uint64 GetGripPoseEvaluationFrame() const { return GripPoseEvaluationFrame; }
#if !UE_BUILD_SHIPPING
	uint8 GetRemoteContactWork() const { return RemoteContactWork; }
private:
	uint8 RemoteContactWork = 0;
public:
#endif
	/** Immutable GT snapshot consumed by the body graph's worker update. */
	const FProject_JInputPoseContact& GetInputPoseContact(bool bPrimary) const
	{ return bPrimary ? SnapshotRightInputPoseContact : SnapshotLeftInputPoseContact; }
	bool UsesAuthoredCarryRotation() const { return bUseAuthoredCarryRotation; }
	bool ShouldLimitCarryReach() const
	{
		return bCarryOverlapsActionSnapshot && bUseAuthoredCarryRotation && SmoothedLeftContactAlpha <= UE_SMALL_NUMBER;
	}

	/**
	 * Explicitly registers or clears the weapon visual component to track.
	 * Event-driven: called on equipment equip/unequip, avoiding per-frame component searches.
	 */
	UFUNCTION(BlueprintCallable, Category = "Project_J|IK|Weapon")
	void UpdateWeaponTarget(USceneComponent* InWeaponComponent, FName InSocketName = NAME_None);

	/** Force updates combat mode for immediate IK blending response. */
	UFUNCTION(BlueprintCallable, Category = "Project_J|IK|State")
	void SetCombatMode(bool bInCombatMode);

public:
	/** Target location for Right Hand Two-Bone IK effector in Component Space. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	FVector RightGripLocation = FVector::ZeroVector;

	/** Target location for Left Hand Two-Bone IK effector in Component Space (two-handed grip). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	FVector LeftGripLocation = FVector::ZeroVector;

	/** Calibrated component-space WRIST orientations. Palm conversion has already been applied. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	FRotator RightGripRotation = FRotator::ZeroRotator;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	FRotator LeftGripRotation = FRotator::ZeroRotator;

	/** Solver-independent wrist targets. Existing location/rotation pins remain compatible. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	FTransform RightWristTarget = FTransform::Identity;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	FTransform LeftWristTarget = FTransform::Identity;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	bool bRightContactTargetValid = false;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	bool bLeftContactTargetValid = false;

	/** Same-frame target for a weapon driven by the visible primary hand. The final rig evaluates it in PrimaryHandBoneName space. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	FTransform LeftGripInPrimaryHandSpace = FTransform::Identity;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	FName PrimaryHandBoneName = NAME_None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	bool bUsePrimaryHandSpaceGrip = false;

	/** Optional component-space joint targets. AnimGraphs may opt into these when authored for the follower skeleton. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	FVector RightElbowTarget = FVector::ZeroVector;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	FVector LeftElbowTarget = FVector::ZeroVector;

	/**
	 * Dynamic blending weight for Right Hand IK.
	 * Automatically interpolates between 1.0 (sheathed on back) and target combat grip alpha.
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	float RightGripAlpha = 1.0f;

	/** Dynamic blending weight for Left Hand IK (secondary grip). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	float LeftGripAlpha = 0.0f;

	/** Alias for RightGripAlpha for backward compatibility with existing Two-Bone IK blueprints. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Grip")
	float GripIKAlpha = 1.0f;

	/** Primary socket name on the weapon to align the right hand with. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Project_J|IK|Config")
	FName PrimaryGripSocketName = TEXT("WeaponGrip_R");

	/** Secondary socket name on the weapon to align the left hand with (two-handed weapons). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Project_J|IK|Config")
	FName SecondaryGripSocketName = TEXT("WeaponGrip_L");

	/** Optional curve name on Leader playing animation to dynamically drive Left Hand IK alpha. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Project_J|IK|Config")
	FName LeftHandIKCurveName = TEXT("LeftHandIK");

	/** Optional curve name on Leader playing animation to dynamically drive Right Hand IK alpha. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Project_J|IK|Config")
	FName RightHandIKCurveName = TEXT("RightHandIK");

	/** Speed of alpha interpolation during draw/sheathe transitions. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Project_J|IK|Config", meta = (ClampMin = "1.0", UIMin = "1.0"))
	float GripInterpSpeed = 12.0f;

	/** True if the character is currently in drawn/combat stance. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|State")
	bool bIsCombatMode = false;

	/** Whether combat-mode drawn grip IK is enabled (e.g. aligning hands to weapon handle in combat). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Project_J|IK|Config")
	bool bEnableCombatGripIK = true;

	/** Fallback: automatically queries weapon component on owner actor if not explicitly set (default false for production). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Project_J|IK|Config")
	bool bAutoDetectWeaponIfNull = false;

	/** Current animation quality tier inherited from the Leader character. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Quality")
	EProject_JAnimBudgetTier CurrentQualityTier = EProject_JAnimBudgetTier::Local;

	/** Opt in only after accessory-only PA writes and BoolAlpha bindings have been inspected. Default preserves existing/custom graphs. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Project_J|IK|Quality")
	bool bAllowSecondaryMotionBudget = false;

	/** Cosmetic body physics on the animated body; inherited quality, never gameplay pose ownership. */
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Quality")
	bool bEnableSecondaryMotion = true;

	/** Optional sections driven by the garment solver. An empty list preserves the shared quality gate. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Project_J|IK|Quality")
	TArray<FName> GarmentMotionSlots;

	/** Shared budget plus actual section visibility, sampled on the game thread. */
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Quality")
	bool bEnableGarmentMotion = true;

	/** Derived after contact-alpha interpolation; gates body contact controls without a second blend clock. */
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Quality")
	bool bHasActiveHandContact = false;

	/** Whether Hand IK is enabled under the current quality tier. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Quality")
	bool bTierAllowsHandIK = true;

	/** Whether Foot IK is enabled under the current quality tier. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Project_J|IK|Quality")
	bool bTierAllowsFootIK = true;

protected:
	friend class FProjectJSecondaryHandContactTest;
	TArray<int32, TInlineAllocator<2>> GarmentMotionIndices;
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
	virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy) override;
	/** Weak reference to the currently tracked weapon visual component. */
	UPROPERTY(Transient)
	TWeakObjectPtr<USceneComponent> CachedWeaponComponent = nullptr;

	/** Weak reference to weapon presentation component on owner if present. */
	UPROPERTY(Transient)
	TWeakObjectPtr<UProject_JWeaponPresentationComponent> CachedPresentationComp = nullptr;

	/** Cached game-thread snapshot passed to worker thread evaluation. */
	FTransform SnapshotRightGripWorldTransform = FTransform::Identity;
	FTransform SnapshotLeftGripWorldTransform = FTransform::Identity;
	FTransform SnapshotOwningCompWorldTransform = FTransform::Identity;
	FTransform SnapshotLeftGripInPrimaryHandSpace = FTransform::Identity;
	FName SnapshotPrimaryHandBoneName = NAME_None;
	bool bHasPrimaryHandSpaceGripSnapshot = false;
	bool bAuthoredCarryRotationSnapshot = false;
	bool bCarryOverlapsActionSnapshot = false;
	bool bPassiveLeftActionBlendSnapshot = false;
	bool bScalePassiveGripFromInputPoseSnapshot = false;
	bool bHasValidRightSnapshot = false;
	/** A hand-driven weapon cannot be an IK target for that same hand, even for one fading frame. */
	bool bPrimaryIKSuppressedSnapshot = false;
	bool bContactRecoverySnapshot = false;
	uint64 GripTargetSnapshotFrame = MAX_uint64;
	uint64 GripPoseEvaluationFrame = MAX_uint64;
	bool bHasValidLeftSnapshot = false;
	FProject_JInputPoseContact SnapshotRightInputPoseContact;
	FProject_JInputPoseContact SnapshotLeftInputPoseContact;
	float TargetRightAlphaSnapshot = 1.0f;
	float TargetLeftAlphaSnapshot = 0.0f;
	float LeftCarryAlphaSnapshot = 0.0f;
	float SmoothedLeftContactAlpha = 0.0f;
	bool bUseAuthoredCarryRotation = false;
	FVector SnapshotRightElbowTarget = FVector::ZeroVector;
	FVector SnapshotLeftElbowTarget = FVector::ZeroVector;
	FProject_JOffHandReachabilitySettings SnapshotOffHandReachability;
	EProject_JOffHandReachMode SnapshotSecondaryReachMode = EProject_JOffHandReachMode::UseProfileDefault;
};
