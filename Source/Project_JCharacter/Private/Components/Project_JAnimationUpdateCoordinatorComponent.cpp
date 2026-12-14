#include "Components/Project_JAnimationUpdateCoordinatorComponent.h"
#include "Movement/Project_JMoverPawn.h"

#include "Components/SkeletalMeshComponent.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JCharacterAnimInstance.h"
#include "Animation/Project_JPresentationMeshResolver.h"
#include "Animation/Project_JAnimationQualityPolicy.h"
#include "Components/Project_JModularMeshComponent.h"
#include "Project_JBaseCharacter.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "GameFramework/Character.h"
#include "Engine/World.h"
#include "TimerManager.h"

UProject_JAnimationUpdateCoordinatorComponent::UProject_JAnimationUpdateCoordinatorComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
	SetIsReplicatedByDefault(false);
}

void UProject_JAnimationUpdateCoordinatorComponent::InvalidateOwnerMeshCoordinatorCaches() const
{
	if (AActor* Owner = GetOwner())
	{
		Owner->ForEachComponent<UProject_JBudgetedSkeletalMeshComponent>(false,
			[](UProject_JBudgetedSkeletalMeshComponent* Mesh) { Mesh->InvalidateAnimationUpdateCoordinatorCache(); });
	}
}

void UProject_JAnimationUpdateCoordinatorComponent::OnRegister()
{
	Super::OnRegister();
	InvalidateOwnerMeshCoordinatorCaches();
}

void UProject_JAnimationUpdateCoordinatorComponent::OnUnregister()
{
	Super::OnUnregister();
	RestoreVisualBudget();
	RestoreRemoteAnimationUpdateRateOptimization();
	VisualSource.Reset();
	InvalidateOwnerMeshCoordinatorCaches();
}

void UProject_JAnimationUpdateCoordinatorComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RestoreVisualBudget();
	RestoreRemoteAnimationUpdateRateOptimization();
	Super::EndPlay(EndPlayReason);
}

void UProject_JAnimationUpdateCoordinatorComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	RestoreVisualBudget();
	RestoreRemoteAnimationUpdateRateOptimization();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void UProject_JAnimationUpdateCoordinatorComponent::Deactivate()
{
	RestoreVisualBudget();
	Super::Deactivate();
}

void UProject_JAnimationUpdateCoordinatorComponent::SetComponentTickEnabled(bool bEnabled)
{
	if (!bEnabled) RestoreVisualBudget();
	Super::SetComponentTickEnabled(bEnabled);
}

void UProject_JAnimationUpdateCoordinatorComponent::RequestUrgentRemoteAnimationUpdate(
	float DurationSeconds, EUrgentPose Pose)
{
	if (!IsRegistered() || !FMath::IsFinite(DurationSeconds) || DurationSeconds <= 0.0f)
	{
		return;
	}
	AProject_JMoverPawn* CharacterOwner = Cast<AProject_JMoverPawn>(GetOwner());
	if (!CharacterOwner || CharacterOwner->GetLocalRole() != ROLE_SimulatedProxy)
	{
		return;
	}

	USkeletalMeshComponent* MeshComponent = CharacterOwner->GetMesh();
	UWorld* World = GetWorld();
	if (!MeshComponent || !World)
	{
		return;
	}

	// Release the exact mesh we changed if an avatar replaces its mesh mid-window.
	if (bUrgentAnimationUpdateActive && OverriddenMesh.Get() != MeshComponent)
	{
		RestoreRemoteAnimationUpdateRateOptimization();
	}
	const float RemainingDuration = World->GetTimerManager().GetTimerRemaining(RestoreAnimationUpdateRateTimer);
	if (!bUrgentAnimationUpdateActive)
	{
		OverriddenMesh = MeshComponent;
		bRestoreAnimationUpdateRateOptimization = MeshComponent->bEnableUpdateRateOptimizations;
	}

	// Player meshes intentionally use URO for MMO scalability. Sparse replicated
	// one-shot boundaries briefly take presentation priority, then restore the
	// exact mesh policy that was active before the first overlapping request.
	// A new edge requires a fresh pose even inside an existing window.
	// Any concurrent non-air event keeps the original full-rate contract.
	if (!bUrgentAnimationUpdateActive || PendingPose != EUrgentPose::FullWindow) PendingPose = Pose;
	bUrgentAnimationUpdateActive = true;
	if (auto* Budgeted = Cast<UProject_JBudgetedSkeletalMeshComponent>(MeshComponent))
	{
		Budgeted->AirEvaluationFrame = MAX_uint64;
		Budgeted->RequestAnimationUpdate(this, EProject_JAnimationUpdateRequirement::Presentation);
		Budgeted->RefreshMontageUpdateRequirement();
	}
	else { MeshComponent->bEnableUpdateRateOptimizations = false; }

	// Requests compose by their latest expiry. A short landing/jump event must
	// never shorten the presentation window already granted to another event.
	const float UrgentUpdateDuration = FMath::Max(DurationSeconds, RemainingDuration);

	World->GetTimerManager().SetTimer(
		RestoreAnimationUpdateRateTimer,
		this,
		&UProject_JAnimationUpdateCoordinatorComponent::RestoreRemoteAnimationUpdateRateOptimization,
		UrgentUpdateDuration,
		false);
}

bool UProject_JAnimationUpdateCoordinatorComponent::CompleteAirPose(const USkeletalMeshComponent& Mesh, bool bAirborne)
{
	if (!IsExclusiveAirUpdate() || OverriddenMesh.Get() != &Mesh ||
		(PendingPose == EUrgentPose::Takeoff) != bAirborne) return false;

	RestoreRemoteAnimationUpdateRateOptimization();
	return true;
}

void UProject_JAnimationUpdateCoordinatorComponent::RestoreRemoteAnimationUpdateRateOptimization()
{
	if (!bUrgentAnimationUpdateActive)
	{
		return;
	}

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(RestoreAnimationUpdateRateTimer);
	}

	USkeletalMeshComponent* MeshComponent = OverriddenMesh.Get();
	if (auto* Budgeted = Cast<UProject_JBudgetedSkeletalMeshComponent>(MeshComponent))
	{
		if (!bVisualWakeActive || VisualSource.Get() != MeshComponent) Budgeted->ReleaseAnimationUpdate(this);
	}
	else if (MeshComponent)
	{
		MeshComponent->bEnableUpdateRateOptimizations = bRestoreAnimationUpdateRateOptimization;
	}

	bUrgentAnimationUpdateActive = false;
	PendingPose = EUrgentPose::FullWindow;
	OverriddenMesh.Reset();
}

namespace
{
TAutoConsoleVariable<int32> VisualBudgetEnabled(TEXT("ProjectJ.VisualAnimationBudget.Enabled"), 1,
	TEXT("Coordinate character retarget/cosmetic mesh evaluation. 0 restores authored mesh controls."));
}

bool UProject_JAnimationUpdateCoordinatorComponent::IsVisualBudgetEnabled() const
{ return bAllowVisualBudget && VisualBudgetEnabled.GetValueOnGameThread() != 0; }

void UProject_JAnimationUpdateCoordinatorComponent::BeginPlay()
{
	Super::BeginPlay();
	if (GetNetMode() == NM_DedicatedServer) { SetComponentTickEnabled(false); return; }
	if (const auto* Character = Cast<AProject_JMoverPawn>(GetOwner()))
	{
		VisualSource = Character->GetMesh();
		AddTickPrerequisiteActor(GetOwner());
	}
}

void UProject_JAnimationUpdateCoordinatorComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(DeltaTime, TickType, Tick);
	RefreshVisualBudget(DeltaTime);
}

bool UProject_JAnimationUpdateCoordinatorComponent::CanManageVisualMesh(const USkeletalMeshComponent* Mesh) const
{
	if (!IsValid(Mesh) || Mesh->GetOwner() != GetOwner() || Mesh == VisualSource.Get() || !Mesh->IsRegistered() ||
		!Mesh->GetSkeletalMeshAsset() || Mesh->LeaderPoseComponent.IsValid() ||
		Mesh->IsSimulatingPhysics() || Mesh->ComponentTags.Contains(TEXT("NoVisualBudget"))) return false;
	// Chaos Cloth has its own tick/visibility contract. Animation's external
	// cadence does not throttle it, and forcing AlwaysTick can wake hidden cloth.
	if (Project_J::Animation::UsesIndependentClothSimulation(*Mesh)) return false;
	const auto* Anim = Mesh->GetAnimInstance();
	const auto* PostProcess = Mesh->GetPostProcessInstance();
	return (Anim || PostProcess) && (!Anim || Anim->RootMotionMode != ERootMotionMode::RootMotionFromEverything) &&
		(!PostProcess || PostProcess->RootMotionMode != ERootMotionMode::RootMotionFromEverything);
}

void UProject_JAnimationUpdateCoordinatorComponent::DiscoverVisualMeshes()
{
	auto* Source = VisualSource.Get();
	if (!Source) { return; }
	const FTickPrerequisite SourcePose(Source, Source->PrimaryComponentTick);
	const FTickPrerequisite CoordinatorOrder(this, PrimaryComponentTick);
	TInlineComponentArray<USkeletalMeshComponent*> Meshes(GetOwner());
	for (auto* Mesh : Meshes)
	{
		if (auto* Part = Cast<UProject_JModularMeshComponent>(Mesh))
			Part->RetryDeferredRemotePresentation();
		DiscoverClothMesh(Mesh);
		if(IsValid(Mesh) && Mesh->IsRegistered() && Mesh->GetOwner()==GetOwner() && Mesh->GetNumLODs()>1 &&
			Mesh->LeaderPoseComponent.IsValid() && Mesh->LeaderPoseComponent->GetOwner()==GetOwner() &&
			!Mesh->IsSimulatingPhysics() && !Project_J::Animation::UsesIndependentClothSimulation(*Mesh) &&
			!Mesh->ComponentTags.Contains(TEXT("NoVisualBudget")) &&
			!RenderParts.ContainsByPredicate([Mesh](const FVisualMesh& Entry){return Entry.Mesh.Get()==Mesh;}))
		{
			FVisualMesh Entry;Entry.Mesh=Mesh;RenderParts.Add(Entry);
		}
		if (!CanManageVisualMesh(Mesh)) continue;
		if (Visuals.ContainsByPredicate([Mesh](const FVisualMesh& Entry) { return Entry.Mesh.Get() == Mesh; })) continue;
		if (Mesh->IsUsingExternalTickRateControl()) continue; // A different allocator owns it.
		if (auto* Native = Cast<UProject_JCharacterAnimInstance>(Source->GetAnimInstance());
			Native && Native->FallbackFollowerTickMesh.Get() == Mesh)
		{
			// Capture authored controls, not the source fallback's hidden-policy override.
			Native->ReleaseFollowerTickOverride();
		}
		FVisualMesh Entry; Entry.Mesh = Mesh; Entry.bSavedURO = Mesh->bEnableUpdateRateOptimizations;
		Entry.bSavedTick = Mesh->IsComponentTickEnabled(); Entry.SavedVisibility = Mesh->VisibilityBasedAnimTickOption;
		const auto& Prerequisites = Mesh->PrimaryComponentTick.GetPrerequisites();
		Entry.bAddedSourcePrerequisite = !Prerequisites.Contains(SourcePose);
		Entry.bAddedCoordinatorPrerequisite = !Prerequisites.Contains(CoordinatorOrder);
		if (Entry.bAddedSourcePrerequisite) Mesh->AddTickPrerequisiteComponent(Source);
		if (Entry.bAddedCoordinatorPrerequisite) Mesh->AddTickPrerequisiteComponent(this);
		Visuals.Add(Entry);
		Mesh->bEnableUpdateRateOptimizations = false;
		Mesh->EnableExternalTickRateControl(true);
		// Group visibility, not an independently hidden source/garment timestamp, owns evaluation.
		Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	}
}

void UProject_JAnimationUpdateCoordinatorComponent::FVisualMesh::RefreshRenderLOD(bool bIndependent)
{
	if (auto* Component=Mesh.Get())
	{
		if (bIndependent && Component->bSyncAttachParentLOD)
		{ Component->bSyncAttachParentLOD=false; bDisabledParentLODSync=true; }
		else if (!bIndependent && bDisabledParentLODSync)
		{ if (!Component->bSyncAttachParentLOD) Component->bSyncAttachParentLOD=true; bDisabledParentLODSync=false; }
		if (bIndependent && Component->LeaderPoseComponent.IsValid() && !Component->bIgnoreLeaderPoseComponentLOD)
		{ Component->bIgnoreLeaderPoseComponentLOD=true; bEnabledIndependentLeaderLOD=true; }
		else if (!bIndependent && bEnabledIndependentLeaderLOD)
		{ Component->bIgnoreLeaderPoseComponentLOD=false; bEnabledIndependentLeaderLOD=false; }
		// Local keeps its authored parent/LOD contract. Never write forced render
		// or streaming LODs: LODSync and asset/platform overrides own those values.
	}
}

void UProject_JAnimationUpdateCoordinatorComponent::FVisualMesh::Restore(UActorComponent* Coordinator, USkeletalMeshComponent* Source)
{
	RefreshRenderLOD(false);
	if (auto* Component = Mesh.Get())
	{
		Component->EnableExternalTickRateControl(false); Component->EnableExternalInterpolation(false);
		Component->EnableExternalEvaluationRateLimiting(false); Component->EnableExternalUpdate(true);
		Component->bEnableUpdateRateOptimizations = bSavedURO;
		if (Component->VisibilityBasedAnimTickOption == EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones)
			Component->VisibilityBasedAnimTickOption = SavedVisibility;
		if (bDisabledTick) Component->SetComponentTickEnabled(bSavedTick);
		if (bAddedCoordinatorPrerequisite) Component->RemoveTickPrerequisiteComponent(Coordinator);
		if (bAddedSourcePrerequisite && Source) Component->RemoveTickPrerequisiteComponent(Source);
	}
}

void UProject_JAnimationUpdateCoordinatorComponent::RestoreVisualBudget()
{
	RestoreClothBudget();
	for(auto& Entry:RenderParts) Entry.RefreshRenderLOD(false);
	RenderParts.Reset();
	for (auto& Entry : Visuals) Entry.Restore(this, VisualSource.Get());
	Visuals.Reset(); VisualSchedule = {}; AccumulatedVisualDelta = VisualInterval = 0;
	bVisualHidden = bSawAuthoredPresentation = false; AuthoredReturnUntil = 0; DiscoveryElapsed = -1.f;
	DowngradeSince = -1; bEvaluateVisuals = true;
	if (bVisualWakeActive)
	{
		bVisualWakeActive = false;
		if (auto* Mesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(VisualSource.Get()))
			if (!bUrgentAnimationUpdateActive || OverriddenMesh != VisualSource) Mesh->ReleaseAnimationUpdate(this);
	}
}

void UProject_JAnimationUpdateCoordinatorComponent::RefreshSourceRequirement()
{
	if (auto* Source = Cast<UProject_JBudgetedSkeletalMeshComponent>(VisualSource.Get()))
	{
		if ((bUrgentAnimationUpdateActive && OverriddenMesh == VisualSource) || bVisualWakeActive) Source->RequestAnimationUpdate(this, EProject_JAnimationUpdateRequirement::Presentation);
		else Source->ReleaseAnimationUpdate(this);
	}
}

void UProject_JAnimationUpdateCoordinatorComponent::RefreshVisualBudget(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_VisualAnimationBudget);
	if (!IsRegistered()) { return; }
	auto* Character = Cast<AProject_JBaseCharacter>(GetOwner());
	auto* Source = Character ? Cast<UProject_JBudgetedSkeletalMeshComponent>(Character->GetMesh()) : nullptr;
	auto* Native = Source ? Cast<UProject_JCharacterAnimInstance>(Source->GetAnimInstance()) : nullptr;
	if (!Source || !Native || !GetWorld() || GetWorld()->GetNetMode() == NM_DedicatedServer ||
		!IsVisualBudgetEnabled() || Source->IsSimulatingPhysics())
	{ RestoreVisualBudget(); return; }
	if (VisualSource.Get() != Source)
	{
		RestoreVisualBudget(); VisualSource = Source;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	if (bVisualWakeActive && Now >= VisualWakeUntil) { bVisualWakeActive = false; RefreshSourceRequirement(); }
	if (ProjectJ::Animation::AdvanceMeshDiscovery(DiscoveryElapsed, DeltaTime, Character->GetUniqueID()))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_VisualMeshDiscovery);
		DiscoverVisualMeshes();
	}
	const bool bLocal = ProjectJ::Animation::IsLocalPlayerAvatar(Character);
	RefreshClothBudget(Source, bLocal, DeltaTime);
	const bool bAuthored = Native->NeedsFullRateVisualUpdate();
	if (bSawAuthoredPresentation && !bAuthored) AuthoredReturnUntil = Now + .2;
	bSawAuthoredPresentation = bAuthored;
	bool bProtected = bLocal || Source->IsCombatCritical() || Source->HasAnimationUpdateRequirement() ||
		Native->RootMotionMode == ERootMotionMode::RootMotionFromEverything || Native->IsAnyMontagePlaying() ||
		bAuthored || Now < AuthoredReturnUntil;
	if (!bProtected) for (const auto& Entry : Visuals) if (const auto* Mesh = Entry.Mesh.Get())
	{
		if (Mesh->IsSimulatingPhysics() || (Mesh->GetAnimInstance() && Mesh->GetAnimInstance()->IsAnyMontagePlaying()) ||
			(Mesh->GetPostProcessInstance() && Mesh->GetPostProcessInstance()->IsAnyMontagePlaying()))
		{ bProtected = true; break; }
	}
	const bool bHidden = !bProtected && !Project_J::Animation::WasCharacterVisualRecentlyRendered(*Character, .25f);
	const bool bWake = bVisualHidden && !bHidden;
	if (bWake)
	{
		bVisualWakeActive = true; VisualWakeUntil = Now + .15;
		RefreshSourceRequirement(); bProtected = true;
		for (const auto& Entry : Visuals) if (auto* Mesh = Entry.Mesh.Get())
		{
			if (auto* Anim = Mesh->GetAnimInstance()) Anim->ResetDynamics(ETeleportType::TeleportPhysics);
			if (auto* Anim = Mesh->GetPostProcessInstance()) Anim->ResetDynamics(ETeleportType::TeleportPhysics);
		}
	}
	// Protected/hidden cases never use distance or external tick rate.
	const float DesiredInterval = (bProtected || bHidden) ? 0.f : ProjectJ::Animation::ResolveVisualInterval(false, false,
		Source->GetAnimationDistanceTier(), Source->IsManagedByBudget() && Source->GetExternalTickRate() > 1);
	// Upgrade immediately; downgrade only after a short quiet period. The schedule
	// phases periodic evaluation per owner so a 200-character arrival does not lockstep.
	if (DesiredInterval > VisualInterval)
	{
		if (DowngradeSince < 0) DowngradeSince = Now;
		if (Now - DowngradeSince >= .2) { VisualInterval = DesiredInterval; DowngradeSince = -1; }
	}
	else { VisualInterval = DesiredInterval; DowngradeSince = -1; }
	AccumulatedVisualDelta += FMath::Max(0.f, DeltaTime);
	bEvaluateVisuals = !bHidden && VisualSchedule.Advance(DeltaTime, VisualInterval, Character->GetUniqueID(), bWake || bProtected);
	const float EffectiveRate = DeltaTime > UE_SMALL_NUMBER ? FMath::Clamp(VisualInterval / DeltaTime, 1.f, 255.f) : 1.f;
	// Evaluation installs a new target pose. Start its blend at 1/rate, then
	// blend the current pose toward that target until the next evaluation.
	const float InterpolationElapsed = bEvaluateVisuals ? 0 : AccumulatedVisualDelta;
	const float Alpha = VisualInterval > 0 ? FMath::Clamp(DeltaTime / FMath::Max(VisualInterval - InterpolationElapsed, DeltaTime), 0.f, 1.f) : 1;
	// The render body owns screen-size LOD. An invisible canonical pose source
	// has no renderer demand and otherwise pins a retarget body to LOD0 forever.
	const bool bHasRenderLODs=Visuals.ContainsByPredicate([](const FVisualMesh& Entry)
	{ const auto* Mesh=Entry.Mesh.Get(); return Mesh && Mesh->GetNumLODs()>1; });
	const auto* RenderBody=bHasRenderLODs ? Native->GetRuntimeRetargetFollowerMesh() : nullptr;
	const bool bHiddenSource=Source->bHiddenInGame || !Source->GetVisibleFlag();
	for(int32 Index=RenderParts.Num()-1;Index>=0;--Index)
	{
		auto& Entry=RenderParts[Index];auto* Mesh=Entry.Mesh.Get();
		if(!Mesh || !Mesh->IsRegistered() || Mesh->GetNumLODs()<2 || Mesh->GetOwner()!=GetOwner() || !Mesh->LeaderPoseComponent.IsValid() ||
			Mesh->LeaderPoseComponent->GetOwner()!=GetOwner() || Mesh->IsSimulatingPhysics() ||
			Project_J::Animation::UsesIndependentClothSimulation(*Mesh) || Mesh->ComponentTags.Contains(TEXT("NoVisualBudget")))
		{Entry.RefreshRenderLOD(false);RenderParts.RemoveAtSwap(Index);continue;}
		Entry.RefreshRenderLOD(bHiddenSource && !bLocal);
	}
	for (int32 Index = Visuals.Num() - 1; Index >= 0; --Index)
	{
		auto& Entry = Visuals[Index]; auto* Mesh = Entry.Mesh.Get();
		if (!Mesh) { Visuals.RemoveAtSwap(Index); continue; }
		if (!CanManageVisualMesh(Mesh))
		{ Entry.Restore(this, VisualSource.Get()); Visuals.RemoveAtSwap(Index); continue; }
		const bool bRenderBody=Mesh==RenderBody && Mesh->GetNumLODs()>1;
		Entry.RefreshRenderLOD(bRenderBody && bHiddenSource && !bLocal);
		// A hidden modular pose producer is still required by its visible
		// LeaderPose consumers. Group visibility owns their shared evaluation;
		// suppress the producer only when none of those consumers can render.
		const bool bMeshHidden = Mesh->bHiddenInGame || !Mesh->GetVisibleFlag();
		const bool bDisable = bHidden || (bMeshHidden && !Mesh->GetFollowerPoseComponents().ContainsByPredicate(
			[Mesh](const TWeakObjectPtr<USkinnedMeshComponent>& Entry)
			{
				const auto* Consumer = Entry.Get();
				return IsValid(Consumer) && Consumer->IsRegistered() && Consumer->GetOwner() == Mesh->GetOwner() &&
					Consumer->LeaderPoseComponent.Get() == Mesh && Consumer->GetSkinnedAsset() &&
					!Consumer->bHiddenInGame && Consumer->GetVisibleFlag();
			}));
		if (bDisable && !Entry.bDisabledTick) { Entry.bSavedTick = Mesh->IsComponentTickEnabled(); Mesh->SetComponentTickEnabled(false); Entry.bDisabledTick = true; }
		else if (!bDisable && Entry.bDisabledTick) { Mesh->SetComponentTickEnabled(Entry.bSavedTick); Entry.bDisabledTick = false; }
		Mesh->EnableExternalUpdate(bEvaluateVisuals);
		Mesh->EnableExternalInterpolation(VisualInterval > 0);
		Mesh->EnableExternalEvaluationRateLimiting(VisualInterval > 0);
		Mesh->SetExternalTickRate(FMath::CeilToInt(EffectiveRate));
		Mesh->SetExternalDeltaTime(AccumulatedVisualDelta); Mesh->SetExternalInterpolationAlpha(Alpha);
	}
	if (bEvaluateVisuals || bHidden) AccumulatedVisualDelta = 0;
	bVisualHidden = bHidden;
}
