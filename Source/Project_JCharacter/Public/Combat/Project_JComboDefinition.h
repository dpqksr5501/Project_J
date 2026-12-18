// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Project_JComboDefinition.generated.h"

class UProject_JAttackDefinition;

/** Half-open montage interval. BufferSeconds is measured by the game clock. */
struct PROJECT_JCHARACTER_API FProject_JComboInterval
{
	float Open = 0.f;
	float Close = 0.f;

	bool CanReserve(float Position, float Rate, float Floor, float Seconds) const
	{
		return Rate > 0.f && Seconds > 0.f && Position >= Floor && Position < Close
			&& Open < Close && Position + Seconds * Rate >= Open;
	}
};

/** A directed input edge between two authored combo nodes. */
USTRUCT(BlueprintType)
struct PROJECT_JCHARACTER_API FProject_JComboTransition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combo")
	FGameplayTag InputTag;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combo")
	FGameplayTag TargetNodeTag;

	/** Delay from the native window start, in source montage seconds. Cannot open a closed window. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Timing", meta=(ClampMin="0"))
	float OpenDelay = 0.f;

	/** All of these tags must be on the owner when this input is consumed. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Conditions")
	FGameplayTagContainer RequiredOwnerTags;

	/** Any of these tags prevents this edge from being used. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Conditions")
	FGameplayTagContainer BlockedOwnerTags;
};

/** One playable attack in a weapon combo graph. */
USTRUCT(BlueprintType)
struct PROJECT_JCHARACTER_API FProject_JComboNode
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Identity")
	FGameplayTag NodeTag;

	/** Inputs that can start this node while no combo is active. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Identity")
	FGameplayTagContainer StartInputTags;

	/** Reusable attack payload. Combo nodes only define graph flow and conditions. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack")
	TObjectPtr<UProject_JAttackDefinition> AttackDefinition = nullptr;

	/** Allows one valid next input to be held before the Combo Window notify opens. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Input")
	bool bAllowInputBuffer = true;

	/** Earliest eligible press on the montage timeline, even at high playback rates. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Timing", meta=(ClampMin="0"))
	float BufferStart = 0.f;

	/** Maximum look-ahead in gameplay seconds, adjusted for the current montage rate. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Timing", meta=(ClampMin="0", ClampMax="1"))
	float BufferSeconds = .3f;

	/** Voluntary dodge only. Zero permits immediate dodge, -1 commits through ability end.
	 * Positive values are montage positions, independent of visual recovery. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Timing", meta=(ClampMin="-1"))
	float DodgeUnlock = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Conditions")
	FGameplayTagContainer RequiredOwnerTags;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Conditions")
	FGameplayTagContainer BlockedOwnerTags;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combo")
	TArray<FProject_JComboTransition> Transitions;

	/** Find the next usable native window in the attack's playback section. */
	bool FindInterval(float Position, float Delay, FProject_JComboInterval& Out) const;
};

/**
 * Immutable, weapon/job-authored combo graph. Runtime combo state deliberately
 * lives in the Gameplay Ability, so this asset can be shared by all players.
 */
UCLASS(BlueprintType, Const)
class PROJECT_JCHARACTER_API UProject_JComboDefinition : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combo")
	TArray<FProject_JComboNode> Nodes;

	/** Native combo windows control admission. Leave disabled for graphs driven by external events. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Timing")
	bool bUseTimedTransitions = false;

	const FProject_JComboNode* FindNode(FGameplayTag NodeTag) const;
	const FProject_JComboNode* FindStartNode(FGameplayTag InputTag, const FGameplayTagContainer& OwnerTags) const;
	const FProject_JComboTransition* FindTransition(const FProject_JComboNode& FromNode, FGameplayTag InputTag, const FGameplayTagContainer& OwnerTags) const;
	void GetReferencedInputTags(FGameplayTagContainer& OutInputTags) const;

	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif

private:
	void RebuildNodeIndex() const;
	mutable TMap<FGameplayTag, int32> NodeIndexByTag;
	mutable int32 CachedNodeCount = INDEX_NONE;
};
