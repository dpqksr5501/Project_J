#pragma once
#include "CoreMinimal.h"
#include "SkeletalMeshComponentBudgeted.h"
#include "Animation/Project_JSharedPhysicsBounds.h"
#include "Project_JBudgetedSkeletalMeshComponent.generated.h"

class UProject_JCharacterAnimationBudgetSubsystem;
class UProject_JAnimationUpdateCoordinatorComponent;
class UAnimInstance;
class UAnimMontage;
struct FAnimMontageInstance;

/** Temporary demands compose on the mesh, independently of their callers' lifetimes. */
enum class EProject_JAnimationUpdateRequirement : uint8
{
	Presentation,
	MontageTiming,
	GameplayPose,
	/** Full visible follower transforms with no gameplay socket consumer. */
	RemoteVisualPose
};

/** Character mesh with explicit ABA ownership. Gameplay-critical poses use the normal engine path. */
UCLASS(ClassGroup=(Animation), meta=(BlueprintSpawnableComponent))
class PROJECT_JCHARACTER_API UProject_JBudgetedSkeletalMeshComponent : public USkeletalMeshComponentBudgeted
{
	GENERATED_BODY()
public:
	UProject_JBudgetedSkeletalMeshComponent(const FObjectInitializer& Initializer);
	void SetCombatCritical(bool bCritical);
	void RequestAnimationUpdate(UObject* Requester, EProject_JAnimationUpdateRequirement Requirement);
	void ReleaseAnimationUpdate(UObject* Requester);
	bool IsManagedByBudget() const { return bManaged; }
	bool IsCombatCritical() const { return bCombatCritical || HasPoseOrTimingDemand(); }
	bool HasGameplayPoseDemand() const { return bGameplayPoseOverride; }
	bool HasRemoteVisualPoseDemand() const { return bRemoteVisualOverride && !bGameplayPoseOverride && !bCombatCritical; }
	bool HasTimingOnlyDemand() const { return bMontageTimingOverride && !bGameplayPoseOverride && !bRemoteVisualOverride && !bCombatCritical; }
	bool HasAnimationUpdateRequirement() const { return bUpdateOverride; }
	/** Fired on GT immediately after TickPose (and any montage-only notify dispatch) completes. */
	FSimpleMulticastDelegate OnPostTickPose;
	virtual void TickPose(float DeltaTime, bool bNeedsValidRootMotion) override;
	virtual void RefreshBoneTransforms(FActorComponentTickFunction* TickFunction = nullptr) override;
	bool RequestedRemoteInterpolationThisFrame() const { return InterpolationFrame == GFrameCounter; }
	bool HasRemoteQualityGrant();
	bool CanPrepareRemoteFall() const;
	/** GT only. A compact forecast never grants a pose hold or a montage-only tick. */
	int32 GetRemoteCompactMode();
	/** Primary GT tick only. Does not change pose cadence, priority or montage ownership. */
	int32 GetRemoteMotionMode();
	bool HeldRemoteVisualPoseThisFrame() const { return RemoteHoldFrame == GFrameCounter; }
	bool RanCombatOverlap() const { return CombatOverlapFrame == GFrameCounter; }
	// Only during synchronous GT preparation. A later full refresh must query contacts again.
	bool IsPreparingUpdateOnly() const { return bPreparingUpdateOnly; }
	bool AdvancedMontageOnlyThisFrame() const { return RemoteClockFrame == GFrameCounter; }
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void FinalizeBoneTransform() override;
	bool WasSkinnedCapeMotionApplied() const { return bAppliedSkinnedCapeMotion && SkinnedCapeWeight > 0.f; }
	/** GT observation shared by animation consumers; never writes gameplay/AI significance. */
	float GetAnimationDistanceTier() const;
	/** Actual local-view observation only. Unknown remains unknown to optional cosmetic consumers. GT only. */
	TOptional<float> GetObservedAnimationDistanceTier() const { check(IsInGameThread()); return ObservedDistanceTier; }
	/** Independent cosmetic cloth grant; unknown observation preserves authored quality. */
	bool HasFullClothQualityGrant() const { return ObservedFullClothQuality.Get(true); }
	/** Requested tick state is distinct from the allocator's current scheduled tick. */
	bool GetRequestedTickEnabled() const { return bRequestedTick; }
	/** Suspend this mesh's render proxy and tick while its ambient instance represents it. */
	void SetAmbientRepresentationActive(bool bActive);
	/** Only the render proxy moves. Montage, notify and socket pose ownership stays here. */
	bool CanInstanceMontageRendering() const;
	void SetInstancedMontageRendering(bool bActive);
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	bool CanUseBudget() const;
	/** Cached owner coordinator lookup to avoid O(N*C) FindComponentByClass scans per frame in 200-player crowds. */
	UProject_JAnimationUpdateCoordinatorComponent* GetCachedAnimationUpdateCoordinator();
	void InvalidateAnimationUpdateCoordinatorCache() { bCoordinatorLookupAttempted = false; }
	virtual void SetComponentTickEnabled(bool bEnabled) override;
    virtual void SetSkeletalMesh(USkeletalMesh* NewMesh,bool bReinitPose=true) override;
    virtual void SetPhysicsAsset(class UPhysicsAsset* NewAsset,bool bForceReInit=false) override;

	/** Actor-level escape hatch; never changes process CVars or other characters. */
	UPROPERTY(EditAnywhere, Category="Budgeting|ProjectJ")
	bool bAllowProjectBudget = true;
	/** Optional animation-only offscreen workload. Gameplay notifies are protected separately. */
	UPROPERTY(EditAnywhere, Category="Budgeting|ProjectJ")
	bool bBudgetTickWhenNotRendered = true;
	/** Opt in only on a visible direct or modular pose owner. Dense remote locomotion has a
	 * staggered clock. Purely visual remote attacks can share the preset's pose budget.
	 * Leave disabled on authored profiles with early physics or custom socket consumers. */
	UPROPERTY(EditDefaultsOnly, Category="Budgeting|ProjectJ")
	bool bUseVisibleLeaderBudget = false;
protected:
#if WITH_EDITOR
	virtual void ParallelAnimationEvaluation() override;
#endif
	virtual void CompleteParallelAnimationEvaluation(bool bDoPostAnimEvaluation) override;
    virtual void OnRegister() override;
    virtual void OnUnregister() override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class UProject_JCharacterAnimationBudgetSubsystem;
	friend class FProjectJBodyMontageTimingTest;
	friend class UProject_JAnimationUpdateCoordinatorComponent;
    friend class UProject_JModularMeshComponent;
    bool IsSharedPhysicsBoundsAvailable() const;
    bool TryReadSharedPhysicsBounds(const Project_J::Bounds::FKey& Key,TConstArrayView<Project_J::Bounds::FBodyValue> BodyValues,FBoxSphereBounds& OutLocal) const;
    void PublishSharedPhysicsBounds(const Project_J::Bounds::FKey& Key,TConstArrayView<Project_J::Bounds::FBodyValue> BodyValues,const FBoxSphereBounds& Local) const;
    void RetireSharedPhysicsBounds();
    mutable Project_J::Bounds::FEntry SharedPhysicsBounds;
    bool bChangingSharedBoundsSource=false;
	static constexpr int32 CapeChainCount = 5;
	static constexpr int32 CapeChainLength = 5;
	struct FCapeChain
	{
		int32 Anchor;
		int32 Bones[CapeChainLength];
	};
	void SetSkinnedCapeWeight(float Weight);
	bool CacheSkinnedCapeBones();
	void ApplySkinnedCapeMotion();
	TWeakObjectPtr<USkeletalMesh> SkinnedCapeMesh;
	TWeakObjectPtr<UPhysicsAsset> SkinnedCapePhysics;
	TArray<FCapeChain> SkinnedCapeChains;
	FVector SkinnedCapeDrag = FVector::ZeroVector;
	double SkinnedCapeLastTime = -1.;
	float SkinnedCapeWeight = 0.f;
	bool bAppliedSkinnedCapeMotion = false;
	void EnterBudget();
	void LeaveBudget();
	void DetachService();
	void RefreshAnimationUpdateRequirements();
	void RefreshMontageUpdateRequirement();
	void SetLateMontageTick(bool bLate);

	bool bCombatOverlap = false;
	uint64 CombatOverlapFrame = MAX_uint64;
	bool IsHiddenMontageOnlySafe(bool bAfterCamera);
	bool bMontageOffscreen = false;
	// The world policy publishes a per-frame grant. A skipped policy pass
	// cannot leave an actor eligible after possession or a camera cut.
	uint64 RemoteEvaluationGrant = MAX_uint64;
	uint64 AirEvaluationGrant = MAX_uint64;
	uint64 AirEvaluationFrame = MAX_uint64;
	float RemoteClockDelta = 0.f;
	int32 AirEvaluationLOD = INDEX_NONE;
	bool bEvaluatedAirborne = false;
	bool CanReuseAirPose();
	uint64 RemoteCompactGrant = MAX_uint64;
	int32 RemoteCompactMode = 0;
	uint64 RemoteMotionGrant = MAX_uint64;
	int32 RemoteMotionMode = 0;
	uint64 LastRemoteEvaluation = MAX_uint64;
	uint64 InterpolationFrame = MAX_uint64;
	uint64 RemoteHoldFrame = MAX_uint64;
	bool bPreparingUpdateOnly = false;
	uint64 RemoteClockFrame = MAX_uint64;
	uint64 RemotePrimaryTick = MAX_uint64;
	int32 RemoteMontageId = INDEX_NONE;
	bool bAdvancingRemoteMontage = false;
	const FAnimMontageInstance* GetBudgetedRemoteMontage();
	bool CanAdvanceRemoteClock(float DeltaSeconds);
	uint64 RequiredRootMotionFrame = MAX_uint64;
	uint64 LastRemotePoseDispatch = MAX_uint64;
	int32 LastRemoteLOD = INDEX_NONE;
	TOptional<ETickingGroup> SavedMontageTickGroup;
	TMap<TWeakObjectPtr<UObject>, EProject_JAnimationUpdateRequirement> UpdateRequirements;
	bool bUpdateOverride = false, bGameplayPoseOverride = false, bMontageTimingOverride = false, bRemoteVisualOverride = false;
	bool HasPoseOrTimingDemand() const { return bGameplayPoseOverride || bRemoteVisualOverride || bMontageTimingOverride; }
	bool bMontageUpdateRequirement = false;
	bool bOverrideSavedURO = false, bOverrideSavedSuppressNotifies = false;
	EVisibilityBasedAnimTickOption OverrideSavedVisibility = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	UFUNCTION() void BindAnimationEvents();
	UFUNCTION() void OnMontageStarted(UAnimMontage* Montage);
	TWeakObjectPtr<UAnimInstance> BoundAnimation;
	TWeakObjectPtr<UProject_JCharacterAnimationBudgetSubsystem> Service;
	TWeakObjectPtr<UProject_JAnimationUpdateCoordinatorComponent> CachedCoordinator;
	TWeakObjectPtr<AActor> CachedCoordinatorOwner;
	bool bCoordinatorLookupAttempted = false;
	TOptional<float> ObservedDistanceTier;
	TOptional<bool> ObservedFullClothQuality;
	// The visible-source clock and ABA never own the mesh together.
	bool bVisibleCadence = false;
	double LastVisibleUpdate = 0.;
	uint64 LastVisibleUpdateFrame = MAX_uint64;
	void ApplyVisibleCadenceDecision(bool bShouldTick, double Now);
	void ApplyRemoteCompletionPolicy(bool bRemoteProxy);
	void ApplyRemotePostProcessPolicy(bool bDisable);
	void FlushPendingRemotePolicies();
	bool bRemoteCompletionOptimized = false;
	bool bPendingRemoteCompletionPolicy = false;
	bool bDesiredRemoteCompletionPolicy = false;
	bool bSavedUpdateOverlapsOnAnimFinalize = true;
	bool bSavedDeferKinematicBoneUpdate = false;
	bool bSavedSkipKinematicWhenInterpolating = false;
	bool bSavedSkipBoundsWhenInterpolating = false;
	bool bRemotePostProcessDisabled = false;
	bool bPendingRemotePostProcessPolicy = false;
	bool bDesiredRemotePostProcessPolicy = false;
	bool bSavedDisablePostProcessBlueprint = false;
	bool bManaged = false, bCombatCritical = false, bEnding = false;
	bool bSavedURO = false, bRequestedTick = true;
	bool bAmbientRepresentationActive = false;
	bool bInstancedMontageRendering = false;
};

namespace Project_J::Anim
{
	PROJECT_JCHARACTER_API bool GetBudgetTickWhenNotRendered();
}
