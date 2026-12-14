#include "Animation/Project_JCharacterAnimInstanceProxy.h"
#include "Animation/AnimInstance.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void FProject_JCharacterAnimInstanceProxy::QueueGameThreadData(const FProject_JAnimThreadSafeData& Data)
{
 check(IsInGameThread());
 PendingGameThreadData=Data;
 PendingPreparedTrajectory.Reset();
 ++PublishedSnapshotRevision;
}
void FProject_JCharacterAnimInstanceProxy::QueueGameThreadData(FProject_JAnimThreadSafeData&& Data)
{
 check(IsInGameThread());
 PendingGameThreadData=MoveTemp(Data);
 PendingPreparedTrajectory.Reset();
 ++PublishedSnapshotRevision;
}
void FProject_JCharacterAnimInstanceProxy::QueueGameThreadData(FProject_JAnimThreadSafeData&& Data,FProject_JPreparedAnimTrajectory&& Prediction)
{
 check(IsInGameThread());
 PendingGameThreadData=MoveTemp(Data);
 PendingPreparedTrajectory.Emplace(MoveTemp(Prediction));
 ++PublishedSnapshotRevision;
}
void FProject_JCharacterAnimInstanceProxy::RetirePreparedTrajectory()
{
 check(IsInGameThread());
 PendingPreparedTrajectory.Reset();PreparedTrajectory.Reset();
 CompletedPreparedRevision=CompletedPreparedSourceGeneration=0;
}
bool FProject_JCharacterAnimInstanceProxy::CompletePreparedTrajectory()
{
 if(!PreparedTrajectory.IsSet()) return true;
 const bool bFlying=PreparedTrajectory->Kind==FProject_JPreparedAnimTrajectory::EKind::NativeFlying;
 const bool bFall=PreparedTrajectory->Kind==FProject_JPreparedAnimTrajectory::EKind::RemoteFall;
 TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(bFall?TEXT("ProjectJ_Anim_PreparedFallPrediction"):
  bFlying?TEXT("ProjectJ_Anim_PreparedFlyingPrediction"):TEXT("ProjectJ_Anim_PreparedGroundPrediction"));
 TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(bFall?
  (IsInGameThread()?TEXT("ProjectJ_Anim_PreparedFallPrediction_GameThread"):TEXT("ProjectJ_Anim_PreparedFallPrediction_Worker")):bFlying?
  (IsInGameThread()?TEXT("ProjectJ_Anim_PreparedFlyingPrediction_GameThread"):TEXT("ProjectJ_Anim_PreparedFlyingPrediction_Worker")):
  (IsInGameThread()?TEXT("ProjectJ_Anim_PreparedGroundPrediction_GameThread"):TEXT("ProjectJ_Anim_PreparedGroundPrediction_Worker")));
 const uint64 Source=PreparedTrajectory->SourceGeneration;
 const bool bCompleted=PreparedTrajectory->Compute(ThreadSafeData,PreparedTrajectoryScratch);
 PreparedTrajectory.Reset();
 if(bCompleted)
 {
  CompletedPreparedRevision=ConsumedSnapshotRevision;
  CompletedPreparedSourceGeneration=Source;
 }
 return bCompleted;
}
void FProject_JCharacterAnimInstanceProxy::PostUpdate(UAnimInstance* Instance) const
{
 FAnimInstanceProxy::PostUpdate(Instance);
 check(IsInGameThread());
 // Proxy output remains intact for completed-frame readers and linked graphs.
 if(CompletedPreparedRevision && CompletedPreparedRevision==ConsumedSnapshotRevision &&
  ConsumedSnapshotRevision==PublishedSnapshotRevision && ThreadSafeData.Movement.bHasTrajectory)
  if(auto* Player=Cast<UProject_JPlayerAnimInstance>(Instance))
   Player->CommitPreparedTrajectorySnapshot(ThreadSafeData,CompletedPreparedSourceGeneration);
}
void FProject_JCharacterAnimInstanceProxy::Initialize(UAnimInstance* Instance)
{
 FAnimInstanceProxy::Initialize(Instance);
 RemoteWindow = {};
 CompactResult = EProjectJRemotePose::Full;
 PendingGameThreadData={}; ThreadSafeData={}; LatestPostSelection={};
 AttackRecoveryFrame={}; EvaluatedAttackRecovery={};
 ResidentLookAngles = FVector2D::ZeroVector;
 ResidentLookOffset = FQuat::Identity;
 ResidentHeadMeshIndex = INDEX_NONE;
 RetirePreparedTrajectory();
 PublishedSnapshotRevision=ConsumedSnapshotRevision=0;
 PlaybackUpdateRevision=CapturedPlaybackRevision=PlaybackUpdateFrame=0;
 bUpdatingGraph=false;
}
void FProject_JCharacterAnimInstanceProxy::AddReferencedObjects(UAnimInstance* Instance,FReferenceCollector& Collector)
{
 FAnimInstanceProxy::AddReferencedObjects(Instance,Collector);
 Collector.AddPropertyReferencesWithStructARO(FProject_JAnimThreadSafeData::StaticStruct(),&PendingGameThreadData,Instance);
 Collector.AddPropertyReferencesWithStructARO(FProject_JAnimThreadSafeData::StaticStruct(),&ThreadSafeData,Instance);
}
void FProject_JCharacterAnimInstanceProxy::ReuseTrajectoryStorage(FTransformTrajectory& Destination)
{
 check(IsInGameThread());
 // NativeUpdate can run more than once before the next graph consumption.
 // A pending revision still belongs to the reader, even on the game thread.
 if (PublishedSnapshotRevision != ConsumedSnapshotRevision || Destination.Samples.Max() != 0) return;
 auto& Spare = PendingGameThreadData.Movement.Trajectory.Samples;
 if (Spare.IsEmpty()) Destination.Samples = MoveTemp(Spare);
}
void FProject_JCharacterAnimInstanceProxy::ConsumeQueuedGameThreadData()
{
 if(ConsumedSnapshotRevision==PublishedSnapshotRevision) return;
 // The old graph traversal has ended at this publication boundary. Keep only
 // its value-only sample capacity, never any UObject fields or past positions.
 auto Spare = MoveTemp(ThreadSafeData.Movement.Trajectory.Samples);
 ThreadSafeData=MoveTemp(PendingGameThreadData);
 PreparedTrajectory=MoveTemp(PendingPreparedTrajectory);
 PendingPreparedTrajectory.Reset();
 CompletedPreparedRevision=CompletedPreparedSourceGeneration=0;
 // Moving arrays does not clear scalar UObject references in the source.
 // Retire them too: the pending slot must not pin an already consumed asset.
 PendingGameThreadData={};
 if (Spare.Max() <= 64)
 {
  Spare.Reset();
  PendingGameThreadData.Movement.Trajectory.Samples = MoveTemp(Spare);
 }
 ConsumedSnapshotRevision=PublishedSnapshotRevision;
}
void FProject_JCharacterAnimInstanceProxy::PreUpdate(UAnimInstance* Instance,float DeltaSeconds)
{
 FAnimInstanceProxy::PreUpdate(Instance,DeltaSeconds);
 RemoteWindow.BeginUpdate(GFrameCounter, CompactResult == EProjectJRemotePose::Compact ||
     CompactResult == EProjectJRemotePose::Matched || CompactResult == EProjectJRemotePose::Mismatch ||
     CompactResult == EProjectJRemotePose::Rejected);
 CompactResult = EProjectJRemotePose::Full;
 ConsumeQueuedGameThreadData();
 ThreadSafeData.DeltaTime=DeltaSeconds;
}
void FProject_JCharacterAnimInstanceProxy::PreEvaluateAnimation(UAnimInstance* Instance)
{
 FAnimInstanceProxy::PreEvaluateAnimation(Instance);
 EvaluatedAttackRecovery = {};
 PrepareResidentLook(Instance);
}
void FProject_JCharacterAnimInstanceProxy::UpdateAnimationNode_WithRoot(const FAnimationUpdateContext& Context,FAnimNode_Base* Root,FName Layer)
{
 // NativeThreadSafeUpdate already consumed the final GT publication before
 // state decisions. Linked layers retain that same snapshot during traversal.
 if(bUpdatingGraph) { FAnimInstanceProxy::UpdateAnimationNode_WithRoot(Context,Root,Layer); return; }
 TGuardValue<bool> Scope(bUpdatingGraph,true);
 ThreadSafeData.DeltaTime=Context.GetDeltaTime();
 if (Root && Root == GetRootNode() && CompactResult == EProjectJRemotePose::Compact)
 {
  // UE still advances montage clocks, events and motion before graph update.
  // Maintain slot relevance for gameplay queries and expose the traversal gap
  // to stateful nodes when the underlying graph becomes relevant again.
  UpdateCounter.Increment();
  UpdateSlotNodeWeight(TEXT("DefaultSlot"), 1.f, Context.GetFinalBlendWeight());
  return;
 }
 FAnimInstanceProxy::UpdateAnimationNode_WithRoot(Context,Root,Layer);
 // Observation metadata is cheap and belongs to this completed traversal.
 // The diagnostic node walk is deferred until a GT consumer requests it.
 PlaybackUpdateFrame=GFrameCounter;
 ++PlaybackUpdateRevision;
}
