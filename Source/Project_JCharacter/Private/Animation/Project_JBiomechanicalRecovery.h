#pragma once

#include "CoreMinimal.h"
#include "Animation/Project_JHandGripProfile.h"

namespace Project_J::Animation::BioRecovery
{
	/** Rig-agnostic torso + neck/head coordinate frame & avoidance cylinder in component space. */
	struct FTorsoFrame
	{
		FVector Center = FVector::ZeroVector;
		FVector SpineTop = FVector::ZeroVector;
		FVector Forward = FVector(0.0, 1.0, 0.0);
		FVector Right = FVector(-1.0, 0.0, 0.0);
		FVector Up = FVector(0.0, 0.0, 1.0);
		double Radius = 14.0;
		double MinZ = 60.0;
		double MaxZ = 180.0;
		bool bValid = false;
	};

	inline float SmootherStep(float Edge0, float Edge1, float X)
	{
		const float T = FMath::Clamp((X - Edge0) / FMath::Max(UE_SMALL_NUMBER, Edge1 - Edge0), 0.f, 1.f);
		return T * T * T * (T * (T * 6.f - 15.f) + 10.f);
	}

	/** Keep Target in the same quaternion hemisphere as Reference to prevent 360-deg flips. */
	inline FQuat EnsureSameHemisphere(const FQuat& Target, const FQuat& Reference)
	{
		return (Target | Reference) < 0.0 ? -Target : Target;
	}

	/** Compute clamped angular velocity vector (rad/s) from Prev to Curr over Delta seconds. */
	FVector ComputeClampedAngularVelocity(const FQuat& Prev, const FQuat& Curr, float Delta, double MaxRadPerSec = 10.0);

	/** Daniel Holden style Dead Blending for positions: extrapolates velocity with exponential decay, then cross-fades. */
	FVector DeadBlendPosition(const FVector& StartPos, const FVector& StartVel, const FVector& TargetPos,
		float Age, float Duration, float HalfLife);

	/** Staged Dead Blending for positions: holds extrapolated follow-through for [0..HoldDur], then blends over [HoldDur..TotalDur]. */
	FVector DeadBlendPositionStaged(const FVector& StartPos, const FVector& StartVel, const FVector& TargetPos,
		float Age, float HoldDuration, float TotalDuration, float HalfLife);

	/** Daniel Holden style Dead Blending for orientations with safe hemisphere continuity. */
	FQuat DeadBlendRotation(const FQuat& StartRot, const FVector& StartAngVel, const FQuat& TargetRot,
		float Age, float Duration, float HalfLife);

	/** Staged Dead Blending for orientations: holds follow-through inertia for [0..HoldDur], then blends over [HoldDur..TotalDur]. */
	FQuat DeadBlendRotationStaged(const FQuat& StartRot, const FVector& StartAngVel, const FQuat& TargetRot,
		float Age, float HoldDuration, float TotalDuration, float HalfLife, double MaxExtrapDegrees = 18.0);

	/**
	 * Build rig-agnostic torso + neck/head coordinate frame and collision cylinder from live skeleton bones.
	 * Uses Cross(Right, Up) * ForwardCrossSign so Forward ALWAYS points out of the live chest at any twist/turn
	 * angle (0..360 deg) and can NEVER flip 180 degrees mid-recovery!
	 */
	FTorsoFrame BuildTorsoFrame(const FVector& PelvisPos, const FVector& SpineTopPos,
		const FVector& LeftShoulderPos, const FVector& RightShoulderPos,
		const FVector& RefForwardHint, double ForwardCrossSign = 1.0);

	/**
	 * Compute an anatomically safe outer-arc hand target in component space.
	 * Uses torso-centered cylindrical coordinates constrained to each arm's reachable
	 * front/lateral hemisphere so an arm can never wrap behind the back or clip through the chest/neck.
	 */
	FVector EvaluateOuterArcHandPosition(const FVector& StartHandPos, const FVector& TargetHandPos,
		const FTorsoFrame& Torso, bool bIsRightArm, float Phase, double HandClearance = 8.5);

	/** Push an arbitrary hand position outside the torso + neck/head cylinder if it penetrates. */
	FVector EnforceTorsoClearance(const FVector& HandPos, const FTorsoFrame& Torso,
		bool bIsRightArm, double HandClearance = 8.5);

	/**
	 * Real 3D blade-segment, forearm-chord & torso/neck/head clearance for weapon hands.
	 * Uses the weapon's true blade direction & length when provided (exact segment-to-cylinder closest point, O(1)),
	 * plus shoulder-to-hand forearm chord clearance so neither the forearm nor the blade clips through the chest.
	 */
	FVector EnforceBladeAndTorsoClearance(const FVector& HandPos, const FQuat& HandRot, const FTorsoFrame& Torso,
		bool bIsRightArm, double HandClearance = 12.5,
		const FVector* BladeAxisInHandLocal = nullptr, float BladeLengthCm = 0.f,
		FQuat* InOutHandRot = nullptr, const FVector* ShoulderPos = nullptr);

	/** Compute an anatomically safe outward/downward elbow pole direction that never collapses into the ribs. */
	FVector ComputeAnatomicalElbowPole(const FVector& ShoulderPos, const FVector& ElbowPos,
		const FVector& HandPos, const FTorsoFrame& Torso, bool bIsRightArm);

	/**
	 * Decompose local rotation relative to RefLocal into Swing * Twist around TwistAxis,
	 * clamp both to anatomical limits, and keep hemisphere continuous with PrevLocal.
	 */
	FQuat ClampAnatomicalJointRotation(const FQuat& CandidateLocal, const FQuat& RefLocal,
		const FQuat& PrevLocal, const FVector& TwistAxis, float MaxSwingDegrees, float MaxTwistDegrees);

	/** Clamp Pelvis height softly so neither leg exceeds SoftRatio * MaxLegLength (eliminates knee snap). */
	FVector ApplySoftIKPelvisClamp(const FVector& DesiredPelvis, const FVector& HipToThighL,
		const FVector& HipToThighR, const FVector& FootL, const FVector& FootR,
		double MaxLegLenL, double MaxLegLenR, const FVector& UpAxis, double SoftRatio = 0.972);

	/** Per-instance stateful hysteresis memory for anatomical off-hand reachability gating. */
	struct FOffHandReachabilityState
	{
		float SmoothedGateAlpha = 1.0f;
		float ReattachConfirmTimer = 0.0f;
		bool bDetached = false;
		bool bInitialized = false;

		void Reset()
		{
			SmoothedGateAlpha = 1.0f;
			ReattachConfirmTimer = 0.0f;
			bDetached = false;
			bInitialized = false;
		}
	};

	struct FOffHandReachabilityResult
	{
		/** Final smooth multiplier [0..1] to apply to secondary hand IK alpha (0 = detached to clean FK). */
		float GateAlpha = 1.0f;
		/** Organic clavicle protraction weight [0..1] in the near-limit band right before detaching. */
		float ClavicleProtractAlpha = 0.0f;
		/** Measured Target distance / MaxArmLength ratio. */
		float ReachRatio = 0.0f;
		bool bDetached = false;
	};

	/**
	 * Shared, zero-allocation anatomical reachability + behind-head/torso occlusion + hysteresis evaluator.
	 * Works for any humanoid weapon/class (1H, 2H, 1H<->2H hybrid) and degrades gracefully on minimal test rigs.
	 */
	FOffHandReachabilityResult EvaluateOffHandReachability(
		const FVector& ShoulderPos,
		const FVector& TargetPos,
		double MaxArmLength,
		const FTorsoFrame& Torso,
		double ShoulderWidth,
		bool bIsRightOffHand,
		const FProject_JOffHandReachabilitySettings& Settings,
		EProject_JOffHandReachMode ModeOverride,
		float DeltaTime,
		FOffHandReachabilityState& InOutState);
}
