#pragma once

#include "CoreMinimal.h"
#include "Misc/TVariant.h"
#include "Movement/Project_JGroundTrajectoryPrediction.h"
#include "Movement/Project_JFallTrajectoryPrediction.h"
#include "MoverNativeFlyingTrajectory.h"

struct FProject_JAnimThreadSafeData;

/** Owns one admitted same-frame forecast. No live mode, predictor, source, delegate
 * or borrowed history enters the existing animation update task. */
struct FProject_JPreparedAnimTrajectory
{
    // The active value also identifies the solver. Failed admission never
    // publishes the scratch packet, and no other solver is constructed.
    TVariant<FEmptyVariantState, FProject_JGroundTrajectoryPrediction,
        FMoverNativeFlyingTrajectory, FProject_JFallTrajectoryPrediction> Input;
    uint8 GroundGraphMode = 0;
    uint64 SourceGeneration = 0;
    TOptional<float> ReferenceYawOverride;

    static void UpdateDerivedMovement(FProject_JAnimThreadSafeData& Data,
        TOptional<float> ReferenceYawOverride);
    bool Compute(FProject_JAnimThreadSafeData& Data,
        TArray<FTrajectorySampleInfo>& Scratch) const;
};
