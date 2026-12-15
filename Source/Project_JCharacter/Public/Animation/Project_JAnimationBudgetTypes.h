#pragma once

#include "CoreMinimal.h"
#include "Project_JAnimationBudgetTypes.generated.h"

UENUM(BlueprintType)
enum class EProject_JAnimBudgetTier : uint8
{
	Local,
	Near,
	Mid,
	Far,
	Hidden
};

USTRUCT(BlueprintType)
struct PROJECT_JCHARACTER_API FProject_JAnimOptimizationPolicy
{
	GENERATED_BODY()

	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Animation|Optimization")
	EProject_JAnimBudgetTier Tier = EProject_JAnimBudgetTier::Local;

/** Whether Body Hand IK should be evaluated. (On for Local/Near, Off for Mid/Far/Hidden). */
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Animation|Optimization")
	bool bEnableHandIK = true;

	/** Whether Foot IK / Leg ground alignment should be evaluated. (On for Local/Near/Mid, Off for Far/Hidden). */
	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Animation|Optimization")
	bool bEnableFootIK = true;

};

USTRUCT(BlueprintType)
struct PROJECT_JCHARACTER_API FProject_JAnimationBudgetSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Budget", meta = (ClampMin = "0.0", UIMin = "0.0"))
	float NearDistance = 2500.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Budget", meta = (ClampMin = "0.0", UIMin = "0.0"))
	float MidDistance = 6000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Budget", meta = (ClampMin = "0.0", UIMin = "0.0"))
	float FarDistance = 12000.0f;

};
