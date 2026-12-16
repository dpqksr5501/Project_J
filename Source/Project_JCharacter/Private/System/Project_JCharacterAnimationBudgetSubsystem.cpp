#include "System/Project_JCharacterAnimationBudgetSubsystem.h"
#include "System/Project_JCrowdWork.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JCharacterAnimInstance.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "Animation/Project_JAnimationQualityPolicy.h"
#include "Components/Project_JAnimationUpdateCoordinatorComponent.h"
#include "Components/Project_JModularMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/Pawn.h"
#include "AI/Project_JThreatComponent.h"
#include "Components/Project_JTargetScoringComponent.h"
#include "Project_JBaseCharacter.h"
#include "Project_JNPCCharacter.h"
#include "Project_JSocialStateInterface.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "SceneView.h"
#include "HAL/IConsoleManager.h"
#include "Async/TaskGraphInterfaces.h"
#include "Misc/App.h"
#include "IAnimationBudgetAllocator.h"
#include "Misc/MemStack.h"
#include "UObject/UObjectIterator.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJCharacterABA, Log, All);

namespace
{
TAutoConsoleVariable<int32> CVarDenseEvaluationPriority(TEXT("ProjectJ.AnimationBudget.DenseEvaluationPriority"), 1,
	TEXT("Windows game clients: use normal evaluation priority in dense views. 0 keeps the engine default."));

// TaskGraph priority is process-wide. Only claim an unconfigured engine value
// in a dedicated game process, never a PIE world. Unset just our tagged entry.
void UpdateDenseEvaluationPriority(bool bWanted, bool& bOwned)
{
	if (bWanted == bOwned) return;
	check(IsInGameThread());
	static const FName Tag(TEXT("ProjectJ.DenseEvaluation"));
	static IConsoleVariable* const Priority = IConsoleManager::Get().FindConsoleVariable(
		TEXT("TaskGraph.TaskPriorities.ParallelAnimationEvaluationTask"));
	if (!Priority) return;
	if (bWanted)
	{
		if ((Priority->GetFlags() & ECVF_SetByMask) != ECVF_SetByConstructor) return;
		Priority->Set(TEXT("nnh"), ECVF_SetByPluginLowPriority, Tag);
	}
	else
	{
		Priority->Unset(ECVF_SetByPluginLowPriority, Tag);
	}
	bOwned = bWanted;
	UE_LOG(LogProjectJCharacterABA, Log, TEXT("DenseEvaluationPriority active=%d value=%s"), bOwned, *Priority->GetString());
}

TAutoConsoleVariable<int32> CVarCharacterABA(TEXT("ProjectJ.AnimationBudget.Enabled"), 1,
	TEXT("Use ABA for eligible non-local, non-combat Character meshes. Requires a.Budget.Enabled=1. 0 restores normal mesh ticking."));
TAutoConsoleVariable<int32> CVarHeadlessViews(TEXT("ProjectJ.AnimationBudget.HeadlessViews"), 0,
	TEXT("Treat NullRHI game cameras as visual consumers for pose diagnostics. Render-capable games and PIE always use their views."));
TAutoConsoleVariable<int32> CVarNearPosePriority(TEXT("ProjectJ.AnimationBudget.NearPosePriority"), 0,
	TEXT("Prioritize viewed characters, engagements and visible party members within the existing Near animation budget."));
// Effects quality can opt into a shared grant for interpolation, held pose or montage ticking.
TAutoConsoleVariable<int32> CVarCompleteAirPose(TEXT("ProjectJ.AnimationBudget.CompleteAirPose"), 1,
	TEXT("Return distant visual proxies to the allocator after the requested air boundary is evaluated."));
TAutoConsoleVariable<int32> CVarCrowdWork(TEXT("ProjectJ.AnimationBudget.CrowdWork"), 0,
	TEXT("Dense client views: 1 prioritize local cloth launch, 2 bound local solver, 4 reserved, 8 overlap remote visual combat, 16 defer remote fall prediction, 32 distinguish index-only pose search annotations, 64 stream combat provider at world start, 128 budget air boundaries and visible poses, 256 bound dense local cloth substeps, 512 allow a second short remote clock tick."), ECVF_Scalability);
TAutoConsoleVariable<int32> CVarRemoteCompact(TEXT("ProjectJ.AnimationBudget.RemoteCompact"), 0,
	TEXT("0 full graph, 1 verified full body slot, 2 compare every eligible slot with the authored graph."), ECVF_Scalability);
TAutoConsoleVariable<int32> CVarRemoteMotion(TEXT("ProjectJ.AnimationBudget.RemoteMotion"), 0,
	TEXT("Remote work per update: bit 1 ground graph, 2 body contacts, 4 compare with reference."), ECVF_Scalability);
TAutoConsoleVariable<int32> CVarRemotePosePopulation(TEXT("ProjectJ.AnimationBudget.RemotePosePopulation"), 0,
	TEXT("Minimum simultaneous eligible visual-only remote montages for alternating pose updates. 0 disables it."), ECVF_Scalability);
TAutoConsoleVariable<int32> CVarRemoteScreenBudget(TEXT("ProjectJ.AnimationBudget.RemoteScreenBudget"), 0,
	TEXT("Allow projected visual-only pose grants during sustained frame pressure and distance-based visual montage quality."), ECVF_Scalability);
TAutoConsoleVariable<int32> CVarVisibleLeaderMaxAdmissions(TEXT("ProjectJ.AnimationBudget.VisibleLeaderMaxAdmissions"), 40,
 TEXT("Limit ordinary visible player updates per frame. First poses and gameplay have separate admission."), ECVF_Scalability);
TAutoConsoleVariable<int32> CVarFullRemoteCloths(TEXT("ProjectJ.ClothBudget.MaxFullRemoteParts"),4,
	TEXT("Maximum nearby remote cloth components granted authored simulation quality. Local players do not consume this cosmetic quota."),
	ECVF_Scalability);
FAutoConsoleCommandWithWorld StatusCommand(TEXT("ProjectJ.AnimationBudget.Status"), TEXT("Report current world's Character ABA ownership."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		const auto* Service = World ? World->GetSubsystem<UProject_JCharacterAnimationBudgetSubsystem>() : nullptr;
		if (Service)
		{
			UE_LOG(LogProjectJCharacterABA, Display, TEXT("World=%s NetMode=%d Enabled=%d Tracked=%d Managed=%d"),
				*World->GetName(), int32(World->GetNetMode()), Service->IsEnabledForWorld(), Service->GetTrackedCount(), Service->GetManagedCount());
		}
	}));

FName GetPartyId(const APlayerState* State)
{
	return IsValid(State) && State->Implements<UProject_JSocialStateInterface>()
		? IProject_JSocialStateInterface::Execute_GetPartyId(State) : NAME_None;
}
}
TRACE_DECLARE_INT_COUNTER(CharacterABAManaged, TEXT("ProjectJ/CharacterABA/Managed"));
TRACE_DECLARE_INT_COUNTER(CharacterABAProtected, TEXT("ProjectJ/CharacterABA/CombatProtected"));
TRACE_DECLARE_INT_COUNTER(AnimationObserverViews, TEXT("ProjectJ/Animation/LocalObserverViews"));
TRACE_DECLARE_INT_COUNTER(NearPosePriorities, TEXT("ProjectJ/Animation/NearPosePriorities"));
TRACE_DECLARE_INT_COUNTER(ClothExecutionReserved, TEXT("ProjectJ/ClothExecution/ReservedVertices"));
TRACE_DECLARE_INT_COUNTER(ClothExecutionProtected, TEXT("ProjectJ/ClothExecution/ProtectedVertices"));
TRACE_DECLARE_INT_COUNTER(ClothExecutionDebt, TEXT("ProjectJ/ClothExecution/DebtVertices"));
TRACE_DECLARE_INT_COUNTER(ClothExecutionUnknown, TEXT("ProjectJ/ClothExecution/UnknownParts"));

bool UProject_JCharacterAnimationBudgetSubsystem::DoesSupportWorldType(EWorldType::Type Type) const
{ return Type == EWorldType::Game || Type == EWorldType::PIE; }
void UProject_JCharacterAnimationBudgetSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	TickHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &ThisClass::OnPostActorTick);
	CleanupHandle = FWorldDelegates::OnWorldCleanup.AddUObject(this, &ThisClass::OnWorldCleanup);
}
bool UProject_JCharacterAnimationBudgetSubsystem::IsEnabledForWorld() const
{
	// Engine/plugin CVars outlive this world service; avoid a registry lookup per
	// policy pass (and per PIE world) in large character workloads.
	static const auto* EngineEnabled = IConsoleManager::Get().FindConsoleVariable(TEXT("a.Budget.Enabled"));
	return !bEnding && GetWorld() && !GetWorld()->bIsTearingDown && GetWorld()->GetNetMode() != NM_DedicatedServer
		&& EnabledOverride.Get(CVarCharacterABA.GetValueOnGameThread() != 0) && EngineEnabled && EngineEnabled->GetInt() == 1;
}
void UProject_JCharacterAnimationBudgetSubsystem::SetEnabledOverride(TOptional<bool> Enabled)
{ EnabledOverride = Enabled; Refresh(); }
void UProject_JCharacterAnimationBudgetSubsystem::RegisterMesh(UProject_JBudgetedSkeletalMeshComponent* Mesh)
{
	check(IsInGameThread());
	if (bEnding || !IsValid(Mesh) || Mesh->GetWorld() != GetWorld() || Meshes.Contains(Mesh)) { return; }
	Meshes.RemoveAllSwap([](const auto& Entry) { return !Entry.IsValid(); });
	if (Meshes.Num() < MaxMeshes) { Meshes.Add(Mesh); }
}
void UProject_JCharacterAnimationBudgetSubsystem::UnregisterMesh(UProject_JBudgetedSkeletalMeshComponent* Mesh)
{
	if (Mesh && IsValid(Mesh->GetOwner()))
		if (auto* Coordinator=Mesh->GetOwner()->FindComponentByClass<UProject_JAnimationUpdateCoordinatorComponent>())
			Coordinator->ReleaseClothExecution();
	if (Mesh) { Mesh->AirEvaluationGrant=MAX_uint64; Mesh->RemoteMotionGrant=MAX_uint64; Mesh->RemoteCompactGrant=MAX_uint64; Mesh->RemoteEvaluationGrant=MAX_uint64; Mesh->ObservedDistanceTier.Reset(); Mesh->ObservedFullClothQuality.Reset(); Mesh->LeaveBudget(); }

	Meshes.RemoveAllSwap([Mesh](const auto& Entry) { return !Entry.IsValid() || Entry.Get() == Mesh; });
}
int32 UProject_JCharacterAnimationBudgetSubsystem::GetManagedCount() const
{
	int32 Count = 0;
	for (const auto& Entry : Meshes) { Count += Entry.IsValid() && Entry->IsManagedByBudget(); }
	return Count;
}
void UProject_JCharacterAnimationBudgetSubsystem::OnPostActorTick(UWorld* World, ELevelTick TickType, float DeltaSeconds)
{
	if(World!=GetWorld()) return;
	if (TickType == LEVELTICK_All && DeltaSeconds > 0.f)
		SmoothedFrameSeconds = FMath::Lerp(SmoothedFrameSeconds, FMath::Clamp(float(FApp::GetDeltaTime()), 1.f/120.f, 1.f/24.f), .08f);
	ProjectJ::Animation::FCombatPressure Pressure{RemotePressureDebt, bRemotePressure};
	Pressure.Observe(TickType == LEVELTICK_All && CVarRemoteScreenBudget.GetValueOnGameThread() != 0 &&
		CVarRemotePosePopulation.GetValueOnGameThread() > 0 && IsEnabledForWorld() && World->GetNetMode() == NM_Client
		? float(FApp::GetDeltaTime()) : 0.f);
	RemotePressureDebt = Pressure.Debt;
	bRemotePressure = Pressure.bActive;
	const TGuardValue<bool> ObserveGuard(bObserveNativeClothFrame,TickType==LEVELTICK_All &&
		FMath::IsFinite(DeltaSeconds) && DeltaSeconds>0 && UProject_JModularMeshComponent::IsClothExecutionObservationEnabled());
	Refresh();
}
void UProject_JCharacterAnimationBudgetSubsystem::RefreshMontageViews()
{
	if (MontageViewsFrame == GFrameCounter) return;
	MontageViewsFrame = GFrameCounter;
	MontageViews.Reset();
	CameraScales.Reset();
	for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		const auto* Controller = It->Get();
		const auto* Local = Controller ? Controller->GetLocalPlayer() : nullptr;
		if (!Local) continue;
		auto* Viewport = Local->ViewportClient ? Local->ViewportClient->Viewport : nullptr;
		FSceneViewProjectionData Projection;
		if (!Viewport || GEngine->IsStereoscopic3D(Viewport) || !Local->GetProjectionData(Viewport, Projection))
		{
			MontageViews.Reset();
			CameraScales.Reset();
			return;
		}
		FConvexVolume& Frustum = MontageViews.AddDefaulted_GetRef();
		const FMatrix VP = Projection.ComputeViewProjectionMatrix();
		GetViewFrustumBounds(Frustum, VP, true);
		CameraScales.Add({VP, Projection.IsPerspectiveProjection() ? FMath::Abs(Projection.ProjectionMatrix.M[1][1]) : 0.});
	}
}

bool UProject_JCharacterAnimationBudgetSubsystem::HasNoRenderViews() const
{
	return !FApp::CanEverRender() && GetWorld() && GetWorld()->WorldType == EWorldType::Game &&
		CVarHeadlessViews.GetValueOnGameThread() == 0;
}
bool UProject_JCharacterAnimationBudgetSubsystem::IsOutsideEveryLocalView(const FBoxSphereBounds& Bounds)
{
	// A NullRHI game can still have a local player and a valid projection.
	// It can never draw the followers. PIE and render-capable games with a
	// temporarily missing view must retain the conservative camera check.
	if (HasNoRenderViews()) return true;
	RefreshMontageViews();
	// Extra room for animated extents, cloth and projection modifications around
	// the ordinary view. Unknown or non-player rendering has no positive proof.
	return !MontageViews.IsEmpty() && !Bounds.Origin.ContainsNaN() && !Bounds.BoxExtent.ContainsNaN()
		&& !MontageViews.ContainsByPredicate([&](const FConvexVolume& Frustum)
		{
			return Frustum.IntersectBox(Bounds.Origin, Bounds.BoxExtent + FVector(100.));
		});
}

bool UProject_JCharacterAnimationBudgetSubsystem::ShouldWarmNPCProviders() const
{
	return IsEnabledForWorld() && (CVarCrowdWork.GetValueOnGameThread() & ProjectJ::CrowdWork::WarmNPCProviders) != 0;
}

void UProject_JCharacterAnimationBudgetSubsystem::Refresh()
{
	check(IsInGameThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CharacterABA_Policy);
	const bool bEnabled = IsEnabledForWorld();
	auto* Allocator = bEnabled ? IAnimationBudgetAllocator::Get(GetWorld()) : nullptr;
	const bool bTickWhenNotRendered = Project_J::Anim::GetBudgetTickWhenNotRendered();
	const bool bUseNearPriority = Allocator && CVarNearPosePriority.GetValueOnGameThread() != 0;
	// The world startup lease is not a per-frame pose policy.
	const uint16 RequestedWork = bEnabled ? CVarCrowdWork.GetValueOnGameThread() & ProjectJ::CrowdWork::FrameMask : 0;
	const uint16 Work = GetCrowdWork() & RequestedWork;
	int32 VisiblePlayers = 0;
	const bool bObservePriority = PLATFORM_WINDOWS && bEnabled && !GIsEditor && FApp::CanEverRender() &&
		GetWorld()->WorldType == EWorldType::Game && GetWorld()->GetNetMode() == NM_Client &&
		ENamedThreads::bHasHighPriorityThreads && CVarDenseEvaluationPriority.GetValueOnGameThread() != 0 &&
		DenseView(bOwnEvaluationPriority, Meshes.Num());
	struct FPriorityView
	{
		const APawn* Pawn;
		const AActor* Focus;
		FName Party;
		const AActor* Target;
	};
	TArray<FPriorityView, TInlineAllocator<2>> PriorityViews;
	const int32 RemoteThreshold = CVarRemotePosePopulation.GetValueOnGameThread();
	const bool bRemotePolicy = bEnabled && RemoteThreshold > 0 && Meshes.Num() >= RemoteThreshold &&
		GetWorld() && GetWorld()->GetNetMode() == NM_Client;
	// Air boundaries and fall prediction have no dependency on montage pose holding.
	const bool bDenseClient = bEnabled && GetWorld() && GetWorld()->GetNetMode() == NM_Client &&
		(bRemotePolicy || (RequestedWork & (ProjectJ::CrowdWork::DeferFallPrediction | ProjectJ::CrowdWork::BudgetAirAndVisiblePoses)) != 0);
	const bool bFinishAir = Allocator && CVarCompleteAirPose.GetValueOnGameThread() != 0;
	bool bCompactWorld = bRemotePolicy;
#if WITH_DEV_AUTOMATION_TESTS
	static const bool bRenderedVariants = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedRemoteVariants"));
	bCompactWorld |= bRenderedVariants && bEnabled && RemoteThreshold > 0 && Meshes.Num() >= RemoteThreshold &&
		GetWorld() && GetWorld()->GetNetMode() == NM_Standalone;
#endif
	const int32 CompactMode = bCompactWorld ? CVarRemoteCompact.GetValueOnGameThread() : 0;
	const int32 MotionMode = bCompactWorld ? CVarRemoteMotion.GetValueOnGameThread() & 7 : 0;
	// Reuse this world's existing GT pass even when ABA is disabled: MM and
	// visual cadence also consume observation. No Actor reads run on workers.
	TArray<FVector, TInlineAllocator<2>> Views;
	if (!Meshes.IsEmpty() && !bEnding && GetWorld() && !GetWorld()->bIsTearingDown && GetWorld()->GetNetMode() != NM_DedicatedServer)
	{
		for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
		{
			const auto* Controller = It->Get();
			if (!IsValid(Controller) || !Controller->IsLocalPlayerController()) continue;
			FVector Location; FRotator Rotation;
			Controller->GetPlayerViewPoint(Location, Rotation);
			if (!Location.ContainsNaN())
			{
				Views.Add(Location);
				if (bUseNearPriority || bDenseClient || CompactMode > 0 || MotionMode)
				{
					const APawn* ViewerPawn = Controller->GetPawn();
					const auto* Scoring = ViewerPawn ? ViewerPawn->FindComponentByClass<UProject_JTargetScoringComponent>() : nullptr;
					PriorityViews.Add({ViewerPawn, Controller->GetViewTarget(),
						GetPartyId(Controller->GetPlayerState<APlayerState>()), Scoring ? Scoring->GetLastScoredTarget() : nullptr});
				}
			}
		}
	}
	TRACE_COUNTER_SET(AnimationObserverViews, Views.Num());
	const bool bScreenPolicy = bRemotePolicy && CVarRemoteScreenBudget.GetValueOnGameThread() != 0;
	if (bScreenPolicy && bRemotePressure) RefreshMontageViews();
	int32 Managed = 0, Protected = 0, Prioritized = 0, AirUpdates = 0;
	// Refresh owns the entire selection pass. The coordinator only receives
	// value grants, so no candidate or temporary pointer survives this scope.
	FMemMark Scratch(FMemStack::Get());
	TArray<TWeakObjectPtr<UProject_JBudgetedSkeletalMeshComponent>, TMemStackAllocator<>> RemotePoses;
	struct FVisibleCadenceCandidate
	{
		TWeakObjectPtr<UProject_JBudgetedSkeletalMeshComponent> Mesh;
		uint64 Age = 0;
		float PriorityScore = 0.f;
		uint32 Id = 0;
		bool bForceInit = false;
	};
	TArray<FVisibleCadenceCandidate, TMemStackAllocator<>> VisibleCadenceCandidates;
	const double WorldNow = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	const int32 FullClothLimit = FMath::Clamp(CVarFullRemoteCloths.GetValueOnGameThread(), 0, 32);
	struct FClothCandidate { TWeakObjectPtr<UProject_JBudgetedSkeletalMeshComponent> Mesh; double Score; int32 Parts; uint32 Id; };
	TArray<FClothCandidate, TMemStackAllocator<>> ClothCandidates;
	struct FExecutionCandidate
	{
		TWeakObjectPtr<UProject_JAnimationUpdateCoordinatorComponent> Coordinator;
		TWeakObjectPtr<UProject_JBudgetedSkeletalMeshComponent> Source;
		FProjectJClothExecutionDemand Demand;
		double Score=0;
		uint32 Id=0;
		bool bProtected=true, bPriority=false;
	};
	TArray<FExecutionCandidate, TMemStackAllocator<>> ExecutionCandidates;
	const int64 ExecutionCap=UProject_JAnimationUpdateCoordinatorComponent::GetClothExecutionVertexCap();
	const bool bParkOptional=UProject_JAnimationUpdateCoordinatorComponent::IsOptionalClothParkingEnabled();
	const bool bBudgetRemoteVariants=UProject_JAnimationUpdateCoordinatorComponent::IsRemoteVariantClothBudgetEnabled();
	const bool bExecutionEnabled=(bParkOptional || bBudgetRemoteVariants || ExecutionCap>0) && GetWorld() && !bEnding &&
		!GetWorld()->bIsTearingDown && FApp::CanEverRender() && GetWorld()->GetNetMode()!=NM_DedicatedServer;
	const bool bHasPartyView = PriorityViews.ContainsByPredicate([](const FPriorityView& View) { return !View.Party.IsNone(); });
	for (int32 Index = Meshes.Num() - 1; Index >= 0; --Index)
	{
		auto* Mesh = Meshes[Index].Get();
		if (!Mesh) { Meshes.RemoveAtSwap(Index); continue; }
		auto* Coordinator=(bObserveNativeClothFrame || !Views.IsEmpty()) && IsValid(Mesh->GetOwner())
			? Mesh->GetCachedAnimationUpdateCoordinator() : nullptr;
		if(bObserveNativeClothFrame && Coordinator) Coordinator->ObserveClothNativeFrameCompletions();
		const bool bPreviouslyFull=Mesh->ObservedFullClothQuality.Get(false);
		Mesh->ObservedFullClothQuality.Reset();
		Mesh->ObservedDistanceTier.Reset();
		TOptional<bool> RecentlyVisible;
		double NearestSquared = TNumericLimits<double>::Max();
		bool bValidScreenRange = false;
		if (!Views.IsEmpty() && IsValid(Mesh->GetOwner()))
		{
			const FVector Position = Mesh->GetOwner()->GetActorLocation();
			bool bHasFiniteDistance = false;
			for (const FVector& View : Views)
			{
				const double Squared = FVector::DistSquared(Position, View);
				if (FMath::IsFinite(Squared)) { NearestSquared = FMath::Min(NearestSquared, Squared); bHasFiniteDistance = true; }
			}
			const auto* Native = Cast<UProject_JCharacterAnimInstance>(Mesh->GetAnimInstance());
			if ((bObservePriority || (RequestedWork && (bDenseClient || bCompactWorld))) && VisiblePlayers < 112 &&
				Native && Native->IsA<UProject_JPlayerAnimInstance>() &&
				Mesh->IsRegistered() && !Mesh->LeaderPoseComponent.IsValid())
			{
				RecentlyVisible = Native->WasOwnerVisualRecentlyRendered(.25f);
				VisiblePlayers += RecentlyVisible.GetValue();
			}
			const auto Settings = Native ? Native->GetEffectiveAnimationBudgetSettings() : FProject_JAnimationBudgetSettings();
			bool bValidSettings = false;
			Mesh->ObservedDistanceTier = ProjectJ::Animation::ResolveAnimationDistanceTier(
				bHasFiniteDistance ? NearestSquared : -1., Settings, &bValidSettings);
			bValidScreenRange = bScreenPolicy && bRemotePressure && bValidSettings;
			if(Coordinator && Coordinator->IsVisualBudgetEnabled() && Mesh->bAllowProjectBudget && Coordinator->GetManagedClothCount()>0)
			{
				const bool bLocal=ProjectJ::Animation::IsLocalPlayerAvatar(Cast<APawn>(Mesh->GetOwner()));
				if(bLocal || !bHasFiniteDistance || !bValidSettings) Mesh->ObservedFullClothQuality=true;
				else
				{
					Mesh->ObservedFullClothQuality=false;
					if (FullClothLimit > 0 && Mesh->ObservedDistanceTier.GetValue() == 0.f)
						ClothCandidates.Add({Mesh,NearestSquared*(bPreviouslyFull?.81:1.),Coordinator->GetManagedClothCount(),Mesh->GetUniqueID()});
				}
			}
		}
		if(Coordinator && bExecutionEnabled && Coordinator->GetManagedClothCount()>0 && Coordinator->IsClothExecutionSource(Mesh))
		{
			FExecutionCandidate Candidate;
			Candidate.Coordinator=Coordinator; Candidate.Source=Mesh; Candidate.Id=Mesh->GetUniqueID();
			// A missing/invalid observer observation preserves execution. Ordinary
			// SP/AI identity is decided separately, not inferred from an absent PC.
			Candidate.bProtected=!Mesh->ObservedDistanceTier.IsSet();
			Candidate.Score=NearestSquared;
			Candidate.bProtected|=!FMath::IsFinite(Candidate.Score);
			ExecutionCandidates.Add(Candidate);
		}
		Mesh->RefreshAnimationUpdateRequirements();
		Mesh->RefreshMontageUpdateRequirement();
		const auto* OwnerPawn = Cast<APawn>(Mesh->GetOwner());
		// Evaluate only on demand. Compact motion, pose grants and cadence
		// share observer checks, but use different neighbourhood rules.
		struct FViewProtection
		{
			bool bProtected = false;
			double NearestPawnSquared = TNumericLimits<double>::Max();
		};
		TOptional<FViewProtection> Protection;
		auto GetProtection = [&]() -> const FViewProtection&
		{
			if (Protection.IsSet()) return Protection.GetValue();
			auto& Result = Protection.Emplace();
			const FName Party = bHasPartyView ? GetPartyId(OwnerPawn->GetPlayerState()) : NAME_None;
			const FVector Location = OwnerPawn->GetActorLocation();
			for (const auto& View : PriorityViews)
			{
				if (!IsValid(View.Pawn) || View.Focus == OwnerPawn || View.Target == OwnerPawn ||
					(!Party.IsNone() && Party == View.Party))
				{
					Result.bProtected = true;
					break;
				}
				const double Distance = FVector::DistSquared(View.Pawn->GetActorLocation(), Location);
				if (Distance < Result.NearestPawnSquared) Result.NearestPawnSquared = Distance;
			}
			return Result;
		};
		Mesh->RemoteCompactGrant = MAX_uint64;
		Mesh->RemoteMotionGrant = MAX_uint64;
		const bool bCompact = CompactMode > 0 && Mesh->bMontageUpdateRequirement;
		if ((bCompact || MotionMode) && Mesh->ObservedDistanceTier.IsSet() &&
			!PriorityViews.IsEmpty() && PriorityViews.Num() == Views.Num() && NearestSquared > FMath::Square(1000.))
		{
			if (OwnerPawn && !GetProtection().bProtected && GetProtection().NearestPawnSquared > FMath::Square(600.))
			{
				if (bCompact) Mesh->RemoteCompactGrant = GFrameCounter + 1;
				if (MotionMode) Mesh->RemoteMotionGrant = GFrameCounter + 1;
				Mesh->RemoteMotionMode = MotionMode;
				Mesh->RemoteCompactMode = CompactMode;
			}
		}
		Mesh->AirEvaluationGrant = MAX_uint64;
		const bool bAir = (Work & ProjectJ::CrowdWork::BudgetAirAndVisiblePoses) && Mesh->HasAnimationUpdateRequirement() &&
			!Mesh->HasRemoteVisualPoseDemand() && !Mesh->HasGameplayPoseDemand() && !Mesh->IsCombatCritical();
		if (bAir && Coordinator && Coordinator->IsExclusiveAirUpdate()) ++AirUpdates;
		const bool bGranted = Mesh->RemoteEvaluationGrant == GFrameCounter;
		Mesh->RemoteEvaluationGrant = MAX_uint64;
		if (((bDenseClient && bAir) || (bRemotePolicy && Mesh->HasRemoteVisualPoseDemand())) && Mesh->ObservedDistanceTier.IsSet()
			&& !PriorityViews.IsEmpty())
		{
			const auto* Proxy = OwnerPawn;
			if (Proxy && !GetProtection().bProtected && GetProtection().NearestPawnSquared > FMath::Square(1200.))
			{
				bool bEligible = Mesh->ObservedDistanceTier.GetValue() >= 1.f;
				if (!bAir && !bEligible && bValidScreenRange && CameraScales.Num() == Views.Num()
					&& PriorityViews.Num() == Views.Num() && !CameraScales.IsEmpty())
				{
					const double Height = Proxy->GetSimpleCollisionHalfHeight() * 2.;
					bEligible = !CameraScales.ContainsByPredicate([&](const FCameraScale& Camera)
					{
						const double Depth = Camera.ViewProjection.TransformPosition(Proxy->GetActorLocation()).W;
						return !ProjectJ::Animation::SmallInView(Depth, Height, Camera.VerticalScale, bGranted);
					});
				}
				if (bAir)
				{
					if (bEligible && PriorityViews.Num() == Views.Num())
					{
						// A replicated event can precede the Mover edge. Neither a dispatch
						// nor a completed pose for the previous mode satisfies that request.
						const auto* Anim = Cast<UProject_JPlayerAnimInstance>(Mesh->GetAnimInstance());
						if (bFinishAir && Coordinator && Anim && Mesh->AirEvaluationFrame == GFrameCounter &&
							!Mesh->IsRunningParallelEvaluation() && Mesh->UpdateRequirements.Num() == 1 &&
							Anim->GetLastLocomotionEvaluationFrame() == GFrameCounter &&
							Mesh->GetCurrentBoneTransformFrame() == uint32(GFrameCounter) && Mesh->AreBoneTransformsValid() &&
							Mesh->UpdateRequirements.Contains(Coordinator) && !Mesh->IsPlayingRootMotionFromEverything() &&
							!Anim->IsAnyMontagePlaying() && Anim->GetLastLocomotionEvaluationMode() ==
								(Mesh->bEvaluatedAirborne ? EProject_JPlayerMovementMode::InAir : EProject_JPlayerMovementMode::OnGround) &&
							Coordinator->CompleteAirPose(*Mesh, Mesh->bEvaluatedAirborne))
						{
							CSV_CUSTOM_STAT_GLOBAL(ProjectJAirCompleted, 1, ECsvCustomStatOp::Accumulate);
						}
						else Mesh->AirEvaluationGrant = GFrameCounter + 1;
					}
				}
				else if (bEligible) RemotePoses.Add(Mesh);
			}
		}
		const bool bIsRemoteClientProxy = GetWorld() && GetWorld()->GetNetMode() == NM_Client &&
			OwnerPawn && OwnerPawn->GetLocalRole() == ROLE_SimulatedProxy &&
			!ProjectJ::Animation::IsLocalPlayerAvatar(OwnerPawn);
		// Keep remote completion optimizations active across Move, Jump, and Combat
		// (decoupled from CanUseBudget(), which returns false during air/montage windows).
		const bool bRemoteCompletionEligible = bEnabled && bIsRemoteClientProxy && Mesh->bUseVisibleLeaderBudget &&
			Mesh->bAllowProjectBudget && !Mesh->bEnding && !Mesh->bAmbientRepresentationActive &&
			Mesh->IsRegistered() && Mesh->HasBegunPlay() &&
			!Mesh->GetGenerateOverlapEvents() && !Mesh->IsQueryCollisionEnabled() &&
			!Mesh->IsAnySimulatingPhysics() && !Mesh->LeaderPoseComponent.IsValid() &&
			!Mesh->ComponentTags.Contains(TEXT("NoVisualBudget"));
		Mesh->ApplyRemoteCompletionPolicy(bRemoteCompletionEligible);
		const bool bRemoteMidOrFar = Mesh->ObservedDistanceTier.IsSet()
			? Mesh->ObservedDistanceTier.GetValue() >= 1.f
			: Mesh->GetAnimationDistanceTier() >= 1.f;
		Mesh->ApplyRemotePostProcessPolicy(bRemoteCompletionEligible && bRemoteMidOrFar);
		Protected += Mesh->IsCombatCritical();
		if (!bEnabled || !Mesh->CanUseBudget())
		{
			Mesh->LeaveBudget();
			continue;
		}
		if (!Allocator) { Mesh->LeaveBudget(); continue; }
		if (Mesh->bUseVisibleLeaderBudget)
		{
			const auto* Proxy = OwnerPawn;
			const auto* Avatar = Cast<AProject_JBaseCharacter>(Proxy);
			const auto* PlayerAnim = Cast<UProject_JPlayerAnimInstance>(Mesh->GetAnimInstance());
			const bool bCandidate = (Work & ProjectJ::CrowdWork::BudgetAirAndVisiblePoses) && bDenseClient && Avatar && Avatar->GetMesh()==Mesh && Proxy->GetLocalRole()==ROLE_SimulatedProxy &&
				!Proxy->IsLocallyControlled() && !Proxy->GetAttachParentActor() && Proxy->CustomTimeDilation == 1.f &&
				Coordinator && Coordinator->IsVisualBudgetEnabled() && !Coordinator->HasUrgentRemoteAnimationUpdate() &&
				Mesh->IsVisible() && !Mesh->bHiddenInGame && Mesh->WasRecentlyRendered(.25f) && !Mesh->bPauseAnims &&
				!Mesh->bNoSkeletonUpdate && !Mesh->ComponentTags.Contains(TEXT("NoVisualBudget")) &&
				Mesh->ObservedDistanceTier.Get(0.f) >= 1.f && !PriorityViews.IsEmpty() && PriorityViews.Num()==Views.Num() &&
				PlayerAnim && !Mesh->GetFollowerPoseComponents().IsEmpty();
			const bool bEligible = bCandidate && !GetProtection().bProtected;
			const bool bNearPawn = bEligible && GetProtection().NearestPawnSquared <= FMath::Square(1200.);
			if (bEligible)
			{
				const uint64 AnimEvalFrame = PlayerAnim->GetLastLocomotionEvaluationFrame();
				// Use the most recent completed pose or attempted tick. A graph that
				// stopped publishing locomotion cannot monopolize every admission.
				const uint64 Attempt = Mesh->bVisibleCadence ? Mesh->LastVisibleUpdateFrame : MAX_uint64;
				const uint64 Age = FMath::Min(AnimEvalFrame <= GFrameCounter ? GFrameCounter - AnimEvalFrame : MAX_uint64,
					Attempt <= GFrameCounter ? GFrameCounter - Attempt : MAX_uint64);
				FVisibleCadenceCandidate Entry;
				Entry.Mesh = Mesh;
				Entry.Age = Age;
				Entry.PriorityScore = (bNearPawn ? 1.5f : 1.f) / FMath::Max(1.f, Mesh->ObservedDistanceTier.Get(1.f));
				Entry.Id = Mesh->GetUniqueID();
				Entry.bForceInit = !Mesh->AreBoneTransformsValid() || WorldNow < Mesh->LastVisibleUpdate;
				VisibleCadenceCandidates.Add(Entry);
				continue;
			}
			else if (Mesh->bVisibleCadence)
			{
				Mesh->LeaveBudget();
			}
		}
		else if (Mesh->bVisibleCadence) Mesh->LeaveBudget();
		if (!Allocator->GetEnabled()) { Allocator->SetEnabled(true); bOwnAllocatorEnable = true; }
		Mesh->EnterBudget();
		if (Mesh->IsManagedByBudget())
		{
			const float Tier = Mesh->GetAnimationDistanceTier();
			Mesh->bBudgetTickWhenNotRendered = bTickWhenNotRendered;
			float Significance = 1.0f / (1.0f + Tier);
			if (bUseNearPriority && !PriorityViews.IsEmpty() && Mesh->ObservedDistanceTier.IsSet() && Tier == 0.f &&
				NearestSquared < TNumericLimits<double>::Max())
			{
				const auto* Owner = OwnerPawn;
				const auto* NPC = Cast<AProject_JNPCCharacter>(Owner);
				const auto* Threat = NPC ? NPC->GetThreatComponent() : nullptr;
				const FName Party = bHasPartyView && Owner ? GetPartyId(Owner->GetPlayerState()) : NAME_None;
				for (const FPriorityView& View : PriorityViews)
				{
					if (Owner && View.Focus == Owner)
					{
						Significance = 3.f;
						break;
					}
					if (Threat && View.Pawn && Threat->GetThreatValue(View.Pawn) > 0.)
					{
						Significance = FMath::Max(Significance, 2.f);
					}
					if (!Party.IsNone() && Party == View.Party)
					{
						Significance = FMath::Max(Significance, 1.5f);
					}
				}
				Prioritized += Significance > 1.f;
			}
			Allocator->SetComponentSignificance(Mesh, Significance, false, Mesh->bBudgetTickWhenNotRendered, false, false);
			++Managed;
		}
	}
	UpdateDenseEvaluationPriority(bObservePriority && DenseView(bOwnEvaluationPriority, VisiblePlayers), bOwnEvaluationPriority);
	CSV_CUSTOM_STAT_GLOBAL(ProjectJDenseEvaluationPriority, int32(bOwnEvaluationPriority), ECsvCustomStatOp::Set);
	const bool bFreshView = (bDenseClient || bCompactWorld) && !Views.IsEmpty() && DenseView(Work != 0, VisiblePlayers);
	CrowdWork = bFreshView ? RequestedWork : 0;
	CrowdFrame = GFrameCounter + 1;
	if (bRemotePolicy && RemotePoses.Num() >= RemoteThreshold)
	{
		for (const auto& Entry : RemotePoses)
			if (auto* Source = Entry.Get())
			{
				Source->RemoteEvaluationGrant = GFrameCounter + 1;
			}
	}

	if (!VisibleCadenceCandidates.IsEmpty())
	{
		const int32 Rotation = ProjectJ::Animation::VisiblePoseAdmissions(VisibleCadenceCandidates.Num(),
			SmoothedFrameSeconds, FMath::Clamp(CVarVisibleLeaderMaxAdmissions.GetValueOnGameThread(), 1, 64));
		// When many air boundaries arrive together, reserve ordinary slots
		// for the oldest poses. Never let ongoing attacks consume these slots.
		const int32 AdmissionBudget = ProjectJ::Animation::ReserveAirWork(Rotation, AirUpdates);
		VisibleCadenceCandidates.Sort([](const FVisibleCadenceCandidate& A, const FVisibleCadenceCandidate& B)
		{
			if (A.bForceInit != B.bForceInit) return A.bForceInit;
			if (A.Age != B.Age) return A.Age > B.Age;
			if (A.PriorityScore != B.PriorityScore) return A.PriorityScore > B.PriorityScore;
			return A.Id < B.Id;
		});
		int32 AdmittedVisible = 0;
		for (const FVisibleCadenceCandidate& Candidate : VisibleCadenceCandidates)
		{
			if (auto* Mesh = Candidate.Mesh.Get())
			{
				const bool bAdmit = Candidate.bForceInit || AdmittedVisible < AdmissionBudget;
				if (bAdmit && !Candidate.bForceInit) ++AdmittedVisible;
				Mesh->ApplyVisibleCadenceDecision(bAdmit, WorldNow);
			}
		}
	}

	const float ExternalAnimMs = PendingExternalVisibleAnimMs;
	PendingExternalVisibleAnimMs = 0.f;
	if (Managed > 0 && Allocator && Allocator->GetEnabled() && ExternalAnimMs > 0.f)
	{
		// Report actual GT time spent by non-ABA visible pose owners back into UE 5.9 ABA
		// so remaining ABA-managed actors (such as Mid/Far NPCs) stay within the global budget.
		Allocator->AddExternalAnimationTimeSpentThisFrame(ExternalAnimMs);
	}

	TRACE_COUNTER_SET(NearPosePriorities, Prioritized);
	// Reuse the existing observer pass and source registry. A protected montage
	// still retains its gameplay pose; it does not reserve unlimited cosmetic cloth.
	ClothCandidates.Sort([](const FClothCandidate& A,const FClothCandidate& B)
	{ return A.Score==B.Score?A.Id<B.Id:A.Score<B.Score; });
	int32 Remaining = FullClothLimit;
	for (const auto& Candidate : ClothCandidates)
	{
		if (Remaining == 0) break;
		if (auto* Mesh = Candidate.Mesh.Get(); Mesh && Candidate.Parts <= Remaining)
		{
			Mesh->ObservedFullClothQuality = true;
			Remaining -= Candidate.Parts;
		}
	}
	// Existing world registry/camera pass owns both desired work and actual
	// admission. Do not reuse a fading-out slot before its native drain closes.
	int64 ReservedCost=0, ProtectedCost=0; int32 UnknownParts=0;
	const auto SumCost=[](int64 A,int64 B) { return A>MAX_int64-B?MAX_int64:A+B; };
	for(auto& Candidate:ExecutionCandidates)
	{
		auto* Coordinator=Candidate.Coordinator.Get(); auto* Source=Candidate.Source.Get();
		if(!Coordinator || !Source) continue;
		const bool bFullQuality=!bParkOptional && Source->HasFullClothQualityGrant();
		Candidate.bPriority=bBudgetRemoteVariants && bFullQuality;
		Candidate.bProtected|=(!bBudgetRemoteVariants && bFullQuality) ||
			ProjectJ::Animation::IsClothExecutionProtected(Cast<APawn>(Source->GetOwner()));
		Candidate.Demand=Coordinator->PrepareClothExecutionDemand(bExecutionEnabled && Source->bAllowProjectBudget,Candidate.bProtected);
		ProtectedCost=SumCost(ProtectedCost,Candidate.Demand.Protected);
		ReservedCost=SumCost(ReservedCost,SumCost(Candidate.Demand.Reserved,Candidate.Demand.Protected));
		UnknownParts+=Candidate.Demand.Unknown;
		Candidate.Score*=Candidate.Demand.bPreviouslyDesired?.81:1.;
	}
	int64 DesiredRemaining=FMath::Max(int64(0),ExecutionCap-FMath::Min(ExecutionCap,ProtectedCost));
	// Without discretionary capacity, every grant is independently decided
	// by protection/priority. Still publish grants and drain previous leases.
	if (!bParkOptional && DesiredRemaining > 0)
	{
		ExecutionCandidates.Sort([](const FExecutionCandidate& A,const FExecutionCandidate& B)
		{ return A.Score==B.Score?A.Id<B.Id:A.Score<B.Score; });
	}
	int64 ResumeRemaining=FMath::Max(int64(0),ExecutionCap-FMath::Min(ExecutionCap,ReservedCost));
	for(auto& Candidate:ExecutionCandidates)
	{
		auto* Coordinator=Candidate.Coordinator.Get();
		if(!Coordinator) continue;
		const bool bDesired=Candidate.bProtected || Candidate.bPriority ||
			(!bParkOptional && Candidate.Demand.Eligible>0 && Candidate.Demand.Eligible<=DesiredRemaining);
		if(!Candidate.bProtected && bDesired) DesiredRemaining-=FMath::Min(DesiredRemaining,Candidate.Demand.Eligible);
		const bool bMayResume=Candidate.bProtected || Candidate.bPriority || (bDesired && UnknownParts==0 && Candidate.Demand.Resume<=ResumeRemaining);
		if(!Candidate.bProtected && bMayResume)
		{
			ResumeRemaining-=FMath::Min(ResumeRemaining,Candidate.Demand.Resume);
			ReservedCost=SumCost(ReservedCost,Candidate.Demand.Resume);
		}
		Coordinator->SetClothExecutionGrant(bDesired,bMayResume,Candidate.bProtected);
	}
	TRACE_COUNTER_SET(ClothExecutionReserved,bExecutionEnabled?ReservedCost:0);
	TRACE_COUNTER_SET(ClothExecutionProtected,bExecutionEnabled?ProtectedCost:0);
	TRACE_COUNTER_SET(ClothExecutionDebt,bExecutionEnabled && !bParkOptional ? FMath::Max(int64(0),ReservedCost-ExecutionCap) : 0);
	TRACE_COUNTER_SET(ClothExecutionUnknown,bExecutionEnabled?UnknownParts:0);
	// Counters describe the last processed world; PIE worlds are distinguished by CPU scope context.
	TRACE_COUNTER_SET(CharacterABAManaged, Managed);
	TRACE_COUNTER_SET(CharacterABAProtected, Protected);
	if (!bEnabled) { RestoreAllocatorIfUnused(); }
}
void UProject_JCharacterAnimationBudgetSubsystem::RestoreAllocatorIfUnused()
{
	if (!bOwnAllocatorEnable || GetManagedCount() != 0) { return; }
	// Conservative ownership check only on disable/teardown, never the per-frame path.
	// Unknown budgeted components may be owned by another feature; do not disable it.
	for (TObjectIterator<USkeletalMeshComponentBudgeted> It; It; ++It)
	{
		if (It->IsTemplate() || !It->IsRegistered() || It->GetWorld() != GetWorld()) { continue; }
		const auto* ProjectMesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(*It);
		if (!ProjectMesh || ProjectMesh->IsManagedByBudget()) { bOwnAllocatorEnable = false; return; }
	}
	if (auto* Allocator = IAnimationBudgetAllocator::Get(GetWorld())) { Allocator->SetEnabled(false); }
	bOwnAllocatorEnable = false;
}
void UProject_JCharacterAnimationBudgetSubsystem::OnWorldCleanup(UWorld* World, bool, bool)
{
	if (World != GetWorld() || bEnding) { return; }
	bEnding = true;
	UpdateDenseEvaluationPriority(false, bOwnEvaluationPriority);
	CrowdWork = 0;

	for (const auto& Entry:Meshes)
		if (Entry.IsValid() && IsValid(Entry->GetOwner()))
			if (auto* Coordinator=Entry->GetOwner()->FindComponentByClass<UProject_JAnimationUpdateCoordinatorComponent>())
				Coordinator->ReleaseClothExecution();
	for (const auto& Entry : Meshes) { if (Entry.IsValid()) { Entry->ObservedDistanceTier.Reset(); Entry->ObservedFullClothQuality.Reset(); Entry->LeaveBudget(); } }
	RestoreAllocatorIfUnused();
	Meshes.Reset();
}
void UProject_JCharacterAnimationBudgetSubsystem::Deinitialize()
{
	OnWorldCleanup(GetWorld(), false, false);
	FWorldDelegates::OnWorldPostActorTick.Remove(TickHandle);
	FWorldDelegates::OnWorldCleanup.Remove(CleanupHandle);
	Super::Deinitialize();
}
