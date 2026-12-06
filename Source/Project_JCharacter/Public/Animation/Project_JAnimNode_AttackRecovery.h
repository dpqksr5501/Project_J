#pragma once

#include "Animation/AnimNodeBase.h"
#include "Animation/Project_JGuidedArmSolver.h"
#include "Animation/Project_JHandGripProfile.h"
#include "BoneContainer.h"
#include "BonePose.h"
#include "Project_JAnimNode_AttackRecovery.generated.h"

USTRUCT(BlueprintType)
struct FProject_JAttackRecoveryFrame
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Recovery")
	int32 Visit = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category="Recovery")
	bool bSettle = false;

	UPROPERTY(BlueprintReadOnly, Category="Recovery")
	bool bCapture = false;

	UPROPERTY(BlueprintReadOnly, Category="Recovery")
	bool bGroundedStance = false;

	UPROPERTY(BlueprintReadOnly, Category="Recovery")
	bool bHasTimeForPlantedStep = false;

	// Runtime-only snapshot (populated on GameThread each tick, zero allocations, 100% worker-thread safe).

	/** 0 = Off (Baseline), 1 = Pure Runtime Biomechanical Recovery (Default). */
	uint8 Mode = 1;

	/** True whenever the player is moving (WASD/airborne/replicated velocity). */
	bool bIsMoving = false;

	/** True when an active recovery was interrupted by a new action/dodge/hit (triggers immediate release). */
	bool bInterrupted = false;

	/** True when the montage already played a slow authored upper-body return (e.g. Greatsword shoulder-hoist). */
	bool bAuthoredUpperReturn = false;

	/** Current world Actor yaw (degrees) for turn-angle-responsive upper-body acceleration during sharp pivots. */
	float ActorYawDeg = 0.f;

	/** Live DefaultSlot montage weight [0..1]; used to mask sped-up montage tails with CachedIdle (zero sword pop!). */
	float MontageSlotWeight = 0.f;

	/** Invalidation key for CachedIdle whenever combat style/weapon changes. */
	uint32 StyleCacheKey = 0;

	/** True weapon blade direction in primary hand local space & blade length resolved from equipped weapon tip socket. */
	FVector WeaponBladeAxisInHandLocal = FVector(0.0, 1.0, 0.0);
	float WeaponBladeLengthCm = 0.f;
	bool bHasWeaponBladeAxis = false;

	/** True if this class's primary weapon hand is the left hand (resolved from HandGripProfile; false = right hand default). */
	bool bPrimaryHandIsLeft = false;

	/** High-level recovery pacing resolved from HandGripProfile DA and scaled by CVar. */
	float MinRecoveryDuration = 1.40f;
	float MaxRecoveryDuration = 1.65f;
	float AuthoredReturnMinLowerDuration = 1.05f;
	float AuthoredReturnMaxLowerDuration = 1.35f;
	float MovingUpperDurationMin = 0.72f;
	float MovingUpperDurationMax = 0.92f;

	/** Off-hand readiness style & late socket-catch ratio resolved from HandGripProfile DA. */
	FProject_JOffHandReachabilitySettings OffHandReachability;

	/** Grounded CastUpperBody state (standing & walking cast support). */
	bool bCastActive = false;
	bool bCastStationary = false;
	int32 CastVisit = INDEX_NONE;
	float CastNormalizedTime = 0.f;
	float CastElapsed = 0.f;
	float CastDuration = 0.f;
};

/**
 * Pure runtime, rig-agnostic biomechanical post-attack & cast recovery node.
 * - Zero borrowed mocap clips, zero heap allocations per frame, 100% worker-thread safe.
 * - Never contributes root motion or gameplay events; bypassed on dedicated server and distant LODs.
 * - Combines continuous Dead Blending, foot-locked procedural stepping, Torso-relative weapon arm
 *   filtering, turn-angle-responsive moving recovery acceleration, and pure-FK off-hand late rejoin.
 */
USTRUCT(BlueprintInternalUseOnly)
struct PROJECT_JCHARACTER_API FProject_JAnimNode_AttackRecovery : public FAnimNode_Base
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Links")
	FPoseLink SourcePose;

	UPROPERTY(EditAnywhere, Category="Recovery", meta=(PinShownByDefault))
	FProject_JAttackRecoveryFrame RecoveryFrame;

	virtual void Initialize_AnyThread(const FAnimationInitializeContext& Context) override;
	virtual void CacheBones_AnyThread(const FAnimationCacheBonesContext& Context) override;
	virtual void Update_AnyThread(const FAnimationUpdateContext& Context) override;
	virtual void Evaluate_AnyThread(FPoseContext& Output) override;

private:
	static constexpr int32 SpineJointCount = 6;   // spine_01, spine_02, spine_03, spine_04, spine_05, neck_01
	static constexpr int32 ClavicleStartIdx = 6;  // clavicle_l, clavicle_r
	static constexpr int32 UpperArmStartIdx = 8;  // upperarm_l, upperarm_r
	static constexpr int32 LowerArmStartIdx = 10; // lowerarm_l, lowerarm_r
	static constexpr int32 HandStartIdx = 12;     // hand_l, hand_r
	static constexpr int32 UpperJointCount = 14;  // 6 spine + 2 clavicles + 2 upperarm + 2 lowerarm + 2 hand

	void ResetRecoveryState();
	void EvaluateRecovery(FPoseContext& Output);
	void EvaluateCastStanceBrace(FPoseContext& Output);
	void ApplyBiomechanicalArms(FCSPose<FCompactPose>& ComponentPose, FCompactPose& OutPose,
		const FTransform& GoalHandL, const FTransform& GoalHandR,
		float EffectiveUpperAge, float HoldDuration, float TotalDuration,
		float UpperPhase, float ArmPhase, float UpperAlpha,
		float CleanLiveTargetWeight, float PivotTurnWeight,
		bool bUseOuterArc, bool bSkipOuterIK);

	// Resolved compact bone indices
	TStaticArray<FCompactPoseBoneIndex, UpperJointCount> Joints;
	FCompactPoseBoneIndex TopSpineBone = FCompactPoseBoneIndex(INDEX_NONE);
	FCompactPoseBoneIndex Hip = FCompactPoseBoneIndex(INDEX_NONE);
	TStaticArray<TStaticArray<FCompactPoseBoneIndex, 3>, 2> Legs; // thigh, calf, foot
	TStaticArray<TStaticArray<FCompactPoseBoneIndex, 3>, 2> Arms; // upperarm, lowerarm, hand

	// Reference skeleton geometry (rig-agnostic, cached once per LOD/skeleton)
	TStaticArray<FQuat, UpperJointCount> RefLocalRot;
	TStaticArray<float, 2> RefAnkleHeight;
	TStaticArray<double, 2> RefLegLength;
	FVector RefPelvisPos = FVector::ZeroVector;
	TStaticArray<FVector, 2> RefFeetPos;
	FVector RefForwardAxis = FVector(0.0, 1.0, 0.0);
	FVector RefRightAxis = FVector(-1.0, 0.0, 0.0);
	FVector RefUpAxis = FVector(0.0, 0.0, 1.0);
	double RefForwardCrossSign = 1.0;
	bool bHaveFeet = false;
	bool bHaveArms = false;

	// Dead-blended capture snapshot (pose + velocities)
	TStaticArray<FQuat, UpperJointCount> AnchorLocalRot;
	TStaticArray<FVector, UpperJointCount> AnchorLocalAngVel;
	TStaticArray<FQuat, UpperJointCount> PrevCapturedLocalRot;
	TStaticArray<FQuat, UpperJointCount> PrevSolvedLocalRot;

	FVector AnchorHipPos = FVector::ZeroVector;
	FVector AnchorHipVel = FVector::ZeroVector;
	FVector PrevCapturedHipPos = FVector::ZeroVector;
	FQuat AnchorHipRot = FQuat::Identity;
	FVector AnchorHipAngVel = FVector::ZeroVector;
	FQuat PrevCapturedHipRot = FQuat::Identity;
	FQuat PrevSolvedHipRot = FQuat::Identity;
	float AnchorActorYawDeg = 0.f;
	FVector AnchorTorsoForward = FVector(0.0, 1.0, 0.0);
	bool bHasAnchorTorsoForward = false;

	TStaticArray<FTransform, 2> AnchorFeetCS;
	TStaticArray<FVector, 2> AnchorKneePole;
	TStaticArray<FTransform, 2> AnchorHandsCS;
	Project_J::Animation::FGuidedArmBendState PrimaryArmBendState;

	// Monotonic recovery playback & Torso-relative smooth filtering state (compact, zero heap alloc)
	int32 CapturedVisit = INDEX_NONE;
	bool bHasVelocitySample = false;
	bool bLowerBodyReleased = false;
	float Delta = 0.f;
	float LowerProgress = 0.f;
	float UpperProgress = 0.f;
	float Duration = 0.f;
	float UpperDuration = 0.f;
	float LowerBodyWeight = 0.f;
	int32 SwingFootIndex = 0;

	bool bArmDepartCaptured = false;
	FVector PrimaryArmDepartRelTorso = FVector::ZeroVector;
	bool bHasSmoothedArmTarget = false;
	FVector SmoothedHandRelTorso = FVector::ZeroVector;
	FQuat SmoothedHandRotRelTorso = FQuat::Identity;

	bool bHasFilteredLiveTargets = false;
	FVector FilteredTargetHipPos = FVector::ZeroVector;
	FQuat FilteredTargetHipRot = FQuat::Identity;
	TStaticArray<FTransform, 2> FilteredTargetFeetCS;
	TStaticArray<FTransform, 2> FilteredTargetHandsCS;

	// Passively cached clean Combat Idle pose for the current weapon style (masks sped-up montage tails cleanly!)
	// Throttled at ~8Hz during idle to avoid unnecessary per-frame FCSPose construction across MMO crowds.
	bool bHasCachedIdle = false;
	uint32 CachedIdleStyleKey = 0;
	float IdleCacheCooldown = 0.f;
	TStaticArray<FQuat, UpperJointCount> CachedIdleLocalRot;
	FVector CachedIdleHipPos = FVector::ZeroVector;
	FQuat CachedIdleHipRot = FQuat::Identity;
	TStaticArray<FTransform, 2> CachedIdleFeetCS;
	TStaticArray<FTransform, 2> CachedIdleHandsCS;

	// Auto-bypass latch when a future class's full-body authored return already ends upright in Idle
	bool bRecoveryBypassedAlreadyIdle = false;

	// CastUpperBody standing brace & walking spine coupling state
	float CastBraceWeight = 0.f;
	float CastWalkSpineWeight = 0.f;
	int32 ActiveCastVisit = INDEX_NONE;
};
