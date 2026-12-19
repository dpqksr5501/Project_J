#pragma once

#include "Animation/AnimNotifies/AnimNotify.h"
#include "Project_JAnimNotify_EffectContact.generated.h"

class UProject_JAttackDefinition;

USTRUCT()
struct FProject_JEffectStroke
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) FVector Start = FVector::ZeroVector;
	UPROPERTY(EditAnywhere) FVector End = FVector::ForwardVector;
	UPROPERTY(EditAnywhere) float Radius = 12.f;
};

/** Baked damage-bearing part of a released effect. Never loads or simulates its visual asset. */
UCLASS(meta=(DisplayName="Effect Contact"))
class PROJECT_JCHARACTER_API UProject_JAnimNotify_EffectContact : public UAnimNotify
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category="Contact") TSoftObjectPtr<UProject_JAttackDefinition> Attack;
	UPROPERTY(EditAnywhere, Category="Contact") TArray<FProject_JEffectStroke> Strokes;
	UPROPERTY(EditAnywhere, Category="Contact") TArray<FVector> FloorProbes;
	UPROPERTY(EditAnywhere, Category="Contact") FName MeshSocket;
	UPROPERTY(EditAnywhere, Category="Contact") bool bActorSpace = false;
	/** Later stations of a travelling effect keep its initial world transform. */
	UPROPERTY(EditAnywhere, Category="Contact") bool bKeepReleaseFrame = false;
	/** Start the stroke at the previous authoritative passage sample, including the node start. */
	UPROPERTY(EditAnywhere, Category="Contact") bool bSweepPassage = false;
	UPROPERTY(EditAnywhere, Category="Contact", meta=(ClampMin="0", ClampMax="7")) uint8 SampleIndex = 0;
	/** Landing contacts require walkable support within a step below the capsule. */
	UPROPERTY(EditAnywhere, Category="Contact") bool bRequireFloor = false;
	/** First passage station may seed a later sweep without damaging the wind-up. */
	UPROPERTY(EditAnywhere, Category="Contact") bool bSeedPassage = false;
	bool IsGeometryValid() const;
	virtual void Notify(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& Event) override;
};
