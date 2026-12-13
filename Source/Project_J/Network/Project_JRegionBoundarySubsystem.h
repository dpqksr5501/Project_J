#pragma once

#include "CoreMinimal.h"
#include "MMO/RegionBoundary.h"
#include "Subsystems/WorldSubsystem.h"
#include "Project_JRegionBoundarySubsystem.generated.h"

class FJsonObject;
class APawn;
class AProject_JWorldEncounter;

/** Anonymous public activity only. No actor handle, character ID, team, target or health crosses the client wire. */
USTRUCT()
struct FProject_JBoundaryMarker
{
	GENERATED_BODY()
	UPROPERTY() FVector Position = FVector::ZeroVector;
	UPROPERTY() uint8 Flags = 0; // Bit 0 = encounter NPC, bit 1 = combat.
};

UCLASS()
class UProject_JRegionBoundarySubsystem final : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	void SetBounds(FVector2D Min, FVector2D Max, int64 Generation);
	bool CanStayConnected(const FVector& P, const FVector& LastSafe, FGuid Character, int64 Epoch) const;
	bool CanRetainCombat(APawn* Pawn, const FVector& P, const FVector& LastSafe, FGuid Character, int64 Epoch);
	bool TryCombatRendezvous(APawn* Pawn, const FTransform& LastSafe, FGuid Character, int64 Epoch, FTransform& Out) const;
	bool CanCommitCombat(const AActor* Participant, FGuid Character, int64 Epoch) const;
	/** Demand only. AI and damage continue to require a real local target. */
	bool HasFieldInterest(const FVector& Origin, double Radius) const;
	void SetFieldActive(AProject_JWorldEncounter& Owner, bool bActive);
	virtual void Deinitialize() override;
private:
	friend class FProjectJBoundaryEncounterTest;
	bool bEngagement = false;
	struct FCombatHold
	{
		TWeakObjectPtr<APawn> Pawn;
		FVector Safe;
		int64 Epoch;
		double Until;
	};
	TMap<FGuid, FCombatHold> CombatHolds;
	bool HasLocalOpponent(const APawn* Pawn) const;
	TArray<TWeakObjectPtr<AProject_JWorldEncounter>> FieldOwners;
	// Owned by encounter activation, independent of which region is assigned
	// later. Never enumerate dormant world actors during boundary exchange.
	TSet<TWeakObjectPtr<AProject_JWorldEncounter>> ActiveFields;
	using FMarker = FProject_JBoundaryMarker;
	void Exchange();
	void Receive(const TSharedPtr<FJsonObject>& Response, double SentAt, int64 Sequence,
		const TArray<FVector>& LocalExclusions, bool bComplete);
	void SendVisible(const TArray<FMarker>& Markers, double Remaining);
	ProjectJ::MMO::Boundary::FRect Home;
	ProjectJ::MMO::Boundary::FGrant Grant;
	int64 Layout = -1;
	FGuid Incarnation;
	int64 NextSequence = 0;
	int64 InFlight = 0;
	int32 FirstViewer = 0;
	FTimerHandle Timer;
};
