#pragma once

#include "MoveLibrary/MovementUtils.h"
#include "MoverSimulationTypes.h"

// Fixed-input visual forecast only. First move and base/wall queries happen in
// the real GT prediction context. No references to the source survive capture.
struct PROJECT_JCORE_API FProject_JFallTrajectoryPrediction
{
    FComputeVelocityParams Air;
    FVector Location, Velocity, FirstVelocity, FirstAngular, GravityDelta;
    FRotator Facing, Target;
    FQuat WorldToGravity;
    FTransform VisualRoot = FTransform::Identity;
    FMoverTimeStep Step;
    float SecondsPerSample = 0.f;
    float Offset, TurnRate, TerminalZ, PlaneLimit, Brake, OverLimitBrake;
    int32 NumPredictionSamples = 0;
    bool bFixedFacing, bDirectional, bVertical;
    bool bVisualRoot = false;

    bool Compute(TArray<FTrajectorySampleInfo>& Samples) const;
};
