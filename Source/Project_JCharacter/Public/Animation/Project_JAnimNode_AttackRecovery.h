#pragma once

#include "Animation/AnimNodeBase.h"
#include "Animation/Project_JGuidedArmSolver.h"
#include "Animation/Project_JAttackRecoveryFrame.h"
#include "BoneContainer.h"
#include "BonePose.h"
#include "Project_JAnimNode_AttackRecovery.generated.h"

/**
 * Pure runtime, rig-agnostic biomechanical post-attack & cast recovery node.
 * - Runtime-only return driven by the animation proxy snapshot.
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

	virtual bool HasPreUpdate() const override { return true; }
	virtual void PreUpdate(const UAnimInstance* Instance) override;
	virtual void Initialize_AnyThread(const FAnimationInitializeContext& Context) override;
	virtual void CacheBones_AnyThread(const FAnimationCacheBonesContext& Context) override;
	virtual void Update_AnyThread(const FAnimationUpdateContext& Context) override;
	virtual void Evaluate_AnyThread(FPoseContext& Output) override;

private:
	friend class FProjectJAttackRecoveryTransitionsTest;
	static constexpr int32 SpineJointCount = 6;   // spine_01, spine_02, spine_03, spine_04, spine_05, neck_01
	static constexpr int32 ClavicleStartIdx = 6;  // clavicle_l, clavicle_r
	static constexpr int32 UpperArmStartIdx = 8;  // upperarm_l, upperarm_r
	static constexpr int32 LowerArmStartIdx = 10; // lowerarm_l, lowerarm_r
	static constexpr int32 HandStartIdx = 12;     // hand_l, hand_r
	static constexpr int32 UpperJointCount = 14;  // 6 spine + 2 clavicles + 2 upperarm + 2 lowerarm + 2 hand

	void ResetRecoveryState();
	void ResetPresentationState();
	void RememberRecoveryPose(const FCompactPose& Pose);
	void BlendInterruptedReturn(FCompactPose& Pose);
	// Allocated only when this avatar actually evaluates a return. Ordered by role, not LOD indices.
	struct FReturnJoint
	{
		FQuat4f Rotation;
		FVector3f Position;
	};
	TArray<FReturnJoint> ReturnPose;
	int32 ReturnOwner = INDEX_NONE;
	int32 BlendRecipient = INDEX_NONE;
	float RemainingReturn = 0.f;
	template<typename Func> void ForReturnJoints(Func&& Visit) const
	{
		int32 Role = 0;
		for (const auto Joint : Joints) Visit(Joint, Role++);
		Visit(Neck02Bone, Role++);
		Visit(HeadBone, Role++);
		if (!bHaveFeet) return;
		Visit(Hip, Role++);
		for (const auto& Leg : Legs)
			for (const auto Joint : Leg) Visit(Joint, Role++);
	}
	void CaptureAnchor(const FPoseContext& Output);
	void EvaluateRecovery(FPoseContext& Output);
	void ApplyGroundedReturn(FCompactPose& OutPose, FCSPose<FCompactPose>& LiveTargetCS,
		const FVector& TargetHip, const FQuat& TargetHipRot, const TStaticArray<FTransform, 2>& TargetFeetCS);
	void EvaluateCastStanceBrace(FPoseContext& Output);
	void ApplyArmContinuity(FCompactPose& Pose, FCSPose<FCompactPose>& ComponentPose);
	bool ApplyBiomechanicalArms(FCSPose<FCompactPose>& ComponentPose, FCompactPose& OutPose,
		const FTransform& GoalHandL, const FTransform& GoalHandR,
		float EffectiveUpperAge, float HoldDuration, float TotalDuration,
		float UpperPhase, float ArmPhase, float UpperAlpha,
		float CleanLiveTargetWeight, float PivotTurnWeight, float MoveShare,
		bool bUseOuterArc, bool bSkipOuterIK);

	const struct FProject_JCharacterAnimInstanceProxy* RecoveryProxy = nullptr;
	FProject_JAttackRecoveryFrame Frame;
	FProject_JAttackRecoveryOwnership PoseOwnership;
	FGraphTraversalCounter LastUpdate;
	float PendingDelta = 0.f;
	float SampleDelta = 0.f;
	const UObject* BoneAsset = nullptr;

	// Resolved compact bone indices
	TStaticArray<FCompactPoseBoneIndex, UpperJointCount> Joints;
	FCompactPoseBoneIndex TopSpineBone = FCompactPoseBoneIndex(INDEX_NONE);
	FCompactPoseBoneIndex Neck02Bone = FCompactPoseBoneIndex(INDEX_NONE);
	FCompactPoseBoneIndex HeadBone = FCompactPoseBoneIndex(INDEX_NONE);
	FCompactPoseBoneIndex Hip = FCompactPoseBoneIndex(INDEX_NONE);
	TStaticArray<TStaticArray<FCompactPoseBoneIndex, 3>, 2> Legs; // thigh, calf, foot
	TStaticArray<TStaticArray<FCompactPoseBoneIndex, 3>, 2> Arms; // upperarm, lowerarm, hand

	// Reference skeleton geometry (rig-agnostic, cached once per LOD/skeleton)
	TStaticArray<FQuat, UpperJointCount> RefLocalRot;
	TStaticArray<double, 2> RefLegLength;
	FVector RefPelvisLocal = FVector::ZeroVector;
	TStaticArray<FVector, 2> RefFeetPos;
	TStaticArray<FVector, 2> FootCenterLocal;
	FVector RefForwardAxis = FVector(0.0, 1.0, 0.0);
	FVector RefRightAxis = FVector(-1.0, 0.0, 0.0);
	FVector RefUpAxis = FVector(0.0, 0.0, 1.0);
	double RefForwardCrossSign = 1.0;
	bool bHaveFeet = false;
	bool bHaveArms = false;

	// Dead-blended capture snapshot (pose + velocities)
	TStaticArray<FQuat, UpperJointCount> AnchorLocalRot;
	TStaticArray<FVector, SpineJointCount> AnchorSpineLocalPos;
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
	FQuat AnchorHeadCSRot = FQuat::Identity;
	FQuat AnchorNeck02LocalRot = FQuat::Identity;
	FQuat AnchorHeadLocalRot = FQuat::Identity;
	FQuat PrevSolvedNeck02Rot = FQuat::Identity;
	FQuat PrevSolvedHeadRot = FQuat::Identity;
	bool bHasAnchorHeadCS = false;
	float AnchorActorYawDeg = 0.f;
	FVector AnchorTorsoForward = FVector(0.0, 1.0, 0.0);
	bool bHasAnchorTorsoForward = false;

	TStaticArray<FTransform, 2> AnchorFeetCS;
	TStaticArray<FVector, 2> AnchorFootVelocity;
	double InitialLegReach = 1.;
	TStaticArray<FVector, 2> AnchorKneePole;
	TStaticArray<FQuat, 4> StanceLegRot; // last solved thigh/calf locals before movement
	TStaticArray<FTransform, 2> AnchorHandsCS;
	Project_J::Animation::FGuidedArmBendState PrimaryArmBendState;

	// Monotonic recovery playback & Torso-relative smooth filtering state (compact, zero heap alloc)
	int32 CapturedVisit = INDEX_NONE;
	bool bHasVelocitySample = false;
	bool bLowerBodyReleased = false;
	bool bMovingRecovery = false;
	float Delta = 0.f;
	float LowerProgress = 0.f;
	float UpperProgress = 0.f;
	float Duration = 0.f;
	float UpperDuration = 0.f;
	float MovingUpperDuration = 0.f;
	float LowerBodyWeight = 0.f;
	float DeepCrouchFactor = 0.f;
	int32 SwingFootIndex = 0;
	int32 ReleaseFootIndex = 0;
	float StepTransferPhase = 0.55f;
	float DepartureLift[2] = {};

	bool bArmDepartCaptured = false;
	bool bTwoHandedGuard = false;
	FVector PrimaryArmDepartRelTorso = FVector::ZeroVector;
	FVector SmoothedHandRelTorso = FVector::ZeroVector;
	FQuat SmoothedHandRotRelTorso = FQuat::Identity;
	FVector AnchorWristAngularVelocity = FVector::ZeroVector;
	FQuat PreviousWristCS = FQuat::Identity;
	FQuat PreviousChestCS = FQuat::Identity;
	bool bArmsNeedCatchup = false;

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
	TStaticArray<FVector, SpineJointCount> CachedIdleSpineLocalPos;
	FVector CachedIdleHipPos = FVector::ZeroVector;
	FQuat CachedIdleHipRot = FQuat::Identity;
	FQuat CachedIdleHeadCSRot = FQuat::Identity;
	FQuat CachedIdleNeck02LocalRot = FQuat::Identity;
	FQuat CachedIdleHeadLocalRot = FQuat::Identity;
	bool bHasCachedIdleHeadCS = false;
	TStaticArray<FTransform, 2> CachedIdleFeetCS;
	TStaticArray<FTransform, 2> CachedIdleHandsCS;

	// Auto-bypass latch when a future class's full-body authored return already ends upright in Idle
	bool bRecoveryBypassedAlreadyIdle = false;

	// CastUpperBody standing brace & walking spine coupling state
	float CastBraceWeight = 0.f;
	float CastWalkSpineWeight = 0.f;
	int32 ActiveCastVisit = INDEX_NONE;
	float CastPoseElapsed = 0.f;
	float CastPoseDuration = 0.f;
};
