#pragma once

#include "CoreMinimal.h"
#include "Combat/Project_JCombatTypes.h"
#include "Combat/Project_JGroundStrikeTypes.h"
#include "Combat/Project_JMeleeTrajectory.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Project_JAttackDefinition.generated.h"

class UAnimMontage;
class UGameplayEffect;
struct FAnimNotifyEvent;

// Cosmetic only. Time is in montage seconds, independent of attack play rate.
UENUM(BlueprintType)
enum class EProject_JBladeContact : uint8
{
	Strike, Plant, Pierce
};

USTRUCT(BlueprintType)
struct FProject_JBladeWindow
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, Category="Contact")
	EProject_JBladeContact Intent = EProject_JBladeContact::Strike;

	UPROPERTY(EditDefaultsOnly, Category="Contact")
	float Begin = 0.f;

	UPROPERTY(EditDefaultsOnly, Category="Contact")
	float Touch = 0.f;

	UPROPERTY(EditDefaultsOnly, Category="Contact")
	float Release = 0.f;

	UPROPERTY(EditDefaultsOnly, Category="Contact")
	float End = 0.f;

	/** Desired edge depth in cm. Only intentional piercing may go below the plane. */
	UPROPERTY(EditDefaultsOnly, Category="Contact", meta=(ClampMin="0", ClampMax="30"))
	float Depth = 0.f;

	/** Preserve the secondary hand's authored position relative to the grip. */
	UPROPERTY(EditDefaultsOnly, Category="Contact", meta=(ClampMin="0", ClampMax="1"))
	float OffHand = 0.f;

	bool IsValid(float Length) const
	{
		return Begin >= 0 && Begin < Touch && Touch <= Release && Release < End && End <= Length
			&& OffHand >= 0 && OffHand <= 1 && Depth >= 0 && Depth <= 30
			&& (Intent == EProject_JBladeContact::Pierce || Depth == 0);
	}
	float Weight(float Time) const
	{
		return FMath::SmoothStep(Begin, Touch, Time) * (1.f - FMath::SmoothStep(Release, End, Time));
	}
};

/** Shared per loadout. Only authored effect strokes opt in, never client traces or rewind. */
UCLASS(BlueprintType, Const)
class PROJECT_JCHARACTER_API UProject_JContactLimits : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditDefaultsOnly, Category="Contact", meta=(ClampMin="1", ClampMax="4500"))
	float MaxEndpointCm = 800.f;
	UPROPERTY(EditDefaultsOnly, Category="Contact", meta=(ClampMin="1", ClampMax="500"))
	float MaxRadiusCm = 125.f;
};

/** Optional server action at the primary effect contact. No class or input dependencies. */
UENUM(BlueprintType)
enum class EProject_JCombatSeam : uint8
{
	None,
	Passage,
	Crosscut,
	Detonate
};

/** Frame captured once at execution. Rotation of the camera cannot bend an active cut. */
UENUM()
enum class EProject_JTravelFrame : uint8
{
    Camera,
    PreviousFacing,
    SavedFacing,
    OppositeTravel
};

/** Legacy leaves existing content untouched. MontageAttention promises a producer in the entry section. */
UENUM(BlueprintType)
enum class EProject_JAttackWarningPolicy : uint8
{
	Legacy,
	NoWarningRequired,
	MontageAttention,
	GroundArea
};

/** How an authored attack is allowed to move the character. */
UENUM(BlueprintType)
enum class EProject_JAttackMovementPolicy : uint8
{
	InPlace UMETA(DisplayName = "In Place"),
	RootMotionMontage UMETA(DisplayName = "Root Motion Montage"),
	RootMotionWarped UMETA(DisplayName = "Root Motion + Motion Warping")
};

/** How an aerial root-motion attack resolves movement after normal completion. */
UENUM(BlueprintType)
enum class EProject_JRootMotionEndMovementPolicy : uint8
{
	Land UMETA(DisplayName = "Land / Walking"),
	Fall UMETA(DisplayName = "Fall"),
	KeepFlying UMETA(DisplayName = "Keep Flying")
};

/** Cosmetic weapon owner while this attack montage plays. The server hit sweep is unaffected. */
UENUM(BlueprintType)
enum class EProject_JAttackWeaponDrive : uint8
{
	WeaponDefault,
	VisualHand,
	SourceAnimation
};

/**
 * One reusable, server-resolved attack. Combo graphs, direct skills and AI may
 * all reference the same definition without duplicating damage or movement data.
 */
UCLASS(BlueprintType, Const)
class PROJECT_JCHARACTER_API UProject_JAttackDefinition : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity")
	FGameplayTag AttackTag;

	UPROPERTY(EditDefaultsOnly, Category="Contact")
	TObjectPtr<UProject_JContactLimits> ContactLimits;

	/** One combo-local reference. A new producer replaces the old one. */
	UPROPERTY(EditDefaultsOnly, Category="Contact|Chain") FName SaveOrigin;
	UPROPERTY(EditDefaultsOnly, Category="Contact|Chain") float OriginForwardCm = 0.f;
	UPROPERTY(EditDefaultsOnly, Category="Contact|Chain") FName UseOrigin;
	/** Each bit can be spent once, in either order. */
	UPROPERTY(EditDefaultsOnly, Category="Contact|Chain") uint8 OriginCost = 0;
	/** Require and spend the chain token, but strike at the actor. The stored
	 * facing may still orient a dash. No hit is projected back to the token. */
	UPROPERTY(EditDefaultsOnly, Category="Contact|Chain") bool bChainTokenOnly = false;
	UPROPERTY(EditDefaultsOnly, Category="Contact|Chain") bool bAimFromOrigin = false;
	UPROPERTY(EditDefaultsOnly, Category="Contact|Chain") bool bRecallToOwner = false;
	/** Reverse at most this much of the leg beyond the saved origin. */
	UPROPERTY(EditDefaultsOnly, Category="Contact|Chain") float ReturnDistanceCm = 0.f;

	/** Grants the cooldown tags together via one timed GE. Alternative to NodeCooldownEffect. */
	UPROPERTY(EditDefaultsOnly, Category="Execution", meta=(ClampMin="0", ClampMax="120"))
	float SharedCooldownSeconds = 0.f;

	/** Optional nonlethal max-health payment for CC resistance until node exit. */
	UPROPERTY(EditDefaultsOnly, Category="Execution", meta=(ClampMin="0", ClampMax="0.25"))
	float ResolveHealthFraction = 0.f;

	UPROPERTY(EditDefaultsOnly, Category="Execution", meta=(ClampMin="0", ClampMax="1"))
	float FrontalGuardSeconds = 0.f;

	/** Local forward/right for authored, grounded movement. Zero preserves the donor's movement policy. */
	UPROPERTY(EditDefaultsOnly, Category="Movement|Travel")
	FVector2D TravelCm = FVector2D::ZeroVector;

	UPROPERTY(EditDefaultsOnly, Category="Movement|Travel")
	float TravelEndPosition = 0.f;

	UPROPERTY(EditDefaultsOnly, Category="Movement|Travel")
	EProject_JTravelFrame TravelFrame = EProject_JTravelFrame::Camera;

	UPROPERTY(EditDefaultsOnly, Category="Movement|Travel")
	bool bRequireRightAngle = false;

	/** Consecutive activations in this combo only. Another node breaks the run. */
	UPROPERTY(EditDefaultsOnly, Category="Movement|Travel")
	FName TravelGroup;

	UPROPERTY(EditDefaultsOnly, Category="Movement|Travel")
	uint8 MaxConsecutiveTravel = 0;

	bool HasAuthoredTravel() const { return TravelEndPosition > 0.f; }

	/** Optional local XY path in cm. Only bypass ordinary pawn capsules on a crossing.
	 * Zero end uses the normal movement collision (approaches and planted attacks). */
	UPROPERTY(EditDefaultsOnly, Category="Movement|Passage")
	FVector2D PassageEndCm = FVector2D::ZeroVector;

	UPROPERTY(EditDefaultsOnly, Category="Movement|Passage")
	FVector2D PassageCornerCm = FVector2D::ZeroVector;

	/** Inherit the heading of the previous release instead of resampling camera yaw. */
	UPROPERTY(EditDefaultsOnly, Category="Movement")
	bool bPreserveEntryHeading = false;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Combat|Seam")
	EProject_JCombatSeam SeamAction = EProject_JCombatSeam::None;

	/** Keep the donor contact indices. A late path sample can close a seam. */
	UPROPERTY(EditDefaultsOnly, Category="Combat|Seam", meta=(ClampMin="0", ClampMax="7"))
	uint8 SeamSample = 0;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Identity", meta = (ClampMin = "1"))
	int32 SchemaVersion = 1;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Execution")
	bool bMontageDriven = true;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Execution|Warning")
	EProject_JAttackWarningPolicy WarningPolicy = EProject_JAttackWarningPolicy::Legacy;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Execution|Warning", meta=(EditCondition="WarningPolicy == EProject_JAttackWarningPolicy::MontageAttention"))
	FGameplayTag RequiredWarningCue;

	/** Checks the selected warning producer without loading cosmetic assets. Empty on success. */
	FString GetWarningContractFailure() const;
	/** A required warning must replay its entry even when a combo reuses a running montage. */
	FName GetPlaybackEntrySection() const;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Animation")
	TObjectPtr<UAnimMontage> Montage = nullptr;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Animation")
	FName MontageSectionName;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Animation", meta = (ClampMin = "0.1", UIMin = "0.1"))
	float PlayRate = 1.0f;

	/** A montage notify can temporarily override this policy for an authored weapon segment. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Animation|Weapon Presentation")
	EProject_JAttackWeaponDrive WeaponDrive = EProject_JAttackWeaponDrive::WeaponDefault;

	/** Ordered, non-overlapping presentation windows. Never used for gameplay contact. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Animation|Weapon Presentation")
	TArray<FProject_JBladeWindow> BladeWindows;

	/** Without an override, the equipped weapon profile supplies the attack hand weights. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Animation|Weapon Presentation")
	bool bOverrideGripIK = false;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Animation|Weapon Presentation", meta = (EditCondition = "bOverrideGripIK", ClampMin = "0.0", ClampMax = "1.0"))
	float PrimaryGripIKAlpha = 1.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Animation|Weapon Presentation", meta = (EditCondition = "bOverrideGripIK", ClampMin = "0.0", ClampMax = "1.0"))
	float SecondaryGripIKAlpha = 0.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Movement")
	EProject_JAttackMovementPolicy MovementPolicy = EProject_JAttackMovementPolicy::InPlace;

	/** Leave facing and strafe direction selection with locomotion during this action. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Movement")
	bool bUseLocomotionFacing = false;

	/** Suppress player locomotion input until the active attack node completes or is cancelled. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Movement")
	bool bLockLocomotionDuringAction = false;

	/** In-place actions can leave jumping to the normal grounded Mover policy. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Movement")
	bool bAllowJumpDuringAction = false;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Movement")
	bool bFaceMoveInput = false;

	/**
	 * Temporarily uses Flying while this root-motion attack is active, allowing
	 * authored vertical root motion to lift the character off the floor.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Movement", meta = (EditCondition = "MovementPolicy != EProject_JAttackMovementPolicy::InPlace", EditConditionHides))
	bool bUseFlyingMovementModeForRootMotion = false;

	/** Movement state after this aerial root-motion montage completes normally. Interruptions always fall. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Movement", meta = (EditCondition = "bUseFlyingMovementModeForRootMotion", EditConditionHides))
	EProject_JRootMotionEndMovementPolicy RootMotionEndMovementPolicy = EProject_JRootMotionEndMovementPolicy::Land;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Hit")
	FProject_JComboHitSpec HitSpec;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Hit")
	FProject_JGroundStrikeSpec GroundStrike;

	/** Detached circular strike. Each notify samples eligible victims again at the release location. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Hit", meta=(ClampMin="0", ClampMax="240", Units="cm"))
	float PulseRadiusCm = 0.f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Hit", meta=(ClampMin="0", ClampMax="240", Units="cm", EditCondition="PulseRadiusCm > 0"))
	float PulseForwardOffsetCm = 0.f;

	bool UsesWeaponSweep() const { return PulseRadiusCm <= 0.f && GroundStrike.Placement == EProject_JCombatGroundPlacement::None; }

	/** Optional authored gameplay path. Disabled retains live source-pose traces. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Hit")
	FProject_JMeleeTrajectory MeleeTrajectory;

	/** Additional queued melee notify windows on this attack montage. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hit")
	TArray<FProject_JMeleeTrajectory> AdditionalMeleeTrajectories;

	/** Empty means supported. Enabled data never silently falls back to a live pose. */
	FString GetMeleeTrajectoryFailure(const USkeletalMesh* SourceMesh) const;
	FString GetMeleeTrajectoryFailure(const USkeletalMesh* SourceMesh, const FProject_JMeleeTrajectory& Path) const;
	const FProject_JMeleeTrajectory* FindMeleeTrajectory(const FAnimNotifyEvent& Event) const;

	/** Server NPC melee only. One preserves the locked-target attack; larger values allow registered hostile sweep contacts.
	 * Counts unique validated targets attempted by one attack, including immunity/failed effects. Captured at activation. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Hit|NPC", meta = (ClampMin = "1", ClampMax = "32"))
	int32 NPCMaxMeleeTargets = 1;

	/** Optional preferred commit range (cm) for a creature with different reach per attack. Zero inherits its action component. */
	UPROPERTY(EditDefaultsOnly, Category="Hit|NPC", meta=(ClampMin="0", ClampMax="2000"))
	float NPCCommitRangeCm = 0;

	static constexpr int32 MaxNPCMeleeTargets = 32;

	/** The server selects this effect from the active attack; clients never choose it. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Damage")
	TSubclassOf<UGameplayEffect> DamageEffect;

	/** Optional SetByCaller tag (e.g. Data.Damage) allowing many skills to share one damage GE. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Damage")
	FGameplayTag DamageSetByCallerTag;

	/** Magnitude injected into DamageEffect when DamageSetByCallerTag is valid. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Damage", meta = (EditCondition = "DamageSetByCallerTag.IsValid()", EditConditionHides))
	float DamageMagnitude = 0.0f;

	/** Optional GameplayCue (e.g. UProject_JGameplayCue_BudgetedImpact) fired on confirmed server hit for per-skill/element impact VFX & budgeted SFX. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Damage|Feedback", meta = (Categories = "GameplayCue"))
	FGameplayTag ImpactCueTag;

	/** Optional per-node resource cost (e.g. Mana/Stamina) checked before starting and applied on authority commit. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Execution|Cost & Cooldown")
	TSubclassOf<UGameplayEffect> NodeCostEffect;

	/** Optional per-node cooldown GE applied on authority commit (grants CooldownBlockedTags). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Execution|Cost & Cooldown")
	TSubclassOf<UGameplayEffect> NodeCooldownEffect;

	/** If the owner currently has any of these tags, this skill node cannot start or be transitioned into. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Execution|Cost & Cooldown")
	FGameplayTagContainer CooldownBlockedTags;

	/** Applied to the casting avatar by the server when this node's montage completes normally. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Execution")
	TSubclassOf<UGameplayEffect> SelfEffectOnCompletion;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Conditions")
	FGameplayTagContainer RequiredOwnerTags;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Conditions")
	FGameplayTagContainer BlockedOwnerTags;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};

/** Collection owned by one combat style. The tag is the stable runtime identity. */
UCLASS(BlueprintType, Const)
class PROJECT_JCHARACTER_API UProject_JAttackSet : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Attacks")
	TArray<TObjectPtr<UProject_JAttackDefinition>> Attacks;

	const UProject_JAttackDefinition* FindAttack(FGameplayTag AttackTag) const;

	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif

private:
	void RebuildAttackIndex() const;
	mutable TMap<FGameplayTag, int32> AttackIndexByTag;
	mutable int32 CachedAttackCount = INDEX_NONE;
};
