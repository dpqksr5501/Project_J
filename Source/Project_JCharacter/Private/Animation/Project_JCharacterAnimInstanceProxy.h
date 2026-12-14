#pragma once
#include "Animation/AnimInstanceProxy.h"
#include "Animation/Project_JRemoteAnimation.h"

enum class EProjectJRemotePose : uint8;
#include "Animation/Project_JAttackRecoveryFrame.h"
#include "Animation/Project_JAnimationSnapshot.h"
#include "Animation/Project_JPreparedAnimTrajectory.h"
#include "MoveLibrary/MovementUtils.h"

/** Immutable common inputs; the generated GASP graph is the only locomotion pose provider. */
struct FProject_JCharacterAnimInstanceProxy : public FAnimInstanceProxy
{
 FProject_JCharacterAnimInstanceProxy()=default;
 explicit FProject_JCharacterAnimInstanceProxy(UAnimInstance* Instance):FAnimInstanceProxy(Instance) {}
 EProjectJRemotePose CompactResult{};
 ProjectJ::Animation::FRemotePoseWindow RemoteWindow;
 bool EvaluateRemotePose(FPoseContext& Output, FAnimNode_Base* Root);
 void QueueGameThreadData(const FProject_JAnimThreadSafeData& Data);
 /** Transfer a complete GT snapshot at its producer's last use. */
 void QueueGameThreadData(FProject_JAnimThreadSafeData&& Data);
 void QueueGameThreadData(FProject_JAnimThreadSafeData&& Data,FProject_JPreparedAnimTrajectory&& Prediction);
 /** GT only. Transfers the retired sample allocation, never live snapshot contents. */
 void ReuseTrajectoryStorage(FTransformTrajectory& Destination);
 /** Called in the existing native thread-safe phase, before player logic/graph. */
 bool CompletePreparedTrajectory();
 /** GT source retirement; never lets an old completion populate a new source. */
 void RetirePreparedTrajectory();
 const FProject_JAnimThreadSafeData& GetThreadSafeData() const { return ThreadSafeData; }
 void SetAttackRecoveryFrame(const FProject_JAttackRecoveryFrame& Frame) { check(IsInGameThread()); AttackRecoveryFrame = Frame; }
 const FProject_JAttackRecoveryFrame& GetAttackRecoveryFrame() const { return AttackRecoveryFrame; }
 void SetEvaluatedAttackRecovery(const FProject_JAttackRecoveryOwnership& Ownership) { EvaluatedAttackRecovery = Ownership; }
 const FProject_JAttackRecoveryOwnership& GetEvaluatedAttackRecovery() const { check(IsInGameThread()); return EvaluatedAttackRecovery; }
 /** Engine-published playback data shared with worker-side pose evaluation. */
 const TArray<FMontageEvaluationState>& GetPresentationMontages() const { return GetMontageEvaluationData(); }
 /** GT-only observation of the last completed traversal; scans nodes only on demand. */
 const FProject_JAnimPlaybackSnapshot& GetLatestPostSelection() const;
protected:
 virtual void Initialize(UAnimInstance* Instance) override;
 virtual void AddReferencedObjects(UAnimInstance* Instance,FReferenceCollector& Collector) override;
 virtual void PreUpdate(UAnimInstance* Instance,float DeltaSeconds) override;
 virtual void PreEvaluateAnimation(UAnimInstance* Instance) override;
 virtual bool Evaluate_WithRoot(FPoseContext& Output, FAnimNode_Base* Root) override;
 virtual void PostUpdate(UAnimInstance* Instance) const override;
 virtual void UpdateAnimationNode_WithRoot(const FAnimationUpdateContext& Context,FAnimNode_Base* Root,FName Layer) override;
private:
 friend class UProject_JCharacterAnimInstance;
 friend class FProjectJPlayerLocomotionSnapshotBoundaryTest;
 friend class FProjectJPlayerLocomotionMoverAimPublication;
 friend class FProjectJPlaybackObservationLifetimeTest;
 void ConsumeQueuedGameThreadData();
 void CapturePlayerLocomotionPostSelection() const;
 void PrepareResidentLook(const UAnimInstance* Instance);
 FProject_JAnimThreadSafeData PendingGameThreadData;
 FProject_JAnimThreadSafeData ThreadSafeData;
 FProject_JAttackRecoveryFrame AttackRecoveryFrame;
 FProject_JAttackRecoveryOwnership EvaluatedAttackRecovery;
 FVector2D ResidentLookAngles = FVector2D::ZeroVector;
 FQuat ResidentLookOffset = FQuat::Identity;
 int32 ResidentHeadMeshIndex = INDEX_NONE;
 TOptional<FProject_JPreparedAnimTrajectory> PendingPreparedTrajectory;
 TOptional<FProject_JPreparedAnimTrajectory> PreparedTrajectory;
 TArray<FTrajectorySampleInfo> PreparedTrajectoryScratch;
 uint64 CompletedPreparedRevision=0;
 uint64 CompletedPreparedSourceGeneration=0;
 mutable FProject_JAnimPlaybackSnapshot LatestPostSelection;
 uint64 PlaybackUpdateRevision=0;
 mutable uint64 CapturedPlaybackRevision=0;
 uint64 PlaybackUpdateFrame=0;
 uint64 PublishedSnapshotRevision=0;
 uint64 ConsumedSnapshotRevision=0;
 bool bUpdatingGraph=false;
};
