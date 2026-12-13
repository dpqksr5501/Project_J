// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "GameFramework/GameModeBase.h"
#include "Project_JMMOTypes.h"
#include "MMO/Coordination.h"
#include "Inventory/Project_JPersistentEdit.h"
#include "World/Project_JDungeonInstanceSubsystem.h"
#include "Project_JGameMode.generated.h"

class AProject_JPlayerState;
class AProject_JPlayerCharacter;
class FJsonObject;
struct FProject_JQuestProgressInput;
struct FProject_JProfileDurableResult;

/**
 *  Simple GameMode for a third person game
 */
UCLASS(abstract, Config=Game)
class AProject_JGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	
	/** Constructor */
	AProject_JGameMode();

	virtual void InitGameState() override;
	virtual void BeginPlay() override;
	virtual void PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage) override;
	virtual FString InitNewPlayer(APlayerController* NewPlayerController, const FUniqueNetIdRepl& UniqueId, const FString& Options, const FString& Portal = TEXT("")) override;
	virtual void PostLogin(APlayerController* NewPlayer) override;
	virtual void HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer) override;
	virtual UClass* GetDefaultPawnClassForController_Implementation(AController* InController) override;
	virtual void Logout(AController* Exiting) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	/** Native trusted-server entry, never an RPC. The adapter must already have
	 * verified Account's principal before Begin, then verify character ownership
	 * before Complete(true). Prototype PostLogin identities do not imply this.
	 * Begin must precede asynchronous ownership verification. */
	bool BeginTrustedSession(APlayerController* Player, const FProject_JAccountId& Account,
		const FProject_JCharacterId& Character, ProjectJ::MMO::FServerSessionAttempt& OutAttempt);
	bool CompleteTrustedSession(const ProjectJ::MMO::FServerSessionAttempt& Attempt, bool bOwnershipVerified,
		ProjectJ::MMO::FServerSessionLease& OutLease);
	bool CancelTrustedSession(const ProjectJ::MMO::FServerSessionAttempt& Attempt);
	bool RevokeTrustedSession(AProject_JPlayerState* Player, const ProjectJ::MMO::FServerSessionLease& ExpectedLease);
	bool IsTrustedSessionCurrent(const AProject_JPlayerState* Player, const ProjectJ::MMO::FServerSessionLease& Lease) const;
	bool RedeemOnlineLogin(APlayerController* Player, FGuid Ticket);
	int64 GetOnlineEpoch(const AProject_JPlayerState* Player) const;
	bool SubmitOnlineCommerce(AProject_JPlayerState* Player, const TSharedRef<FJsonObject>& Body,
		FGuid Key, FGuid ListingItem, FProject_JPersistentCompletion Complete);
	bool HasOnlineSnapshotEdit(FGuid Character) const { return OnlineInventoryPending.Contains(Character); }
	void PublishRecoveredQuestProgress(FGuid Character, const FJsonObject& Snapshot) const;
	int32 GetOnlineChannelId() const { return OnlineChannelId; }
	FGuid GetOnlineIncarnation() const { return OnlineIncarnation; }
	bool OwnsEncounterLocation(const FVector& Location) const;
	void ObserveFrozenRegion(double SampledAt, int64 Layout);
	bool IsRegionCutPending() const { return PendingRegionCut.IsValid(); }
	struct FRegionCheckpointStats
	{
		int32 Pending = 0;
		int64 Confirmed = 0;
		int64 FailedAttempts = 0;
		int64 Abandoned = 0;
		int64 LastConfirmedUnixSeconds = 0;
		double OldestPendingSeconds = 0.;
	};
	FRegionCheckpointStats GetRegionCheckpointStats() const;
	bool IsRegionCheckpointBacklogged() const;
	bool HasPendingRegionCheckpoints() const { return !RegionWrites.IsEmpty() || !RegionFlights.IsEmpty(); }
	FName GetOnlineDungeonId() const { return OnlineDungeonId; }
	void NotifyServerDraining();
	bool IsServerDraining() const;
	bool HasOnlineChannelLease() const { return FPlatformTime::Seconds() < OnlineChannelLeaseDeadline; }
	bool SubmitOnlineInventoryEdit(AProject_JPlayerState* Player, const FProject_JPersistentEdit& Edit,
		FProject_JPersistentCompletion Complete = {}, TFunction<void(const FProject_JProfileDurableResult&)> OnDurable = {});
	/** Opt-in server policy: login waits without prototype identity/Pawn until a
	 * trusted adapter completes ownership verification. No verifier is supplied.
	 * After Complete, the adapter calls normal HandleStartingNewPlayer. */
	UPROPERTY(EditDefaultsOnly, Category="MMO|Session")
	bool bRequireTrustedSessions = false;
	/** Applied once during InitGameState, before login; clamped by NetDriver capacity (256 ready for source Iris). */
	UPROPERTY(Config, EditDefaultsOnly, Category="MMO|Session", meta=(ClampMin="1"))
	int32 MaxTrustedSessions = 256;
	/** Opt-in dungeon gate. A ticket is consumed only by the matching verified trusted session. */
	UPROPERTY(EditDefaultsOnly, Category="MMO|Dungeon")
	bool bRequireDungeonTicket = false;

protected:
	/** Selects the avatar from the server's committed progression on initial spawn and respawn. */
	UPROPERTY(EditDefaultsOnly, Category="MMO|Character")
	TMap<FName, TSubclassOf<AProject_JPlayerCharacter>> PlayerPawnClassesByJob;

	virtual FProject_JWorldInstanceId CreatePrototypeWorldInstanceId() const;
	virtual void AssignPrototypeIdentity(AProject_JPlayerState& ProjectPlayerState) const;

private:
	friend class AProject_JPlayerState;
	friend class FProjectJRegionCheckpointTest;
	friend class FProjectJBoundaryEncounterTest;
	void PlayerSessionEnded(AProject_JPlayerState* Player);
	struct FPendingSession
	{
		ProjectJ::MMO::FServerSessionAttempt Attempt;
		TWeakObjectPtr<APlayerController> Controller;
		TWeakObjectPtr<AProject_JPlayerState> State;
	};
	struct FBoundSession
	{
		ProjectJ::MMO::FServerSessionLease Lease;
		TWeakObjectPtr<APlayerController> Controller;
		TWeakObjectPtr<AProject_JPlayerState> State;
	};
	void RetireSession(const FBoundSession& Binding);
	bool IsSessionPlayer(const APlayerController* Player, const AProject_JPlayerState* State) const;
	bool CanBindSessionIdentity(const APlayerController* Player, const AProject_JPlayerState* State,
		const FGuid& Account, const FGuid& Character) const;
	ProjectJ::MMO::FServerSessionGate SessionGate;
	TMap<FGuid, FPendingSession> PendingSessions;
	TMap<FGuid, FBoundSession> BoundSessions;
	TMap<TWeakObjectPtr<APlayerController>, FProject_JDungeonJoinTicket> PendingDungeonTickets;
	struct FPendingDungeonReturn
	{
		FProject_JDungeonJoinTicket Ticket;
		FProject_JReturnAnchor Anchor;
	};
	TMap<TWeakObjectPtr<APlayerController>, FPendingDungeonReturn> PendingDungeonReturns;
	UPROPERTY(Config, EditDefaultsOnly, Category="MMO|Online")
	FString OnlineAdvertisedEndpoint;
	UPROPERTY(Config, EditDefaultsOnly, Category="MMO|Online", meta=(ClampMin="1"))
	int32 OnlineChannelId = 1;
	/** A dedicated worker advertises a single authored dungeon on this endpoint. */
	UPROPERTY(Config, EditDefaultsOnly, Category="MMO|Online")
	FName OnlineDungeonId;
	/** Requires a matching layout in pj_world_regions. Ordinary maps remain unpartitioned. */
	UPROPERTY(Config, EditDefaultsOnly, Category="MMO|Online")
	bool bOnlineRegionWorker = false;
	FGuid OnlineIncarnation;
	FTSTicker::FDelegateHandle OnlineHeartbeat;
	// Orders population snapshots and login dispatches within this worker incarnation.
	int64 OnlinePopulationSequence = 0;
	int64 LastAcceptedHeartbeat = 0;
	double NextOnlineHeartbeat = 0.;
	double LastHeartbeatDispatch = 0.;
	double OnlineChannelLeaseDeadline = 0.;
	struct FOnlineRegion
	{
		FVector2D Min = FVector2D::ZeroVector;
		FVector2D Max = FVector2D::ZeroVector;
		FTransform Spawn = FTransform::Identity;
		bool Contains(const FVector& Location) const;
	};
	struct FRegionPlayer
	{
		FGuid Character;
		int64 Epoch = 0;
		FTransform LastInside = FTransform::Identity;
		FTransform Checkpoint = FTransform::Identity;
		FTransform Confirmed = FTransform::Identity;
		bool bConfirmationUnknown = false;
		double NextCheckpointAt = 0.;
		FGuid Pending;
		double RetryAfter = 0.;
	};
	TOptional<FOnlineRegion> OnlineRegion;
	int64 RegionGeneration = -1;
	double NextRegionApproach = 0.;
	int32 FirstApproachPlayer = 0;
	void ObserveRegionApproach(const FRegionPlayer& Session, FVector Position, double Now);
	FGuid PendingRegionCut;
	TOptional<FOnlineRegion> RegionCutEnvelope;
	TSet<FGuid> RegionCutRecoveries;
	FGuid RegionProbeId;
	TOptional<FOnlineRegion> RegionProbeBounds;
	int32 RegionProbeLimit = 0;
	bool CanOfferRegionStrip(const FOnlineRegion& Current, const FOnlineRegion& Proposed);
	bool CanReleaseRegionRecoveries(const TSet<FGuid>& Candidates) const;
	bool CanHoldRegionCut(const FOnlineRegion& Current, const FOnlineRegion& Proposed,
		const TSet<const APawn*>* Releasing = nullptr) const;
	struct FCutDeparture
	{
		TWeakObjectPtr<APlayerController> Controller;
		TWeakObjectPtr<AProject_JPlayerState> State;
		TWeakObjectPtr<APawn> Pawn;
		FGuid Character;
		int64 Epoch;
		FTransform Position;
	};
	TArray<FCutDeparture> CutDepartures;
	bool BuildCutDeparturePlan(const FOnlineRegion& Current, const FOnlineRegion& Proposed, const TSet<FGuid>& Candidates,
		int32 Limit, TArray<FCutDeparture>& Plan);
	bool PrepareCutDepartures(const FOnlineRegion& Current, const FOnlineRegion& Proposed, const TSet<FGuid>& Candidates, int32 Limit);
	void CompleteCutDepartures(const FJsonObject* Reply);
	void WriteCutDepartures(FJsonObject& Body) const;
	TMap<TWeakObjectPtr<APlayerController>, FRegionPlayer> RegionPlayers;
	// A revoked pawn can still be referenced by Mover packets in flight until the
	// old connection closes. It must never return to the active region roster.
	struct FDepartingRegionPawn
	{
		TWeakObjectPtr<APawn> Pawn;
		double Deadline;
	};
	TMap<TWeakObjectPtr<APlayerController>, FDepartingRegionPawn> DepartingRegionPawns;
	void ReleaseDepartingPawn(TWeakObjectPtr<APlayerController> Controller);
	double NextRegionCheck = 0.;
	bool ReadRegionLease(const FJsonObject& Response);
	bool SpawnRegionPlayer(APlayerController* PC, const FJsonObject& Response, FGuid Character, int64 Epoch);
	void PollRegionPlayers();
	void PrepareRegionTravel(APlayerController* PC, const FTransform& Destination);
	void LeaveRegion(APlayerController* PC);
	void CancelRegionTransfer(const FRegionPlayer& Session);
	struct FRegionWrite
	{
		FGuid Key;
		int64 Epoch = 0;
		int64 Sequence = 0;
		FTransform Position = FTransform::Identity;
		double QueuedAt = 0.;
		double TryAt = 0.;
		int32 Attempts = 0;
	};
	// A newer final sample can supersede a periodic one while its HTTP
	// request still owns a transport slot. Only its own callback frees it.
	static constexpr int32 MaxRegionFlights = 16;
	struct FRegionFlight
	{
		FGuid Character;
		double QueuedAt;
		FVector Location;
	};
	TMap<FGuid, FRegionFlight> RegionFlights;
	// Only the latest location is relevant. This queue never replays across a worker restart.
	TMap<FGuid, FRegionWrite> RegionWrites;
	FRegionCheckpointStats RegionWriteStats;
	int64 RegionWriteSequence = 0;
	UPROPERTY(Config, EditDefaultsOnly, Category="MMO|Online", meta=(ClampMin="1", ClampMax="300"))
	float RegionCheckpointIntervalSeconds = 10.f;
	void QueueRegionCheckpoint(const FRegionPlayer& Session, bool bFinal);
	void PumpRegionCheckpoints(double Now);
	void CompleteRegionCheckpoint(FGuid Character, FGuid Key, const TSharedPtr<FJsonObject>& Reply);
	void FlushRegionCheckpoints();
	TSet<TWeakObjectPtr<APlayerController>> OnlineLoginPending;
	TMap<TWeakObjectPtr<const AProject_JPlayerState>, int64> OnlineEpochs;
	TMap<FGuid, TWeakObjectPtr<AProject_JPlayerState>> OnlineInventoryPending;
	void ReleaseOnlineSnapshotEdit(FGuid Character, TWeakObjectPtr<AProject_JPlayerState> Player);
	int32 ChannelCapacity = 0;
	void PublishOnlineHeartbeat();
	bool InstallOnlineLogin(APlayerController* Player, const FJsonObject& Response);
	bool SubmitOnlineSnapshotEdit(AProject_JPlayerState* Player, FName Route, const TSharedRef<FJsonObject>& Body, FGuid Key,
		FProject_JPersistentCompletion Complete, TFunction<void(const FProject_JProfileDurableResult&)> OnDurable = {});
	bool SubmitOnlineQuestProgress(AProject_JPlayerState* Player, TConstArrayView<FProject_JQuestProgressInput> Inputs);
	bool bSessionsClosing = false;
};



