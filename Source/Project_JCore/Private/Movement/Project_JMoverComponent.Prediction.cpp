#include "Movement/Project_JMoverComponent.h"
#include "Movement/Project_JGroundTrajectoryPrediction.h"
#include "Movement/Project_JFallTrajectoryPrediction.h"
#include "Movement/Project_JMoverInputs.h"
#include "Movement/Project_JMoverLifecycle.h"
#include "DefaultMovementSet/Settings/CommonLegacyMovementSettings.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionLayeredMove.h"
#include "MoveLibrary/GroundMovementUtils.h"
#include "MoveLibrary/MovementUtils.h"
#include "MoveLibrary/BasedMovementUtils.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "MoveLibrary/RollbackBlackboard.h"
#include <atomic>

namespace
{
TAutoConsoleVariable<int32> PreparedFallingPrediction(
    // Keep opt-in until frame gains and remote delivery hold together under contention.
    TEXT("ProjectJ.Mover.PreparedFallingPrediction"), 0,
    TEXT("Use the native fixed-input visual forecast for unbased simulated proxies. 0 uses GenerateMove per sample."));
#if !UE_BUILD_SHIPPING
std::atomic<int32> PreparedFallCount{0};
std::atomic<int32> PreparedGroundQueries{0};
std::atomic<int32> PreparedGroundCaptures{0};
struct FDelegatedMoverCounterDeleter
{
    void operator()(IConsoleVariable* Variable) const
    {
        if (Variable) { IConsoleManager::Get().UnregisterConsoleObject(Variable, false); }
    }
};
// Delegated readonly counters avoid CVar Set/sink/history work in the per-character hot path.
TUniquePtr<IConsoleVariable, FDelegatedMoverCounterDeleter> CVarPreparedFallCount(
    IConsoleManager::Get().RegisterDelegatedConsoleVariable(TEXT("ProjectJ.Mover.PreparedFallCount"), int32(0),
        [] { return PreparedFallCount.load(std::memory_order_relaxed); }, [](const int32&) {},
        TEXT("Completed native visual falling queries."), ECVF_ReadOnly));
TUniquePtr<IConsoleVariable, FDelegatedMoverCounterDeleter> CVarPreparedGroundQueries(
    IConsoleManager::Get().RegisterDelegatedConsoleVariable(TEXT("ProjectJ.Mover.PreparedGroundQueries"), int32(0),
        [] { return PreparedGroundQueries.load(std::memory_order_relaxed); }, [](const int32&) {},
        TEXT("Read-only saturated number of queries that consumed the native ground value path."), ECVF_ReadOnly));
TUniquePtr<IConsoleVariable, FDelegatedMoverCounterDeleter> CVarPreparedGroundCaptures(
    IConsoleManager::Get().RegisterDelegatedConsoleVariable(TEXT("ProjectJ.Mover.PreparedGroundCaptures"), int32(0),
        [] { return PreparedGroundCaptures.load(std::memory_order_relaxed); }, [](const int32&) {},
        TEXT("Read-only saturated GT admissions of owned ground packets. A captured packet may retire without worker consumption."), ECVF_ReadOnly));
FORCEINLINE void IncrementSaturatedCounter(std::atomic<int32>& Counter)
{
    const int32 Current = Counter.load(std::memory_order_relaxed);
    if (Current < MAX_int32) { Counter.store(Current + 1, std::memory_order_relaxed); }
}
#endif
int32 PreparedGroundPrediction = 1;
FAutoConsoleVariableRef CVarPreparedGroundPrediction(
    TEXT("ProjectJ.Mover.PreparedGroundPrediction"), PreparedGroundPrediction,
    TEXT("Native ground forecast. 0 ordinary mode/BP, 1 owned value path, 2 additionally borrow read-only GT state while capturing a packet."),
    ECVF_Default);

// Only for visual-root forecasts of simulated proxies. The ordinary first
// move resolves planar input, wall filtering, air control and tuning in the
// real prediction context. The native mode reads no further world state that
// can change during this unbased, fixed-command forecast.
bool CaptureRemoteFall(UProject_JMoverComponent& Mover, const UProject_JFallingMode& Mode,
    const FMoverSimContext& Context, const FMoverTickStartData& Start, FMoverTimeStep Step,
    const FMoverPredictTrajectoryParams& Query, FProject_JFallTrajectoryPrediction& Out)
{
    const AActor* Owner = Mover.GetOwner();
    if (!Query.bUseVisualComponentRoot || !IsValid(Owner) || Owner->GetLocalRole() != ROLE_SimulatedProxy ||
        Mode.GetClass() != UProject_JFallingMode::StaticClass() || Mode.GetOuter() != &Mover ||
        !Mode.bShouldClampTerminalVerticalSpeed || Mover.GetUpDirection() != FVector::UpVector ||
        Start.SyncState.MovementMode != DefaultModeNames::Falling || Start.SyncState.LayeredMoves.HasAnyMoves() ||
        Start.SyncState.LayeredMoveInstances.HasAnyMoves() || Start.SyncState.MovementModifiers.HasAnyMoves() ||
        Query.OptionalStartSyncState.IsSet() || Query.OptionalStartAuxState.IsSet() || Query.OptionalStartTime.IsSet() ||
        !Query.OptionalInputCmds.IsEmpty() || Query.NumPredictionSamples <= 0 ||
        !FMath::IsFinite(Query.SecondsPerSample) || Query.SecondsPerSample <= FLT_EPSILON ||
        !FMath::IsFinite(Step.StepMs) || Step.StepMs * .001f <= FLT_EPSILON || !FMath::IsFinite(Step.BaseSimTimeMs))
        return false;

    const auto* Sync = Start.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
    const auto* Input = Start.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
    const auto* Intent = Start.InputCmd.InputCollection.FindDataByType<FProject_JMoverInputs>();
    const auto* Settings = Mover.FindSharedSettings<UCommonLegacyMovementSettings>();
    if (!Sync || !Settings || Sync->GetMovementBase() || !Sync->GetMovementBaseBoneName().IsNone() ||
        Sync->GetScriptStruct() != FMoverDefaultSyncState::StaticStruct() ||
        (Input && (Input->GetScriptStruct() != FCharacterDefaultInputs::StaticStruct() || Input->bUsingMovementBase ||
         (Input->GetMoveInputType() != EMoveInputType::DirectionalIntent && Input->GetMoveInputType() != EMoveInputType::None))))
        return false;

    TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Trajectory_CaptureFall);
    const float Dt = Step.StepMs * .001f;
    const FVector GravityDelta = UMovementUtils::ComputeVelocityFromGravity(Mover.GetGravityAcceleration(), Dt);
    const FQuat WorldToGravity = Mover.GetWorldToGravityTransform();
    const bool bDirectional = Input && Input->GetMoveInputType() == EMoveInputType::DirectionalIntent;
    const bool bFixedFacing = Input && !Input->OrientationIntent.IsNearlyZero();
    const FRotator Target = bFixedFacing ? Input->GetOrientationIntentDir_WorldSpace().Rotation() : FRotator::ZeroRotator;
    const float Offset = Input && Intent && Intent->bStrafe ? Intent->RotationOffset : 0.f;
    const float TurnRate = Input ? Mode.AirTurningRate : Settings->TurningRate;
    const float TerminalZ = Mode.TerminalVerticalSpeed;
    const float PlaneLimit = Mode.TerminalMovementPlaneSpeed;
    const float Brake = Mode.FallingDeceleration;
    const float OverLimitBrake = Mode.OverTerminalSpeedFallingDeceleration;
    const bool bVertical = Settings->bShouldRemainVertical;
    if (GravityDelta.ContainsNaN() || WorldToGravity.ContainsNaN() || !WorldToGravity.IsNormalized() ||
        Target.ContainsNaN() || !FMath::IsFinite(Offset) || !FMath::IsFinite(TerminalZ) || TerminalZ < 0.f ||
        !FMath::IsFinite(PlaneLimit) || !FMath::IsFinite(TurnRate) || !FMath::IsFinite(Brake) ||
        !FMath::IsFinite(OverLimitBrake)) return false;

    FProposedMove Move;
    Mode.GenerateMove(Context, Start, Step, Move);
    Out.Location = Sync->GetLocation_WorldSpace();
    Out.Velocity = Sync->GetVelocity_WorldSpace();
    Out.Facing = Sync->GetOrientation_WorldSpace();
    Out.FirstVelocity = Move.LinearVelocity;
    Out.FirstAngular = Move.AngularVelocityDegrees;
    Out.NumPredictionSamples = Query.NumPredictionSamples;
    Out.SecondsPerSample = Query.SecondsPerSample;
    Out.Step = Step;
    Out.GravityDelta = GravityDelta;
    Out.WorldToGravity = WorldToGravity;
    Out.Target = Target;
    Out.Offset = Offset;
    Out.TurnRate = TurnRate;
    Out.TerminalZ = TerminalZ;
    Out.PlaneLimit = PlaneLimit;
    Out.Brake = Brake;
    Out.OverLimitBrake = OverLimitBrake;
    Out.bVertical = bVertical;
    Out.bFixedFacing = bFixedFacing;
    Out.bDirectional = bDirectional;
    auto& Air = Out.Air;
    Air.MoveInputType = EMoveInputType::DirectionalIntent;
    Air.MoveDirectionIntent = Air.MoveInput = Move.DirectionIntent;
    Air.DeltaSeconds = Dt;
    Air.MaxSpeed = Settings->MaxSpeed;
    Air.Acceleration = Settings->Acceleration * Mode.AirControlPercentage;
    Air.Friction = Mode.FallingLateralFriction;
    Air.TurningBoost = Settings->TurningBoost;
    return !Out.Location.ContainsNaN() && !Out.Velocity.ContainsNaN() && !Out.Facing.ContainsNaN() &&
        !Out.FirstVelocity.ContainsNaN() && !Out.FirstAngular.ContainsNaN() &&
        !Air.MoveInput.ContainsNaN() && FMath::IsFinite(Air.MaxSpeed) && FMath::IsFinite(Air.Acceleration) &&
        FMath::IsFinite(Air.Friction) && FMath::IsFinite(Air.TurningBoost);
}

bool HasCanonicalNativeParent(const UClass* Class)
{
    while (Class && !Class->HasAnyClassFlags(CLASS_Native)) Class = Class->GetSuperClass();
    return Class == UProject_JGroundWalkingMode::StaticClass();
}

bool UsesNativeEvent(const UBaseMovementMode& Mode, FName Name)
{
    const UFunction* Function = Mode.FindFunction(Name);
    return Function && Function->GetOwnerClass()->HasAnyClassFlags(CLASS_Native);
}

bool CaptureCanonicalBasePose(const UPrimitiveComponent* Base, FName Bone,
    const UProject_JMoverComponent& Mover, FVector& Position, FQuat& Rotation)
{
    if (!IsValid(Base) || !Base->IsRegistered() || Base->IsBeingDestroyed() || Base->GetWorld() != Mover.GetWorld() || !Bone.IsNone()) return false;
    const UClass* Class = Base->GetClass();
    if (Class != UBoxComponent::StaticClass() && Class != UCapsuleComponent::StaticClass() &&
        Class != USphereComponent::StaticClass() && Class != UStaticMeshComponent::StaticClass()) return false;
    return UBasedMovementUtils::GetMovementBaseTransform(Base, NAME_None, Position, Rotation) &&
        !Position.ContainsNaN() && !Rotation.ContainsNaN() && Rotation.IsNormalized();
}

bool IsFiniteTuning(const FProject_JGroundMovementSettings& Tuning, const FSmoothWalkingMoveParams& Smooth)
{
    const float Values[] = {Tuning.WalkSpeed, Tuning.RunSpeed, Tuning.SprintSpeed,
        Tuning.WalkAcceleration, Tuning.RunAcceleration, Tuning.SprintAcceleration,
        Tuning.GaitChangeDeceleration, Tuning.StoppingDeceleration, Tuning.RunTurnStrength,
        Tuning.SprintTurnStrength, Tuning.RunFacingTime, Tuning.SprintFacingTime, Tuning.IdleFacingTime,
        Smooth.Acceleration, Smooth.Deceleration, Smooth.DirectionalAccelerationFactor,
        Smooth.TurningStrength, Smooth.AccelerationSmoothingTime, Smooth.DecelerationSmoothingTime,
        Smooth.AccelerationSmoothingCompensation, Smooth.DecelerationSmoothingCompensation,
        Smooth.VelocityDeadzoneThreshold, Smooth.AccelerationDeadzoneThreshold,
        Smooth.OutsideInfluenceSmoothingTime, Smooth.FacingSmoothingTime,
        Smooth.FacingDeadzoneThreshold, Smooth.AngularVelocityDeadzoneThreshold};
    for (const float Value : Values) if (!FMath::IsFinite(Value)) return false;
    return true;
}

// Own every value used in the inner loop. No mode, collection, blackboard or UObject
// reference enters the calculation. The real mode remains the only tuning writer.
using FGroundPredictionState = FProject_JGroundTrajectoryPrediction::FState;
using FGroundPredictionParams = FProject_JGroundTrajectoryPrediction::FParameters;

// Only values and already allocated output storage are touched here. The caller
// admits the canonical native implementation; unsupported callbacks use Super.
// The native forecast has fixed input and timestep. After its initial
// spring reset, an identical state produces the same next step. Position
// is output only on an unbased query. Never use an epsilon for this test.
bool IsSteadyGroundStep(const FGroundPredictionState& Before, const FGroundPredictionState& After)
{
    return Before.Velocity == After.Velocity && Before.Orientation == After.Orientation &&
        Before.AngularVelocity == After.AngularVelocity &&
        Before.Spring.SpringVelocity == After.Spring.SpringVelocity &&
        Before.Spring.SpringAcceleration == After.Spring.SpringAcceleration &&
        Before.Spring.IntermediateVelocity == After.Spring.IntermediateVelocity &&
        Before.Spring.IntermediateFacing == After.Spring.IntermediateFacing &&
        Before.Spring.IntermediateAngularVelocity == After.Spring.IntermediateAngularVelocity;
}

// A pose consumer only needs the two endpoints around each authored sample.
// Keep the first timestamp and the original order for Mover's own resampler.
// No integration step is dropped, even on a moving base.
struct FGroundPoseBrackets
{
    TArray<FTrajectorySampleInfo>& Output;
    const int32 Count;
    const float Start;
    const float Interval;
    float Target;
    int32 Remaining;
    int32 Last = INDEX_NONE;
    double PreviousTime = 0.;
    FVector PreviousPosition = FVector::ZeroVector;
    FQuat PreviousFacing = FQuat::Identity;

    int32 Num() const { return Count; }

    void Append(int32 Index, double Time, const FVector& Position, const FQuat& Facing)
    {
        auto& Sample = Output.AddDefaulted_GetRef();
        Sample.SimTimeMs = Time;
        Sample.Transform = FTransform(Facing, Position);
        Last = Index;
    }

    void Emit(int32 Index, double Time, const FVector& Position, const FQuat& Facing)
    {
        if (Index == 0) Append(Index, Time, Position, Facing);
        else if (Remaining > 0)
        {
            // Match UMoverTrajectoryPredictor::ResamplePredictionSamples, including
            // float accumulation and its clamp to the last available bracket.
            const float Upper = (Time - Output[0].SimTimeMs) * .001f + Start;
            if (Target <= Upper || Index == Count - 1)
            {
                if (Last != Index - 1) Append(Index - 1, PreviousTime, PreviousPosition, PreviousFacing);
                Append(Index, Time, Position, Facing);
                do { Target += Interval; --Remaining; } while (Remaining > 0 && Target <= Upper);
            }
        }
        PreviousTime = Time;
        PreviousPosition = Position;
        PreviousFacing = Facing;
    }
};

template<typename TOutput>
void ComputeGroundPrediction(FGroundPredictionParams& Params, FGroundPredictionState& State,
    FMoverTimeStep Step, float SecondsPerSample,
    TOutput& Samples)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Trajectory_NativeGroundLoop);
    FVector PriorVelocity = State.Velocity;
    FRotator PriorOrientation = State.Orientation;
    for (int32 Index = 0; Index < Samples.Num(); ++Index)
    {
        const FQuat Facing = State.Orientation.Quaternion();
        if constexpr (std::is_same_v<TOutput, FGroundPoseBrackets>)
        {
            Samples.Emit(Index, Step.BaseSimTimeMs, State.Location, Facing);
        }
        else
        {
            FTrajectorySampleInfo& Sample = Samples[Index];
            Sample.Transform.SetTranslationAndScale3D(State.Location, FVector::OneVector);
            Sample.Transform.SetRotation(Facing);
            Sample.LinearVelocity = State.Velocity;
            Sample.InstantaneousAcceleration = (State.Velocity - PriorVelocity) / SecondsPerSample;
            Sample.AngularVelocity = (State.Orientation - PriorOrientation) * (1.f / SecondsPerSample);
            Sample.SimTimeMs = Step.BaseSimTimeMs;
            PriorVelocity = State.Velocity;
            PriorOrientation = State.Orientation;
        }

        // The final state is private scratch. No consumer requests step N+1.
        if (Index + 1 == Samples.Num()) return;
        const FGroundPredictionState Before = State;
        const float PreviousCap = Params.MaxSpeedOverride;
        Params.Input.CurrentFacing = Facing;
        if (!Params.bHasInput)
        {
            Params.Input.MoveInput = Params.FallbackIntent;
            Params.Input.FacingIntent = Params.Input.CurrentFacing.GetForwardVector();
        }
        // The old outer mode reads the previous step's cap before the ground
        // adapter writes its next cap. Preserve that order, including step zero.
        Params.Input.bHasMaxMoveSpeed = Params.MaxSpeedOverride >= 0.f || Params.bHasLegacySpeed;
        Params.Input.MaxMoveSpeed = Params.MaxSpeedOverride >= 0.f ? Params.MaxSpeedOverride : Params.LegacyMaxSpeed;
        const FSimpleWalkingInputResult Input = UGroundMovementUtils::ComputeSimpleWalkingInput(Params.Input);
        const FProject_JPreparedGroundMove Ground = UProject_JGroundMovementLibrary::PrepareGroundMove(
            Params.Ground, Input.DesiredVelocity, Input.DesiredFacing, Params.Input.CurrentFacing, State.Velocity);
        if (Ground.bVelocityBypass)
        {
            State.Velocity = Ground.Velocity;
            const FQuat ToFacing = Params.Input.CurrentFacing.Inverse() * Input.DesiredFacing;
            State.AngularVelocity = Params.Smooth.DeltaSeconds > 0.f ?
                FMath::RadiansToDegrees(ToFacing.ToRotationVector() / Params.Smooth.DeltaSeconds) : FVector::ZeroVector;
        }
        else
        {
            Params.MaxSpeedOverride = Ground.MaxSpeedOverride;
            Params.Smooth.Acceleration = Ground.Acceleration;
            Params.Smooth.Deceleration = Ground.Deceleration;
            Params.Smooth.TurningStrength = Ground.TurningStrength;
            Params.Smooth.FacingSmoothingTime = Ground.FacingSmoothingTime;
            Params.Smooth.bInitializeSpring = Index == 0 ? Params.bInitializeSpring : Params.bInitializeSubsequentSpring;
            Params.Smooth.DesiredVelocity = Ground.Velocity;
            Params.Smooth.DesiredFacing = Ground.Facing;
            Params.Smooth.CurrentFacing = Params.Input.CurrentFacing;
            FSmoothWalkingStateView View{State.Spring.SpringVelocity, State.Spring.SpringAcceleration,
                State.Spring.IntermediateVelocity, State.Spring.IntermediateFacing, State.Spring.IntermediateAngularVelocity};
            UGroundMovementUtils::ComputeSmoothWalkingMove(Params.Smooth, View, State.AngularVelocity, State.Velocity);
            UProject_JGroundMovementLibrary::ApplyGroundRotationLimit(Ground, State.AngularVelocity);
        }
        State.Location += State.Velocity * SecondsPerSample;
        State.Orientation = UMovementUtils::ApplyAngularVelocityToRotator(
            State.Orientation, State.AngularVelocity, SecondsPerSample);
        if (Params.bBased)
        {
            // Preserve SetTransforms_WorldSpace -> next Get*_WorldSpace exactly.
            // Initial getters used the sync's old cached base pose; this advance
            // captures the current base pose just as the ordinary setter does.
            FVector LocalLocation, LocalVelocity, LocalAngular;
            FRotator LocalOrientation;
            UBasedMovementUtils::TransformLocationToLocal(Params.BasePosition, Params.BaseRotation, State.Location, LocalLocation);
            UBasedMovementUtils::TransformRotatorToLocal(Params.BaseRotation, State.Orientation, LocalOrientation);
            UBasedMovementUtils::TransformDirectionToLocal(Params.BaseRotation, State.Velocity, LocalVelocity);
            UBasedMovementUtils::TransformDirectionToLocal(Params.BaseRotation, State.AngularVelocity, LocalAngular);
            UBasedMovementUtils::TransformLocationToWorld(Params.BasePosition, Params.BaseRotation, LocalLocation, State.Location);
            UBasedMovementUtils::TransformRotatorToWorld(Params.BaseRotation, LocalOrientation, State.Orientation);
            UBasedMovementUtils::TransformDirectionToWorld(Params.BaseRotation, LocalVelocity, State.Velocity);
            UBasedMovementUtils::TransformDirectionToWorld(Params.BaseRotation, LocalAngular, State.AngularVelocity);
            Params.FallbackIntent = Params.BaseRotation.RotateVector(Params.FallbackIntentBase);
            // Spring fields are world-space state and must not rotate with a base.
        }
        Step.BaseSimTimeMs += Step.StepMs;
        ++Step.ServerFrame;
        if (!Params.bBased && Index > 0 && PreviousCap == Params.MaxSpeedOverride && IsSteadyGroundStep(Before, State))
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Trajectory_ConstantGroundMotion);
            // Preserve iterative rounding and all output timestamps. The
            // transition into steady motion may still have acceleration.
            for (int32 Tail = Index + 1; Tail < Samples.Num(); ++Tail)
            {
                if constexpr (std::is_same_v<TOutput, FGroundPoseBrackets>)
                {
                    Samples.Emit(Tail, Step.BaseSimTimeMs, State.Location, Facing);
                }
                else
                {
                    FTrajectorySampleInfo& Next = Samples[Tail];
                    Next.Transform.SetTranslationAndScale3D(State.Location, FVector::OneVector);
                    Next.Transform.SetRotation(Facing);
                    Next.LinearVelocity = State.Velocity;
                    Next.InstantaneousAcceleration = FVector::ZeroVector;
                    Next.AngularVelocity = FRotator::ZeroRotator;
                    Next.SimTimeMs = Step.BaseSimTimeMs;
                }
                State.Location += State.Velocity * SecondsPerSample;
                Step.BaseSimTimeMs += Step.StepMs;
            }
            return;
        }
    }
}
}

bool FProject_JFallTrajectoryPrediction::Compute(TArray<FTrajectorySampleInfo>& Samples) const
{
    if (NumPredictionSamples <= 0 || SecondsPerSample <= FLT_EPSILON) return false;
    TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Trajectory_NativeFallLoop);
    Samples.SetNumUninitialized(NumPredictionSamples);
    auto Time = Step.BaseSimTimeMs;
    FVector Position = Location, Speed = Velocity, PreviousVelocity = Velocity;
    FRotator Rotation = Facing, PreviousFacing = Facing;
    FVector Linear = FirstVelocity, Angular = FirstAngular;
    FComputeVelocityParams Params = Air;
    const float Dt = Params.DeltaSeconds;
    for (int32 Index = 0; Index < Samples.Num(); ++Index)
    {
        FTrajectorySampleInfo& Sample = Samples[Index];
        Sample.Transform.SetTranslationAndScale3D(Position, FVector::OneVector);
        Sample.Transform.SetRotation(Rotation.Quaternion());
        Sample.LinearVelocity = Speed;
        Sample.InstantaneousAcceleration = (Speed - PreviousVelocity) / SecondsPerSample;
        Sample.AngularVelocity = (Rotation - PreviousFacing) * (1.f / SecondsPerSample);
        Sample.SimTimeMs = Time;
        if (Sample.Transform.ContainsNaN() || Speed.ContainsNaN() || Sample.InstantaneousAcceleration.ContainsNaN() ||
            Sample.AngularVelocity.ContainsNaN() || !FMath::IsFinite(Sample.SimTimeMs)) return false;
        if (Index + 1 == Samples.Num()) break;
        PreviousVelocity = Speed;
        PreviousFacing = Rotation;
        if (Index > 0)
        {
            // UProject_JFallingMode replaces the horizontal component. With
            // world Z up, UFallingMode's clamped vertical is independent of it.
            Params.InitialVelocity = FVector::VectorPlaneProject(Speed, FVector::UpVector);
            Params.Deceleration = Params.InitialVelocity.Size() >= PlaneLimit ? OverLimitBrake : Brake;
            Linear = bDirectional ? UMovementUtils::ComputeVelocity(Params) : FVector::ZeroVector;
            const double Z = Speed.Z + GravityDelta.Z;
            Linear.Z = FMath::Abs(Z) > TerminalZ ? FMath::Sign(Z) * TerminalZ : Z;
            FRotator Desired = bFixedFacing ? Target : Rotation;
            Desired.Yaw += Offset;
            Desired = UMovementUtils::ApplyGravityToOrientationIntent(Desired, WorldToGravity, bVertical);
            Angular = UMovementUtils::ComputeAngularVelocityDegrees(Rotation, Desired, Dt, TurnRate);
        }
        Speed = Linear;
        Position += Speed * SecondsPerSample;
        Rotation = UMovementUtils::ApplyAngularVelocityToRotator(Rotation, Angular, SecondsPerSample);
        Time += Step.StepMs;
    }
    if (bVisualRoot)
        for (auto& Sample : Samples) Sample.Transform = VisualRoot * Sample.Transform;
    return true;
}

bool UProject_JMoverComponent::TryPrepareFallTrajectory(const FMoverPredictTrajectoryParams& Query,
    FProject_JFallTrajectoryPrediction& OutPrediction)
{
    if (!IsInGameThread() || IsBackendAsync() || Query.NumPredictionSamples <= 0) return false;
    FProject_JFallTrajectoryPrediction Captured;
    const bool bCaptured = WithPredictionContext(Query,
        [&](const UBaseMovementMode& Mode, const FMoverSimContext& Context, FMoverTickStartData& Start,
            const FMoverTimeStep& FirstStep, URollbackBlackboard& Blackboard)
        {
            Blackboard.BeginPredictionFrame(FirstStep);
            if (Mode.GetClass() != UProject_JFallingMode::StaticClass() ||
                !CaptureRemoteFall(*this, static_cast<const UProject_JFallingMode&>(Mode),
                    Context, Start, FirstStep, Query, Captured)) return false;
            if (const USceneComponent* Visual = GetPrimaryVisualComponent())
            {
                Captured.VisualRoot = Visual->GetRelativeTransform();
                Captured.bVisualRoot = true;
            }
            return true;
        });
    if (bCaptured) OutPrediction = MoveTemp(Captured);
    return bCaptured;
}

void Project_J::Movement::ComputePreparedGroundTrajectory(const FProject_JGroundTrajectoryPrediction& Prediction,
    TArray<FTrajectorySampleInfo>& OutSamples)
{
    FGroundPredictionParams Params = Prediction.Params;
    FGroundPredictionState State = Prediction.State;
    OutSamples.SetNumUninitialized(Prediction.NumPredictionSamples);
    ComputeGroundPrediction(Params, State, Prediction.FirstStep, Prediction.SecondsPerSample, OutSamples);
    if (Prediction.bUseVisualRoot)
    {
        for (FTrajectorySampleInfo& Sample : OutSamples)
        {
            Sample.Transform = Prediction.VisualRootTransform * Sample.Transform;
        }
    }
}

void Project_J::Movement::ComputeGroundPoseBrackets(const FProject_JGroundTrajectoryPrediction& Prediction,
    float Start, float Interval, int32 Count, TArray<FTrajectorySampleInfo>& OutSamples)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Trajectory_GroundPoseBrackets);
    OutSamples.Reset();
    if (Prediction.NumPredictionSamples < 2 || Count <= 0 || Interval <= 0.f ||
        !FMath::IsFinite(Start) || !FMath::IsFinite(Interval)) return;
    FGroundPredictionParams Params = Prediction.Params;
    FGroundPredictionState State = Prediction.State;
    FGroundPoseBrackets Brackets{OutSamples, Prediction.NumPredictionSamples, Start, Interval, Start + Interval, Count};
    ComputeGroundPrediction(Params, State, Prediction.FirstStep, Prediction.SecondsPerSample, Brackets);
    if (Prediction.bUseVisualRoot)
        for (auto& Sample : OutSamples) Sample.Transform = Prediction.VisualRootTransform * Sample.Transform;
}

bool UProject_JMoverComponent::TryPrepareGroundTrajectory(const FMoverPredictTrajectoryParams& Query,
    FProject_JGroundTrajectoryPrediction& OutPrediction)
{
    if (!IsInGameThread() || PreparedGroundPrediction <= 0 || IsBackendAsync() || Query.NumPredictionSamples <= 0) return false;
    FProject_JGroundTrajectoryPrediction Captured;
    const auto Capture = [&](const UBaseMovementMode& Mode, const FMoverSimContext& SimContext,
            const FMoverInputCmdContext& StartInput, const FMoverSyncState& StartSync,
            const FMoverTimeStep& FirstStep, URollbackBlackboard& Blackboard)
        {
            // The base scope restores gravity then closes this real GT lifetime,
            // including unsupported admission. No blackboard reaches the packet.
            Blackboard.BeginPredictionFrame(FirstStep);
            const auto* Ground = Cast<UProject_JGroundWalkingMode>(&Mode);
            if (!Ground || !Ground->TryCaptureTrajectory(*this, SimContext, StartInput, StartSync, FirstStep, Query, Captured)) return false;
            if (Query.bUseVisualComponentRoot)
            {
                if (const USceneComponent* Visual = GetPrimaryVisualComponent())
                {
                    Captured.VisualRootTransform = Visual->GetRelativeTransform();
                    Captured.bUseVisualRoot = true;
                }
            }
            return true;
        };
    // Only the ordinary no-override GT snapshot can be borrowed. The packet
    // always owns its inputs, including when the worker outlives this call.
    const bool bBorrow = PreparedGroundPrediction == 2 && Query.OptionalInputCmds.IsEmpty() &&
        !Query.OptionalStartSyncState.IsSet() && !Query.OptionalStartAuxState.IsSet() && !Query.OptionalStartTime.IsSet();
    const FMoverSyncState* BorrowedSync = bBorrow ? &GetSyncState() : nullptr;
    const bool bCaptured = BorrowedSync
        ? WithPredictionScope(Query, *BorrowedSync,
            [&](const UBaseMovementMode& Mode, const FMoverSimContext& Context,
                const FMoverTimeStep& Step, URollbackBlackboard& Board)
            {
                return Capture(Mode, Context, GetLastInputCmd(), *BorrowedSync, Step, Board);
            })
        : WithPredictionContext(Query,
            [&](const UBaseMovementMode& Mode, const FMoverSimContext& Context, FMoverTickStartData& State,
                const FMoverTimeStep& Step, URollbackBlackboard& Board)
            {
                return Capture(Mode, Context, State.InputCmd, State.SyncState, Step, Board);
            });
    if (!bCaptured) return false;
    OutPrediction = MoveTemp(Captured);
#if !UE_BUILD_SHIPPING
    IncrementSaturatedCounter(PreparedGroundCaptures);
#endif
    return true;
}

bool UProject_JMoverComponent::TryGetPreparedPrediction(const UBaseMovementMode& Mode,
    const FMoverSimContext& SimContext, const FMoverTickStartData& StartState,
    const FMoverTimeStep& FirstStep, const FMoverPredictTrajectoryParams& PredictionParams,
    TArray<FTrajectorySampleInfo>& OutSamples)
{
    if (Mode.GetClass() == UProject_JFallingMode::StaticClass() && PreparedFallingPrediction.GetValueOnGameThread() != 0)
    {
        FProject_JFallTrajectoryPrediction Captured;
        const bool bPrepared = PredictionParams.NumPredictionSamples == OutSamples.Num() &&
            CaptureRemoteFall(*this, static_cast<const UProject_JFallingMode&>(Mode),
                SimContext, StartState, FirstStep, PredictionParams, Captured) && Captured.Compute(OutSamples);
#if !UE_BUILD_SHIPPING
        if (bPrepared) { IncrementSaturatedCounter(PreparedFallCount); }
#endif
        return bPrepared;
    }
    if (PreparedGroundPrediction <= 0) return false;
    if (const auto* Ground = Cast<UProject_JGroundWalkingMode>(&Mode))
    {
        const bool bPrepared = const_cast<UProject_JGroundWalkingMode*>(Ground)->TryPredictTrajectory(
            *this, SimContext, StartState, FirstStep, PredictionParams, OutSamples);
#if !UE_BUILD_SHIPPING
        if (bPrepared) { IncrementSaturatedCounter(PreparedGroundQueries); }
#endif
        return bPrepared;
    }
    return false;
}

bool UProject_JGroundWalkingMode::TryPredictTrajectory(UProject_JMoverComponent& Mover,
    const FMoverSimContext& SimContext, const FMoverTickStartData& StartState,
    const FMoverTimeStep& FirstStep, const FMoverPredictTrajectoryParams& Query,
    TArray<FTrajectorySampleInfo>& OutSamples)
{
    if (OutSamples.Num() != Query.NumPredictionSamples) return false;
    FProject_JGroundTrajectoryPrediction Captured;
    if (!TryCaptureTrajectory(Mover, SimContext, StartState.InputCmd, StartState.SyncState, FirstStep, Query, Captured)) return false;
    ComputeGroundPrediction(Captured.Params, Captured.State, FirstStep, Query.SecondsPerSample, OutSamples);
    return true;
}

bool UProject_JGroundWalkingMode::TryCaptureTrajectory(UProject_JMoverComponent& Mover,
    const FMoverSimContext& SimContext, const FMoverInputCmdContext& StartInput, const FMoverSyncState& StartSync,
    const FMoverTimeStep& FirstStep, const FMoverPredictTrajectoryParams& Query,
    FProject_JGroundTrajectoryPrediction& OutPrediction) const
{
    static const FName GenerateName(TEXT("GenerateMove"));
    static const FName WalkName(TEXT("GenerateWalkMove"));
    if (!IsInGameThread() || Mover.IsBackendAsync() || GetOuter() != &Mover ||
        !HasCanonicalNativeParent(GetClass()) || !UsesNativeEvent(*this, GenerateName) ||
        !UsesNativeEvent(*this, WalkName) || Query.NumPredictionSamples <= 0 ||
        !Query.OptionalInputCmds.IsEmpty() ||
        Query.OptionalStartTime.IsSet() || Query.OptionalStartSyncState.IsSet() || Query.OptionalStartAuxState.IsSet() ||
        !FMath::IsFinite(Query.SecondsPerSample) || Query.SecondsPerSample <= FLT_EPSILON || !FMath::IsFinite(FirstStep.StepMs) ||
        FirstStep.StepMs * 0.001f <= FLT_EPSILON || !FMath::IsFinite(FirstStep.BaseSimTimeMs)) return false;

    const auto* Sync = StartSync.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
    const auto* Input = StartInput.InputCollection.FindDataByType<FCharacterDefaultInputs>();
    const auto* Intent = StartInput.InputCollection.FindDataByType<FProject_JMoverInputs>();
    const auto* Life = StartSync.SyncStateCollection.FindDataByType<FProject_JMoverLifecycle>();
    if (!Sync || Sync->GetScriptStruct() != FMoverDefaultSyncState::StaticStruct() ||
        (Input && (Input->GetScriptStruct() != FCharacterDefaultInputs::StaticStruct() ||
            (Input->GetMoveInputType() != EMoveInputType::DirectionalIntent && Input->GetMoveInputType() != EMoveInputType::Velocity)))) return false;

    if (Input && Input->bUsingMovementBase && Input->MovementBase)
    {
        // Its world-space input getters read the same cached component pose on
        // every native step. Capture that admitted direction/facing once on GT.
        FVector InputBasePosition;
        FQuat InputBaseRotation;
        if (!CaptureCanonicalBasePose(Input->MovementBase.Get(), Input->MovementBaseBoneName,
            Mover, InputBasePosition, InputBaseRotation)) return false;
    }

    // A custom tag provider may have observable work on every GenerateMove.
    // Capture only known constant native montage tags; unknown providers retain
    // their original per-step dispatch and no borrowed layered move is retained.
    const FMoverSyncState& Physical = Mover.GetSyncState();
    if (Mover.FindMovementModeByName(Physical.MovementMode) != this ||
        Physical.MovementModifiers.GetActiveModifiersIterator()) return false;
    for (const TSharedPtr<FLayeredMoveBase>& Move : Physical.LayeredMoves.GetActiveMoves())
    {
        if (!Move || (Move->GetScriptStruct() != FLayeredMove_AnimRootMotion::StaticStruct() &&
            Move->GetScriptStruct() != FLayeredMove_AnimRootMotion_SimDriven::StaticStruct())) return false;
    }

    FGroundPredictionParams Params;
    if (const auto* Base = Sync->GetMovementBase())
    {
        // Its pose remains owned native values, never a borrowed worker base.
        if (!CaptureCanonicalBasePose(Base, Sync->GetMovementBaseBoneName(), Mover,
            Params.BasePosition, Params.BaseRotation)) return false;
        Params.bBased = true;
    }
    FGroundPredictionState State;
    State.Location = Sync->GetLocation_WorldSpace();
    State.Orientation = Sync->GetOrientation_WorldSpace();
    State.Velocity = Sync->GetVelocity_WorldSpace();
    State.AngularVelocity = Sync->GetAngularVelocityDegrees_WorldSpace();
    Params.bHasInput = Input != nullptr;
    Params.Input.MoveInput = Input ? Input->GetMoveInput_WorldSpace() : Sync->GetIntent_WorldSpace();
    Params.Input.MoveInputType = Input ? Input->GetMoveInputType() : EMoveInputType::DirectionalIntent;
    Params.Input.FacingIntent = Input ? Input->GetOrientationIntentDir_WorldSpace() : State.Orientation.Quaternion().GetForwardVector();
    Params.Input.UpDirection = Mover.GetUpDirection();
    Params.FallbackIntent = Sync->GetIntent_WorldSpace();
    Params.FallbackIntentBase = Sync->GetIntent_BaseSpace();
    Params.MaxSpeedOverride = MaxSpeedOverride;
    Params.bHasLegacySpeed = CommonLegacySettings != nullptr;
    Params.LegacyMaxSpeed = CommonLegacySettings ? CommonLegacySettings->MaxSpeed : 0.f;
    CaptureSmoothWalkingSettings(Params.Smooth);
    Params.Smooth.DeltaSeconds = FirstStep.StepMs * 0.001f;
    Params.Ground.Tuning = Mover.GroundMovementSettings;
    Params.Ground.InputType = Params.Input.MoveInputType;
    Params.Ground.bHasInput = Input != nullptr;
    Params.Ground.bIdle = !Input || Input->GetMoveInput().IsNearlyZero();
    Params.Ground.bSprint = Intent && Intent->bSprint;
    Params.Ground.bWalk = Intent && Intent->bWalk;
    Params.Ground.bHasLandingBraking = Life && Life->LandingBrakingTimeMs > 0.f;
    Params.Ground.bHasGameplayRootMotion = Mover.HasGameplayTag(Mover_AnimRootMotion, false);
    Params.Ground.bStrafe = Intent && Intent->bStrafe;
    Params.Ground.RotationOffset = Intent ? Intent->RotationOffset : 0.f;
    Params.Ground.ControlRotationRate = Intent ? Intent->ControlRotationRate : 0.f;
    if (const auto* Policy = Mover.FindSharedSettings<UCommonLegacyMovementSettings>()) Params.Ground.PolicyMaxSpeed = Policy->MaxSpeed;
    if (!Params.Ground.bHasGameplayRootMotion && Params.Ground.Tuning.bSlopeRelativeVelocity)
    {
        FHitResult Floor;
        Mover.TryGetFloorCheckHitResult(Floor);
        Params.Ground.FloorNormal = Floor.Normal;
    }
    if (State.Location.ContainsNaN() || State.Orientation.ContainsNaN() || State.Velocity.ContainsNaN() || State.AngularVelocity.ContainsNaN() ||
        Params.Input.MoveInput.ContainsNaN() || Params.Input.FacingIntent.ContainsNaN() || Params.Input.UpDirection.ContainsNaN() ||
        Params.FallbackIntent.ContainsNaN() || Params.FallbackIntentBase.ContainsNaN() || Params.Ground.FloorNormal.ContainsNaN() ||
        !FMath::IsFinite(Params.MaxSpeedOverride) || !FMath::IsFinite(Params.LegacyMaxSpeed) ||
        (Params.Ground.PolicyMaxSpeed.IsSet() && !FMath::IsFinite(Params.Ground.PolicyMaxSpeed.GetValue())) ||
        !IsFiniteTuning(Params.Ground.Tuning, Params.Smooth)) return false;

    // This read-only capture is the last admission check. After it succeeds,
    // prime the scoped prediction receipt and calculate only owned values.
    if (!CapturePredictionState(StartSync, SimContext, State.Spring, Params.bInitializeSpring)) return false;
    // Initial reset was captured before this write. The closed calculation has no
    // callbacks/blackboard access, so prime once and use the actual readback for
    // later samples; BeginPredictionFrame does not advance the real read timestamp.
    MarkPredictionGenerated(SimContext, Params.bInitializeSubsequentSpring);
    OutPrediction = FProject_JGroundTrajectoryPrediction();
    OutPrediction.Params = MoveTemp(Params);
    OutPrediction.State = MoveTemp(State);
    OutPrediction.FirstStep = FirstStep;
    OutPrediction.SecondsPerSample = Query.SecondsPerSample;
    OutPrediction.NumPredictionSamples = Query.NumPredictionSamples;
    // Forecast tuning remains packet-owned. The physical native mode keeps its
    // existing admission/generation writers; no deferred mode write is required.
    return true;
}
