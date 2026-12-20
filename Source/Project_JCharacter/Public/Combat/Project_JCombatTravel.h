#pragma once

#include "CoreMinimal.h"

/** Two adjacent movements in a single combo. Local prediction and authority each
 * derive this from their own accepted transforms. Never accept a client path. */
struct FProject_JCombatTravel
{
    FVector Origin = FVector::ZeroVector;
    FVector Facing = FVector::ZeroVector;
    FVector Axis = FVector::ZeroVector;
    FVector PreviousAxis = FVector::ZeroVector;
    double Length = 0.;
    // Owner prediction only. The previous leg can finish reconciling after
    // the local montage has already opened an orthogonal continuation.
    double PendingPreviousCm = 0.;
    FName Group;
    uint8 Consecutive = 0;

    bool HasMoved(const FVector& Here) const
    {
        const FVector Delta = Here - Origin;
        const double Along = Delta.Dot(Axis);
        if (Length < 60. || Along < 60. || Along > Length + 85. || FMath::Abs(Delta.Z) > 220.) return false;
        FVector Drift = Delta - Axis * Along;
        if (PendingPreviousCm > 0.)
        {
            Drift -= PreviousAxis * FMath::Clamp(Drift.Dot(PreviousAxis), 0., PendingPreviousCm);
        }
        return Drift.SizeSquared2D() <= FMath::Square(65.);
    }

    bool HasRightAngle(const FVector& Here) const
    {
        // Small tolerance for camera quantization. Facing changes without travel don't qualify.
        return !PreviousAxis.IsNearlyZero() && HasMoved(Here) && FMath::Abs(PreviousAxis.Dot(Axis)) <= .035;
    }

    bool Allows(FName NextGroup, uint8 Limit) const
    {
        return NextGroup.IsNone() || NextGroup != Group || Consecutive < Limit;
    }

    void Begin(const FVector& Here, const FVector& Forward, const FVector2D& LocalCm, FName NewGroup,
        double TravelLimit = -1., bool bPredictingOwner = false)
    {
        PreviousAxis = HasMoved(Here) ? Axis : FVector::ZeroVector;
        const double Remaining = Length - (Here - Origin).Dot(PreviousAxis);
        Origin = Here;
        Facing = Forward.GetSafeNormal2D();
        Length = TravelLimit >= 0. ? FMath::Min(TravelLimit, LocalCm.Size()) : LocalCm.Size();
        Axis = (Facing * LocalCm.X + FVector::CrossProduct(FVector::UpVector, Facing) * LocalCm.Y).GetSafeNormal2D();
        // Only the unused distance in the original, collision-limited direction can
        // arrive late. No extra forward length, reverse motion or allowance on authority.
        PendingPreviousCm = bPredictingOwner && !PreviousAxis.IsNearlyZero() && FMath::Abs(PreviousAxis.Dot(Axis)) <= .035
            ? FMath::Max(0., Remaining) : 0.;
        Consecutive = NewGroup.IsNone() ? 0 : Group == NewGroup ? FMath::Min(255, Consecutive + 1) : 1;
        Group = NewGroup;
    }

    static double ReturnLength(const FTransform& Pivot, const FVector& Here, double Limit)
    {
        const FVector Local = Pivot.InverseTransformPositionNoScale(Here);
        if (Local.X < 2. || Local.X > Limit + 90. || FMath::Abs(Local.Y) > 55. || FMath::Abs(Local.Z) > 110.) return 0.;
        return FMath::Min(Limit, Local.X);
    }
};
