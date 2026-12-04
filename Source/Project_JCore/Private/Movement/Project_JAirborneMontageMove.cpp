#include "Movement/Project_JAirborneMontageMove.h"
#include "Movement/Project_JMontageLocomotionHandoff.h"

#include "Animation/AnimMontage.h"
#include "Movement/Project_JMontageVerticalMotion.h"
#include "MoverComponent.h"
#include "MoverSimulationTypes.h"
#include "MoverTypes.h"

bool FProject_JAirborneMontageMove::GenerateMove(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep,
	const UMoverComponent* Mover, UMoverBlackboard* Blackboard, FProposedMove& OutMove)
{
	const double RemainingMs = DurationMs - (TimeStep.BaseSimTimeMs - StartSimTimeMs);
	if (StartState.SyncState.MovementMode != DefaultModeNames::Falling || RemainingMs <= 0.0)
	{
		DurationMs = 0.f;
		return false;
	}
	if (TimeStep.StepMs <= UE_KINDA_SMALL_NUMBER) { return false; }

	// Preserve the authored displacement when a simulation step straddles the end of the window.
	FMoverTimeStep ExtractionStep = TimeStep;
	ExtractionStep.StepMs = FMath::Min<double>(TimeStep.StepMs, RemainingMs);
	if (!FLayeredMove_AnimRootMotion::GenerateMove(StartState, ExtractionStep, Mover, Blackboard, OutMove))
	{
		return false;
	}
	const float Fraction = ExtractionStep.StepMs / TimeStep.StepMs;
	OutMove.LinearVelocity *= Fraction;
	OutMove.AngularVelocityDegrees *= Fraction;
	const auto* Lift = MontageState.Montage ? MontageState.Montage->FindMetaDataByClass<UProject_JMontageAirLift>() : nullptr;
	const auto* Sync = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (Lift && Sync)
	{
		const FVector Up = Mover->GetUpDirection();
		const double Gravity = FVector::DotProduct(Mover->GetGravityAcceleration(), Up);
		double SpeedUp = FVector::DotProduct(Sync->GetVelocity_WorldSpace(), Up);
		const double Rate = MontageState.PlayRate * MontageState.Montage->RateScale;
		const double SampleStart = MontageState.StartingMontagePosition + (TimeStep.BaseSimTimeMs - StartSimTimeMs)*.001*Rate;
		const double SampleEnd = SampleStart + ExtractionStep.StepMs*.001*Rate;
		if (Lift->LiftTime >= SampleStart && Lift->LiftTime < SampleEnd && Gravity < 0. &&
			FMath::IsFinite(Lift->ExtraHeightCm) && Lift->ExtraHeightCm > 0.f)
		{
			// Cross the marker once in simulation time (including rollback).
			// Add a fixed amount of apex height even if the jump is still rising.
			const double StepToLift = (Lift->LiftTime-SampleStart)/Rate;
			const double AtLift = FMath::Max(0., SpeedUp + Gravity*StepToLift);
			SpeedUp = FMath::Sqrt(FMath::Square(AtLift) - 2.*Gravity*FMath::Min(25., static_cast<double>(Lift->ExtraHeightCm)))
				- Gravity*StepToLift;
		}
		OutMove.LinearVelocity = FVector::VectorPlaneProject(OutMove.LinearVelocity, Up) +
			Up*(SpeedUp + Gravity*TimeStep.StepMs*.001);
	}
	return true;
}

FLayeredMoveBase* FProject_JAirborneMontageMove::Clone() const
{
	return new FProject_JAirborneMontageMove(*this);
}

UScriptStruct* FProject_JAirborneMontageMove::GetScriptStruct() const
{
	return StaticStruct();
}

bool FProject_JGroundRecoveryMove::GenerateMove(const FMoverTickStartData& Start, const FMoverTimeStep& Step,
	const UMoverComponent* Mover, UMoverBlackboard* Blackboard, FProposedMove& Out)
{
	const auto* Montage = MontageState.Montage.Get();
	const auto* Handoff = Montage ? Montage->FindMetaDataByClass<UProject_JMontageLocomotionHandoff>() : nullptr;
	const auto* Input = Start.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
	if (Handoff && Input && !Input->GetMoveInput_WorldSpace().IsNearlyZero())
	{
		const double Seconds = (Step.BaseSimTimeMs - StartSimTimeMs) * .001;
		const double Position = MontageState.StartingMontagePosition + Seconds * MontageState.PlayRate * Montage->RateScale;
		if (Position >= Handoff->RecoveryStart)
		{
			// Retiring the rollback-owned move latches the transfer even when input is released.
			DurationMs = 0.f;
			return false;
		}
	}
	return FLayeredMove_AnimRootMotion::GenerateMove(Start, Step, Mover, Blackboard, Out);
}
