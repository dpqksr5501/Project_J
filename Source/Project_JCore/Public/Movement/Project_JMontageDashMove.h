#pragma once

#include "DefaultMovementSet/LayeredMoves/AnimRootMotionLayeredMove.h"
#include "Project_JMontageDashMove.generated.h"

/** A grounded montage dash with independent travel direction and a locomotion handoff. */
USTRUCT()
struct PROJECT_JCORE_API FProject_JMontageDashMove : public FLayeredMove_AnimRootMotion
{
    GENERATED_BODY()

    FProject_JMontageDashMove();

    UPROPERTY()
    FVector TravelDirection = FVector::ForwardVector;

    /** Only for a committed strike. A regular dodge faces travel and returns to gait. */
    UPROPERTY()
    float StrikeLimitCm = -1.f;

    UPROPERTY()
    float StrikeFacingYaw = 0.f;

    /** A blocked strike with zero remaining reach still owns its attack pose. */
    bool IsCommittedStrike() const { return StrikeLimitCm >= 0.f; }

    /** Read by the authority after simulation. Never serialized or supplied by input. */
    FVector AcceptedStrike(const FVector& Actual, const FMoverTimeStep& Step) const;
    bool GenerateMove(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep,
        const UMoverComponent* Mover, UMoverBlackboard* Blackboard, FProposedMove& OutMove) override;
    FLayeredMoveBase* Clone() const override;
    void NetSerialize(FArchive& Ar) override;
    UScriptStruct* GetScriptStruct() const override;

private:
    double ProposalTimeMs = -1.;
    double ProposedStrikeCm = 0.;
};

template<>
struct TStructOpsTypeTraits<FProject_JMontageDashMove> : TStructOpsTypeTraitsBase2<FProject_JMontageDashMove>
{
    enum { WithCopy = true };
};
