#pragma once

#include "CoreMinimal.h"
#include "Movement/Project_JGroundTrajectoryPrediction.h"
#include "Movement/Project_JFallTrajectoryPrediction.h"
#include "MoverNativeFlyingTrajectory.h"

struct FProject_JAnimThreadSafeData;

/** Owns one admitted same-frame forecast. No live mode, predictor, source, delegate
 * or borrowed history enters the existing animation update task. */
struct FProject_JPreparedAnimTrajectory
{
    enum class EKind : uint8 { Ground, NativeFlying, RemoteFall };
    EKind Kind = EKind::Ground;
    uint8 GroundGraphMode = 0;
    FProject_JGroundTrajectoryPrediction Prediction;
    FMoverNativeFlyingTrajectory FlyingPrediction;
    TOptional<FProject_JFallTrajectoryPrediction> FallPrediction;
    uint64 SourceGeneration = 0;
    TOptional<float> ReferenceYawOverride;

    static void UpdateDerivedMovement(FProject_JAnimThreadSafeData& Data,
        TOptional<float> ReferenceYawOverride);
    bool Compute(FProject_JAnimThreadSafeData& Data,
        TArray<FTrajectorySampleInfo>& Scratch) const;
};
