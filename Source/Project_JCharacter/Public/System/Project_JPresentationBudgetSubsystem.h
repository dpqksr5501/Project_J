#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "InstanceDataTypes.h"
#include "UObject/ObjectKey.h"
#include "Project_JPresentationBudgetSubsystem.generated.h"

class UActorComponent;
class UInstancedStaticMeshComponent;
class UStaticMesh;
class UProject_JWeaponPresentationComponent;
class UProject_JCombatPresentationComponent;
struct FProjectJPresentationBudgetStats
{
	uint64 Applied = 0, Coalesced = 0, Rejected = 0;
	uint64 BurstGroups = 0, BurstJoins = 0, BurstReleases = 0;
	uint64 Cancelled = 0, QueueVisits = 0;
	int32 Pending = 0, LastApplications = 0;
	uint64 Frame = MAX_uint64, ImmediateApplications = 0, ImmediateRejected = 0;
	uint64 RejectedInvalid = 0, RejectedFrameCap = 0, RejectedReserved = 0, RejectedSupporting = 0;
	int32 FrameApplications = 0, FrameVisits = 0, PeakFrameApplications = 0;
	// Queued apply time only. Immediate one-shots share the hard count, not this soft timer.
	double FrameQueueMilliseconds = 0;
	double LastMilliseconds = 0, MaxQueueMilliseconds = 0;
};

/** Shared world-local GT attempt budget for queued remote weapons/loops and immediate remote one-shots.
 * Credits reset only on a real engine frame change; not an active-emitter, load or GPU budget.
 * Local/viewed and authored exact-timing cue exceptions remain immediate. */
UCLASS()
class PROJECT_JCHARACTER_API UProject_JPresentationBudgetSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	static constexpr int32 MaxPending = 4096;
	static constexpr int32 MaxApplications = 4;
	bool Request(UProject_JWeaponPresentationComponent* Component, uint64 Revision);
	bool Request(UProject_JCombatPresentationComponent* Component, uint64 Revision);
	/** Acquire this instant or drop it; reserve one credit per pending owner. No refund or late replay. */
	bool TryAcquireOneShot(UProject_JCombatPresentationComponent* Component, bool bSupporting = false);
	// Caller owns the cue slot and timer. The world owns the shared render component.
	bool TryInstanceBurst(UStaticMesh* Mesh, const FTransform& Transform, float Duration, float Opacity,
		TWeakObjectPtr<UInstancedStaticMeshComponent>& OutGroup, FPrimitiveInstanceId& OutId);
	void ReleaseBurst(TWeakObjectPtr<UInstancedStaticMeshComponent>& Group, FPrimitiveInstanceId& Id);
	void Cancel(UProject_JWeaponPresentationComponent* Component);
	void Cancel(UProject_JCombatPresentationComponent* Component);
	const FProjectJPresentationBudgetStats& GetStats() const { return Stats; }
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override;
	virtual TStatId GetStatId() const override;
	virtual void OnWorldEndPlay(UWorld& World) override;
	virtual void Deinitialize() override;
protected:
	virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
private:
	struct FBurstBatch
	{
		TWeakObjectPtr<UInstancedStaticMeshComponent> Component;
		FInt64Vector Cell;
		FVector Parameters;
	};
	UPROPERTY(Transient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> ActiveBursts;
	TArray<FBurstBatch, TInlineAllocator<MaxApplications>> OpenBursts;
	uint64 BurstFrame = MAX_uint64;
	void ResetBursts();
	void RefreshFrameBudget();
	bool RequestComponent(UActorComponent* Component, uint64 Revision);
	void CancelComponent(UActorComponent* Component);
	// Identity survives GC without retaining the owner. Links live in the map so
	// cancellation frees capacity and removes the visit immediately, even mid-burst.
	using FOwnerKey = TObjectKey<UActorComponent>;
	struct FRequest { uint64 Revision; double QueuedAt; FOwnerKey Previous, Next; };
	bool Unlink(FOwnerKey Key, FRequest& Removed);
	TMap<FOwnerKey, FRequest> Requests;
	FOwnerKey Head, Tail;
	bool bStopped = false, bTicking = false;
	FProjectJPresentationBudgetStats Stats;
};
