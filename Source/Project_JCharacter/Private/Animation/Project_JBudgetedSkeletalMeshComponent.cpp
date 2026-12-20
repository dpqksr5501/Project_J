#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Mass/Project_JAmbientCrowdSubsystem.h"
#include "Mass/Project_JPlayerGPUOutfitSubsystem.h"
#include "System/Project_JCharacterAnimationBudgetSubsystem.h"
#include "System/Project_JCrowdWork.h"
#include "Components/Project_JAnimationUpdateCoordinatorComponent.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Project_JBaseCharacter.h"
#include "Project_JPlayerCharacter.h"
#include "Project_JNPCCharacter.h"
#include "Movement/Project_JMoverComponent.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "Animation/Project_JBodyAnimInstance.h"
#include "Animation/AnimSequence.h"
#include "PoseSearch/PoseSearchAnimNotifies.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "Components/MeshComponent.h"
#include "Components/Project_JModularMeshComponent.h"
#include "IAnimationBudgetAllocator.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "HAL/IConsoleManager.h"
#include "Animation/Project_JAnimationQualityPolicy.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "UObject/StrongObjectPtr.h"
#if WITH_EDITOR
#include "Async/TaskTrace.h"
#include "Trace/Trace.inl"

UE_TRACE_EVENT_BEGIN(ProjectJCrowd, Evaluation)
	UE_TRACE_EVENT_FIELD(uint64, Timestamp)
	UE_TRACE_EVENT_FIELD(uint32, Mesh)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(ProjectJCrowd, Completion)
	UE_TRACE_EVENT_FIELD(uint64, Timestamp)
	UE_TRACE_EVENT_FIELD(uint64, Frame)
	UE_TRACE_EVENT_FIELD(uint32, Mesh)
	UE_TRACE_EVENT_FIELD(uint8, Role)
UE_TRACE_EVENT_END()
#endif
#include "UObject/GarbageCollection.h"

namespace Project_J::Anim
{
	// Exact native types only. UE 5.9 indexes these annotations from the
	// asset. Neither implements runtime callbacks. Subclasses can have BP
	// logic, and named notifies and other graph states must keep ticking.
	static bool IsSearchAnnotation(const FAnimNotifyEvent& Event)
	{
		if (Event.Notify || !IsValid(Event.NotifyStateClass)) return false;
		const UClass* Type = Event.NotifyStateClass->GetClass();
		return Type == UAnimNotifyState_PoseSearchBlockTransition::StaticClass() ||
			Type == UAnimNotifyState_PoseSearchBranchIn::StaticClass();
	}

	static bool HasRuntimeEvents(TConstArrayView<FAnimNotifyEvent> Events)
	{
		return Events.ContainsByPredicate([](const FAnimNotifyEvent& Event) { return !IsSearchAnnotation(Event); });
	}

	static bool HasRuntimeSegmentEvents(const FAnimTrack& Track)
	{
		// An event can start during this tick. Segment notifications need
		// graph slot filtering, unlike the montage's own track events.
		for (const FAnimSegment& Segment : Track.AnimSegments)
		{
			const auto* Sequence = Cast<UAnimSequence>(Segment.GetAnimReference());
			if (!Sequence || HasRuntimeEvents(Sequence->Notifies))
				return true;
		}
		return false;
	}

	// A long gap, a missed grant or a transition always requires new bones.
	// Only the immediately preceding short update may authorize a second
	// one, with a hard bound in animation seconds as well as frames.
	static bool CanStagger(uint64 Age, bool bPreviousUpdate, float PreviousDelta, float Delta,
		uint64 Phase, bool bExtended)
	{
		if (!(Delta > 0.f) || Age < 1 || Age > 2) return false;
		if (!bExtended) return Age == 1 && (Phase & 1u);
		if (Phase % 3 == 0) return false;
		return Age == 1 || (bPreviousUpdate && PreviousDelta > 0.f && PreviousDelta + Delta <= 1.f / 18.f);
	}

	// After a hitch, a single 50 ms cutoff used to force the entire crowd
	// back into evaluation on the very next frame. Keep the normal cadence
	// through 50 ms, then retire cohorts up to the 15 Hz hard stop. The
	// phase bit must not select the retirement cohort as well.
	static bool CanStaggerAir(float Delta, uint64 Frame, uint32 Key)
	{
		if (!(Delta > 0.f) || Delta >= 1.f / 15.f || ((Frame + Key) & 1u) == 0) return false;
		if (Delta <= 1.f / 20.f) return true;
		const uint32 Cohort = (Key >> 1) & 63u;
		return Delta < FMath::Lerp(1.f / 20.f, 1.f / 15.f, (float(Cohort) + .5f) / 64.f);
	}

	static bool CanReuseRemoteFrame(const UWorld& World)
	{
		const float Delta = World.GetDeltaSeconds();
		return Delta > 0.f && Delta <= 1.f / 12.f;
	}

	static TAutoConsoleVariable<int32> CVarServerMeleeWindow(
		TEXT("ProjectJ.Animation.ServerMeleeWindow"), 1,
		TEXT("Evaluate live server melee bones around contact. Keep the montage clock throughout."));

	static bool IsUpdateRequesterAlive(UObject* Requester)
	{
		if (!IsValid(Requester)) { return false; }
		if (const auto* Component = Cast<UActorComponent>(Requester))
		{
			const auto* Owner = Component->GetOwner();
			return !Component->IsBeingDestroyed() && IsValid(Owner) && !Owner->IsActorBeingDestroyed();
		}
		if (const auto* Actor = Cast<AActor>(Requester)) { return !Actor->IsActorBeingDestroyed(); }
		return true;
	}
	static TAutoConsoleVariable<int32> CVarRemotePoseHold(
		TEXT("ProjectJ.AnimationBudget.RemotePoseHold"), 0,
		TEXT("Remote visual grant: 0 interpolate, 1 hold one evaluation, 2 also use UE montage-only update on eligible hidden sources."), ECVF_Scalability);
	static TAutoConsoleVariable<int32> CVarBudgetTickWhenNotRendered(
		TEXT("Project_J.Anim.BudgetTickWhenNotRendered"),
		1,
		TEXT("Policy A (1): bBudgetTickWhenNotRendered=true (keeps Hidden Leader ticked by ABA).\n")
		TEXT("Policy B (0): bBudgetTickWhenNotRendered=false (skips off-screen non-combat characters, wakes only on GameplayPose).\n"),
		ECVF_Scalability);

	static TAutoConsoleVariable<int32> CVarRemoteProxyMontageTimingOnly(
		TEXT("Project_J.Anim.RemoteProxyMontageTimingOnly"),
		1,
		TEXT("Keep montage timing on client simulated players whose visual source is visible and uses visibility-based pose updates. Full-pose requirements retain priority."),
		ECVF_Default);

	static TAutoConsoleVariable<int32> CVarEarlyRenderedLeaders(
		TEXT("Project_J.Anim.EarlyRenderedLeaders"), 0,
		TEXT("Experiment only. Keep a recently drawn modular proxy at its original full-pose tick group. "
			"Only uncertain visibility needs a post-camera offscreen decision."), ECVF_Default);

	static TAutoConsoleVariable<int32> CVarRemoteCompletionOptimizations(
		TEXT("ProjectJ.AnimationBudget.RemoteCompletionOptimizations"), 1,
		TEXT("Skip redundant overlap scans and defer kinematic bone updates during CompleteParallelAnimationEvaluation on non-local remote SimulatedProxy meshes."),
		ECVF_Default);

	static TAutoConsoleVariable<int32> CVarRemoteMidPostProcess(
		TEXT("ProjectJ.AnimationQuality.RemoteMidPostProcess"), 0,
		TEXT("0 disables redundant PostProcessAnimBlueprint evaluation on Mid/Far (>=25m) non-local, non-gameplay remote SimulatedProxy meshes (where HandIK, FootClearance, and SecondaryMotion are already disabled). 1 keeps legacy behavior."),
		ECVF_Default);

	bool GetBudgetTickWhenNotRendered()
	{
		return CVarBudgetTickWhenNotRendered.GetValueOnGameThread() != 0;
	}
}

UProject_JBudgetedSkeletalMeshComponent::UProject_JBudgetedSkeletalMeshComponent(const FObjectInitializer& Initializer)
	: Super(Initializer)
{
	SetAutoRegisterWithBudgetAllocator(false);
	SetAutoCalculateSignificance(false);
	SetShouldUseActorRenderedFlag(true);
	bBudgetTickWhenNotRendered = true;
}


bool UProject_JBudgetedSkeletalMeshComponent::IsSharedPhysicsBoundsAvailable() const
{
    const auto* World=GetWorld();const auto* Owner=GetOwner();
    return IsInGameThread() && !IsGarbageCollecting() && !bEnding && !bChangingSharedBoundsSource && !IsTemplate() &&
        IsRegistered() && AreBoneTransformsValid() && !IsBeingDestroyed() && IsValid(World) && !World->bIsTearingDown &&
        IsValid(Owner) && !Owner->IsActorBeingDestroyed();
}
bool UProject_JBudgetedSkeletalMeshComponent::TryReadSharedPhysicsBounds(const Project_J::Bounds::FKey& Key,
    TConstArrayView<Project_J::Bounds::FBodyValue> BodyValues,FBoxSphereBounds& OutLocal) const
{
    if(!IsSharedPhysicsBoundsAvailable() || Key.Frame!=GFrameCounter || Key.Source!=FObjectKey(this) ||
        Key.Owner!=FObjectKey(GetOwner()) || Key.World!=FObjectKey(GetWorld()) ||
        Key.SourceAsset!=FObjectKey(GetSkeletalMeshAsset()) || Key.PhysicsAsset!=FObjectKey(GetPhysicsAsset())) return false;
    if(!SharedPhysicsBounds.bValid || !(Key==SharedPhysicsBounds.Key) ||
        !Project_J::Bounds::SameBodies(BodyValues,SharedPhysicsBounds.Bodies)) return false;
    OutLocal=SharedPhysicsBounds.LocalBounds;
    return true;
}
void UProject_JBudgetedSkeletalMeshComponent::PublishSharedPhysicsBounds(const Project_J::Bounds::FKey& Key,
    TConstArrayView<Project_J::Bounds::FBodyValue> BodyValues,const FBoxSphereBounds& Local) const
{
    if(!IsSharedPhysicsBoundsAvailable() || BodyValues.Num()>Project_J::Bounds::MaxSharedBodies || Key.Frame!=GFrameCounter ||
        Key.Source!=FObjectKey(this) || Key.Owner!=FObjectKey(GetOwner()) || Key.World!=FObjectKey(GetWorld()) ||
        Key.SourceAsset!=FObjectKey(GetSkeletalMeshAsset()) || Key.PhysicsAsset!=FObjectKey(GetPhysicsAsset())) return;
    SharedPhysicsBounds.bValid=false;
    SharedPhysicsBounds.Key=Key;
    SharedPhysicsBounds.Bodies.Reset(); // Preserve steady-state allocation, never more than64 values.
    SharedPhysicsBounds.Bodies.Append(BodyValues.GetData(),BodyValues.Num());
    SharedPhysicsBounds.LocalBounds=Local;
    SharedPhysicsBounds.bValid=true;
}
void UProject_JBudgetedSkeletalMeshComponent::RetireSharedPhysicsBounds()
{
    SharedPhysicsBounds.bValid=false;
    SharedPhysicsBounds.Bodies.Empty(); // Lifecycle retirement releases the one-entry value allocation.
}
void UProject_JBudgetedSkeletalMeshComponent::OnRegister()
{
    CachedCoordinator.Reset();
    CachedCoordinatorOwner.Reset();
    bCoordinatorLookupAttempted = false;
    const TStrongObjectPtr<UProject_JBudgetedSkeletalMeshComponent> Keep(IsGarbageCollecting()?nullptr:this);
    RetireSharedPhysicsBounds();TGuardValue<bool> Changing(bChangingSharedBoundsSource,true);
    Super::OnRegister();RetireSharedPhysicsBounds();
}

UProject_JAnimationUpdateCoordinatorComponent* UProject_JBudgetedSkeletalMeshComponent::GetCachedAnimationUpdateCoordinator()
{
    AActor* Owner = GetOwner();
    if (!IsValid(Owner))
    {
        CachedCoordinator.Reset();
        CachedCoordinatorOwner.Reset();
        bCoordinatorLookupAttempted = false;
        return nullptr;
    }
    if (CachedCoordinatorOwner.Get() != Owner || !bCoordinatorLookupAttempted || CachedCoordinator.IsStale())
    {
        CachedCoordinatorOwner = Owner;
        CachedCoordinator.Reset();
        Owner->ForEachComponent<UProject_JAnimationUpdateCoordinatorComponent>(false,
            [this](UProject_JAnimationUpdateCoordinatorComponent* Candidate)
            {
                if (!CachedCoordinator.IsValid() && Candidate->IsRegistered() && !Candidate->IsBeingDestroyed())
                    CachedCoordinator = Candidate;
            });
        bCoordinatorLookupAttempted = true;
    }
    return CachedCoordinator.Get();
}
void UProject_JBudgetedSkeletalMeshComponent::OnUnregister()
{
	if (bVisibleCadence) LeaveBudget();
	ApplyRemoteCompletionPolicy(false);
	ApplyRemotePostProcessPolicy(false);
    const TStrongObjectPtr<UProject_JBudgetedSkeletalMeshComponent> Keep(IsGarbageCollecting()?nullptr:this);
    RetireSharedPhysicsBounds();TGuardValue<bool> Changing(bChangingSharedBoundsSource,true);
    Super::OnUnregister();RetireSharedPhysicsBounds();
	FlushPendingRemotePolicies();
}
void UProject_JBudgetedSkeletalMeshComponent::SetSkeletalMesh(USkeletalMesh* NewMesh,bool bReinitPose)
{
    const TStrongObjectPtr<UProject_JBudgetedSkeletalMeshComponent> Keep(IsGarbageCollecting()?nullptr:this);
    RetireSharedPhysicsBounds();TGuardValue<bool> Changing(bChangingSharedBoundsSource,true);
    Super::SetSkeletalMesh(NewMesh,bReinitPose);RetireSharedPhysicsBounds();
}
void UProject_JBudgetedSkeletalMeshComponent::SetPhysicsAsset(UPhysicsAsset* NewAsset,bool bForceReInit)
{
    const TStrongObjectPtr<UProject_JBudgetedSkeletalMeshComponent> Keep(IsGarbageCollecting()?nullptr:this);
    RetireSharedPhysicsBounds();TGuardValue<bool> Changing(bChangingSharedBoundsSource,true);
    Super::SetPhysicsAsset(NewAsset,bForceReInit);RetireSharedPhysicsBounds();
}

void UProject_JBudgetedSkeletalMeshComponent::BeginPlay()
{
	bEnding = false;
	// Only the project service owns registration, including when a BP overrides defaults.
	SetAutoRegisterWithBudgetAllocator(false);
	Super::BeginPlay();
	bBudgetTickWhenNotRendered = Project_J::Anim::CVarBudgetTickWhenNotRendered.GetValueOnGameThread() != 0;
	bRequestedTick = IsComponentTickEnabled();
	OnAnimInitialized.AddUniqueDynamic(this, &ThisClass::BindAnimationEvents);
	BindAnimationEvents();
	if (auto* World = GetWorld())
	{
		Service = World->GetSubsystem<UProject_JCharacterAnimationBudgetSubsystem>();
		if (Service.IsValid()) { Service->RegisterMesh(this); }
	}
}

void UProject_JBudgetedSkeletalMeshComponent::BindAnimationEvents()
{
	bCombatOverlap = false;
	RemoteEvaluationGrant = LastRemoteEvaluation = LastRemotePoseDispatch = MAX_uint64;
	AirEvaluationGrant = AirEvaluationFrame = MAX_uint64;
	RemoteClockDelta = 0.f;
	RemoteClockFrame = RemoteHoldFrame = InterpolationFrame = MAX_uint64;
	RemoteMontageId = INDEX_NONE;
    RetireSharedPhysicsBounds();
	ObservedDistanceTier.Reset(); ObservedFullClothQuality.Reset();
	LeaveBudget(); // Reinitialization cannot retain old external tick-rate state.
	if (BoundAnimation.IsValid()) { BoundAnimation->OnMontageStarted.RemoveDynamic(this, &ThisClass::OnMontageStarted); }
	BoundAnimation = GetAnimInstance();
	if (BoundAnimation.IsValid()) { BoundAnimation->OnMontageStarted.AddUniqueDynamic(this, &ThisClass::OnMontageStarted); }
	RefreshMontageUpdateRequirement();
}

float UProject_JBudgetedSkeletalMeshComponent::GetAnimationDistanceTier() const
{
	check(IsInGameThread());
	const auto* Pawn = Cast<APawn>(GetOwner());
	if (ProjectJ::Animation::IsLocalPlayerAvatar(Pawn)) return 0.f;
	// No local view (including isolated fixtures and dedicated servers) retains
	// the existing caller-provided tier without creating a second global writer.
	const auto* Character = Cast<AProject_JBaseCharacter>(GetOwner());
	const float Tier = ObservedDistanceTier.Get(Character ? Character->GetSignificance() : 0.f);
	return FMath::IsFinite(Tier) ? FMath::Max(0.f, Tier) : 0.f;
}

void UProject_JBudgetedSkeletalMeshComponent::OnMontageStarted(UAnimMontage*)
{
	LastRemoteEvaluation = MAX_uint64;
	if ((bAmbientRepresentationActive || bInstancedMontageRendering) && GetWorld())
		if (auto* Crowd = GetWorld()->GetSubsystem<UProject_JAmbientCrowdSubsystem>()) Crowd->InterruptInstance(*this);
	LeaveBudget();
	RefreshMontageUpdateRequirement();
}

int32 UProject_JBudgetedSkeletalMeshComponent::GetRemoteMotionMode()
{
	check(IsInGameThread());
	if (RemoteMotionGrant != GFrameCounter || RemotePrimaryTick != GFrameCounter ||
		!bAllowProjectBudget || bEnding || bCombatCritical || RequiredRootMotionFrame == GFrameCounter ||
		!IsRegistered() || bPauseAnims || bNoSkeletonUpdate || IsSimulatingPhysics() || LeaderPoseComponent.IsValid()) return 0;
	const auto* Player = Cast<AProject_JPlayerCharacter>(GetOwner());
	const auto* Coordinator = GetCachedAnimationUpdateCoordinator();
	if (!Player || Player->GetMesh() != this || ProjectJ::Animation::IsClothExecutionProtected(Player) ||
		!Coordinator || !Coordinator->IsVisualBudgetEnabled() || Coordinator->HasUrgentRemoteAnimationUpdate() ||
		ComponentTags.Contains(TEXT("NoVisualBudget"))) return 0;
	if (Player->GetNetMode() == NM_Client && Player->GetLocalRole() == ROLE_SimulatedProxy && !bGameplayPoseOverride)
		return RemoteMotionMode;
#if WITH_DEV_AUTOMATION_TESTS
	if (Player->GetNetMode() == NM_Standalone && !ProjectJ::Animation::IsLocalPlayerAvatar(Player))
	{
		for (const auto& Request : UpdateRequirements)
			if (Request.Key.Get() != this && !Cast<UProject_JCombatHitValidationComponent>(Request.Key.Get())) return 0;
		return RemoteMotionMode;
	}
#endif
	return 0;
}

int32 UProject_JBudgetedSkeletalMeshComponent::GetRemoteCompactMode()
{
	check(IsInGameThread());
	if (RemoteCompactGrant != GFrameCounter || RemotePrimaryTick != GFrameCounter ||
		!bAllowProjectBudget || bEnding || bManaged || bCombatCritical || !bMontageUpdateRequirement ||
		!UpdateRequirements.Contains(this) || RequiredRootMotionFrame == GFrameCounter ||
		!IsRegistered() || bPauseAnims || bNoSkeletonUpdate || bEnableUpdateRateOptimizations ||
		IsUsingExternalTickRateControl() || IsSimulatingPhysics() || LeaderPoseComponent.IsValid()) return 0;
	const auto* Player = Cast<AProject_JPlayerCharacter>(GetOwner());
	const auto* Coordinator = GetCachedAnimationUpdateCoordinator();
	if (!Player || Player->GetMesh() != this || ProjectJ::Animation::IsClothExecutionProtected(Player) ||
		!Coordinator || !Coordinator->IsVisualBudgetEnabled() || Coordinator->HasUrgentRemoteAnimationUpdate() ||
		ComponentTags.Contains(TEXT("NoVisualBudget"))) return 0;
	if (Player->GetNetMode() == NM_Client && Player->GetLocalRole() == ROLE_SimulatedProxy &&
		UpdateRequirements.Num() == 1 && HasRemoteVisualPoseDemand())
		return RemoteCompactMode;
#if WITH_DEV_AUTOMATION_TESTS
	// Only the local rendered fixture can issue this standalone grant.
	if (Player->GetNetMode() == NM_Standalone && !ProjectJ::Animation::IsLocalPlayerAvatar(Player))
	{
		// These AI have PlayerStates and run the authority validation component.
		// No real client is allowed to substitute an authoritative pose.
		for (const auto& Request : UpdateRequirements)
			if (Request.Key.Get() != this && !Cast<UProject_JCombatHitValidationComponent>(Request.Key.Get())) return 0;
		return RemoteCompactMode;
	}
#endif
	return 0;
}

bool UProject_JBudgetedSkeletalMeshComponent::CanPrepareRemoteFall() const
{
	check(IsInGameThread());
	if (!Service.IsValid() || !(Service->GetCrowdWork() & ProjectJ::CrowdWork::DeferFallPrediction) || bEnding || !bAllowProjectBudget ||
		!IsRegistered() || HasGameplayPoseDemand() || LeaderPoseComponent.IsValid() ||
		IsSimulatingPhysics() || ComponentTags.Contains(TEXT("NoVisualBudget"))) return false;
	const auto* Player = Cast<AProject_JPlayerCharacter>(GetOwner());
	return Player && Player->GetMesh() == this && Player->GetNetMode() == NM_Client &&
		Player->GetLocalRole() == ROLE_SimulatedProxy && !Player->IsLocallyControlled();
}

bool UProject_JBudgetedSkeletalMeshComponent::HasRemoteQualityGrant()
{
	// The world already protected local views, party and focus. Revalidate the
	// live request here, including any new gameplay or root-motion consumer.
	return RemotePrimaryTick == GFrameCounter && GetBudgetedRemoteMontage() && Project_J::Anim::CanReuseRemoteFrame(*GetWorld());
}

const FAnimMontageInstance* UProject_JBudgetedSkeletalMeshComponent::GetBudgetedRemoteMontage()
{
	if (RemoteEvaluationGrant != GFrameCounter || UpdateRequirements.Num() != 1 || !HasRemoteVisualPoseDemand() || !bAllowProjectBudget ||
		!bMontageUpdateRequirement || bManaged || bEnding || !IsRegistered() || bPauseAnims || bNoSkeletonUpdate ||
		bEnableUpdateRateOptimizations ||
		IsUsingExternalTickRateControl() || IsRunningParallelEvaluation() || IsSimulatingPhysics() ||
		LastRemotePoseDispatch == GFrameCounter || RequiredRootMotionFrame == GFrameCounter || LeaderPoseComponent.IsValid())
		return nullptr;
	const auto* Player = Cast<AProject_JPlayerCharacter>(GetOwner());
	const auto* Coordinator = GetCachedAnimationUpdateCoordinator();
	const auto* Anim = GetAnimInstance();
	const auto* World = GetWorld();
	if (!World || World->GetNetMode() != NM_Client || !Player || Player->GetLocalRole() != ROLE_SimulatedProxy ||
		Player->GetMesh() != this || ProjectJ::Animation::IsClothExecutionProtected(Player) || !Coordinator ||
		Coordinator->HasUrgentRemoteAnimationUpdate() || !Anim || Anim->RootMotionMode == ERootMotionMode::RootMotionFromEverything)
		return nullptr;

	// UE removes a blending-out instance from the active lookup before its
	// visual weight reaches zero. Preserve identity only for a single tail.
	if (const auto* Active = Anim->GetActiveMontageInstance()) return Active;
	const auto* Tail = Anim->MontageInstances.Num() == 1 ? Anim->MontageInstances[0] : nullptr;
	return Tail && Tail->IsPlaying() && Tail->GetWeight() > 0.f ? Tail : nullptr;
}

bool UProject_JBudgetedSkeletalMeshComponent::CanAdvanceRemoteClock(float DeltaSeconds)
{
	if (bAdvancingRemoteMontage || RemotePrimaryTick != GFrameCounter || LastRemotePoseDispatch == MAX_uint64 ||
		LastRemotePoseDispatch + 1 != GFrameCounter || LastRemoteEvaluation == MAX_uint64 ||
		LastRemoteEvaluation >= GFrameCounter ||
		RemoteClockFrame == GFrameCounter || (!bHiddenInGame && IsVisible()) || bRecentlyRendered ||
		DeltaSeconds <= 0 || DeltaSeconds > 1.f / 15.f ||
		LastRemoteLOD != GetPredictedLODLevel() || !AreBoneTransformsValid() ||
		VisibilityBasedAnimTickOption != EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones) return false;

	const uint64 Age = GFrameCounter - LastRemoteEvaluation;
	const bool bExtended = Service.IsValid() && (Service->GetCrowdWork() & ProjectJ::CrowdWork::ExtendMontageClock) &&
		ObservedDistanceTier.Get(0.f) >= 1.f && GetCurrentBoneTransformFrame() == uint32(LastRemoteEvaluation);
	if (!Project_J::Anim::CanStagger(Age, RemoteClockFrame == GFrameCounter - 1,
		RemoteClockDelta, DeltaSeconds, GFrameCounter + GetTypeHash(FObjectKey(this)), bExtended))
		return false;

	// A fading slot needs the graph underneath it on every update.
	const auto* Action = GetBudgetedRemoteMontage();
	if (!Action || !Action->IsActive() || Action->GetInstanceID() != RemoteMontageId ||
		(Age > 1 && (Action->GetWeight() < .999f || Action->GetDesiredWeight() < .999f)) ||
		!Project_J::Anim::CanReuseRemoteFrame(*GetWorld()) || !ShouldTickAnimation() || IsPlayingRootMotionFromEverything())
		return false;

	// UE's montage-only tick skips graph state notifies and resets marker sync.
	// Montage-owned states still run in FAnimMontageInstance::HandleEvents.
	// Preserve executable graph states, linked montages and synchronized transitions.
	auto* Anim = GetAnimInstance();
	const UAnimMontage* Montage = Action->Montage;
	if (Anim->MontageInstances.Num() != 1 || !Montage->SyncGroup.IsNone() ||
		!Action->GetSyncGroupName().IsNone() || Montage->SlotAnimTracks.Num() != 1 ||
		!Anim->Montage_IsPlaying(Montage) || Anim->GetSlotMontageGlobalWeight(Montage->SlotAnimTracks[0].SlotName) < .999f)
		return false;
	bool bHasAnnotations = false;
	for (const FAnimNotifyEvent& Event : Anim->ActiveAnimNotifyState)
	{
		if (Event.GetLinkedMontage() == Montage) continue;
		if (Event.GetLinkedMontage() || !Service.IsValid() || !(Service->GetCrowdWork() & ProjectJ::CrowdWork::IndexOnlyPoseAnnotations) ||
			!Project_J::Anim::IsSearchAnnotation(Event)) return false;
		bHasAnnotations = true;
	}
	if (bHasAnnotations && Project_J::Anim::HasRuntimeSegmentEvents(Montage->SlotAnimTracks[0].AnimTrack)) return false;
	const auto NeedsGraph = [](const UAnimInstance* Other)
	{
		return Other && (Other->IsAnyMontagePlaying() || !Other->ActiveAnimNotifyState.IsEmpty());
	};
	const USkeletalMeshComponent& Source = *this;
	return !NeedsGraph(GetPostProcessInstance()) && !Source.GetLinkedAnimInstances().ContainsByPredicate(NeedsGraph);
}

void UProject_JBudgetedSkeletalMeshComponent::TickPose(float DeltaTime, bool bNeedsValidRootMotion)
{
	CSV_SCOPED_TIMING_STAT_GLOBAL(ProjectJLeaderTickPose);
	const bool bTrackExternalAnim = !bManaged && bUseVisibleLeaderBudget && Service.IsValid() && IsInGameThread();
	const double ExternalStart = bTrackExternalAnim ? FPlatformTime::Seconds() : 0.0;
	if (bNeedsValidRootMotion) RequiredRootMotionFrame = GFrameCounter;
	const auto Normal = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	const auto Clock = EVisibilityBasedAnimTickOption::OnlyTickMontagesWhenNotRendered;
	const bool bClock = !bNeedsValidRootMotion && RemoteEvaluationGrant == GFrameCounter &&
		Project_J::Anim::CVarRemotePoseHold.GetValueOnGameThread() == 2 && CanAdvanceRemoteClock(DeltaTime);
	if (bClock)
	{
		// Montage notifies can synchronously release or upgrade our demand.
		// Let the demand owner restore its own baseline on these callbacks.
		TGuardValue<bool> Advancing(bAdvancingRemoteMontage, true);
		VisibilityBasedAnimTickOption = Clock;
		Super::TickPose(DeltaTime, bNeedsValidRootMotion);
		if (VisibilityBasedAnimTickOption == Clock && (bRemoteVisualOverride || bGameplayPoseOverride))
			VisibilityBasedAnimTickOption = Normal;
	}
	else
	{
		Super::TickPose(DeltaTime, bNeedsValidRootMotion);
	}
	if (!bEnding && OnPostTickPose.IsBound())
	{
		OnPostTickPose.Broadcast();
	}
	if (bClock && !bEnding && IsRegistered() && GetAnimInstance() && PoseTickedThisFrame())
	{
		const auto* Current = GetBudgetedRemoteMontage();
		if (Current && Current->IsActive() && Current->GetInstanceID() == RemoteMontageId &&
			LastRemoteLOD == GetPredictedLODLevel() && LastRemoteEvaluation < GFrameCounter &&
			GFrameCounter - LastRemoteEvaluation <= 2)
		{
			if (GFrameCounter - LastRemoteEvaluation == 2)
				CSV_CUSTOM_STAT_GLOBAL(ProjectJSecondCombatClock, 1, ECsvCustomStatOp::Accumulate);
			RemoteClockFrame = GFrameCounter;
			RemoteClockDelta = DeltaTime;
		}
		else if (HasGameplayPoseDemand() || HasRemoteVisualPoseDemand())
			TickAnimation(0.f, false); // A notify upgraded demand. Rebuild graph inputs without advancing time twice.
	}
	if (bTrackExternalAnim && Service.IsValid())
	{
		Service->RecordExternalVisibleAnimationTimeMs(float((FPlatformTime::Seconds() - ExternalStart) * 1000.0));
	}
}

#if WITH_EDITOR
void UProject_JBudgetedSkeletalMeshComponent::ParallelAnimationEvaluation()
{
#if UE_TASK_TRACE_ENABLED
	// The address is only hashed. No owner, role, frame or mesh state is read on this thread.
	static const bool bTrace = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedEvaluationOwners"));
	if (bTrace)
	{
		UE_TRACE_LOG(ProjectJCrowd, Evaluation, TaskTrace::TaskChannel)
			<< Evaluation.Timestamp(FPlatformTime::Cycles64())
			<< Evaluation.Mesh(PointerHash(this));
	}
#endif
	Super::ParallelAnimationEvaluation();
}
#endif

void UProject_JBudgetedSkeletalMeshComponent::CompleteParallelAnimationEvaluation(bool bDoPostAnimEvaluation)
{
	CSV_SCOPED_TIMING_STAT_GLOBAL(ProjectJLeaderCompletion);
#if !UE_BUILD_SHIPPING
	// Read owner/role only on the game thread, before post-evaluation can
	// dispatch notifies or replace a mesh. Completion is not a worker wait.
	static const bool bMeasureOwners = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedEvaluationOwners"));
	if (bMeasureOwners && IsInGameThread() && IsRunningParallelEvaluation())
	{
		const auto* Character = Cast<AProject_JBaseCharacter>(GetOwner());
		[[maybe_unused]] uint8 Role = 0;
		if (!Character || Character->GetMesh() != this || !bDoPostAnimEvaluation)
		{
			CSV_CUSTOM_STAT_GLOBAL(ProjectJOtherCompletion, 1, ECsvCustomStatOp::Accumulate);
		}
		else if (Character->IsA<AProject_JNPCCharacter>())
		{
			CSV_CUSTOM_STAT_GLOBAL(ProjectJNPCCompletion, 1, ECsvCustomStatOp::Accumulate);
			Role = 3;
		}
		else if (Character->IsA<AProject_JPlayerCharacter>() && Character->GetLocalRole() == ROLE_SimulatedProxy)
		{
			CSV_CUSTOM_STAT_GLOBAL(ProjectJProxyCompletion, 1, ECsvCustomStatOp::Accumulate);
			Role = 2;
			if (GetPostProcessInstance() && !GetDisablePostProcessBlueprint())
			{
				CSV_CUSTOM_STAT_GLOBAL(ProjectJProxyPostProcessEnabled, 1, ECsvCustomStatOp::Accumulate);
			}
		}
		else if (Character->IsA<AProject_JPlayerCharacter>() && Character->GetLocalRole() == ROLE_AutonomousProxy)
		{
			CSV_CUSTOM_STAT_GLOBAL(ProjectJOwnerCompletion, 1, ECsvCustomStatOp::Accumulate);
			Role = 1;
		}
		else
		{
			CSV_CUSTOM_STAT_GLOBAL(ProjectJOtherCompletion, 1, ECsvCustomStatOp::Accumulate);
		}
#if WITH_EDITOR && UE_TASK_TRACE_ENABLED
		UE_TRACE_LOG(ProjectJCrowd, Completion, TaskTrace::TaskChannel)
			<< Completion.Timestamp(FPlatformTime::Cycles64())
			<< Completion.Frame(GFrameCounter)
			<< Completion.Mesh(PointerHash(this))
			<< Completion.Role(Role);
#endif
	}
#endif
	const bool bTrackExternalAnim = !bManaged && bUseVisibleLeaderBudget && Service.IsValid() && IsInGameThread();
	const double ExternalStart = bTrackExternalAnim ? FPlatformTime::Seconds() : 0.0;
	Super::CompleteParallelAnimationEvaluation(bDoPostAnimEvaluation);
	if (IsInGameThread())
	{
		FlushPendingRemotePolicies();
	}
	if (bTrackExternalAnim && Service.IsValid())
	{
		Service->RecordExternalVisibleAnimationTimeMs(float((FPlatformTime::Seconds() - ExternalStart) * 1000.0));
	}
}

bool UProject_JBudgetedSkeletalMeshComponent::CanReuseAirPose()
{
	if (!bUpdateOverride || bManaged || IsCombatCritical() || UpdateRequirements.Num() != 1 ||
		!Service.IsValid() || !(Service->GetCrowdWork() & ProjectJ::CrowdWork::BudgetAirAndVisiblePoses) || !bAllowProjectBudget || bEnding ||
		RemotePrimaryTick != GFrameCounter || RequiredRootMotionFrame == GFrameCounter ||
		!PoseTickedThisFrame() || !ShouldTickAnimation() || bPauseAnims || bNoSkeletonUpdate ||
		IsUsingExternalTickRateControl() || bEnableUpdateRateOptimizations || !IsRegistered() ||
		IsSimulatingPhysics() || LeaderPoseComponent.IsValid() || IsPlayingRootMotionFromEverything() ||
		ComponentTags.Contains(TEXT("NoVisualBudget"))) return false;
	const auto* Coordinator = GetCachedAnimationUpdateCoordinator();
	const auto* Player = Cast<AProject_JPlayerCharacter>(GetOwner());
	const auto* Anim = GetAnimInstance();
	if (!Coordinator || !Coordinator->IsExclusiveAirUpdate() || !Coordinator->IsVisualBudgetEnabled() ||
		!UpdateRequirements.Contains(Coordinator) || !Player || Player->GetMesh() != this ||
		Player->GetLocalRole() != ROLE_SimulatedProxy || Player->GetNetMode() != NM_Client ||
		!Cast<UProject_JPlayerAnimInstance>(Anim) || !Anim->MontageInstances.IsEmpty() ||
		Anim->RootMotionMode == ERootMotionMode::RootMotionFromEverything ||
		Player->GetAttachParentActor() || ProjectJ::Animation::IsClothExecutionProtected(Player)) return false;
	const auto* Mover = Player->GetMover();
	if (!Mover || (!Mover->IsAirborne() && !Mover->IsOnGround())) return false;
	const bool bInAir = Mover->IsAirborne();
	const int32 LOD = GetPredictedLODLevel();
	// Never skip the first sample after replication or a physical mode edge.
	// The GT dispatch record is not proof of completion; require the bones too.
	const bool bReuse = AirEvaluationGrant == GFrameCounter && AirEvaluationFrame != MAX_uint64 &&
		AirEvaluationFrame + 1 == GFrameCounter && GetCurrentBoneTransformFrame() == uint32(AirEvaluationFrame) &&
		LOD == AirEvaluationLOD && bInAir == bEvaluatedAirborne && AreBoneTransformsValid() &&
		Project_J::Anim::CanStaggerAir(GetWorld()->GetDeltaSeconds(), GFrameCounter, GetTypeHash(FObjectKey(this)));
	if (!bReuse)
	{
		AirEvaluationFrame = GFrameCounter;
		AirEvaluationLOD = LOD;
		bEvaluatedAirborne = bInAir;
	}
	return bReuse;
}

void UProject_JBudgetedSkeletalMeshComponent::RefreshBoneTransforms(FActorComponentTickFunction* TickFunction)
{
	CSV_SCOPED_TIMING_STAT_GLOBAL(ProjectJLeaderRefresh);
	TGuardValue<bool> PrepareEvaluation(bPreparingUpdateOnly, false);
	if (TickFunction == &PrimaryComponentTick && IsInGameThread() && CanReuseAirPose())
	{
		CSV_CUSTOM_STAT_GLOBAL(ProjectJAirUpdateOnly, 1, ECsvCustomStatOp::Accumulate);
		if (GetWorld()->GetDeltaSeconds() > 1.f / 20.f)
		{
			CSV_CUSTOM_STAT_GLOBAL(ProjectJAirRecovery, 1, ECsvCustomStatOp::Accumulate);
		}
		bPreparingUpdateOnly = true;
		Super::DispatchParallelTickPose(TickFunction);
		return;
	}
	// Keep UpdateAnimation (including montage time, notifies and root motion)
	// on its ordinary clock. Only the visual pose evaluation is rate limited.
	// This call happens after TickPose, so re-check demands from its callbacks.
	// UE may still refresh bones when TickPose did not advance this frame.
	// Never make that refresh the predecessor for a hold or interpolation.
	const auto* Action = TickFunction == &PrimaryComponentTick && IsInGameThread() ? GetBudgetedRemoteMontage() : nullptr;
	if (!Action || !PoseTickedThisFrame() || !ShouldTickAnimation())
	{
		Super::RefreshBoneTransforms(TickFunction);
		return;
	}
	if (AdvancedMontageOnlyThisFrame())
	{
		LastRemotePoseDispatch = RemoteHoldFrame = GFrameCounter;
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_RemoteCombatPose);
	const int32 CurrentLOD = GetPredictedLODLevel();
	const int32 InstanceId = Action->GetInstanceID();
	// A long frame must evaluate. Record that evaluation as a valid predecessor
	// for the next short frame instead of forcing two crowd-wide refreshes.
	const bool bWarm = Project_J::Anim::CanReuseRemoteFrame(*GetWorld()) &&
		InstanceId != INDEX_NONE && InstanceId == RemoteMontageId &&
		LastRemotePoseDispatch != MAX_uint64 && LastRemotePoseDispatch + 1 == GFrameCounter &&
		LastRemoteLOD == CurrentLOD && LastRemoteEvaluation != MAX_uint64;
	const bool bReusePose = bWarm && LastRemoteEvaluation + 1 == GFrameCounter &&
		((GFrameCounter + GetTypeHash(FObjectKey(this))) & 1u) != 0;
	RemoteMontageId = InstanceId;
	LastRemoteLOD = CurrentLOD;
	LastRemotePoseDispatch = GFrameCounter;
	if (Project_J::Anim::CVarRemotePoseHold.GetValueOnGameThread() != 0)
	{
		// Use UE's AlwaysTickPose update-only dispatch. TickPose has already
		// advanced the montage. Native post-update drains queued events without
		// rebuilding bones, followers or the interpolation curve cache.
		// Only a completed TickPose authorizes reuse. The engine handles both a
		// synchronous graph update and pending main/post-process graph work.
		if (bReusePose && AreBoneTransformsValid() && !IsPlayingRootMotionFromEverything())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_RemoteCombatPoseHold);
			RemoteHoldFrame = GFrameCounter;
			bPreparingUpdateOnly = true;
			Super::DispatchParallelTickPose(TickFunction);
			return;
		}
		LastRemoteEvaluation = GFrameCounter;
		Super::RefreshBoneTransforms(TickFunction);
		return;
	}
	const bool bInterpolateOnly = bReusePose;
	if (bInterpolateOnly) InterpolationFrame = GFrameCounter;
	else LastRemoteEvaluation = GFrameCounter;

	// The engine owns cached bones, curves and attributes. An invalid cache
	// forces evaluation even on a requested interpolation frame. Do not
	// change DeltaTime or tick ownership beyond the dispatch. The worker
	// consumes the alpha until completion, before the next component tick.
	const bool bOldUpdate = bExternalUpdate;
	const bool bOldInterpolate = bExternalInterpolate;
	const bool bOldLimit = bExternalEvaluationRateLimited;
	EnableExternalTickRateControl(true);
	EnableExternalEvaluationRateLimiting(true);
	EnableExternalInterpolation(true);
	EnableExternalUpdate(!bInterpolateOnly);
	SetExternalInterpolationAlpha(bWarm && !bInterpolateOnly ? .5f : 1.f);
	Super::RefreshBoneTransforms(TickFunction);
	EnableExternalUpdate(bOldUpdate);
	EnableExternalInterpolation(bOldInterpolate);
	EnableExternalEvaluationRateLimiting(bOldLimit);
	EnableExternalTickRateControl(false);
}

void UProject_JBudgetedSkeletalMeshComponent::SetLateMontageTick(bool bLate)
{
	if (bLate && !SavedMontageTickGroup.IsSet())
	{
		SavedMontageTickGroup = PrimaryComponentTick.TickGroup;
		SetTickGroup(TG_PostUpdateWork);
	}
	else if (!bLate && SavedMontageTickGroup.IsSet())
	{
		SetTickGroup(SavedMontageTickGroup.GetValue());
		SavedMontageTickGroup.Reset();
	}
}

bool UProject_JBudgetedSkeletalMeshComponent::IsHiddenMontageOnlySafe(bool bAfterCamera)
{
	if (!bAfterCamera || !Service.IsValid() || IsSimulatingPhysics() || LeaderPoseComponent.IsValid()) return false;
	const auto* Coordinator = GetCachedAnimationUpdateCoordinator();
	if (!Coordinator || Coordinator->HasUrgentRemoteAnimationUpdate()) return false;

	bool bHasFollower = false;
	const auto IsDemanding = [this](const UMeshComponent& Part)
	{
		return Part.WasRecentlyRendered(.25f) || !Service->IsOutsideEveryLocalView(Part.Bounds);
	};
	// LeaderPose consumers may be attached to a sibling instead of the source.
	TArray<const USceneComponent*, TInlineAllocator<24>> Children;
	Children.Add(this);
	const AActor* Owner = GetOwner();
	for (const auto& Follower : GetFollowerPoseComponents())
	{
		const auto* Part = Follower.Get();
		if (!IsValid(Part) || Part->GetOwner() != Owner || Part->LeaderPoseComponent.Get() != this || !Part->IsRegistered()
			|| !Part->IsVisible() || Part->bHiddenInGame || !Part->GetSkinnedAsset()) continue;
		// The managed modular parts and native cloth have source prerequisites.
		// An unknown consumer can run before the late source: keep full pose.
		if (!Part->IsA<UProject_JModularMeshComponent>() || IsDemanding(*Part)) return false;
		Children.AddUnique(Part);
		bHasFollower = true;
	}
	// Include weapons and other mesh children (including ChildActorComponent
	// descendants) whose socket position is driven by this pose or a follower.
	for (int32 Index = 0; Index < Children.Num(); ++Index)
	{
		const auto* Parent = Children[Index];
		if (!IsValid(Parent) || !Parent->IsRegistered() || Children.Num() > 128) return false;
		for (const USceneComponent* Child : Parent->GetAttachChildren())
		{
			if (!IsValid(Child) || Children.Contains(Child)) continue;
			Children.Add(Child);
			const auto* Part = Cast<UMeshComponent>(Child);
			if (Part && Part->IsRegistered() && Part->IsVisible() && !Part->bHiddenInGame && IsDemanding(*Part)) return false;
		}
	}
	return bHasFollower;
}

void UProject_JBudgetedSkeletalMeshComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	FlushPendingRemotePolicies();
	if (bVisibleCadence && ThisTickFunction == &PrimaryComponentTick && TickType == LEVELTICK_All)
	{
		const double Now = GetWorld()->GetTimeSeconds();
		const double Elapsed = Now - LastVisibleUpdate;
		LastVisibleUpdate = Now;
		LastVisibleUpdateFrame = GFrameCounter;
		if (Elapsed > DeltaTime && GetOwner() && GetOwner()->CustomTimeDilation == 1.f)
			DeltaTime = float(Elapsed);
	}
	if (SavedMontageTickGroup.IsSet())
	{
		// UE updates local cameras before TG_PostUpdateWork. Use the actual
		// frame's tick group because a new montage can start during a tick.
		const bool bNewOffscreen = (bHiddenInGame || !IsVisible() || (Service.IsValid() && Service->HasNoRenderViews())) &&
			IsHiddenMontageOnlySafe(ThisTickFunction
			&& ThisTickFunction->GetActualTickGroup() >= TG_PostUpdateWork);
		if (bNewOffscreen != bMontageOffscreen)
		{
			bMontageOffscreen = bNewOffscreen;
			RefreshMontageUpdateRequirement();
		}
	}
	TGuardValue<uint64> Primary(RemotePrimaryTick, ThisTickFunction == &PrimaryComponentTick &&
		TickType == LEVELTICK_All && RemotePrimaryTick == MAX_uint64 ? GFrameCounter : MAX_uint64);
	if (bCombatOverlap && RemotePrimaryTick == GFrameCounter && HasRemoteVisualPoseDemand() &&
		ThisTickFunction->GetActualTickGroup() < TG_PostUpdateWork) CombatOverlapFrame = GFrameCounter;
	bool bTimingOnly = false;
	if (bGameplayPoseOverride && !bRemoteVisualOverride && !bRecentlyRendered && !bPauseAnims &&
		OverrideSavedVisibility == EVisibilityBasedAnimTickOption::OnlyTickMontagesWhenNotRendered &&
		TickType == LEVELTICK_All && ThisTickFunction == &PrimaryComponentTick &&
		GetWorld() && GetWorld()->GetNetMode() == NM_DedicatedServer &&
		Project_J::Anim::CVarServerMeleeWindow.GetValueOnGameThread() &&
		!IsSimulatingPhysics() && !IsPlayingRootMotionFromEverything() && !IsRunningParallelEvaluation() &&
		VisibilityBasedAnimTickOption == EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones)
	{
		for (const auto& Demand : UpdateRequirements)
		{
			if (Demand.Value != EProject_JAnimationUpdateRequirement::GameplayPose) continue;
			const auto* Hit = Cast<UProject_JCombatHitValidationComponent>(Demand.Key.Get());
			bTimingOnly = Hit && Hit->CanAdvanceWithoutMeleeBones(*this, DeltaTime);
			if (!bTimingOnly) break;
		}
	}
	if (bTimingOnly)
	{
		VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickMontagesWhenNotRendered;
		CSV_CUSTOM_STAT_GLOBAL(ProjectJServerMeleeTiming, 1, ECsvCustomStatOp::Accumulate);
	}
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	// A notify can replace or end the attack during the tick.
	if (bTimingOnly && !bEnding && IsRegistered()) RefreshAnimationUpdateRequirements();
}

void UProject_JBudgetedSkeletalMeshComponent::RefreshMontageUpdateRequirement()
{
	if (bEnding) { return; }
	const auto* Anim = GetAnimInstance();
	const bool bNeedsUpdate = Anim && Anim->IsAnyMontagePlaying();
	// Attack ownership may end before its montage blend-out. This independent
	// demand preserves offscreen evaluation and end notifies until all instances
	// drain, then composes with (rather than releasing) other callers' demands.
	// On dedicated servers, montage ticking/notifies do not need full skeletal bone evaluation
	// unless an explicit GameplayPose requester (e.g. non-baked live-socket attack) demands it.
	if (bNeedsUpdate)
	{
		const UWorld* World = GetWorld();
		const AProject_JPlayerCharacter* RemotePlayer = Cast<AProject_JPlayerCharacter>(GetOwner());
		const auto Baseline = HasPoseOrTimingDemand() ? OverrideSavedVisibility : VisibilityBasedAnimTickOption;
		const bool bRemoteProxy = World && World->GetNetMode() == NM_Client
			&& RemotePlayer && RemotePlayer->GetLocalRole() == ROLE_SimulatedProxy && !RemotePlayer->IsLocallyControlled()
			&& RemotePlayer->GetMesh() == this && bAllowProjectBudget
			&& Project_J::Anim::CVarRemoteProxyMontageTimingOnly.GetValueOnGameThread() != 0;
		// Mesh visibility is authored data. It does not imply a renderer on a
		// headless game client. Use the same camera contract as the followers.
		// Keep the late proof, explicit gameplay demands and local owner untouched.
		const bool bNoDisplay = bRemoteProxy && Service.IsValid() && Service->HasNoRenderViews() &&
			!GetFollowerPoseComponents().IsEmpty();
		const bool bVisualSource = IsVisible() && !bHiddenInGame && !bNoDisplay;
		// A visible body opts in independently of optional LeaderPose equipment.
		const bool bBudgetVisibleSource = bUseVisibleLeaderBudget && bRemoteProxy && bVisualSource;
		const auto* Coordinator = bRemoteProxy && (!bVisualSource || bBudgetVisibleSource) ? GetCachedAnimationUpdateCoordinator() : nullptr;
		const bool bPoseSource = Coordinator && !IsSimulatingPhysics() && !LeaderPoseComponent.IsValid()
			&& Anim->RootMotionMode != ERootMotionMode::RootMotionFromEverything
			&& Baseline == EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		// A recent follower already vetoes montage-only ticking in
		// IsHiddenMontageOnlySafe. Take that conservative branch early so pose
		// workers can overlap the rest of the frame. Never infer invisibility
		// from a stale view. A miss still goes through the post-camera proof.
		// Stagger dispatch through the original visibility owner. Keep one
		// stable cohort at the authored group while the others use the late
		// camera test. Use a different hash bit from the alternating hold.
		const bool bSplit = bPoseSource && RemoteEvaluationGrant == GFrameCounter &&
			Service.IsValid() && (Service->GetCrowdWork() & ProjectJ::CrowdWork::OverlapRemoteCombat) && (GetTypeHash(FObjectKey(this)) & 2u) &&
			!bManaged && bAllowProjectBudget && HasRemoteVisualPoseDemand() && UpdateRequirements.Num() == 1 &&
			UpdateRequirements.Contains(this) && !EndPhysicsTickFunction.IsTickFunctionRegistered() &&
			!ComponentTags.Contains(TEXT("NoVisualBudget")) && !Coordinator->HasUrgentRemoteAnimationUpdate() &&
			Coordinator->IsVisualBudgetEnabled() && !ProjectJ::Animation::IsClothExecutionProtected(RemotePlayer);
		bool bKnownVisible = bBudgetVisibleSource;
		if (!bKnownVisible && bPoseSource && (bSplit || Project_J::Anim::CVarEarlyRenderedLeaders.GetValueOnGameThread() != 0 ||
			(UProject_JPlayerGPUOutfitSubsystem::CoordinatesRemotePoses() && RemoteEvaluationGrant == GFrameCounter)))
		{
			for (const auto& Follower : GetFollowerPoseComponents())
			{
				const auto* Part = Follower.Get();
				if (IsValid(Part) && Part->IsRegistered() && Part->LeaderPoseComponent.Get() == this &&
					Part->IsVisible() && !Part->bHiddenInGame && Part->WasRecentlyRendered(.25f))
				{
					bKnownVisible = true;
					break;
				}
			}
		}
		bool bNeedsLateView = bPoseSource && !bKnownVisible;
		// Keep on-screen demand at full visibility. Split visible remote combat
		// sources 50/50 between TG_PrePhysics and TG_PostUpdateWork so worker
		// evaluation overlaps with physics and actor ticks instead of stalling
		// all 199 completions at EndOfFrameUpdates.
		const bool bEarlyVisibleCombatCohort = bBudgetVisibleSource && bPoseSource && !bCombatCritical &&
			!HasGameplayPoseDemand() && !EndPhysicsTickFunction.IsTickFunctionRegistered() &&
			Coordinator->IsVisualBudgetEnabled() && !Coordinator->HasUrgentRemoteAnimationUpdate() &&
			!ProjectJ::Animation::IsClothExecutionProtected(RemotePlayer) && !ComponentTags.Contains(TEXT("NoVisualBudget")) &&
			Service.IsValid() && (Service->GetCrowdWork() & ProjectJ::CrowdWork::OverlapRemoteCombat) &&
			((GetTypeHash(FObjectKey(this)) & 2u) != 0);
		if (bBudgetVisibleSource && bPoseSource && !bSplit && !bEarlyVisibleCombatCohort &&
			!bCombatCritical && !HasGameplayPoseDemand() &&
			!EndPhysicsTickFunction.IsTickFunctionRegistered() && !Coordinator->HasUrgentRemoteAnimationUpdate() &&
			Coordinator->IsVisualBudgetEnabled() && !ProjectJ::Animation::IsClothExecutionProtected(RemotePlayer) &&
			!ComponentTags.Contains(TEXT("NoVisualBudget"))) bNeedsLateView = true;
		bCombatOverlap = (bSplit || bEarlyVisibleCombatCohort) && bKnownVisible;
		SetLateMontageTick(bNeedsLateView);
		if (!bNeedsLateView || Coordinator->HasUrgentRemoteAnimationUpdate()) bMontageOffscreen = false;
		const bool bVisibleSourceTiming = bRemoteProxy && bVisualSource
			&& (Baseline == EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered
				|| Baseline == EVisibilityBasedAnimTickOption::OnlyTickMontagesWhenNotRendered);
		const bool bRemoteClientNPC = World && World->GetNetMode() == NM_Client
			&& !RemotePlayer && Cast<AProject_JNPCCharacter>(GetOwner())
			&& GetOwner()->GetLocalRole() == ROLE_SimulatedProxy && bAllowProjectBudget
			&& !IsSimulatingPhysics() && !LeaderPoseComponent.IsValid()
			&& Anim->RootMotionMode != ERootMotionMode::RootMotionFromEverything;
		const EProject_JAnimationUpdateRequirement Requirement =
			((World && World->GetNetMode() == NM_DedicatedServer) || bVisibleSourceTiming || bMontageOffscreen)
				? EProject_JAnimationUpdateRequirement::MontageTiming
				: (bPoseSource || bRemoteClientNPC) ? EProject_JAnimationUpdateRequirement::RemoteVisualPose
				: EProject_JAnimationUpdateRequirement::GameplayPose;
		if (!bMontageUpdateRequirement || UpdateRequirements.FindRef(this) != Requirement)
		{
			bMontageUpdateRequirement = true;
			RequestAnimationUpdate(this, Requirement);
		}
	}
	else if (bMontageUpdateRequirement)
	{
		bMontageOffscreen = false;
		SetLateMontageTick(false);
		bCombatOverlap = false;
		bMontageUpdateRequirement = false;
		ReleaseAnimationUpdate(this);
	}
}

bool UProject_JBudgetedSkeletalMeshComponent::CanUseBudget() const
{
	const auto* World = GetWorld();
	const auto* Pawn = Cast<APawn>(GetOwner());
	const auto* Anim = GetAnimInstance();
	const bool bLocalPlayer = ProjectJ::Animation::IsLocalPlayerAvatar(Pawn);
	return !bEnding && !bAmbientRepresentationActive && bAllowProjectBudget && !IsCombatCritical() && !bUpdateOverride
		&& bRequestedTick && IsRegistered() && HasBegunPlay()
		// ABA enables external control itself. A pre-existing foreign controller
		// must retain ownership; do not reject our own active ABA registration.
		&& (bManaged || !IsUsingExternalTickRateControl())
		&& World && World->IsGameWorld() && !World->bIsTearingDown && World->GetNetMode() != NM_DedicatedServer
		&& GetOwner() && !GetOwner()->IsActorBeingDestroyed() && !bLocalPlayer && !IsSimulatingPhysics()
		&& !LeaderPoseComponent.IsValid() && Anim && Anim->RootMotionMode != ERootMotionMode::RootMotionFromEverything
		// Stopped/blending-out instances still need animation ticks to dispatch
		// their end callbacks and release montage ownership. ABA can completely
		// skip an offscreen mesh, so rejoin only after those instances are drained.
		&& !Anim->IsAnyMontagePlaying();
}

void UProject_JBudgetedSkeletalMeshComponent::EnterBudget()
{
	if (bManaged || !CanUseBudget()) { return; }
	if (auto* Allocator = IAnimationBudgetAllocator::Get(GetWorld()))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CharacterABA_Register);
		bSavedURO = bEnableUpdateRateOptimizations;
		Allocator->RegisterComponent(this);
		bManaged = true;
	}
}

void UProject_JBudgetedSkeletalMeshComponent::ApplyVisibleCadenceDecision(bool bShouldTick, double Now)
{
	if (!bVisibleCadence)
	{
		LeaveBudget();
		bSavedURO = bEnableUpdateRateOptimizations;
		bEnableUpdateRateOptimizations = false;
		bVisibleCadence = true;
		LastVisibleUpdate = Now;
		LastVisibleUpdateFrame = GFrameCounter;
	}
	PrimaryComponentTick.SetTickFunctionEnable(bShouldTick);
	if (!bShouldTick) CSV_CUSTOM_STAT_GLOBAL(ProjectJVisibleCadenceDeferred, 1, ECsvCustomStatOp::Accumulate);
}
void UProject_JBudgetedSkeletalMeshComponent::ApplyRemoteCompletionPolicy(bool bRemoteProxy)
{
	check(IsInGameThread());
	if (IsRunningParallelEvaluation())
	{
		// Mutating bitfields shared with worker-read flags while parallel anim evaluation is
		// active is a GT/worker race; defer until evaluation finishes.
		bPendingRemoteCompletionPolicy = true;
		bDesiredRemoteCompletionPolicy = bRemoteProxy;
		return;
	}
	bPendingRemoteCompletionPolicy = false;
	const bool bWant = bRemoteProxy && Project_J::Anim::CVarRemoteCompletionOptimizations.GetValueOnGameThread() != 0 &&
		!IsSimulatingPhysics();
	if (bWant == bRemoteCompletionOptimized) { return; }
	if (bWant)
	{
		bSavedUpdateOverlapsOnAnimFinalize = bUpdateOverlapsOnAnimationFinalize;
		bSavedDeferKinematicBoneUpdate = bDeferKinematicBoneUpdate;
		bSavedSkipKinematicWhenInterpolating = bSkipKinematicUpdateWhenInterpolating;
		bSavedSkipBoundsWhenInterpolating = bSkipBoundsUpdateWhenInterpolating;
		bUpdateOverlapsOnAnimationFinalize = false;
		bDeferKinematicBoneUpdate = true;
		bSkipKinematicUpdateWhenInterpolating = true;
		bSkipBoundsUpdateWhenInterpolating = true;
		bRemoteCompletionOptimized = true;
	}
	else
	{
		bUpdateOverlapsOnAnimationFinalize = bSavedUpdateOverlapsOnAnimFinalize;
		bDeferKinematicBoneUpdate = bSavedDeferKinematicBoneUpdate;
		bSkipKinematicUpdateWhenInterpolating = bSavedSkipKinematicWhenInterpolating;
		bSkipBoundsUpdateWhenInterpolating = bSavedSkipBoundsWhenInterpolating;
		bRemoteCompletionOptimized = false;
	}
}
void UProject_JBudgetedSkeletalMeshComponent::ApplyRemotePostProcessPolicy(bool bDisable)
{
	check(IsInGameThread());
	if (IsRunningParallelEvaluation())
	{
		// SetDisablePostProcessBlueprint(false) initializes PostProcessAnimInstance immediately
		// on GT without fencing parallel anim tasks; defer until parallel evaluation completes.
		bPendingRemotePostProcessPolicy = true;
		bDesiredRemotePostProcessPolicy = bDisable;
		return;
	}
	bPendingRemotePostProcessPolicy = false;
	const bool bWant = bDisable && Project_J::Anim::CVarRemoteMidPostProcess.GetValueOnGameThread() == 0 &&
		!bCombatCritical && !HasGameplayPoseDemand() && !IsSimulatingPhysics() &&
		ProjectJ::Animation::CanSkipRemoteBodyPostProcess(*this);
	if (bWant == bRemotePostProcessDisabled) { return; }
	if (bWant)
	{
		bSavedDisablePostProcessBlueprint = GetDisablePostProcessBlueprint();
		if (!bSavedDisablePostProcessBlueprint)
		{
			SetDisablePostProcessBlueprint(true);
		}
		bRemotePostProcessDisabled = true;
	}
	else
	{
		if (!bSavedDisablePostProcessBlueprint)
		{
			SetDisablePostProcessBlueprint(false);
		}
		bRemotePostProcessDisabled = false;
	}
}
void UProject_JBudgetedSkeletalMeshComponent::FlushPendingRemotePolicies()
{
	if (!IsInGameThread() || IsRunningParallelEvaluation()) { return; }
	if (bPendingRemoteCompletionPolicy)
	{
		const bool bDesired = bDesiredRemoteCompletionPolicy;
		bPendingRemoteCompletionPolicy = false;
		ApplyRemoteCompletionPolicy(bDesired);
	}
	if (bPendingRemotePostProcessPolicy)
	{
		const bool bDesired = bDesiredRemotePostProcessPolicy;
		bPendingRemotePostProcessPolicy = false;
		ApplyRemotePostProcessPolicy(bDesired);
	}
}
void UProject_JBudgetedSkeletalMeshComponent::LeaveBudget()
{
	if (bVisibleCadence)
	{
		bVisibleCadence = false;
		bEnableUpdateRateOptimizations = bSavedURO;
		PrimaryComponentTick.SetTickFunctionEnable(bRequestedTick && !bAmbientRepresentationActive);
	}
	if (!bManaged) { return; }
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CharacterABA_Unregister);
	if (auto* World = GetWorld())
	{
		if (auto* Allocator = IAnimationBudgetAllocator::Get(World)) { Allocator->UnregisterComponent(this); }
	}
	bManaged = false;
	bEnableUpdateRateOptimizations = bSavedURO;
	PrimaryComponentTick.SetTickFunctionEnable(bRequestedTick && !bAmbientRepresentationActive);
}

void UProject_JBudgetedSkeletalMeshComponent::SetCombatCritical(bool bCritical)
{
	check(IsInGameThread());
	bCombatCritical = bCritical;
	if (bCritical && (bAmbientRepresentationActive || bInstancedMontageRendering) && GetWorld())
		if (auto* Crowd = GetWorld()->GetSubsystem<UProject_JAmbientCrowdSubsystem>()) Crowd->InterruptInstance(*this);
	if (bCritical)
	{
		bCombatOverlap = false;
		LeaveBudget();
		if (bRemotePostProcessDisabled || bPendingRemotePostProcessPolicy)
		{
			ApplyRemotePostProcessPolicy(false);
		}
	}
	// Rejoin only in the next policy pass, after all end/montage callbacks complete.
}

void UProject_JBudgetedSkeletalMeshComponent::RequestAnimationUpdate(UObject* Requester, EProject_JAnimationUpdateRequirement Requirement)
{
	check(IsInGameThread());
	if (bEnding || !Project_J::Anim::IsUpdateRequesterAlive(Requester)) { return; }
	if ((bAmbientRepresentationActive || bInstancedMontageRendering) && GetWorld())
		if (auto* Crowd = GetWorld()->GetSubsystem<UProject_JAmbientCrowdSubsystem>()) Crowd->InterruptInstance(*this);
	UpdateRequirements.Add(Requester, Requirement);
	RefreshAnimationUpdateRequirements();
}

void UProject_JBudgetedSkeletalMeshComponent::ReleaseAnimationUpdate(UObject* Requester)
{
	check(IsInGameThread());
	UpdateRequirements.Remove(Requester);
	RefreshAnimationUpdateRequirements();
}

void UProject_JBudgetedSkeletalMeshComponent::RefreshAnimationUpdateRequirements()
{
	// The world policy pass also retires weak requesters. Idle meshes do no map
	// traversal or policy writes; no new component tick or expiry timer is needed.
	if (UpdateRequirements.IsEmpty() && !bUpdateOverride) { return; }
	bool bNeedsGameplayPose = false;
	bool bNeedsRemoteVisual = false;
	bool bNeedsMontageTiming = false;
	for (auto It = UpdateRequirements.CreateIterator(); It; ++It)
	{
		if (!Project_J::Anim::IsUpdateRequesterAlive(It.Key().Get())) { It.RemoveCurrent(); }
		else
		{
			bNeedsRemoteVisual |= It.Value() == EProject_JAnimationUpdateRequirement::RemoteVisualPose;
			bNeedsGameplayPose |= It.Value() == EProject_JAnimationUpdateRequirement::GameplayPose;
			bNeedsMontageTiming |= It.Value() == EProject_JAnimationUpdateRequirement::MontageTiming;
		}
	}
	if (!bNeedsRemoteVisual || bNeedsGameplayPose || UpdateRequirements.Num() != 1) bCombatOverlap = false;
	const bool bFullPose = bNeedsGameplayPose || bNeedsRemoteVisual;
	const bool bWasFullPose = bGameplayPoseOverride || bRemoteVisualOverride;
	// Visibility and notify dispatch share one lifetime. Presentation alone
	// still owns URO independently of both.
	const bool bHadPoseOrTiming = HasPoseOrTimingDemand();
	const bool bNeedsPoseOrTiming = bFullPose || bNeedsMontageTiming;
	const bool bNeedsUpdate = !UpdateRequirements.IsEmpty();
	if (bNeedsUpdate && !bUpdateOverride)
	{
		// ABA must return its saved policy before we capture the baseline.
		LeaveBudget();
		bOverrideSavedURO = bEnableUpdateRateOptimizations;
	}
	if (bNeedsPoseOrTiming && !bHadPoseOrTiming)
	{
		OverrideSavedVisibility = VisibilityBasedAnimTickOption;
		bOverrideSavedSuppressNotifies = bSuppressNotifyEventDispatch;
	}
	using enum EVisibilityBasedAnimTickOption;
	if (bFullPose)
	{
		VisibilityBasedAnimTickOption = AlwaysTickPoseAndRefreshBones;
	}
	else
	{
		// A second timing reader may outlive the offscreen montage. Release
		// that visibility constraint even when notify dispatch remains active.
		// Preserve a newer explicit policy if it differs from our override.
		const bool bClock = VisibilityBasedAnimTickOption == OnlyTickMontagesWhenNotRendered;
		const bool bRestoreFull = bWasFullPose && (VisibilityBasedAnimTickOption == AlwaysTickPoseAndRefreshBones ||
			(bAdvancingRemoteMontage && bClock));
		const bool bRestoreClock = bMontageTimingOverride && bClock && (!bNeedsMontageTiming ||
			(!bMontageOffscreen && OverrideSavedVisibility != OnlyTickPoseWhenRendered));
		if (bRestoreFull || bRestoreClock)
		{
			VisibilityBasedAnimTickOption = OverrideSavedVisibility;
		}
		if (bNeedsMontageTiming && (VisibilityBasedAnimTickOption == OnlyTickPoseWhenRendered || bMontageOffscreen))
		{
			VisibilityBasedAnimTickOption = OnlyTickMontagesWhenNotRendered;
		}
	}
	if (bNeedsPoseOrTiming) { bSuppressNotifyEventDispatch = false; }
	else if (bHadPoseOrTiming && !bSuppressNotifyEventDispatch) { bSuppressNotifyEventDispatch = bOverrideSavedSuppressNotifies; }
	if (bNeedsUpdate) { bEnableUpdateRateOptimizations = false; }
	else if (bUpdateOverride && !bEnableUpdateRateOptimizations) { bEnableUpdateRateOptimizations = bOverrideSavedURO; }
	bGameplayPoseOverride = bNeedsGameplayPose;
	bRemoteVisualOverride = bNeedsRemoteVisual;
	bMontageTimingOverride = bNeedsMontageTiming;
	bUpdateOverride = bNeedsUpdate;
	if (bNeedsGameplayPose && (bRemotePostProcessDisabled || bPendingRemotePostProcessPolicy))
	{
		ApplyRemotePostProcessPolicy(false);
	}
}

void UProject_JBudgetedSkeletalMeshComponent::SetComponentTickEnabled(bool bEnabled)
{
	bRequestedTick = bEnabled;
	Super::SetComponentTickEnabled(bEnabled && !bAmbientRepresentationActive);
}

void UProject_JBudgetedSkeletalMeshComponent::SetAmbientRepresentationActive(bool bActive)
{
	check(IsInGameThread());
	if (bAmbientRepresentationActive == bActive) return;
	bAmbientRepresentationActive = bActive;
	if (bActive) LeaveBudget();
	Super::SetComponentTickEnabled(bRequestedTick && !bActive);
	MarkRenderStateDirty();
}

bool UProject_JBudgetedSkeletalMeshComponent::CanInstanceMontageRendering() const
{
	// The mesh's own montage demand guarantees a refreshed pose even with
	// the render proxy absent. Any other consumer gets the original renderer.
	return !bAmbientRepresentationActive && !bEnding && !bManaged && !bCombatCritical
		&& bMontageUpdateRequirement && bGameplayPoseOverride && UpdateRequirements.Num() == 1
		&& bRequestedTick && IsComponentTickEnabled() && !bEnableUpdateRateOptimizations
		&& !bSuppressNotifyEventDispatch && !IsUsingExternalTickRateControl()
		&& VisibilityBasedAnimTickOption == EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
}

void UProject_JBudgetedSkeletalMeshComponent::SetInstancedMontageRendering(bool bActive)
{
	check(IsInGameThread());
	if (bInstancedMontageRendering == bActive) return;
	bInstancedMontageRendering = bActive;
	MarkRenderStateDirty();
}

FPrimitiveSceneProxy* UProject_JBudgetedSkeletalMeshComponent::CreateSceneProxy()
{
	return bAmbientRepresentationActive || bInstancedMontageRendering ? nullptr : Super::CreateSceneProxy();
}

void UProject_JBudgetedSkeletalMeshComponent::DetachService()
{
    RetireSharedPhysicsBounds();
	bEnding = true;
	OnPostTickPose.Clear();
	ObservedDistanceTier.Reset(); ObservedFullClothQuality.Reset();
	LeaveBudget();
	UpdateRequirements.Reset();
	bMontageUpdateRequirement = false;
	bMontageOffscreen = false;
	SetLateMontageTick(false);
	RefreshAnimationUpdateRequirements();
	ApplyRemoteCompletionPolicy(false);
	ApplyRemotePostProcessPolicy(false);
	if (Service.IsValid()) { Service->UnregisterMesh(this); }
	Service.Reset();
	OnAnimInitialized.RemoveDynamic(this, &ThisClass::BindAnimationEvents);
	if (BoundAnimation.IsValid()) { BoundAnimation->OnMontageStarted.RemoveDynamic(this, &ThisClass::OnMontageStarted); }
	BoundAnimation.Reset();
}
void UProject_JBudgetedSkeletalMeshComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	DetachService();
	Super::EndPlay(Reason);
}
void UProject_JBudgetedSkeletalMeshComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	DetachService();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJAirRecoveryTest, "ProjectJ.Animation.Budget.AirRecovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJAirRecoveryTest::RunTest(const FString&)
{
	using namespace Project_J::Anim;
	for (uint64 Frame : {0ull, 1ull})
	{
		const auto Count = [Frame](float Delta)
		{
			int32 Skipped = 0;
			for (uint32 Key = 0; Key < 128; ++Key)
				Skipped += CanStaggerAir(Delta, Frame, Key);
			return Skipped;
		};
		TestEqual(TEXT("Paused"), Count(0.f), 0);
		TestEqual(TEXT("Normal cadence"), Count(.050f), 64);
		TestEqual(TEXT("Crossing 50 ms does not wake the crowd"), Count(.05024f), 63);
		TestEqual(TEXT("Only part of the crowd can reuse at midpoint"), Count(7.f / 120.f), 32);
		TestEqual(TEXT("No reuse at 15 Hz"), Count(1.f / 15.f), 0);
		for (uint32 Key = 0; Key < 128; ++Key)
			if (CanStaggerAir(.05024f, Frame, Key) && CanStaggerAir(.06166f, Frame + 1, Key))
				AddError(TEXT("Consecutive air holds after slow frames"));
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJRemoteAnnotationTest, "ProjectJ.Animation.Budget.RemoteAnnotations",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJRemoteAnnotationTest::RunTest(const FString&)
{
	using namespace Project_J::Anim;
	TestTrue(TEXT("Second short tick"), CanStagger(2, true, .025f, .025f, 2, true));
	TestFalse(TEXT("No third hold"), CanStagger(3, true, .01f, .01f, 1, true));
	TestFalse(TEXT("No missing predecessor"), CanStagger(2, false, .02f, .02f, 2, true));
	TestFalse(TEXT("No accumulated slow frame"), CanStagger(2, true, .03f, .03f, 2, true));
	TestFalse(TEXT("Cadence always refreshes the third phase"), CanStagger(1, false, 0.f, .01f, 3, true));
	TestFalse(TEXT("Legacy cadence never holds twice"), CanStagger(2, true, .01f, .01f, 1, false));
	FAnimTrack Track;
	Track.AnimSegments.AddDefaulted();
	TestTrue(TEXT("Unknown segment needs graph"), HasRuntimeSegmentEvents(Track));
	TArray<FAnimNotifyEvent> Events;
	FAnimNotifyEvent& Event = Events.AddDefaulted_GetRef();
	Event.NotifyName = TEXT("PoseSearchBranchIn");
	TestTrue(TEXT("A matching event name is insufficient"), HasRuntimeEvents(Events));
	Event.NotifyStateClass = NewObject<UAnimNotifyState_PoseSearchBranchIn>();
	TestFalse(TEXT("Native database entry"), HasRuntimeEvents(Events));
	Event.NotifyStateClass = NewObject<UAnimNotifyState_PoseSearchBlockTransition>();
	TestFalse(TEXT("Native transition index"), HasRuntimeEvents(Events));
	Event.NotifyStateClass = NewObject<UAnimNotifyState_PoseSearchModifyCost>();
	TestTrue(TEXT("Do not authorize all pose search classes"), HasRuntimeEvents(Events));
	Event.NotifyStateClass = NewObject<UAnimNotifyState_PoseSearchBlockTransition>();
	Events.AddDefaulted();
	TestTrue(TEXT("Any additional named event requires graph"), HasRuntimeEvents(Events));
	return true;
}
#endif
