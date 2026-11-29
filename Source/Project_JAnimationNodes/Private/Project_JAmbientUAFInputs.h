#pragma once

#include "Animation/TrajectoryTypes.h"
#include "Variables/UAFNativeInputVariables.h"
#include "Project_JAmbientUAFInputs.generated.h"

USTRUCT()
struct FProject_JAmbientUAFInputs : public FUAFNativeInputVariablesBase
{
	GENERATED_BODY()

	UPROPERTY() FTransformTrajectory Trajectory;
	UPROPERTY() FQuat TargetOrientation = FQuat::Identity;
	UPROPERTY() FTransform MeshWorldTransform = FTransform::Identity;
	UPROPERTY() FTransform DeltaTransform = FTransform::Identity;
};

// Native inputs carry Mass trajectory data. Trait pins bind to graph variables.
USTRUCT()
struct FProject_JAmbientUAFLocomotion
{
	GENERATED_BODY()

	UPROPERTY() float AmbientSpeed = 0.f;
	UPROPERTY() float AmbientStartPhase = 0.f;
};
