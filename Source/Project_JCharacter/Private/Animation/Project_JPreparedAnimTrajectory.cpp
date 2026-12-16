#include "Animation/Project_JPreparedAnimTrajectory.h"
#include "Animation/Project_JAnimationSnapshot.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Movement/Project_JMoverComponent.h"
#include "MoverPoseSearchTrajectoryPredictor.h"
#include "MoveLibrary/MovementUtils.h"
#include "DefaultMovementSet/Modes/FlyingMode.h"
#include "PoseSearch/PoseSearchTrajectoryLibrary.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "UObject/Class.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
constexpr int32 HistorySamples = 15;
constexpr int32 PredictionSamples = 15;
constexpr float HistoryInterval = .033f;
constexpr float PredictionInterval = .1f;

TAutoConsoleVariable<int32> DeferGroundPrediction(
    TEXT("ProjectJ.PlayerTrajectory.DeferGroundPrediction"), 1,
    TEXT("0: synchronous forecasts. 1 (default): defer admitted native ground forecasts. 2: also defer native Flying for explicit performance qualification. Unsupported queries retain the synchronous path."));

void AdvanceHistory(FTransformTrajectory& MoverTrajectory, float DeltaSeconds, const FVector& Position,
    const FQuat& Facing, const FVector& Velocity, const FVector& AngularVelocity)
{
    FPoseSearchTrajectoryData::FSampling Sampling;
    Sampling.NumHistorySamples = HistorySamples;
    Sampling.SecondsPerHistorySample = HistoryInterval;
    Sampling.NumPredictionSamples = PredictionSamples;
    Sampling.SecondsPerPredictionSample = PredictionInterval;
    UPoseSearchTrajectoryLibrary::InitTrajectorySamples(MoverTrajectory, Position, Facing, Sampling, DeltaSeconds);
    // Pose Search owns the sample cadence and platform translation. Preserve
    // the predictor's world-space angular correction without its experimental API.
    const FQuat PreviousFacing = MoverTrajectory.Samples[HistorySamples].Facing;
    UPoseSearchTrajectoryLibrary::UpdateHistory_TransformHistory(
        MoverTrajectory, Position, Velocity, Sampling, DeltaSeconds);
    const FQuat Intent = FQuat::MakeFromRotationVector(FMath::DegreesToRadians(AngularVelocity) * DeltaSeconds);
    const FQuat BaseDelta = (Facing * PreviousFacing.Inverse() * Intent.Inverse()).GetNormalized();
    if (BaseDelta != FQuat::Identity)
    {
        for (int32 Index = 0; Index < HistorySamples; ++Index)
        {
            auto& Sample = MoverTrajectory.Samples[Index];
            Sample.Position = Position + BaseDelta.RotateVector(Sample.Position - Position);
            Sample.Facing = (BaseDelta * Sample.Facing).GetNormalized();
        }
    }
    auto& CurrentSample = MoverTrajectory.Samples[HistorySamples];
    CurrentSample.TimeInSeconds = DeltaSeconds;
    CurrentSample.Position = Position;
    CurrentSample.Facing = Facing;
}

bool HasCanonicalNativeParent(const UClass* Class)
{
    while (Class && !Class->HasAnyClassFlags(CLASS_Native)) Class = Class->GetSuperClass();
    return Class == UProject_JPlayerAnimInstance::StaticClass();
}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJTrajectoryHistoryTest, "ProjectJ.Mover.TrajectoryHistory",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJTrajectoryHistoryTest::RunTest(const FString&)
{
    FTransformTrajectory History;
    const FVector Pivot(400., -800., 20.);
    const FVector Spin(0., 0., 90.);
    const FQuat Turn = FQuat::MakeFromRotationVector(FMath::DegreesToRadians(Spin) * .05f);
    AdvanceHistory(History, .05f, Pivot, FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector);
    AdvanceHistory(History, .05f, Pivot, Turn, FVector::ZeroVector, Spin);
    TestTrue(TEXT("Character intent does not rotate past samples"),
        History.Samples[0].Facing.Equals(FQuat::Identity, 1.e-8));

    // A null predictor gives the engine wrapper a fixed zero position and
    // identity facing. Seed nontrivial history, then exercise both sides of
    // the sampling interval and a rotating, translating base.
    for (float Delta : {.008f, .016f, .04f, .025f})
    {
        History.Samples[HistorySamples].Position = Pivot;
        History.Samples[HistorySamples].Facing = FRotator(12., 55., -7.).Quaternion();
        History.Samples[2].Position = Pivot + FVector(10., 25., 100.);
        FTransformTrajectory Expected = History, Output;
        float Yaw = 0.f;
        UPoseSearchTrajectoryLibrary::PoseSearchGenerateTransformTrajectoryWithPredictor(
            TScriptInterface<IPoseSearchTrajectoryPredictorInterface>(), Delta, Expected, Yaw, Output,
            HistoryInterval, HistorySamples, PredictionInterval, PredictionSamples);
        AdvanceHistory(History, Delta, FVector::ZeroVector, FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector);
        for (int32 Index = 0; Index <= HistorySamples; ++Index)
        {
            const auto& A = History.Samples[Index];
            const auto& B = Output.Samples[Index];
            if (A.TimeInSeconds != B.TimeInSeconds || !A.Position.Equals(B.Position, 1.e-6) || !A.Facing.Equals(B.Facing, 1.e-8))
            {
                AddError(FString::Printf(TEXT("Predictor history mismatch at %d (dt=%f)"), Index, Delta));
                return false;
            }
        }
    }
    return !HasAnyErrors();
}
#endif

void FProject_JPreparedAnimTrajectory::UpdateDerivedMovement(
    FProject_JAnimThreadSafeData& Data, TOptional<float> ReferenceYawOverride)
{
    Data.Movement.FutureTrajectoryVelocity =
        (Data.Movement.Trajectory.GetSampleAtTime(.6f).Position -
         Data.Movement.Trajectory.GetSampleAtTime(.4f).Position) / .2f;
    const float ReferenceYaw = ReferenceYawOverride.IsSet() ? ReferenceYawOverride.GetValue() :
        Data.Movement.Trajectory.GetSampleAtTime(0.f).Facing.Rotator().Yaw;
    Data.Movement.FutureTrajectoryTurnAngle = FMath::FindDeltaAngleDegrees(ReferenceYaw,
        Data.Movement.Trajectory.GetSampleAtTime(.5f).Facing.Rotator().Yaw);
    Data.Movement.bHasTrajectory = !Data.Movement.Trajectory.Samples.IsEmpty();
}

bool FProject_JPreparedAnimTrajectory::Compute(FProject_JAnimThreadSafeData& Data,
    TArray<FTrajectorySampleInfo>& Scratch) const
{
    // Admission fixes these dimensions before the packet is published. A retired
    // or malformed packet must never be labelled a completed trajectory.
    const auto* Ground = Input.TryGet<FProject_JGroundTrajectoryPrediction>();
    const auto* Flying = Input.TryGet<FMoverNativeFlyingTrajectory>();
    const auto* Fall = Input.TryGet<FProject_JFallTrajectoryPrediction>();
    const int32 SampleCount = Ground ? Ground->NumPredictionSamples :
        Flying ? Flying->NumPredictionSamples : Fall ? Fall->NumPredictionSamples : 0;
    if (!ensureMsgf(SourceGeneration != 0 && SampleCount >= 2 &&
        Data.Movement.Trajectory.Samples.Num() == HistorySamples + 1 + PredictionSamples,
        TEXT("An admitted animation forecast lost its source or sample dimensions")))
    {
        Data.Movement.Trajectory.Samples.Reset();
        Data.Movement.bHasTrajectory = false;
        Data.Movement.FutureTrajectoryVelocity = FVector::ZeroVector;
        Data.Movement.FutureTrajectoryTurnAngle = 0.f;
        return false;
    }
    if (Flying)
    {
        if (!ensureMsgf(UE::MoverUtils::ComputeNativeFlyingTrajectory(*Flying, Scratch),
            TEXT("An admitted native Flying forecast could not be computed")))
        {
            Data.Movement.Trajectory.Samples.Reset();
            Data.Movement.bHasTrajectory = false;
            Data.Movement.FutureTrajectoryVelocity = FVector::ZeroVector;
            Data.Movement.FutureTrajectoryTurnAngle = 0.f;
            return false;
        }
    }
    else if (Fall)
    {
        if (!ensureMsgf(Fall->Compute(Scratch), TEXT("Remote falling forecast lost valid inputs")))
        {
            Data.Movement.Trajectory.Samples.Reset();
            Data.Movement.bHasTrajectory = false;
            Data.Movement.FutureTrajectoryVelocity = FVector::ZeroVector;
            Data.Movement.FutureTrajectoryTurnAngle = 0.f;
            return false;
        }
#if !UE_BUILD_SHIPPING
        if (IsInGameThread()) { CSV_CUSTOM_STAT_GLOBAL(ProjectJFallGT, 1, ECsvCustomStatOp::Accumulate); }
        else { CSV_CUSTOM_STAT_GLOBAL(ProjectJFallWorker, 1, ECsvCustomStatOp::Accumulate); }
#endif
    }
    else
    {
        // Only Mover's transform/time resampler consumes this buffer. Keep all
        // simulation steps and both original endpoints of each interpolation.
        Project_J::Movement::ComputeGroundPoseBrackets(*Ground,
            Data.Movement.Trajectory.Samples[HistorySamples].TimeInSeconds, PredictionInterval, PredictionSamples, Scratch);
    }
    if (!ensureMsgf(UMoverTrajectoryPredictor::ResamplePredictionSamples(Scratch,
        Data.Movement.Trajectory, PredictionSamples, PredictionInterval, HistorySamples),
        TEXT("An admitted animation forecast could not be resampled")))
    {
        Data.Movement.Trajectory.Samples.Reset();
        Data.Movement.bHasTrajectory = false;
        Data.Movement.FutureTrajectoryVelocity = FVector::ZeroVector;
        Data.Movement.FutureTrajectoryTurnAngle = 0.f;
        return false;
    }
#if !UE_BUILD_SHIPPING
    if (Ground && (GroundGraphMode & 5) == 5)
    {
        auto Reference = Data.Movement.Trajectory;
        TArray<FTrajectorySampleInfo> Full;
        Project_J::Movement::ComputePreparedGroundTrajectory(*Ground, Full);
        bool bMatched = UMoverTrajectoryPredictor::ResamplePredictionSamples(Full,
            Reference, PredictionSamples, PredictionInterval, HistorySamples);
        for (int32 Index = HistorySamples + 1; Index < Reference.Samples.Num(); ++Index)
        {
            const auto& A = Reference.Samples[Index];
            const auto& B = Data.Movement.Trajectory.Samples[Index];
            bMatched &= A.TimeInSeconds == B.TimeInSeconds && A.Position.Equals(B.Position, 1.e-6)
                && A.Facing.Equals(B.Facing, 1.e-8);
        }
        if (!ensureAlwaysMsgf(bMatched, TEXT("Remote ground trajectory mismatch")))
            Data.Movement.Trajectory = MoveTemp(Reference);
    }
#endif
    UpdateDerivedMovement(Data, ReferenceYawOverride);
    return true;
}

bool UProject_JPlayerAnimInstance::TryCoveredForecast(float DeltaSeconds, FProject_JAnimThreadSafeData& Data)
{
    check(IsInGameThread());
    if (!FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.f || DeltaSeconds > .1f ||
        !IsValid(MoverPredictor) || MoverPredictor->GetClass() != UMoverTrajectoryPredictor::StaticClass() ||
        !HasCanonicalNativeParent(GetClass()) || GetClass()->IsFunctionImplementedInScript(TEXT("BlueprintUpdateAnimation"))) return false;
    FVector Position, Velocity, AngularVelocity;
    FQuat Facing;
    MoverPredictor->GetCurrentState(Position, Facing, Velocity);
    MoverPredictor->GetAngularVelocity(AngularVelocity);
    if (Position.ContainsNaN() || Velocity.ContainsNaN() || AngularVelocity.ContainsNaN() ||
        Facing.ContainsNaN() || !Facing.IsNormalized()) return false;

    AdvanceHistory(MoverTrajectory, DeltaSeconds, Position, Facing, Velocity, AngularVelocity);
    // The slot masks locomotion. Maintain the normal sample layout and real history
    // for the handoff without simulating a second future for cosmetic observers.
    for (int32 Index = 1; Index <= PredictionSamples; ++Index)
    {
        auto& Sample = MoverTrajectory.Samples[HistorySamples + Index];
        const float Offset = Index * PredictionInterval;
        Sample.TimeInSeconds = DeltaSeconds + Offset;
        Sample.Position = Position + Velocity * Offset;
        Sample.Facing = Facing;
    }
    Data.Movement.Trajectory = MoverTrajectory;
    return true;
}

bool UProject_JPlayerAnimInstance::TryPrepareNativeTrajectory(float DeltaSeconds,
    int32 PredictionHz, FProject_JAnimThreadSafeData& Data,
    FProject_JPreparedAnimTrajectory& Out)
{
    check(IsInGameThread());
    // A GT Blueprint update executes before the animation task. Its consumers
    // must continue to see the complete synchronous trajectory for this frame.
    const int32 DeferredPredictionMode = DeferGroundPrediction.GetValueOnGameThread();
    if (DeferredPredictionMode <= 0 ||
        !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.f || PredictionHz <= 0 ||
        !HasCanonicalNativeParent(GetClass()) ||
        GetClass()->IsFunctionImplementedInScript(TEXT("BlueprintUpdateAnimation"))) return false;

    // Cache only registered object identities on GT; read their live values below.
    // A missing registration is retried rather than becoming a permanent null.
    static const IConsoleVariable* WarpedMontage = nullptr;
    if (!WarpedMontage) WarpedMontage = IConsoleManager::Get().FindConsoleVariable(
        TEXT("a.PoseSearchTrajectory.UseWarpedMontage"));
    if (!WarpedMontage || (WarpedMontage->GetInt() != 0 && GetActiveMontageInstance())) return false;

    auto* Pawn = TryGetPawnOwner();
    auto* Mover = Cast<UProject_JMoverComponent>(LocomotionSource.Get());
    auto* Predictor = MoverPredictor.Get();
    const uint64 Generation = LocomotionSourceGeneration;
    if (!IsValid(Pawn) || !IsValid(Mover) || !IsValid(Predictor) ||
        Pawn->IsActorBeingDestroyed() || Mover->IsBeingDestroyed() ||
        Mover->GetOwner() != Pawn || Mover->GetWorld() != GetWorld() ||
        !Mover->HasBeenInitialized() || !Mover->HasBegunPlay() || Generation == 0 || Generation == MAX_uint64 ||
        Predictor->GetClass() != UMoverTrajectoryPredictor::StaticClass() || Predictor->GetOuter() != this) return false;

    const UBaseMovementMode* Mode = Mover->GetMovementMode();
    const bool bPrepareNativeFlying = Mode && Mode->GetClass() == UFlyingMode::StaticClass();
    // Moving calculation off GT did not establish an end-to-end gain under
    // the measured mixed workload. Preserve default placement until qualified.
    if (bPrepareNativeFlying && DeferredPredictionMode < 2) return false;

    const FFrameRate& Rate = Predictor->GetPredictionSamplingFrameRate();
    if (Rate.Numerator <= 0 || Rate.Denominator <= 0) return false;
    const float SamplingInterval = static_cast<float>(Rate.AsInterval());
    const float LookAheadTime = PredictionSamples * PredictionInterval;
    const float RequiredSamples = LookAheadTime / SamplingInterval;
    if (!FMath::IsFinite(SamplingInterval) || SamplingInterval <= 0.f ||
        !FMath::IsFinite(RequiredSamples) || RequiredSamples >= float(MAX_int32 - 2)) return false;

    FVector Position, Velocity, AngularVelocity;
    FQuat Facing;
    // Preserve the wrapper's virtual state reads on GT. The exact native
    // predictor cannot dispatch a custom Predict implementation on the worker.
    Predictor->GetCurrentState(Position, Facing, Velocity);
    Predictor->GetAngularVelocity(AngularVelocity);
    if (Position.ContainsNaN() || Velocity.ContainsNaN() || AngularVelocity.ContainsNaN() ||
        Facing.ContainsNaN() || !Facing.IsNormalized()) return false;

    FMoverPredictTrajectoryParams Query;
    Query.NumPredictionSamples = FMath::FloorToInt32(RequiredSamples) + 2;
    Query.SecondsPerSample = SamplingInterval;
    Query.bUseVisualComponentRoot = true;
    Query.bDisableGravity = Predictor->IsPredictionGravityDisabled();
    // Out belongs to this NativeUpdate until QueueGameThreadData. Fill its
    // selected input in place; only a successful source fence can publish it.
    if (bPrepareNativeFlying)
    {
        Out.Input.Emplace<FMoverNativeFlyingTrajectory>();
        if (!Mover->TryPrepareNativeFlyingTrajectory(Query, Out.Input.Get<FMoverNativeFlyingTrajectory>())) return false;
    }
    else if (Mode && Mode->GetClass() == UProject_JFallingMode::StaticClass())
    {
        const auto* Mesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(GetSkelMeshComponent());
        if (!Mesh || !Mesh->CanPrepareRemoteFall() || !Data.Air.bIsInAir ||
            Data.Movement.bHasGameplayRootMotion || Data.Movement.bMovementDashTravel ||
            IsAnyMontagePlaying()) return false;
        Out.Input.Emplace<FProject_JFallTrajectoryPrediction>();
        if (!Mover->TryPrepareFallTrajectory(Query, Out.Input.Get<FProject_JFallTrajectoryPrediction>())) return false;
    }
    else
    {
        Out.Input.Emplace<FProject_JGroundTrajectoryPrediction>();
        if (!Mover->TryPrepareGroundTrajectory(Query, Out.Input.Get<FProject_JGroundTrajectoryPrediction>())) return false;
    }
    // No history/output changes precede successful native admission. Keep this
    // source fence next to the subsequent history publication as well.
    if (LocomotionSourceGeneration != Generation || LocomotionSource.Get() != Mover ||
        MoverPredictor.Get() != Predictor || TryGetPawnOwner() != Pawn ||
        !IsValid(Mover) || Mover->IsBeingDestroyed() || Pawn->IsActorBeingDestroyed()) return false;

    AdvanceHistory(MoverTrajectory, DeltaSeconds, Position, Facing, Velocity, AngularVelocity);
    Data.Movement.Trajectory = MoverTrajectory;

    Out.SourceGeneration = Generation;
    static const IConsoleVariable* SourcePolicy = nullptr;
    if (!SourcePolicy) SourcePolicy = IConsoleManager::Get().FindConsoleVariable(
        TEXT("ProjectJ.AnimationQuality.SourcePolicy.Enabled"));
    if (SourcePolicy && SourcePolicy->GetInt() == 0)
        Out.ReferenceYawOverride = Pawn->GetActorRotation().Yaw;
    return true;
}
