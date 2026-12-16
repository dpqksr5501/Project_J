#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "Project_JVisualAssetSubsystem.generated.h"

struct FProjectJVisualAssetGroup;
struct FProjectJVisualAssetStats
{
	uint64 Accepted = 0, Rejected = 0, Loads = 0, Delivered = 0, Failed = 0;
	uint64 TimedOut = 0, BackoffRejected = 0, SkippedPrefetch = 0;
	int32 InFlight = 0, PeakInFlight = 0;
	int32 LastTickApplications = 0;
	int32 LastTickLeaseVisits = 0, LastTickLoadVisits = 0;
	uint64 ExecutedTicks = 0;
	double LastTickMilliseconds = 0;
};

/** Shared world-local visual loading. GT callbacks consume a bounded apply budget; a token pins the asset until Release. */
UCLASS()
class PROJECT_JCORE_API UProject_JVisualAssetSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	static constexpr int32 MaxGroups = 256;
	static constexpr int32 MaxLeases = 2048;
	static constexpr int32 MaxLeasesPerOwner = 64;
	static constexpr double RequestLifetimeSeconds = 30.0;
	static constexpr double FailureBackoffSeconds = 2.0;
	static constexpr int32 MaxLoadsInFlight = 16;
	static constexpr int32 MaxStartsPerTick = 4;
	static constexpr int32 MaxApplicationsPerTick = 8;
	static constexpr int32 MaxLeaseVisitsPerTick = 128;
	static constexpr double ApplyBudgetMilliseconds = 1.0;
	static constexpr double IdleSweepIntervalSeconds = 0.5;
	/** Zero means rejected. Accepted callbacks run once on GT, with null on failure.
	 * Preload uses an empty callback and retains its token until its consumer no longer needs the asset. */
	uint64 Request(UObject* Owner, FSoftObjectPath Path, TFunction<void(UObject*)> Apply = {},
		bool* bDeferredForCapacity = nullptr);
	/** Best-effort remote prewarming only. A live cue or owner always uses Request. */
	bool AllowRemotePrefetch(const FSoftObjectPath& Path);
	void Release(uint64 Token);
	int32 GetLeaseCount() const { return Leases.Num(); }
	int32 GetGroupCount() const { return GroupsByPath.Num(); }
	const FProjectJVisualAssetStats& GetStats() const { return Stats; }
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void OnWorldEndPlay(UWorld& World) override;
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override;
	virtual TStatId GetStatId() const override;
protected:
	virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FProjectJVisualPressureTest;
	friend class FProjectJSubsystemCallbackGCTest;
	friend class FProjectJVisualResidencyCommand;
	friend class FProjectJVisualLeaseChurnCommand;
	void ExpireForTest(uint64 Token);
	void AgeOrphanForTest(const FSoftObjectPath& Path);
#endif
	void Stop();
	void OnTearDown(UWorld* World);
	// The path index owns stable nodes. Only waiting groups have FIFO
	// links, and only issued requests need timeout / completion polling.
	TMap<FSoftObjectPath, TSharedPtr<FProjectJVisualAssetGroup>> GroupsByPath;
	FProjectJVisualAssetGroup* PendingFirst = nullptr;
	FProjectJVisualAssetGroup* PendingLast = nullptr;
	TArray<TSharedPtr<FProjectJVisualAssetGroup>, TInlineAllocator<MaxLoadsInFlight>> ActiveLoads;
	void BeginLoad(const TSharedPtr<FProjectJVisualAssetGroup>& Group, double Now);
	void UnlinkPending(FProjectJVisualAssetGroup& Group);
	struct FProjectJVisualAssetLease
	{
		uint64 Token = 0;
		uint64 PreviousToken = 0, NextToken = 0;
		TWeakObjectPtr<UObject> Owner;
		TObjectKey<UObject> OwnerKey;
		TSharedPtr<FProjectJVisualAssetGroup> Group;
		TFunction<void(UObject*)> Apply;
		bool bDelivered = false;
		double Deadline = 0;
	};
	TArray<FProjectJVisualAssetLease> Leases;
	// Tokens remain stable while swap removal keeps retirement work independent
	// of the other characters' resident and pending leases.
	TMap<uint64, int32> LeaseSlots;
	// Admission must not scan every other player's leases during an arrival burst.
	TMap<TObjectKey<UObject>, int32> OwnerLeaseCounts;
	TMap<FSoftObjectPath, double> FailedUntil;
	FDelegateHandle TearDownHandle;
	FProjectJVisualAssetStats Stats;
	uint64 NextToken = 0;
	// Non-owning token links preserve fair round-robin order independently of dense slots.
	uint64 LeaseCursorToken = 0;
	int32 PendingLeases = 0, IdleSweepRemaining = 0;
	double NextIdleSweep = 0;
	double NextOrphanExpiry = TNumericLimits<double>::Max();
	bool bGroupCleanupNeeded = false;
	bool bAccepting = false;
	bool bTicking = false;
};
