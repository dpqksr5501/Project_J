#pragma once

#include "CoreMinimal.h"
#include "Engine/NetSerialization.h"
#include "Project_JGroundStrikeTypes.generated.h"

UENUM(BlueprintType)
enum class EProject_JCombatGroundPlacement : uint8
{
	None,
	CameraCenter,
	Forward,
	LockedCameraCenter
};

/** Optional authority-owned ground strike. Positive PathLengthCm travels over connected surfaces. */
USTRUCT(BlueprintType)
struct PROJECT_JCHARACTER_API FProject_JGroundStrikeSpec
{
    GENERATED_BODY()
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Ground")
    EProject_JCombatGroundPlacement Placement = EProject_JCombatGroundPlacement::None;
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Ground", meta=(ClampMin="0", ClampMax="800"))
    float RangeCm = 0.f;
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Ground", meta=(ClampMin="0", ClampMax="480"))
    float PathLengthCm = 0.f;
    /** Burst radius or half-width of the wave. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Ground", meta=(ClampMin="1", ClampMax="400"))
    float RadiusCm = 100.f;
    /** Circular core grows to RadiusCm over this many seconds. Zero resolves immediately. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Ground", meta=(ClampMin="0", ClampMax="1", Units="s"))
    float SpreadSeconds = 0.f;
};

USTRUCT()
struct PROJECT_JCHARACTER_API FProject_JCombatCueGroundContact
{
	GENERATED_BODY()

	enum : uint8 { Unset, NoSurface, HasSurface, ContactFrame };
	// Reflected fields are required by Iris's RPC struct descriptor.
	UPROPERTY()
	uint8 State = Unset;
	UPROPERTY()
	FVector_NetQuantize Point = FVector::ZeroVector;
	UPROPERTY()
	FVector_NetQuantizeNormal Normal = FVector::ZeroVector;
	UPROPERTY()
	uint16 HeadingYaw = 0;
};
