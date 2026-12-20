#pragma once

#include "CoreMinimal.h"
#include "BoneContainer.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "Animation/Project_JHandGripProfile.h"

namespace Project_J::Animation::BioRecovery
{
	inline const FName RecoveryUpperPhaseAttribute(TEXT("ProjectJ.AttackRecovery.UpperPhase"));
	inline const FName GuardedHandGoalAttribute(TEXT("ProjectJ.HandContact.GuardedGoal"));

	inline constexpr float MaxRecoveryEvaluationDelta = 0.1f;

	inline float SanitizeRecoveryDelta(float Delta)
	{
		return FMath::IsFinite(Delta) ? FMath::Clamp(Delta, 0.f, 1.f) : 0.f;
	}

	inline bool ShouldBypassAuthoredReturn(bool bAuthored, float HipDrop, float FootSpan, float HandTravel)
	{
		return bAuthored && HipDrop < 4.f && FootSpan < 7.f && HandTravel < 14.f;
	}

	inline void LimitWristTargetStep(FVector& Position, FQuat& Rotation, const FVector& NextPosition,
		const FQuat& NextRotation, float Delta, bool bMoving)
	{
		// The rate limit also has a per-evaluation ceiling for hitches and skipped evaluations.
		const double StepTime = FMath::Min(SanitizeRecoveryDelta(Delta), 1.f / 28.f);
		Position += (NextPosition - Position).GetClampedToMaxSize((bMoving ? 520.0 : 220.0) * StepTime);
		const double Angle = Rotation.AngularDistance(NextRotation);
		const double Limit = FMath::DegreesToRadians((bMoving ? 720.0 : 280.0) * StepTime);
		Rotation = Angle > Limit
			? FQuat::Slerp(Rotation, NextRotation, Limit / Angle).GetNormalized()
			: NextRotation;
	}

	void ResolveReachTorsoBones(const FBoneContainer& Bones, FCompactPoseBoneIndex& Pelvis, FCompactPoseBoneIndex& Spine);
	double ResolveReachForwardSign(const FBoneContainer& Bones, FCompactPoseBoneIndex Left, FCompactPoseBoneIndex Right);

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

	inline float SmoothStep(float Edge0, float Edge1, float X)
	{
		if (!FMath::IsFinite(X) || !FMath::IsFinite(Edge0) || !FMath::IsFinite(Edge1)) { return 0.f; }
		const float Range = Edge1 - Edge0;
		if (FMath::Abs(Range) <= UE_SMALL_NUMBER) { return X >= Edge0 ? 1.f : 0.f; }
		const float T = FMath::Clamp((X - Edge0) / Range, 0.f, 1.f);
		return T * T * (3.f - 2.f * T);
	}

	inline float SmootherStep(float Edge0, float Edge1, float X)
	{
		if (!FMath::IsFinite(X) || !FMath::IsFinite(Edge0) || !FMath::IsFinite(Edge1)) { return 0.f; }
		const float Range = Edge1 - Edge0;
		if (FMath::Abs(Range) <= UE_SMALL_NUMBER) { return X >= Edge0 ? 1.f : 0.f; }
		const float T = FMath::Clamp((X - Edge0) / Range, 0.f, 1.f);
		return T * T * T * (T * (T * 6.f - 15.f) + 10.f);
	}

	// A suppressed passive hand must earn contact again through the profile's
	// forward, reach, occlusion and confirmation checks, even on the first sample.
	inline void BeginPassiveRegrip(FOffHandReachabilityState& State)
	{
		State.Reset();
		State.bInitialized = State.bDetached = true;
		State.SmoothedGateAlpha = 0.f;
	}

	inline float EvaluatePassiveGripScale(float StartPhase, float UpperPhase)
	{
		return SmootherStep(FMath::Clamp(StartPhase, 0.f, 0.98f), 0.99f, UpperPhase);
	}

	/** Keep Target in the same quaternion hemisphere as Reference to prevent 360-deg flips. */
	inline FQuat EnsureSameHemisphere(const FQuat& Target, const FQuat& Reference)
	{
		return (Target | Reference) < 0.0 ? -Target : Target;
	}

	/** Express a bend in the reference plane perpendicular to component down. */
	FVector ReferenceKneePole(const FVector& Bend, const FVector& LegAxis, const FVector& Fallback);

	/** Interpolate both reference directions, then carry the result onto the moving leg. */
	FVector RecoveryKneePole(const FVector& Start, const FVector& End, const FVector& LegAxis,
		const FVector& Outward, float Phase);

	/** Compare both step orders once. Prefer the larger step unless its path cuts through the support. */
	int32 SelectRecoveryLead(const FVector& Left, const FVector& Right, const FVector& GoalL,
		const FVector& GoalR, double Clearance, int32 Preferred);

	/** Keep the extrapolated tip above the component-space sole plane. */
	FQuat LimitBladeDip(const FQuat& Hand, const FVector& LocalAxis, double Length, double HandHeight);

	/** Decelerate a departing foot over the space it has above the ground. */
	FVector RecoveryFootDrift(const FVector& Velocity, float Height, float Age);

	/** Compute clamped angular velocity vector (rad/s) from Prev to Curr over Delta seconds. */
	FVector ComputeClampedAngularVelocity(const FQuat& Prev, const FQuat& Curr, float Delta, double MaxRadPerSec = 10.0);


	/** Staged Dead Blending for positions: holds extrapolated follow-through for [0..HoldDur], then blends over [HoldDur..TotalDur]. */
	FVector DeadBlendPositionStaged(const FVector& StartPos, const FVector& StartVel, const FVector& TargetPos,
		float Age, float HoldDuration, float TotalDuration, float HalfLife);

	/** Continue a measured swing without choosing a new path back to guard on every sample. */
	FQuat GuardReturnRotation(const FQuat& Start, const FQuat& Guard, const FVector& AngularVelocity,
		float Age, float Phase);

	/** Limit the inertial turn consistently when choosing and evaluating the blend path. */
	FQuat ExtrapolateRecoveryRotation(const FQuat& Start, const FVector& AngularVelocity,
		float Age, float HalfLife, double MaxExtrapDegrees);

	enum class ERotationPath : uint8 { Shortest, ContinuousTarget };

	/** A continuous target carries the sign chosen at capture through subsequent samples. */
	FQuat DeadBlendRotationStaged(const FQuat& StartRot, const FVector& StartAngVel, const FQuat& TargetRot,
		float Age, float HoldDuration, float TotalDuration, float HalfLife, double MaxExtrapDegrees = 18.0,
		ERotationPath Path = ERotationPath::Shortest);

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

	/** Clamp Pelvis height softly so neither leg exceeds SoftRatio * MaxLegLength (eliminates knee snap). */
	FVector ApplySoftIKPelvisClamp(const FVector& DesiredPelvis, const FVector& HipToThighL,
		const FVector& HipToThighR, const FVector& FootL, const FVector& FootR,
		double MaxLegLenL, double MaxLegLenR, const FVector& UpAxis, double SoftRatio = 0.972);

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
