#pragma once

#include "CoreMinimal.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectFilter.h"
#include "Project_JCrowdDensityNetObjectFilter.generated.h"

class AActor;
class APawn;
class UWorld;
class UNetConnection;
class UObjectReplicationBridge;
class UReplicationSystem;

/** Pure candidate representation for deterministic crowd-density culling (shared by Iris and unit tests). */
struct PROJECT_JCHARACTER_API FProject_JCrowdDensityCandidate
{
	uint32 ObjectId = 0;
	FVector Location = FVector::ZeroVector;
	double MaxCullDistanceSq = 12000.0 * 12000.0;
	float CombatWeight = 1.0f;
	bool bAlwaysExempt = false;
	bool bDirectThreat = false;
};

struct FProject_JCrowdDensitySelectionCounts
{
	int32 Exempt = 0;
	int32 OutsideDistance = 0;
	int32 OverCap = 0;
};

struct PROJECT_JCHARACTER_API FProject_JCrowdDensityStats
{
	int32 TrackedObjects = 0;
	int32 EffectiveCap = 60;
	int64 LastPassAllowedPairs = 0;
	int64 LastPassCulledPairs = 0;
	int64 LastPassExemptPairs = 0;
	int64 LastPassOverCapPairs = 0;
	int64 LastPassVisitedPairs = 0;
	int64 ImpactSelections = 0;
	int64 ImpactRecipients = 0;
	int64 ImpactProtectedRecipients = 0;
	int64 ImpactRankBuilds = 0;
	int64 ImpactRankCandidates = 0;
	int64 ImpactRankExtractions = 0;
	int64 ImpactOptionalSkipped = 0;
};

/** The caller adds protected owners and party members first. */
using FProjectJImpactRecipients = TArray<uint32, TInlineAllocator<48>>;

/**
 * Pure Top-K crowd-density budget solver with hysteresis retention.
 * Caps selected in-range non-exempt actors per viewer. The broad phase must include every exemption.
 */
struct PROJECT_JCHARACTER_API FProject_JCrowdDensityBudgetSolver
{
	static void EvaluateForViewer(
		const FVector& ViewerLocation,
		TConstArrayView<FProject_JCrowdDensityCandidate> Candidates,
		const TSet<uint32>& PreviouslyAllowed,
		int32 MaxNonExemptAllowed,
		float HysteresisBonus,
		TSet<uint32>& OutAllowed,
		int32& OutCulledCount,
		FProject_JCrowdDensitySelectionCounts* OutCounts = nullptr);
};

UCLASS(Transient, Config = Engine)
class PROJECT_JCHARACTER_API UProject_JCrowdDensityNetObjectFilterConfig : public UNetObjectFilterConfig
{
	GENERATED_BODY()

public:
	UPROPERTY(Config)
	int32 DefaultMaxVisibleRemoteActors = 60;

	UPROPERTY(Config)
	float DefaultMaxDistanceCm = 12000.0f;

	UPROPERTY(Config)
	float HysteresisRetentionBonus = 1.35f;
};

/**
 * Production UE 5.8 Iris UNetObjectFilter implementing spatial distance culling +
 * per-connection dynamic Top-K crowd density capping coupled to UProject_JServerLoadGovernorSubsystem.
 */
UCLASS()
class PROJECT_JCHARACTER_API UProject_JCrowdDensityNetObjectFilter : public UNetObjectFilter
{
	GENERATED_BODY()

public:
	static const FName FilterName_CrowdDensity;

	static bool IsCrowdDensityFilterEnabled();
	static int32 GetConfiguredBaseCrowdCap();
	static bool AssignActorToCrowdFilter(AActor* TargetActor);
	static FProject_JCrowdDensityStats GetLatestStats(const UWorld* World);

	void RegisterTrackedActor(UE::Net::FNetRefHandle Handle, AActor* Actor);
	bool TracksActor(uint32 Index, const AActor* Actor) const;
	const AActor* GetActiveParticipant(uint32 Index, const APawn* Viewer, bool& bTargetingViewer) const;
	/** Same-pass selection shared by Pawn and PlayerState regardless of Iris filter order. */
	const TSet<uint32>* GetPassSelection(const FNetObjectFilteringParams& Params);
	/** Last completed pass only. A false result requires normal GAS multicast. */
	bool AppendNearbyImpactRecipients(AActor* Source, int32 Limit, FProjectJImpactRecipients& Recipients);

protected:
	virtual void OnInit(const FNetObjectFilterInitParams& Params) override;
	virtual void OnDeinit() override;
	virtual void OnMaxInternalNetRefIndexIncreased(UE::Net::FInternalNetRefIndex NewMaxInternalIndex) override;
	virtual void AddConnection(uint32 ConnectionId) override;
	virtual void RemoveConnection(uint32 ConnectionId) override;
	virtual bool AddObject(UE::Net::FInternalNetRefIndex ObjectIndex, FNetObjectFilterAddObjectParams& Params) override;
	virtual void RemoveObject(UE::Net::FInternalNetRefIndex ObjectIndex, const FNetObjectFilteringInfo& Info) override;
	virtual void PreFilter(FNetObjectPreFilteringParams& Params) override;
	virtual void Filter(FNetObjectFilteringParams& Params) override;
	virtual void PostFilter(FNetObjectPostFilteringParams& Params) override;

private:
	friend class FProjectJGovernorAndCrowdDensity500Test;
	friend class FProjectJCrowdAudienceTransitionTest;
	struct FPreFilteredActor
	{
		UE::Net::FInternalNetRefIndex ObjectIndex = UE::Net::InvalidInternalNetRefIndex;
		TWeakObjectPtr<AActor> Actor;
		FIntPoint Cell = FIntPoint::ZeroValue;
		FVector Location = FVector::ZeroVector;
		double MaxCullDistSq = 12000.0 * 12000.0;
		float CombatWeight = 1.0f;
		FName PartyId;
		FName GuildId;
		TWeakObjectPtr<UNetConnection> OwnerConnection;
		TWeakObjectPtr<AActor> AttackTarget;
		bool bIsBoss = false;
		bool bAlwaysRelevant = false;
		bool bOnlyRelevantToOwner = false;
	};

	UPROPERTY(Transient)
	TObjectPtr<UReplicationSystem> ReplicationSystem;

	UPROPERTY(Transient)
	TObjectPtr<UObjectReplicationBridge> Bridge;

	UPROPERTY(Transient)
	TObjectPtr<UProject_JCrowdDensityNetObjectFilterConfig> FilterConfig;

	TMap<UE::Net::FInternalNetRefIndex, TWeakObjectPtr<AActor>> TrackedActors;
	TArray<FPreFilteredActor> FrameActors;
	TMap<uint32, int32> FrameActorIndices;
	// Each frame index is in one cell and zero or more distance-independent lists.
	TMultiMap<FIntPoint, int32> Cells;
	TMultiMap<FName, int32> Parties, Guilds;
	TMultiMap<TWeakObjectPtr<UNetConnection>, int32> Owners;
	TMap<TWeakObjectPtr<AActor>, int32> ActorIndices;
	TArray<int32> GlobalExemptions;
	TBitArray<> Visited;
	double CellSize = 0;
	FIntPoint CellMin, CellMax;
	struct FViewer
	{
		TWeakObjectPtr<UNetConnection> Connection;
		FVector Position;
		uint32 Id;
	};
	TArray<FViewer> Viewers;
	// One budget per live connection, shared by all emitters and filter passes.
	struct FImpactBudget
	{
		uint64 Frame = MAX_uint64;
		int32 Used = 0;

		bool TryReserve(uint64 Now, int32 Limit, bool bReady, int32 BytesPerSecond, int32 NetSpeed)
		{
			if (Limit <= 0) return true;
			if (!bReady || (NetSpeed > 0 && BytesPerSecond >= FMath::Min(75000, NetSpeed - NetSpeed / 4))) return false;
			if (Now != Frame) { Frame = Now; Used = 0; }
			if (Used >= Limit) return false;
			++Used;
			return true;
		}
	};
	TArray<FImpactBudget> ImpactBudgets;
	TMultiMap<FIntPoint, int32> ViewerCells;
	struct FImpactRanking
	{
		struct FCandidate
		{
			double DistanceSquared;
			uint32 ConnectionId;
			int32 ViewerIndex;
			bool operator<(const FCandidate& Other) const
			{
				return DistanceSquared == Other.DistanceSquared ? ConnectionId < Other.ConnectionId :
					DistanceSquared < Other.DistanceSquared;
			}
		};
		FVector Origin = FVector::ZeroVector;
		TArray<FCandidate> Pending;
		TArray<int32> Prefix;
		int32 Num() const { return Pending.Num() + Prefix.Num(); }
	};
	TMap<uint32, FImpactRanking> ImpactViewers;
	uint64 FeedbackFrame = MAX_uint64;
	double ViewerCellSize = 0;
	void RankImpactViewers(uint32 ObjectIndex, FVector Origin, double Radius, FImpactRanking& Ranking);
	enum class EImpactDecision : uint8 { Stale, Admit, Skip };
	void AppendImpactViewers(FImpactRanking& Ranking, int32 Limit, FProjectJImpactRecipients& Recipients,
		TFunctionRef<EImpactDecision(const FViewer&)> Select);
	void BuildCandidateIndex(double MaxDistance);
	void PopulateCandidateBuckets();
	template <typename TConsumer>
	void VisitCandidates(const FVector& Location, APawn* ViewerPawn, UNetConnection* Connection,
		FName ViewerPartyId, FName ViewerGuildId, TConsumer&& Consume);
	int32 SelectCandidates(const FVector& Location, APawn* ViewerPawn, UNetConnection* Connection,
		FName ViewerPartyId, FName ViewerGuildId, const TSet<uint32>& Previous, float Hysteresis,
		FProject_JCrowdDensitySelectionCounts& Counts, bool bTrace);
#if WITH_DEV_AUTOMATION_TESTS
	void GatherCandidates(const FVector& Location, APawn* ViewerPawn, UNetConnection* Connection,
		FName ViewerPartyId, FName ViewerGuildId);
#endif
	TBitArray<> SelectionReady;
	TArray<TSet<uint32>> PreviousAllowedByConnection;
	TArray<FProject_JCrowdDensityCandidate> ScratchCandidates;
	TSet<uint32> ScratchAllowed;

	FProject_JCrowdDensityStats LatestStats;
	int32 ActiveEffectiveCap = 60;
	int64 PassAllowedPairs = 0;
	int64 PassCulledPairs = 0;
	int64 PassExemptPairs = 0;
	int64 PassOverCapPairs = 0;
	int64 PassVisitedPairs = 0;
};
