#pragma once
#include "CoreMinimal.h"
#include "Optimization/Project_JTargetSpatialSnapshot.h"
#include "Subsystems/WorldSubsystem.h"
#include "Project_JChatRoutingSubsystem.generated.h"

class FJsonObject;
class AProject_JGameMode;
enum class EProject_JChatChannel : uint8;

/** One local position snapshot per active chat frame and one optional relay reader per world. */
UCLASS()
class UProject_JChatRoutingSubsystem final : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	static constexpr double LocalRadius = 3500.;
	bool GatherLocal(FVector Origin, TArray<FGuid>& Out);
	void StartRelay();
	bool IsRelayActive() const { return PollTimer.IsValid(); }
	bool Publish(FGuid Sender, int64 Epoch, EProject_JChatChannel Channel, FGuid Target, const FString& Message,
		bool bByMembership = false, int64 PartyRevision = 0);
	virtual void Deinitialize() override;
private:
	void Poll();
	void Deliver(const TSharedPtr<FJsonObject>& Response, FGuid Worker);
	FTimerHandle PollTimer;
	bool bReceiving = false;
	int32 PendingSends = 0;
	double RetryAt = 0.;
	double Backoff = .25;
	uint64 SnapshotFrame = MAX_uint64;
	bool bReady = false;
	TArray<FGuid> Characters;
	ProjectJ::TargetScoring::FTargetSpatialSnapshot Positions;
};
