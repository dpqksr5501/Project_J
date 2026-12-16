#include "Components/Project_JModularMeshComponent.h"
#include "Components/Project_JAvatarAppearanceComponent.h"
#include "Mass/Project_JPlayerGPUOutfitSubsystem.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "AIController.h"
#endif
#include "Engine/SkeletalMesh.h"
#include "Components/Project_JAnimationUpdateCoordinatorComponent.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Animation/Project_JCopyPoseAnimInstance.h"
#include "Animation/Skeleton.h"
#include "Animation/Project_JPresentationMeshResolver.h"
#include "Animation/Project_JAnimationQualityPolicy.h"
#include "ClothingSimulationInstance.h"
#include "ClothingSimulationInteractor.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerState.h"
#include "Project_JPlayerCharacter.h"
#include "System/Project_JVisualAssetSubsystem.h"
#include "HAL/IConsoleManager.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/GarbageCollection.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Templates/UniquePtr.h"
#include "UnrealEngine.h"
#include <atomic>

namespace
{
TAutoConsoleVariable<int32> CVarSharedPhysicsBounds(TEXT("ProjectJ.Bounds.SharedPhysicsCache"),0,
    TEXT("Opt-in exact native local physics-bounds reuse across eligible shared-pose parts. 0: original native path (default). No quality, pose or physics change."));
using FSharedBodyValues=TArray<Project_J::Bounds::FBodyValue,TInlineAllocator<Project_J::Bounds::MaxSharedBodies>>;
#if !UE_BUILD_SHIPPING
std::atomic<int32> SharedPhysicsHits{0}, SharedPhysicsMisses{0};
struct FDelegatedCounterDeleter
{
    void operator()(IConsoleVariable* Variable) const
    {
        IConsoleManager::Get().UnregisterConsoleObject(Variable,false);
    }
};
// Delegated readonly reads avoid CVar Set/string/history work in the hot path.
// Only GT increments; other threads may observe these relaxed diagnostic values.
// Register directly: delegated variables expose GetInt, not typed variable data.
// Remove the object/delegates before module code and the earlier atomics retire.
TUniquePtr<IConsoleVariable,FDelegatedCounterDeleter> CVarSharedPhysicsHits(IConsoleManager::Get().RegisterDelegatedConsoleVariable(TEXT("ProjectJ.Bounds.SharedPhysicsHits"),int32(0),
    [] { return SharedPhysicsHits.load(std::memory_order_relaxed); },[](const int32&) {},
    TEXT("Read-only saturated count of actual opt-in native shared-local-bounds installations."),ECVF_ReadOnly));
TUniquePtr<IConsoleVariable,FDelegatedCounterDeleter> CVarSharedPhysicsMisses(IConsoleManager::Get().RegisterDelegatedConsoleVariable(TEXT("ProjectJ.Bounds.SharedPhysicsMisses"),int32(0),
    [] { return SharedPhysicsMisses.load(std::memory_order_relaxed); },[](const int32&) {},
    TEXT("Read-only saturated count of eligible shared-bounds misses that invoke native Super calculation."),ECVF_ReadOnly));
#endif


bool IsFiniteUniformQuery(const FTransform& T)
{
    const FVector Scale=T.GetScale3D();
    return !T.ContainsNaN() && T.GetRotation().IsNormalized() && Scale.IsUniform() &&
        FMath::Abs(Scale.X)>UE_SMALL_NUMBER && FMath::Abs(Scale.Y)>UE_SMALL_NUMBER && FMath::Abs(Scale.Z)>UE_SMALL_NUMBER;
}
bool IsCleanBoundsAsset(const UObject* Asset)
{
    return IsValid(Asset) && !Asset->GetOutermost()->IsDirty();
}
bool IsFiniteLocalBounds(const FBoxSphereBounds& V)
{
    return !V.Origin.ContainsNaN() && !V.BoxExtent.ContainsNaN() && V.BoxExtent.X>=0 && V.BoxExtent.Y>=0 && V.BoxExtent.Z>=0 &&
        FMath::IsFinite(V.SphereRadius) && V.SphereRadius>=0;
}
// This is the original native PA body selection/getter sequence, not an AABB
// solver. Local-cache mode calls CalcMeshBound with Identity, not caller world T.
bool CaptureSharedPhysicsBounds(const UProject_JModularMeshComponent& Part,const UProject_JBudgetedSkeletalMeshComponent& Source,
    const FTransform& Query,Project_J::Bounds::FKey& Key,FSharedBodyValues& Values,
    TConstArrayView<Project_J::Bounds::FBodyValue> IndexHints)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Bounds_SharedKey);
    static const IConsoleVariable* CacheLocal=nullptr;
    if(!CacheLocal) CacheLocal=IConsoleManager::Get().FindConsoleVariable(TEXT("a.CacheLocalSpaceBounds"));
    if(!CacheLocal || CacheLocal->GetInt()!=1 || Part.GetClass()!=UProject_JModularMeshComponent::StaticClass() ||
        Source.GetClass()!=UProject_JBudgetedSkeletalMeshComponent::StaticClass()) return false;
    const auto* World=Part.GetWorld();const auto* Owner=Part.GetOwner();
    const auto* Asset=Part.GetSkeletalMeshAsset();const auto* SourceAsset=Source.GetSkeletalMeshAsset();
    const auto* PA=Source.GetPhysicsAsset();
    if(!IsValid(World) || World->bIsTearingDown || (World->WorldType!=EWorldType::Game && World->WorldType!=EWorldType::PIE) ||
        !IsValid(Owner) || Owner->IsActorBeingDestroyed() || Part.IsTemplate() || Source.IsTemplate() ||
        !Part.IsRegistered() || !Source.IsRegistered() || Part.IsBeingDestroyed() || Source.IsBeingDestroyed() ||
        Source.GetWorld()!=World || Source.GetOwner()!=Owner || Part.LeaderPoseComponent.Get()!=&Source || Source.LeaderPoseComponent.IsValid() ||
        Part.GetPhysicsAsset()!=nullptr || !IsCleanBoundsAsset(PA) || PA->GetClass()!=UPhysicsAsset::StaticClass() || PA->SkeletalBodySetups.IsEmpty() ||
        !IsCleanBoundsAsset(Asset) || !IsCleanBoundsAsset(SourceAsset) || Asset->GetClass()!=USkeletalMesh::StaticClass() || SourceAsset->GetClass()!=USkeletalMesh::StaticClass() ||
        Part.bUseBoundsFromLeaderPoseComponent || Part.bUseAttachParentBound || Part.bComponentUseFixedSkelBounds || Part.bIncludeComponentLocationIntoBounds ||
        Source.bUseBoundsFromLeaderPoseComponent || Source.bUseAttachParentBound || Source.bComponentUseFixedSkelBounds || Source.bIncludeComponentLocationIntoBounds ||
        !FMath::IsFinite(Part.BoundsScale) || !FMath::IsFinite(Source.BoundsScale) || Part.BoundsScale<=0 || Source.BoundsScale<=0 ||
        !Part.ShouldRender() || Part.DetailMode>GetCachedScalabilityCVars().DetailMode ||
        Part.IsRunningParallelEvaluation() || Source.IsRunningParallelEvaluation() || Part.bBlendPhysics || Source.bBlendPhysics ||
        Part.IsAnySimulatingPhysics() || Source.IsAnySimulatingPhysics() || !IsFiniteUniformQuery(Query) || !IsFiniteUniformQuery(Source.GetComponentTransform())) return false;
#if WITH_EDITOR
    if(Part.IsCompiling() || Source.IsCompiling() || Asset->IsCompiling() || SourceAsset->IsCompiling()) return false;
#endif
    if(Asset->HasActiveClothingAssets() || SourceAsset->HasActiveClothingAssets() ||
        !Part.GetClothingSimulationInstances().IsEmpty() || !Source.GetClothingSimulationInstances().IsEmpty()) return false;
    const int32 Count=Part.bConsiderAllBodiesForBounds?PA->SkeletalBodySetups.Num():PA->BoundsBodies.Num();
    if(Count<0 || Count>Project_J::Bounds::MaxSharedBodies) return false;
    Key.Frame=GFrameCounter;Key.Source=FObjectKey(&Source);Key.Owner=FObjectKey(Owner);Key.World=FObjectKey(World);
    Key.SourceAsset=FObjectKey(SourceAsset);Key.PhysicsAsset=FObjectKey(PA);Key.BoundsScale=Part.BoundsScale;Key.SourceBoundsScale=Source.BoundsScale;
    Key.NativeFlags=uint32(Part.bConsiderAllBodiesForBounds) | (uint32(Part.bCastHiddenShadow)<<1) |
        (uint32(Source.ShouldRender())<<2) | (uint32(Source.bCastHiddenShadow)<<3) | (uint32(Source.bConsiderAllBodiesForBounds)<<4);
    Key.DetailMode=GetCachedScalabilityCVars().DetailMode;
    Values.Reset();
    const auto& LeaderMap=Part.GetLeaderBoneMap();
    // A frame boundary retires bounds, not skeleton indices. Use only the
    // integer hints and validate each against the live name and leader map.
    const bool bHaveHints=IndexHints.Num()==Count;
    const auto& SourceTransforms=Source.GetComponentSpaceTransforms();
    const auto ResolveIndex=[](const USkeletalMeshComponent& Mesh,const FReferenceSkeleton& Skeleton,FName Name,int32 Hint)
    {
        return Hint>=0 && Hint<Skeleton.GetNum() && Skeleton.GetBoneName(Hint)==Name ? Hint : Mesh.GetBoneIndex(Name);
    };
    for(int32 I=0;I<Count;++I)
    {
        const int32 BodyIndex=Part.bConsiderAllBodiesForBounds?I:PA->BoundsBodies[I];
        if(!PA->SkeletalBodySetups.IsValidIndex(BodyIndex)) return false;
        const auto* Body=PA->SkeletalBodySetups[BodyIndex].Get();
        if(!IsCleanBoundsAsset(Body) || Body->GetClass()!=USkeletalBodySetup::StaticClass() || !Body->BodySetupGuid.IsValid()) return false;
        Project_J::Bounds::FBodyValue V;V.Body=FObjectKey(Body);V.GeometryGuid=Body->BodySetupGuid;V.BoneName=Body->BoneName;
        V.bConsider=Body->bConsiderForBounds || Part.bConsiderAllBodiesForBounds;
        if(V.bConsider)
        {
            const auto* Hint=bHaveHints?&IndexHints[I]:nullptr;
            V.PartIndex=ResolveIndex(Part,Asset->GetRefSkeleton(),Body->BoneName,Hint?Hint->PartIndex:INDEX_NONE);
            const int32 BoneIndex=V.PartIndex;
            V.bPresent=BoneIndex!=INDEX_NONE;
            if(V.bPresent)
            {
                // Admit canonical named leader mappings only; never reproduce the
                // missing-bone ancestor fallback. Bone index itself is not the key.
                V.SourceIndex=ResolveIndex(Source,SourceAsset->GetRefSkeleton(),Body->BoneName,Hint?Hint->SourceIndex:INDEX_NONE);
                const int32 SourceIndex=V.SourceIndex;
                if(!LeaderMap.IsValidIndex(BoneIndex) || !SourceTransforms.IsValidIndex(SourceIndex) || LeaderMap[BoneIndex]!=SourceIndex) return false;
                // The canonical leader branch of GetBoneTransform with an
                // identity query reads this exact component-space transform.
                V.Transform=SourceTransforms[SourceIndex];
                if(V.Transform.ContainsNaN() || !V.Transform.GetRotation().IsNormalized()) return false;
            }
        }
        Values.Add(MoveTemp(V));
    }
    return true;
}

TAutoConsoleVariable<int32> CVarObserveClothExecution(TEXT("ProjectJ.ClothBudget.ObserveExecution"), 0,
    TEXT("Observe eligible native cloth tick/end-tick completion without changing execution. 0: off (default)."));
}

FBoxSphereBounds UProject_JModularMeshComponent::CalcBounds(const FTransform& LocalToWorld) const
{
    // A dedicated server has no per-piece rendering. For a cosmetic leaf at
    // its pose leader's transform use the already updated parent world bounds.
    // Never cache this result or change bUseAttachParentBound: the next query
    // may come from a different parent, collision mode or transform.
    if (IsInGameThread() && bFollowAttachParentPose && IsRegistered() && IsNetMode(NM_DedicatedServer) &&
        !GetIsReplicated() && BodyInstance.GetCollisionEnabled(false) == ECollisionEnabled::NoCollision &&
        !GetPhysicsAsset() && GetAttachChildren().IsEmpty() && GetAttachSocketName().IsNone() &&
        !bComponentUseFixedSkelBounds && !bIncludeComponentLocationIntoBounds && BoundsScale == 1.f)
    {
        const auto* Leader = LeaderPoseComponent.Get();
        if (Leader && Leader == GetAttachParent() && Leader->IsRegistered() && Leader->GetOwner() == GetOwner() &&
            LocalToWorld.Equals(Leader->GetComponentTransform()) && LocalToWorld.Equals(GetComponentTransform()) &&
            Leader->Bounds.SphereRadius > 0. && !Leader->Bounds.ContainsNaN())
        {
            return Leader->Bounds;
        }
    }

    // Original native cache hits, including non-GT callers, never build a key.
    if(bCachedLocalBoundsUpToDate || bCachedWorldSpaceBoundsUpToDate) return Super::CalcBounds(LocalToWorld);
    if(!IsInGameThread() || IsGarbageCollecting()) return Super::CalcBounds(LocalToWorld);
    CSV_SCOPED_TIMING_STAT_GLOBAL(ProjectJModularBounds);
    if(CVarSharedPhysicsBounds.GetValueOnGameThread()<=0) return Super::CalcBounds(LocalToWorld);
    const auto* Source=Cast<UProject_JBudgetedSkeletalMeshComponent>(LeaderPoseComponent.Get());
    if(!Source || !Source->IsSharedPhysicsBoundsAvailable()) return Super::CalcBounds(LocalToWorld);
    // Child identity protects this query but is not shared semantic equality:
    // sibling meshes may differ while their actual selected body values agree.
    const auto* ChildAsset=GetSkeletalMeshAsset();
    Project_J::Bounds::FKey Key;FSharedBodyValues Values;
    if(!CaptureSharedPhysicsBounds(*this,*Source,LocalToWorld,Key,Values,Source->SharedPhysicsBounds.Bodies) || GetSkeletalMeshAsset()!=ChildAsset)
        return Super::CalcBounds(LocalToWorld);
    FBoxSphereBounds Shared(FVector::ZeroVector,FVector::ZeroVector,0.);
    if(Source->TryReadSharedPhysicsBounds(Key,Values,Shared) && GetSkeletalMeshAsset()==ChildAsset && IsFiniteLocalBounds(Shared))
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Bounds_SharedHit);
        CachedWorldOrLocalSpaceBounds=Shared;CachedWorldToLocalTransform.SetIdentity();
        bCachedLocalBoundsUpToDate=true;bCachedWorldSpaceBoundsUpToDate=false;
#if !UE_BUILD_SHIPPING
        const int32 HitCount=SharedPhysicsHits.load(std::memory_order_relaxed);
        if(HitCount<MAX_int32) SharedPhysicsHits.store(HitCount+1,std::memory_order_relaxed);
#endif
        return Super::CalcBounds(LocalToWorld); // Native conversion with THIS caller's exact world query.
    }
    TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Bounds_SharedMiss);
    const TStrongObjectPtr<const UProject_JModularMeshComponent> KeepSelf(this);
    const TStrongObjectPtr<const UProject_JBudgetedSkeletalMeshComponent> KeepSource(Source);
#if !UE_BUILD_SHIPPING
    const int32 MissCount=SharedPhysicsMisses.load(std::memory_order_relaxed);
    if(MissCount<MAX_int32) SharedPhysicsMisses.store(MissCount+1,std::memory_order_relaxed);
#endif
    const FBoxSphereBounds Result=Super::CalcBounds(LocalToWorld);
    if(GetSkeletalMeshAsset()!=ChildAsset || !Source->IsSharedPhysicsBoundsAvailable() ||
        !bCachedLocalBoundsUpToDate || bCachedWorldSpaceBoundsUpToDate || !CachedWorldToLocalTransform.Equals(FMatrix::Identity,0.) ||
        !IsFiniteLocalBounds(CachedWorldOrLocalSpaceBounds)) return Result;
    Project_J::Bounds::FKey AfterKey;FSharedBodyValues AfterValues;
    if(CaptureSharedPhysicsBounds(*this,*Source,LocalToWorld,AfterKey,AfterValues,Values) && Key==AfterKey && Project_J::Bounds::SameBodies(Values,AfterValues))
        Source->PublishSharedPhysicsBounds(Key,Values,CachedWorldOrLocalSpaceBounds);
    return Result;
}

bool UProject_JModularMeshComponent::IsClothExecutionObservationEnabled()
{
    check(IsInGameThread());
    return CVarObserveClothExecution.GetValueOnGameThread() != 0 ||
        UProject_JAnimationUpdateCoordinatorComponent::IsClothExecutionPolicyEnabled();
}

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
bool UProject_JModularMeshComponent::SetClothTickRateForTest(int32 Hertz)
{
    check(IsInGameThread());
    if (Hertz <= 0 || !GetSkeletalMeshAsset() || !GetSkeletalMeshAsset()->HasActiveClothingAssets() ||
        !ClothTickFunction.IsTickFunctionRegistered() || !ClothTickFunction.IsTickFunctionEnabled() ||
        IsClothingSimulationSuspended() || bDisableClothSimulation || bWaitForParallelClothTask ||
        ClothTickFunction.TickInterval > 0.f || IsClothBoundToLeaderComponent()) return false;
    ClothTickFunction.UpdateTickIntervalAndCoolDown(1.f / Hertz);
    return true;
}

double UProject_JModularMeshComponent::GetLastClothIntervalTickForTest() const
{
    return ClothTickFunction.TickInterval > 0.f ? ClothTickFunction.GetLastIntervalTickGameTime() : -1.;
}
#endif

void UProject_JModularMeshComponent::ResetClothNativeObservation()
{
    if (ClothObservationArmedFrame == MAX_uint64 && !ClothObservationTickCompletion.IsValid() &&
        !ClothObservationEndCompletion.IsValid()) return;
    ClothObservationArmedFrame = ClothObservationQualifiedFrame = MAX_uint64;
    ClothObservationArmedRegistration = 0; ClothObservationLOD = INDEX_NONE;
    ClothObservationAsset.Reset(); ClothObservationLeader.Reset(); ClothObservationInteractors.Reset();
    ClothObservationTickCompletion.SafeRelease(); ClothObservationEndCompletion.SafeRelease();
}

bool UProject_JModularMeshComponent::IsClothNativeObservationEligible() const
{
    const UWorld* ClothWorld = GetWorld();
    const AActor* ClothOwner = GetOwner();
    const USkeletalMesh* ClothAsset = GetSkeletalMeshAsset();
    if (!IsRegistered() || IsBeingDestroyed() || IsTemplate() || !ClothWorld || ClothWorld->bIsTearingDown
        || (ClothWorld->WorldType != EWorldType::Game && ClothWorld->WorldType != EWorldType::PIE)
        || ClothWorld->IsPaused() || !FMath::IsFinite(ClothWorld->GetDeltaSeconds()) || ClothWorld->GetDeltaSeconds() <= 0
        || !IsValid(ClothOwner) || ClothOwner->IsActorBeingDestroyed() || !FMath::IsFinite(ClothOwner->CustomTimeDilation)
        || ClothOwner->CustomTimeDilation <= 0 || !FApp::CanEverRender() || !IsValid(ClothAsset)
        || !bRecentlyRendered || bDisableClothSimulation || IsClothingSimulationSuspended()
        || IsClothBoundToLeaderComponent() || bWaitForParallelClothTask || !CanSimulateClothing()
        || !ClothAsset->HasActiveClothingAssetsForLOD(GetPredictedLODLevel())) return false;
#if WITH_EDITOR
    if (ClothAsset->IsCompiling()) return false;
#endif
    // Match the default native end-tick path; the EOF fallback is unconfirmed.
    static const IConsoleVariable* EndWait = IConsoleManager::Get().FindConsoleVariable(TEXT("p.ClothPhysics.UseEndTickWait"));
    static const IConsoleVariable* InTickWait = IConsoleManager::Get().FindConsoleVariable(TEXT("p.ClothPhysics.WaitForParallelClothTask"));
    if (!EndWait || EndWait->GetInt() == 0 || !InTickWait || InTickWait->GetInt() != 0) return false;
    const auto NormalTick = [](const FTickFunction& NativeTick)
    {
        return NativeTick.IsTickFunctionRegistered() && NativeTick.IsTickFunctionEnabled() && NativeTick.TickInterval == 0
            && !NativeTick.bRunOnAnyThread && !NativeTick.bDispatchManually;
    };
    if (!NormalTick(PrimaryComponentTick) || !NormalTick(ClothTickFunction) || !NormalTick(ClothEndTickFunction)
        || ClothTickFunction.Target != this || ClothEndTickFunction.Target != this
        || ClothTickFunction.TickGroup != TG_PrePhysics || ClothTickFunction.EndTickGroup != TG_PostPhysics
        || ClothTickFunction.GetActualTickGroup() > TG_PostPhysics || ClothTickFunction.GetActualEndTickGroup() > TG_PostPhysics
        || ClothEndTickFunction.TickGroup != TG_LastDemotable || ClothEndTickFunction.EndTickGroup != TG_LastDemotable
        || ClothEndTickFunction.GetActualTickGroup() != TG_LastDemotable || ClothEndTickFunction.GetActualEndTickGroup() != TG_LastDemotable) return false;
    if (!ClothTickFunction.GetPrerequisites().ContainsByPredicate([this](const FTickPrerequisite& NativePrerequisite)
        { return NativePrerequisite.PrerequisiteObject.Get() == this && NativePrerequisite.PrerequisiteTickFunction == &PrimaryComponentTick; })
        || !ClothEndTickFunction.GetPrerequisites().ContainsByPredicate([this](const FTickPrerequisite& NativePrerequisite)
        { return NativePrerequisite.PrerequisiteObject.Get() == this && NativePrerequisite.PrerequisiteTickFunction == &ClothTickFunction; })) return false;
    const auto& NativeSimulations = GetClothingSimulationInstances();
    if (NativeSimulations.IsEmpty()) return false;
    for (const FClothingSimulationInstance& NativeSimulation : NativeSimulations)
        if (!IsValid(NativeSimulation.GetClothingSimulationInteractor())) return false;
    return true;
}

bool UProject_JModularMeshComponent::IsClothNativeObservationCurrent() const
{
    if (!IsClothNativeObservationEligible() || ClothObservationArmedRegistration != ClothObservationRegistration
        || !ClothObservationAsset.IsValid() || ClothObservationAsset.Get() != GetSkeletalMeshAsset()
        || ClothObservationLeader.IsStale() || ClothObservationLeader.Get() != LeaderPoseComponent.Get()
        || ClothObservationLOD != GetPredictedLODLevel()) return false;
    const auto& NativeSimulations = GetClothingSimulationInstances();
    if (NativeSimulations.Num() != ClothObservationInteractors.Num()) return false;
    for (int32 NativeIndex = 0; NativeIndex < NativeSimulations.Num(); ++NativeIndex)
        if (!ClothObservationInteractors[NativeIndex].IsValid()
            || ClothObservationInteractors[NativeIndex].Get() != NativeSimulations[NativeIndex].GetClothingSimulationInteractor()) return false;
    return true;
}

bool UProject_JModularMeshComponent::ShouldRunClothTick() const
{
    // A disabled modular garment has no work for either native tick. The
    // normal engine registration path still handles reactivation and LOD.
    return !bDisableClothSimulation && Super::ShouldRunClothTick();
}

void UProject_JModularMeshComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    // The observer supports GT ticks only; an authored concurrent tick keeps
    // its normal engine behavior and is never treated as completion evidence.
    if (!IsInGameThread()) return;
    ResetClothNativeObservation();
    if (bDisableClothSimulation || IsClothingSimulationSuspended()) return;
    if (GetClothingSimulationInstances().IsEmpty() || !IsClothExecutionObservationEnabled()
        || TickType != LEVELTICK_All || !FMath::IsFinite(DeltaTime) || DeltaTime <= 0
        || !IsClothNativeObservationEligible() || !ClothTickFunction.IsCompletionHandleValid()
        || !ClothEndTickFunction.IsCompletionHandleValid()) return;
    // The primary tick has not returned yet, so its native dependents cannot
    // already have completed. Keep only these two current-frame public handles.
    ClothObservationTickCompletion = ClothTickFunction.GetCompletionHandle();
    ClothObservationEndCompletion = ClothEndTickFunction.GetCompletionHandle();
    if (!ClothObservationTickCompletion.IsValid() || !ClothObservationEndCompletion.IsValid()
        || ClothObservationTickCompletion->IsComplete() || ClothObservationEndCompletion->IsComplete())
    { ResetClothNativeObservation(); return; }
    ClothObservationArmedFrame = GFrameCounter;
    ClothObservationArmedRegistration = ClothObservationRegistration;
    ClothObservationAsset = GetSkeletalMeshAsset(); ClothObservationLeader = LeaderPoseComponent;
    ClothObservationLOD = GetPredictedLODLevel();
    for (const FClothingSimulationInstance& NativeSimulation : GetClothingSimulationInstances())
        ClothObservationInteractors.Add(NativeSimulation.GetClothingSimulationInteractor());
}

void UProject_JModularMeshComponent::ObserveClothNativeFrameCompletion()
{
    check(IsInGameThread());
    if (ClothObservationArmedFrame == MAX_uint64) return;
    const UWorld* ClothWorld = GetWorld();
    if (!IsClothExecutionObservationEnabled() || !ClothWorld || ClothWorld->TickGroup != TG_NewlySpawned
        || ClothObservationArmedFrame != GFrameCounter || !IsClothNativeObservationCurrent())
    { ResetClothNativeObservation(); return; }
    if (ClothObservationQualifiedFrame == GFrameCounter) return;
    const bool bQualified = ClothObservationTickCompletion.IsValid() && ClothObservationEndCompletion.IsValid()
        && ClothObservationTickCompletion->IsComplete() && ClothObservationEndCompletion->IsComplete();
    ClothObservationTickCompletion.SafeRelease(); ClothObservationEndCompletion.SafeRelease();
    if (bQualified) ClothObservationQualifiedFrame = GFrameCounter;
    else ResetClothNativeObservation();
}

bool UProject_JModularMeshComponent::HasQualifiedClothNativeFrame(uint64 InFrame) const
{
    check(IsInGameThread());
    return IsClothExecutionObservationEnabled() && InFrame != MAX_uint64 && ClothObservationQualifiedFrame == InFrame
        && IsClothNativeObservationCurrent();
}

UProject_JModularMeshComponent::UProject_JModularMeshComponent()
{
	// Default optimization: don't tick animations if not rendered, relying on the main mesh's significance or leader pose.
	VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.bAllowTickBatching = true;
	bEnableUpdateRateOptimizations = true;
}

void UProject_JModularMeshComponent::ReleaseClothExecutionLease()
{
	if (auto* OwnerActor = GetOwner())
		if (auto* Coordinator = OwnerActor->FindComponentByClass<UProject_JAnimationUpdateCoordinatorComponent>())
			Coordinator->ReleaseClothExecution(this);
}

void UProject_JModularMeshComponent::SetClothExecutionBudgetAllowed(bool bAllowed)
{
	bHasClothExecutionOverride = true;
	ReleaseClothExecutionLease();
	bAllowClothExecutionBudget = bAllowed;
}

bool UProject_JModularMeshComponent::IsUsingRemotePresentationMesh() const
{
	return (AuthoredPresentationMesh || !ClientPresentationMesh.IsNull()) && !RemotePresentationMesh.IsNull() &&
		GetSkeletalMeshAsset() && GetSkeletalMeshAsset() == RemotePresentationMesh.Get();
}

bool UProject_JModularMeshComponent::CanUseClothExecutionBudget(bool bBudgetRemoteVariants) const
{
	// The authored remote slot explicitly selects the cosmetic mesh for other
	// players. Keep fallback/original meshes and later explicit opt-outs outside
	// the automatic policy. Proxy installation already validates role and identity.
	return bAllowClothExecutionBudget || (bBudgetRemoteVariants && !bHasClothExecutionOverride && IsUsingRemotePresentationMesh());
}

void UProject_JModularMeshComponent::SetComponentTickEnabled(bool bEnabled)
{
	if (!bEnabled) ReleaseClothExecutionLease();
	Super::SetComponentTickEnabled(bEnabled);
}

void UProject_JModularMeshComponent::OnPreUnregister()
{
	if (auto* World = GetWorld())
		if (auto* GPU = World->GetSubsystem<UProject_JPlayerGPUOutfitSubsystem>()) GPU->UnregisterPart(*this);
	ReleaseClothExecutionLease();
	Super::OnPreUnregister();
}

void UProject_JModularMeshComponent::OnDestroyPhysicsState()
{
	// Before Super destroys simulator identity; no tick, recreation or wait here.
	ReleaseClothExecutionLease();
	Super::OnDestroyPhysicsState();
}

void UProject_JModularMeshComponent::AttachAndSetLeader(USkeletalMeshComponent* MainMesh)
{
	if (!MainMesh || MainMesh == this) return;
	ReleaseClothExecutionLease();
	if (!AttachToComponent(MainMesh, FAttachmentTransformRules::KeepRelativeTransform)) return;
	bFollowAttachParentPose = true;
	RefreshAttachParentPose();
}

namespace
{
// Only mesh bones can drive vertices. A shared USkeleton may contain the union of
// many outfits, including chains that are absent from this particular pose owner.
bool HasMatchingPoseHierarchy(const USkeletalMesh& Source, const USkeletalMesh& Target, bool bAllowExtraBranches)
{
	const auto& From = Source.GetRefSkeleton();
	const auto& To = Target.GetRefSkeleton();
	if (!From.GetRawBoneNum() || !To.GetRawBoneNum() || From.GetBoneName(0) != To.GetBoneName(0)) return false;
	bool bHasSharedChild = false;
	for (int32 Index = 1; Index < To.GetRawBoneNum(); ++Index)
	{
		const int32 Match = From.FindRawBoneIndex(To.GetBoneName(Index));
		if (Match == INDEX_NONE)
		{
			if (!bAllowExtraBranches) return false;
			continue;
		}
		const int32 Parent = To.GetRawParentIndex(Index);
		const int32 SourceParent = From.GetRawParentIndex(Match);
		if (Parent == INDEX_NONE || SourceParent == INDEX_NONE ||
			To.GetBoneName(Parent) != From.GetBoneName(SourceParent)) return false;
		bHasSharedChild = true;
	}
	return !bAllowExtraBranches || bHasSharedChild;
}
}

bool UProject_JModularMeshComponent::CanShareLeaderPose(const USkeletalMesh* Source, const USkeletalMesh* Target)
{
	return Source && Target && Source->GetSkeleton() && Source->GetSkeleton() == Target->GetSkeleton() &&
		HasMatchingPoseHierarchy(*Source, *Target, false);
}

bool UProject_JModularMeshComponent::CanCopyBasePose(const USkeletalMesh* Source, const USkeletalMesh* Target)
{
	if (!Source || !Target || !Source->GetSkeleton() || !Target->GetSkeleton()) return false;
	const auto* A = Source->GetSkeleton();
	const auto* B = Target->GetSkeleton();
	const auto Has = [](const USkeleton* From, const USkeleton* To)
	{
		return From->GetCompatibleSkeletons().ContainsByPredicate(
			[To](const TSoftObjectPtr<USkeleton>& Entry) { return Entry.Get() == To; });
	};
	return (A == B || Has(A, B) || Has(B, A)) && HasMatchingPoseHierarchy(*Source, *Target, true);
}

bool UProject_JModularMeshComponent::AttachAndCopyPose(USkeletalMeshComponent* MainMesh)
{
 if(!MainMesh || MainMesh==this || !CanCopyBasePose(MainMesh->GetSkeletalMeshAsset(),GetSkeletalMeshAsset()))return false;
 ReleaseClothExecutionLease();
 ResetClothNativeObservation();
 const bool PreviousAuto = bFollowAttachParentPose;
 bFollowAttachParentPose = false;
 if(!AttachToComponent(MainMesh,FAttachmentTransformRules::KeepRelativeTransform))
 {bFollowAttachParentPose=PreviousAuto;return false;}
 ClearPosePrerequisite();
 SetLeaderPoseComponent(nullptr);
 AddTickPrerequisiteComponent(MainMesh);PosePrerequisite=MainMesh;
 SetAnimInstanceClass(UProject_JCopyPoseAnimInstance::StaticClass());
 SetComponentTickEnabled(true);
 return true;
}

void UProject_JModularMeshComponent::ClearPosePrerequisite()
{
 if(auto* Source=PosePrerequisite.Get())RemoveTickPrerequisiteComponent(Source);
 PosePrerequisite.Reset();
}
void UProject_JModularMeshComponent::OnUnregister()
{
	if (bDeferredAuthoredClothForRemote)
	{
		bDeferredAuthoredClothForRemote = false;
		SetAllowClothActors(true);
	}
 ReleaseRemotePresentationLoad();
 ReleaseClothExecutionLease();
 ResetClothNativeObservation();
 if (++ClothObservationRegistration == 0) ++ClothObservationRegistration;
 ClearPosePrerequisite();
 // SetLeaderPoseComponent recreates physics while registered. The engine has
 // already destroyed physics before OnUnregister, so clear the leader only
 // after Super marks us unregistered and releases the clothing resources.
 Super::OnUnregister();
	if (bFollowAttachParentPose) SetLeaderPoseComponent(nullptr);
	if (AuthoredPresentationMesh && GetSkeletalMeshAsset() && GetSkeletalMeshAsset() == RemotePresentationMesh.Get())
		ApplyPresentationMesh(AuthoredPresentationMesh, false);
}
void UProject_JModularMeshComponent::SetGPUOutfitInstanced(bool bActive)
{
	check(IsInGameThread());
	if (bGPUOutfitInstanced == bActive) return;
	bGPUOutfitInstanced = bActive;
	MarkRenderStateDirty();
}

FPrimitiveSceneProxy* UProject_JModularMeshComponent::CreateSceneProxy()
{
	return bGPUOutfitInstanced ? nullptr : Super::CreateSceneProxy();
}

void UProject_JModularMeshComponent::OnRegister()
{
 if (ClientPresentationMesh.IsNull() && !RemotePresentationMesh.IsNull() && !AuthoredPresentationMesh && !HasBegunPlay())
  AuthoredPresentationMesh = GetSkeletalMeshAsset();
 ResetClothNativeObservation();
 if (++ClothObservationRegistration == 0) ++ClothObservationRegistration;
 // Super still creates cloth when rendering is impossible. Keep this runtime
 // visual-part creation policy before Super; preserve cook/preview/authored RHI values.
 const UWorld* RuntimeWorld = GetWorld();
 const bool bHeadlessGameWorld = RuntimeWorld &&
  (RuntimeWorld->WorldType == EWorldType::Game || RuntimeWorld->WorldType == EWorldType::PIE) &&
  !IsRunningCommandlet() && !FApp::CanEverRender();
 if (IsNetMode(NM_DedicatedServer) || bHeadlessGameWorld)
 {
  SetAllowClothActors(false);
  SetDisablePostProcessBlueprint(true);
 }
 else if (RuntimeWorld && RuntimeWorld->GetNetMode() == NM_Client && FApp::CanEverRender() &&
  ClientPresentationMesh.IsNull() && !RemotePresentationMesh.IsNull() && AuthoredPresentationMesh &&
  GetSkeletalMeshAsset() == AuthoredPresentationMesh)
 {
  const auto* RemotePlayer = Cast<AProject_JPlayerCharacter>(GetOwner());
  if (RemotePlayer && RemotePlayer->GetLocalRole() == ROLE_SimulatedProxy &&
   !RemotePlayer->IsLocallyControlled() && !ProjectJ::Animation::IsLocalPlayerAvatar(RemotePlayer))
  {
   if (USkeletalMesh* LoadedRemote = RemotePresentationMesh.Get();
    LoadedRemote && LoadedRemote != AuthoredPresentationMesh &&
    LoadedRemote->GetSkeleton() == AuthoredPresentationMesh->GetSkeleton())
   {
    Super::SetSkeletalMesh(LoadedRemote, false);
   }
   else if (!LoadedRemote && GetAllowClothActors())
   {
    bDeferredAuthoredClothForRemote = true;
    SetAllowClothActors(false);
   }
  }
 }
 Super::OnRegister();
	if (RuntimeWorld && RuntimeWorld->GetNetMode() == NM_Client)
		if (auto* GPU = RuntimeWorld->GetSubsystem<UProject_JPlayerGPUOutfitSubsystem>()) GPU->RegisterPart(*this);
	if (bFollowAttachParentPose)
	{
		RefreshAttachParentPose();
		RefreshRemotePresentationMesh();
		return;
	}
 if (!IsNetMode(NM_DedicatedServer) && GetAnimClass()==UProject_JCopyPoseAnimInstance::StaticClass())
  if(auto* Source=Cast<USkeletalMeshComponent>(GetAttachParent()))
   if(CanCopyBasePose(Source->GetSkeletalMeshAsset(),GetSkeletalMeshAsset()))
   {AddTickPrerequisiteComponent(Source);PosePrerequisite=Source;SetComponentTickEnabled(true);}
 RefreshRemotePresentationMesh();
}

void UProject_JModularMeshComponent::OnAttachmentChanged()
{
	if (bGPUOutfitInstanced && GetWorld())
		if (auto* GPU = GetWorld()->GetSubsystem<UProject_JPlayerGPUOutfitSubsystem>()) GPU->RestorePart(*this);
	ReleaseClothExecutionLease();
	ResetClothNativeObservation();
	Super::OnAttachmentChanged();
	if (bFollowAttachParentPose && IsRegistered()) RefreshAttachParentPose();
}

void UProject_JModularMeshComponent::RefreshAttachParentPose()
{
	ReleaseClothExecutionLease();
	ResetClothNativeObservation();
	// SCS establishes the attach parent before registration. Reattachment and
	// re-registration must replace the old source without a Tick or owner-name lookup.
	ClearPosePrerequisite();
	if (auto* Source = Cast<USkeletalMeshComponent>(GetAttachParent()))
	{
		if (GetAnimClass()) SetAnimInstanceClass(nullptr);
		// Rebinding an unchanged source must not recreate cloth or reset its history.
		SetLeaderPoseComponent(Source, LeaderPoseComponent.Get() != Source || bFollowerShouldTickPose, false);
	}
	else
	{
		SetLeaderPoseComponent(nullptr);
	}
	RefreshSharedPoseTick();
}

void UProject_JModularMeshComponent::Activate(bool bReset)
{
	Super::Activate(bReset);
	if (bFollowAttachParentPose) RefreshSharedPoseTick();
}

void UProject_JModularMeshComponent::RefreshSharedPoseTick()
{
	// Bone sharing does not replace Chaos Cloth's vertex simulation. Cloth needs
	// the component tick, but bFollowerShouldTickPose=false prevents another AnimGraph.
	// Respect the same creation admission as OnRegister, even before streamed
	// simulation resources exist. Metadata alone must not tick headless parts.
	const bool bNeedsCloth = LeaderPoseComponent.IsValid() && GetAllowClothActors() && !IsNetMode(NM_DedicatedServer) &&
		Project_J::Animation::UsesIndependentClothSimulation(*this);
	SetComponentTickEnabled(bNeedsCloth);
}

void UProject_JModularMeshComponent::SetSkeletalMesh(USkeletalMesh* NewMesh, bool bReinitPose)
{
	ReleaseRemotePresentationLoad();
	ApplyPresentationMesh(NewMesh, bReinitPose);
	RefreshRemotePresentationMesh();
}

void UProject_JModularMeshComponent::ApplyPresentationMesh(USkeletalMesh* NewMesh, bool bReinitPose)
{
	if (GetWorld())
		if (auto* GPU = GetWorld()->GetSubsystem<UProject_JPlayerGPUOutfitSubsystem>()) GPU->RestorePart(*this);
	ReleaseClothExecutionLease();
	ResetClothNativeObservation();
	if (bDeferredAuthoredClothForRemote && NewMesh == AuthoredPresentationMesh && GetSkeletalMeshAsset() == NewMesh)
		RestoreDeferredAuthoredCloth();
	if (bDeferredAuthoredClothForRemote)
	{
		bDeferredAuthoredClothForRemote = false;
		SetAllowClothActors(true);
	}
	Super::SetSkeletalMesh(NewMesh, bReinitPose);
	if (bFollowAttachParentPose && IsRegistered()) RefreshAttachParentPose();
}

bool UProject_JModularMeshComponent::WantsRemotePresentationMesh() const
{
	const auto* Pawn = Cast<AProject_JPlayerCharacter>(GetOwner());
	const auto* World = GetWorld();
	if (!IsRegistered() || IsBeingDestroyed() || !IsValid(Pawn) || Pawn->IsActorBeingDestroyed() ||
		!Pawn->HasActorBegunPlay() || !World || World->bIsTearingDown || !FApp::CanEverRender() ||
		ProjectJ::Animation::IsLocalPlayerAvatar(Pawn))
	{
		return false;
	}
	const ENetMode Mode = World->GetNetMode();
#if WITH_DEV_AUTOMATION_TESTS
	// Explicit local benchmark only. Never modify pawn roles, ability ownership,
	// player control, replication or the eligibility rules for networked worlds.
	if (Mode == NM_Standalone && bFixtureRemoteVariant && Cast<AAIController>(Pawn->GetController()) &&
		IsValid(Pawn->GetPlayerState())) return true;
#endif
	if (Pawn->IsLocallyControlled()) return false;
	if (Mode == NM_Client && Pawn->GetLocalRole() == ROLE_SimulatedProxy) return true;
	return Mode == NM_ListenServer && IsValid(Pawn->GetPlayerState());
}

void UProject_JModularMeshComponent::ReleaseRemotePresentationLoad()
{
	bRemoteAdmissionDeferred = false;
	RequestedPresentation.Reset();
	if (!RemotePresentationLoad) return;
	const uint64 Token = RemotePresentationLoad;
	RemotePresentationLoad = 0;
	if (auto* Assets = GetWorld() ? GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>() : nullptr)
		Assets->Release(Token);
}

// Optional client-only content. Choose the first mesh after possession and
// PlayerState resolution, before creating a native simulation for either cloak.
void UProject_JModularMeshComponent::RefreshClientPart()
{
	auto* Pawn = Cast<APawn>(GetOwner());
	if (!IsRegistered() || !IsValid(Pawn) || !GetWorld() || !GetWorld()->IsGameWorld() || GetWorld()->bIsTearingDown ||
		IsBeingDestroyed() || Pawn->IsActorBeingDestroyed() || IsNetMode(NM_DedicatedServer) ||
		!FApp::CanEverRender() || !bFollowAttachParentPose) return;
	if (!Pawn->HasActorBegunPlay())
	{
		bRemoteAdmissionDeferred = true;
		return;
	}
	auto* Current = GetSkeletalMeshAsset();
	if (Current && Current!=ClientPresentationMesh.Get() && Current!=RemotePresentationMesh.Get())
	{
		// A wardrobe swap owns this component now.
		ReleaseRemotePresentationLoad();
		return;
	}
	const bool bRemote = !RemotePresentationMesh.IsNull() && WantsRemotePresentationMesh();
	auto& Target = bRemote ? RemotePresentationMesh : ClientPresentationMesh;
	const FSoftObjectPath Desired = Target.ToSoftObjectPath();
	if (RemotePresentationLoad && RequestedPresentation == Desired) return;
	ReleaseRemotePresentationLoad();
	if (Current && Current == Target.Get()) return;

	auto* Assets = GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>();
	if (!Assets) return;
	RequestedPresentation = Desired;
	RemotePresentationLoad = Assets->Request(this, Desired,
		[Weak = TWeakObjectPtr<UProject_JModularMeshComponent>(this), Desired, bRemote](UObject* Asset)
		{
			auto* Part = Weak.Get();
			if (!Part || Part->RequestedPresentation != Desired) return;
			Part->ReleaseRemotePresentationLoad();
			if (!Part->IsRegistered() || Part->IsBeingDestroyed() ||
				!IsValid(Part->GetOwner()) || Part->GetOwner()->IsActorBeingDestroyed()) return;
			if (bRemote != (!Part->RemotePresentationMesh.IsNull() && Part->WantsRemotePresentationMesh()))
			{
				Part->RefreshRemotePresentationMesh();
				return;
			}
			auto* Mesh = Cast<USkeletalMesh>(Asset);
			const auto* Source = Cast<USkeletalMeshComponent>(Part->GetAttachParent());
			if (!Source || !Mesh || Mesh->GetPostProcessAnimBlueprint() ||
				!CanShareLeaderPose(Source->GetSkeletalMeshAsset(), Mesh))
			{
				UE_LOG(LogTemp, Warning, TEXT("Client presentation mesh unavailable or incompatible: %s"), *Desired.ToString());
				return;
			}
			Part->ApplyPresentationMesh(Mesh, false);
			if (Weak.IsValid() && Part->IsRegistered() && IsValid(Part->GetOwner()) && !Part->GetOwner()->IsActorBeingDestroyed())
				if (auto* Look = Part->GetOwner()->FindComponentByClass<UProject_JAvatarAppearanceComponent>())
					Look->RefreshEquipment();
		}, &bRemoteAdmissionDeferred);
}

void UProject_JModularMeshComponent::RestoreDeferredAuthoredCloth()
{
	if (!bDeferredAuthoredClothForRemote) return;
	bDeferredAuthoredClothForRemote = false;
	SetAllowClothActors(true);
	const UWorld* World = GetWorld();
	if (IsRegistered() && !IsBeingDestroyed() && World && !World->bIsTearingDown &&
		IsValid(GetOwner()) && !GetOwner()->IsActorBeingDestroyed() &&
		AuthoredPresentationMesh && GetSkeletalMeshAsset() == AuthoredPresentationMesh)
	{
		// SetAllowClothActors only restores permission. Registration deferred
		// creation, so the unchanged original also needs its solver and tick.
		RecreateClothingActors();
		if (LeaderPoseComponent.IsValid()) RefreshSharedPoseTick();
	}
}

void UProject_JModularMeshComponent::RefreshRemotePresentationMesh()
{
	bRemoteAdmissionDeferred = false;
	if (!ClientPresentationMesh.IsNull())
	{
		RefreshClientPart();
		return;
	}
	if (!AuthoredPresentationMesh || RemotePresentationMesh.IsNull())
	{
		ReleaseRemotePresentationLoad();
		RestoreDeferredAuthoredCloth();
		return;
	}
	if (!GetOwner() || !GetOwner()->HasActorBegunPlay()) return;
	if (!WantsRemotePresentationMesh())
	{
		ReleaseRemotePresentationLoad();
		RestoreDeferredAuthoredCloth();
		if (GetSkeletalMeshAsset() && GetSkeletalMeshAsset() == RemotePresentationMesh.Get())
			ApplyPresentationMesh(AuthoredPresentationMesh, false);
		return;
	}
	if (RemotePresentationLoad || GetSkeletalMeshAsset() != AuthoredPresentationMesh) return;
	if (auto* Assets = GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>())
	{
		// Only global capacity pressure is retried on staggered mesh discovery.
		RemotePresentationLoad = Assets->Request(this, RemotePresentationMesh.ToSoftObjectPath(),
			[WeakPart = TWeakObjectPtr<UProject_JModularMeshComponent>(this)](UObject* Object)
			{
				auto* Part = WeakPart.Get();
				if (!Part) return;
				Part->ReleaseRemotePresentationLoad();
				auto* Variant = Cast<USkeletalMesh>(Object);
				if (Variant && Part->AuthoredPresentationMesh && Variant != Part->AuthoredPresentationMesh && Variant == Part->RemotePresentationMesh.Get() &&
					Variant->GetSkeleton() == Part->AuthoredPresentationMesh->GetSkeleton() &&
					Part->GetSkeletalMeshAsset() == Part->AuthoredPresentationMesh && Part->WantsRemotePresentationMesh())
				{
					Part->ApplyPresentationMesh(Variant, false);
				}
				else
				{
					Part->RestoreDeferredAuthoredCloth();
				}
			}, &bRemoteAdmissionDeferred);
	}
	// A capacity deferral is retried. Rejection, failure or no loader is terminal.
	if (!RemotePresentationLoad && !bRemoteAdmissionDeferred) RestoreDeferredAuthoredCloth();
}

#if WITH_DEV_AUTOMATION_TESTS
void UProject_JModularMeshComponent::RequestRemoteVariantForFixture()
{
	if (!GetWorld() || GetWorld()->GetNetMode() != NM_Standalone || RemotePresentationMesh.IsNull()) return;
	bFixtureRemoteVariant = true;
	RefreshRemotePresentationMesh();
}
#endif

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
bool UProject_JModularMeshComponent::UsesNativeClothCadenceForTest() const
{
	return ClothTickFunction.TickInterval == 0.f && ClothTickFunction.IsTickFunctionRegistered() &&
		ClothTickFunction.IsTickFunctionEnabled() && !bDisableClothSimulation && !IsClothBoundToLeaderComponent();
}
#endif
