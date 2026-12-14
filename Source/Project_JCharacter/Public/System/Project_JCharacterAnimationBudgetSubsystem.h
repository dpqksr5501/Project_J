#pragma once
#include "CoreMinimal.h"
#include "ConvexVolume.h"
#include "Subsystems/WorldSubsystem.h"
#include "Project_JCharacterAnimationBudgetSubsystem.generated.h"

class UProject_JBudgetedSkeletalMeshComponent;

/** One GT policy pass per world. Does not run UObject work on worker threads. */
UCLASS()
class PROJECT_JCHARACTER_API UProject_JCharacterAnimationBudgetSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	void RegisterMesh(UProject_JBudgetedSkeletalMeshComponent* Mesh);
	void UnregisterMesh(UProject_JBudgetedSkeletalMeshComponent* Mesh);
	/** Per-world switch for reproducible tests; unset uses ProjectJ.AnimationBudget.Enabled. */
	void SetEnabledOverride(TOptional<bool> Enabled);
	bool IsEnabledForWorld() const;
	int32 GetManagedCount() const;
	int32 GetTrackedCount() const { return Meshes.Num(); }
	/** Previous completed view observation, usable for one game frame. */
	uint8 GetCrowdWork() const { return CrowdFrame == GFrameCounter ? CrowdWork : 0; }
	/** Post-actor callbacks may run on either side of Refresh. Only a preload
	 * hint may use the view just collected here. Keep pose grants frame-exact. */
	bool ShouldWarmNPCProviders() const
	{
		return (CrowdFrame == GFrameCounter || CrowdFrame == GFrameCounter + 1) && (CrowdWork & 64);
	}
	static bool DenseView(bool bActive, int32 VisiblePlayers) { return VisiblePlayers >= (bActive ? 80 : 112); }
	void Refresh();
	bool IsOutsideEveryLocalView(const FBoxSphereBounds& Bounds);
private:
	friend class FProjectJHiddenLeaderMontageTimingTest;
	void RefreshMontageViews();
	uint64 MontageViewsFrame = MAX_uint64;
	TArray<FConvexVolume, TInlineAllocator<2>> MontageViews;
	struct FCameraScale
	{
		FMatrix ViewProjection;
		double VerticalScale;
	};
	TArray<FCameraScale, TInlineAllocator<2>> CameraScales;
	uint64 CrowdFrame = MAX_uint64;
	uint8 CrowdWork = 0;

	float RemotePressureDebt = 0.f;
	bool bRemotePressure = false;
	void OnPostActorTick(UWorld* World, ELevelTick TickType, float DeltaSeconds);
	void RestoreAllocatorIfUnused();
	void OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);
	TArray<TWeakObjectPtr<UProject_JBudgetedSkeletalMeshComponent>> Meshes;
	TOptional<bool> EnabledOverride;
	FDelegateHandle TickHandle;
	FDelegateHandle CleanupHandle;
	bool bOwnAllocatorEnable = false, bEnding = false;
	bool bObserveNativeClothFrame = false;
	static constexpr int32 MaxMeshes = 4096;
};
