#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif
#include "Project_JHandGripProfile.generated.h"

namespace Project_J::Animation::BioRecovery
{
	/** Per-instance stateful hysteresis memory for anatomical off-hand reachability gating. */
	struct FOffHandReachabilityState
	{
		float SmoothedGateAlpha = 1.0f;
		float ReattachConfirmTimer = 0.0f;
		bool bDetached = false;
		bool bInitialized = false;

		void Reset()
		{
			*this = {};
		}
	};
}

UENUM(BlueprintType)
enum class EProject_JMissingPalmPolicy : uint8
{
	LegacyWristOrigin UMETA(DisplayName = "Legacy Wrist Origin (Compatibility)"),
	DisableContactIK UMETA(DisplayName = "Disable Contact IK")
};

/** Controls how the secondary (off-hand) contact IK handles unreachable or anatomically occluded targets. */
UENUM(BlueprintType)
enum class EProject_JOffHandReachMode : uint8
{
	UseProfileDefault UMETA(DisplayName = "Use Body Profile Default"),
	DynamicReachGate UMETA(DisplayName = "Dynamic Reachability + Hysteresis"),
	ExtendedReach UMETA(DisplayName = "Extended Reach (Stylized Wide Swing)"),
	ForceDetach UMETA(DisplayName = "Force Detach (One-Handed Window)"),
	UnconstrainedLegacy UMETA(DisplayName = "Unconstrained (Legacy)")
};

/** Defines how the off-hand carries itself in pure FK while waiting for a returning weapon during post-attack recovery. */
UENUM(BlueprintType)
enum class EProject_JOffHandReadyStyle : uint8
{
	/** Pure-FK athletic counter-balance posture holding elbow down/out, rejoining 2H guard cleanly at the end of recovery. */
	CounterBalanceReady UMETA(DisplayName = "Pure-FK Counter-Balance Ready + Late Catch"),
	/** Compact disciplined chest-level pure-FK ready posture rejoining 2H guard at the end of recovery. */
	GuardChestReady UMETA(DisplayName = "Pure-FK Tight Chest Ready + Late Catch"),
	/** Pure-FK return directly to the weapon's own 1H idle without waiting on the primary hand (1H weapons). */
	CounterBalanceSide UMETA(DisplayName = "1H Pure-FK to Own Idle"),
	/** Keep the off-hand's own idle/guard trajectory without waiting on the primary hand (shields, dual-wield, catalysts). */
	KeepOwnIdle UMETA(DisplayName = "Keep Own Idle / Off-Hand Guard")
};

/**
 * Shared, rig-agnostic anatomical reachability, torso/head occlusion, hysteresis,
 * and clavicle protraction settings for two-handed and hybrid (1H <-> 2H) weapons.
 */
USTRUCT(BlueprintType)
struct PROJECT_JCHARACTER_API FProject_JOffHandReachabilitySettings
{
	GENERATED_BODY()

	/** Enables dynamic anatomical detach/re-attach so the off-hand never twists behind the head/back. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability")
	bool bEnableReachabilityGate = true;

	/** Detach off-hand IK when Target distance / MaxArmLength exceeds this ratio. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability", meta = (ClampMin = "0.60", ClampMax = "1.15"))
	float DetachReachRatio = 0.94f;

	/** Re-attach off-hand IK only when Target distance / MaxArmLength returns below this tighter ratio (hysteresis). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability", meta = (ClampMin = "0.50", ClampMax = "1.05"))
	float ReattachReachRatio = 0.85f;

	/** Detach when Target moves behind the shoulder plane by more than this distance (negative = behind). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability", meta = (Units = "cm"))
	float MinForwardOffsetCm = -10.0f;

	/** Re-attach only when Target is in front of the shoulder plane by at least this distance. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability", meta = (Units = "cm"))
	float ReattachForwardOffsetCm = 2.0f;

	/** Height above shoulder at which targets near/behind the head plane are rejected (prevents behind-head arm wrap). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability", meta = (ClampMin = "0.0", Units = "cm"))
	float BehindHeadHeightCm = 16.0f;

	/** Forward clearance required when Target is above BehindHeadHeightCm to avoid crossing behind the head. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability", meta = (Units = "cm"))
	float BehindHeadForwardCm = 8.0f;

	/** Maximum inward cross-body travel (in multiples of shoulder width) before detaching. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability", meta = (ClampMin = "0.50", ClampMax = "2.00"))
	float MaxCrossBodyRatio = 1.15f;

	/** Torso/neck/head cylinder radius ratio used for shoulder-to-target segment occlusion checks. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability", meta = (ClampMin = "0.0", ClampMax = "1.50"))
	float TorsoOcclusionRatio = 0.78f;

	/** Arm extension ratio at which subtle organic clavicle protraction begins (before detaching). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability|Clavicle", meta = (ClampMin = "0.50", ClampMax = "1.00"))
	float ClavicleProtractStartRatio = 0.80f;

	/** Maximum procedural clavicle forward/inward rotation in degrees to absorb near-limit reach organically. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability|Clavicle", meta = (ClampMin = "0.0", ClampMax = "20.0", Units = "deg"))
	float MaxClavicleProtractDeg = 8.0f;

	/** Fast smooth release duration when Target leaves the anatomically reachable workspace. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability|Blending", meta = (ClampMin = "0.01", ClampMax = "0.50", Units = "s"))
	float DetachBlendTime = 0.08f;

	/** Smooth re-grip duration when Target returns to the safe front workspace. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability|Blending", meta = (ClampMin = "0.02", ClampMax = "1.00", Units = "s"))
	float ReattachBlendTime = 0.24f;

	/** Continuous time Target must remain inside the tighter re-attach zone before re-gripping (anti-jitter hysteresis). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability|Blending", meta = (ClampMin = "0.0", ClampMax = "0.50", Units = "s"))
	float ReattachConfirmSeconds = 0.07f;

	/** Normalized recovery ratio [0..1] up to which downstream weapon-socket IK stays suppressed (0.85 = catch only once sword settles). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability|Recovery", meta = (ClampMin = "0.0", ClampMax = "0.95"))
	float RecoveryPassiveGripSuppressEndPhase = 0.85f;

	/** Post-attack off-hand readiness style while waiting for the weapon arm to return (data-driven per weapon/class). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability|Recovery")
	EProject_JOffHandReadyStyle RecoveryReadyStyle = EProject_JOffHandReadyStyle::CounterBalanceReady;

	/** Normalized recovery ratio [0..1] where the off-hand FK begins lifting from its neutral combat-ready posture into 2H Idle guard. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Off-Hand Reachability|Recovery", meta = (ClampMin = "0.10", ClampMax = "0.90"))
	float RecoveryOffHandRejoinStartPhase = 0.58f;

	bool IsValid() const
	{
		return FMath::IsFinite(DetachReachRatio) && FMath::IsFinite(ReattachReachRatio)
			&& DetachReachRatio >= ReattachReachRatio && ReattachReachRatio >= 0.4f
			&& FMath::IsFinite(MinForwardOffsetCm) && FMath::IsFinite(ReattachForwardOffsetCm)
			&& ReattachForwardOffsetCm >= MinForwardOffsetCm
			&& FMath::IsFinite(BehindHeadHeightCm) && BehindHeadHeightCm >= 0.f
			&& FMath::IsFinite(BehindHeadForwardCm)
			&& FMath::IsFinite(MaxCrossBodyRatio) && MaxCrossBodyRatio >= 0.5f
			&& FMath::IsFinite(TorsoOcclusionRatio) && TorsoOcclusionRatio >= 0.f
			&& FMath::IsFinite(ClavicleProtractStartRatio) && ClavicleProtractStartRatio >= 0.f
			&& FMath::IsFinite(DetachBlendTime) && DetachBlendTime > 0.f
			&& FMath::IsFinite(ReattachBlendTime) && ReattachBlendTime > 0.f
			&& FMath::IsFinite(ReattachConfirmSeconds) && ReattachConfirmSeconds >= 0.f
			&& FMath::IsFinite(MaxClavicleProtractDeg) && MaxClavicleProtractDeg >= 0.f
			&& FMath::IsFinite(RecoveryPassiveGripSuppressEndPhase)
			&& RecoveryPassiveGripSuppressEndPhase >= 0.f && RecoveryPassiveGripSuppressEndPhase < 0.99f
			&& FMath::IsFinite(RecoveryOffHandRejoinStartPhase)
			&& RecoveryOffHandRejoinStartPhase >= 0.f && RecoveryOffHandRejoinStartPhase <= RecoveryPassiveGripSuppressEndPhase;
	}
};

/**
 * Data-driven post-attack recovery pacing shared across all weapons/classes.
 * Automatically scales duration between [MinRecoveryDuration, MaxRecoveryDuration] from
 * the captured finish pose's Effort (crouch depth + foot spread + hand travel) with zero per-skill toil.
 */
USTRUCT(BlueprintType)
struct PROJECT_JCHARACTER_API FProject_JAttackRecoverySettings
{
	GENERATED_BODY()

	/** Stationary recovery duration for light/shallow attack finishes (Effort = 0). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack Recovery", meta = (ClampMin = "0.50", ClampMax = "6.00", Units = "s"))
	float MinRecoveryDuration = 1.40f;

	/** Stationary recovery duration for deep-crouch / wide heavy attack finishes (Effort = 1). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack Recovery", meta = (ClampMin = "0.50", ClampMax = "6.00", Units = "s"))
	float MaxRecoveryDuration = 1.65f;

	/** Lower-body stand-up duration after an authored upper-body return (e.g. Greatsword shoulder hoist), Effort = 0. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack Recovery", meta = (ClampMin = "0.40", ClampMax = "4.00", Units = "s"))
	float AuthoredReturnMinLowerDuration = 1.05f;

	/** Lower-body stand-up duration after an authored upper-body return, Effort = 1. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack Recovery", meta = (ClampMin = "0.40", ClampMax = "4.00", Units = "s"))
	float AuthoredReturnMaxLowerDuration = 1.35f;

	/** Upper-body weapon return duration when the player runs straight forward during recovery, Effort = 0. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack Recovery", meta = (ClampMin = "0.25", ClampMax = "2.50", Units = "s"))
	float MovingUpperDurationMin = 0.72f;

	/** Upper-body weapon return duration when the player runs straight forward during recovery, Effort = 1. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack Recovery", meta = (ClampMin = "0.25", ClampMax = "2.50", Units = "s"))
	float MovingUpperDurationMax = 0.92f;

	bool IsValid() const
	{
		return FMath::IsFinite(MinRecoveryDuration) && FMath::IsFinite(MaxRecoveryDuration)
			&& MinRecoveryDuration >= 0.4f && MaxRecoveryDuration >= MinRecoveryDuration && MaxRecoveryDuration <= 6.f
			&& FMath::IsFinite(AuthoredReturnMinLowerDuration) && FMath::IsFinite(AuthoredReturnMaxLowerDuration)
			&& AuthoredReturnMinLowerDuration >= 0.3f && AuthoredReturnMaxLowerDuration >= AuthoredReturnMinLowerDuration && AuthoredReturnMaxLowerDuration <= 4.f
			&& FMath::IsFinite(MovingUpperDurationMin) && FMath::IsFinite(MovingUpperDurationMax)
			&& MovingUpperDurationMin >= 0.2f && MovingUpperDurationMax >= MovingUpperDurationMin && MovingUpperDurationMax <= 2.5f;
	}
};

/** Calibrated wrist relative to an independent bone in the incoming pose. */
struct FProject_JInputPoseContact
{
	FName Bone = NAME_None;
	FTransform Wrist = FTransform::Identity;
	bool IsValid() const { return !Bone.IsNone() && !Wrist.ContainsNaN(); }
};

USTRUCT(BlueprintType)
struct PROJECT_JCHARACTER_API FProject_JArmBendStability
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Elbow Stability")
	bool bEnabled = true;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Elbow Stability")
	FVector FallbackPoleAxis = FVector::YAxisVector;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Elbow Stability", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float HoldBendRatio = 0.15f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Elbow Stability", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ReliableBendRatio = 0.25f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Elbow Stability", meta = (ClampMin = "1.0", Units = "deg/s"))
	float ReacquireDegreesPerSecond = 720.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Elbow Stability", meta = (ClampMin = "0.01", Units = "s"))
	float MaxHistorySeconds = 0.25f;
	bool IsValid() const
	{
		return !FallbackPoleAxis.ContainsNaN() && !FallbackPoleAxis.IsNearlyZero() &&
			FMath::IsFinite(HoldBendRatio) && FMath::IsFinite(ReliableBendRatio) &&
			FMath::IsFinite(ReacquireDegreesPerSecond) && FMath::IsFinite(MaxHistorySeconds) &&
			HoldBendRatio >= 0.0f && ReliableBendRatio > HoldBendRatio && ReliableBendRatio <= 1.0f &&
			ReacquireDegreesPerSecond > 0.0f && MaxHistorySeconds > 0.0f;
	}
};

/** Optional anatomical roles. A missing Hand is inferred from its palm socket; upper/elbow must be set together. */
USTRUCT(BlueprintType)
struct PROJECT_JCHARACTER_API FProject_JGripArmBones
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hand IK")
	FName Shoulder = NAME_None;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hand IK")
	FName Elbow = NAME_None;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hand IK")
	FName Hand = NAME_None;

	static bool IsLeftHandBone(FName Bone)
	{
		static const FName MannyLeft(TEXT("hand_l"));
		static const FName BipLeft(TEXT("Bip01-L-Hand"));
		return Bone == MannyLeft || Bone == BipLeft || Bone.ToString().EndsWith(TEXT("_l"), ESearchCase::IgnoreCase);
	}
};

/** Body alignment is independent of weapon sockets and gameplay class. */
USTRUCT(BlueprintType)
struct PROJECT_JCHARACTER_API FProject_JHandGripCalibration
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Hand IK")
	FName PrimaryPalmSocketName = TEXT("PalmGrip_R");
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Hand IK")
	FName SecondaryPalmSocketName = TEXT("PalmGrip_L");
	/** Preserve old assets by default. New body profiles should disable IK for a missing palm anchor. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Hand IK")
	EProject_JMissingPalmPolicy MissingPalmPolicy = EProject_JMissingPalmPolicy::LegacyWristOrigin;
	/** Local to the weapon contact socket, before the palm-to-wrist conversion. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Hand IK")
	FTransform PrimaryHandOffset = FTransform::Identity;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Hand IK")
	FTransform SecondaryHandOffset = FTransform::Identity;
	/** Component-space pole targets consumed by an authored Two Bone IK graph. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Hand IK")
	FVector PrimaryElbowTarget = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Hand IK")
	FVector SecondaryElbowTarget = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Hand IK")
	FProject_JGripArmBones PrimaryArm;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Hand IK")
	FProject_JGripArmBones SecondaryArm;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Hand IK")
	FProject_JArmBendStability PrimaryBendStability;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Hand IK")
	FProject_JArmBendStability SecondaryBendStability;
	/** Multi-class anatomical reachability, torso/head occlusion, hysteresis & clavicle settings for off-hand grip. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Hand IK")
	FProject_JOffHandReachabilitySettings OffHandReachability;
	/** Data-driven post-attack recovery pacing (auto-scales between [Min, Max] from finish pose effort). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Recovery")
	FProject_JAttackRecoverySettings AttackRecovery;
};

/** Reusable per-skeleton/body contact profile; contains no class, attack, or equipment ownership. */
UCLASS(BlueprintType)
class PROJECT_JCHARACTER_API UProject_JHandGripProfile : public UPrimaryDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hand IK")
	FProject_JHandGripCalibration Calibration;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
