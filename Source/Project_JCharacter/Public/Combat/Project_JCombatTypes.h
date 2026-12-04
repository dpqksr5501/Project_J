#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Project_JCombatTypes.generated.h"

UENUM(BlueprintType)
enum class EProject_JWeaponType : uint8
{
	None UMETA(DisplayName = "None"),
	Unarmed UMETA(DisplayName = "Unarmed"),
	OneHandSword UMETA(DisplayName = "One-Hand Sword"),
	TwoHandSword UMETA(DisplayName = "Two-Hand Sword"),
	DualBlades UMETA(DisplayName = "Dual Blades"),
	Staff UMETA(DisplayName = "Staff"),
	Bow UMETA(DisplayName = "Bow")
};

/**
 * How a weapon family contributes continuous combat animation beneath action
 * montages. This is presentation-only; it must never change movement or GAS
 * authority.
 */
UENUM(BlueprintType)
enum class EProject_JCombatAnimationPresentationMode : uint8
{
	/** Keep the shared Motion Matching lower body and overlay only the armed upper body. */
	UpperBodyOverlay UMETA(DisplayName = "Upper-Body Overlay"),

	/** Replace continuous locomotion with a weapon-authored full-body pose set. */
	FullBodyLocomotion UMETA(DisplayName = "Full-Body Locomotion")
};

/** Gameplay parameters for one authored swing. Input ownership belongs to the combo graph, not this hit specification. */
USTRUCT(BlueprintType)
struct FProject_JComboHitSpec
{
	GENERATED_BODY()

	/** Legacy authoring placeholder; server damage is owned by AttackDefinition.DamageEffect. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combat|Legacy", meta = (ClampMin = "0.0", ToolTip = "Legacy serialized placeholder. DamageEffect owns damage magnitude; BaseDamage is not consumed by the server hit path."))
	float BaseDamage = 1.5f;

	/** Max client-submitted root travel per frame, not weapon reach. Tip rotation allowance is added by validation. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combat|Trace", meta = (ClampMin = "0.0"))
	float TraceDistance = 100.0f;

	/** The canonical blade tip is reconstructed from the Leader socket, never the visual weapon. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combat|Trace")
	bool bUseCanonicalBladeTipOffset = false;

	/** Local-space tip offset from the Melee Hit Notify's Leader SocketName. Configure per attack/weapon. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combat|Trace", meta = (EditCondition = "bUseCanonicalBladeTipOffset", EditConditionHides))
	FVector CanonicalBladeTipOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combat|Trace", meta = (ClampMin = "0.0"))
	float TraceRadius = 50.0f;

	/** Extra outer reach of a rounded slash, in cm. Zero keeps the original contact path. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Combat|Trace", meta=(ClampMin="0", ClampMax="60"))
	float SlashReachCm = 0.f;

	float GetSweepRadius() const { return TraceRadius + SlashReachCm * .5f; }
	FVector GetSweepTipOffset() const
	{
		return CanonicalBladeTipOffset + CanonicalBladeTipOffset.GetSafeNormal() * (SlashReachCm * .5f);
	}

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combat|Impulse")
	float KnockbackImpulse = 200.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combat|Impulse")
	float LaunchImpulse = 250.0f;
};
