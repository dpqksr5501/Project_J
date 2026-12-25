#pragma once

#include "Animation/Project_JHandGripProfile.h"
#include "Project_JAttackRecoveryFrame.generated.h"

// Snapshot for the hand-attached path. No component lookups on the animation worker.
struct FProject_JBladeShape
{
	static constexpr int32 Capacity = 24;
	TArray<FVector, TInlineAllocator<Capacity>> Samples;
};

struct FProject_JBladePlane
{
	TSharedPtr<const FProject_JBladeShape, ESPMode::ThreadSafe> Shape;
	FVector Normal = FVector::UpVector;
	double PlaneOffset = 0;
	float Weight = 0;
	float OffHand = 0;
	bool bPrimaryLeft = false;
};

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
	uint8 Mode = 0;

	FProject_JBladePlane BladePlane;
	bool bWeaponOwnsGrip = false;
	bool bHasSecondaryGrip = false;
	bool bCanCacheIdle = false;

	/** True whenever the player is moving (WASD/airborne/replicated velocity). */
	bool bIsMoving = false;

	/** True when an active recovery was interrupted by a new action/dodge/hit (triggers immediate release). */
	bool bInterrupted = false;

	/** True when the montage already played a slow authored upper-body return (e.g. Greatsword shoulder-hoist). */
	bool bAuthoredUpperReturn = false;

	/** Explicit upper-body ownership skips even the procedural spine and FK pass. */
	bool bPreserveUpperPose = false;

	/** Current world Actor yaw (degrees) for turn-angle-responsive upper-body acceleration during sharp pivots. */
	float ActorYawDeg = 0.f;

	/** Live DefaultSlot montage weight [0..1]; used to mask sped-up montage tails with CachedIdle (zero sword pop!). */
	float MontageSlotWeight = 0.f;

	// Individual blend-in, independent of a fading montage sharing the slot.
	int32 IncomingVisit = INDEX_NONE;
	float IncomingWeight = 0.f;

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
	bool bCastUsesAuthoredLegs = false;
	int32 CastVisit = INDEX_NONE;
	float CastElapsed = 0.f;
	float CastDuration = 0.f;
};

struct FProject_JAttackRecoveryOwnership
{
	int32 Visit = INDEX_NONE;
	uint32 StyleCacheKey = 0;
	float UpperPhase = 0.f;
	bool bFinished = false;
	// Independent of upper-body grip ownership. Published only for a fully planted solve.
	int32 PlantedVisit = INDEX_NONE;

	bool IsCurrent(const FProject_JAttackRecoveryFrame& Frame) const
	{
		return Visit != INDEX_NONE && Visit == Frame.Visit && StyleCacheKey == Frame.StyleCacheKey;
	}

	bool Matches(const FProject_JAttackRecoveryFrame& Frame) const
	{
		return IsCurrent(Frame) && !bFinished
			&& Frame.Mode != 0 && Frame.bSettle && !Frame.bInterrupted && !Frame.bWeaponOwnsGrip;
	}
};

