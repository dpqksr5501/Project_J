#pragma once
#include "CoreMinimal.h"

/** Captured once on the game thread. Four consecutive observers share an XYZ
 * block; no actor access, gathering or precision conversion in the query loop. */
struct PROJECT_JCHARACTER_API FProjectJNPCObserverSnapshot
{
	void Reset() { Blocks.Reset(); Count = 0; }
	int32 Num() const { return Count; }
	void Add(const FVector& Position)
	{
		const int32 Lane = Count & 3;
		if (!Lane) Blocks.AddUninitialized();
		FBlock& Block = Blocks.Last();
		Block.X[Lane] = Position.X;
		Block.Y[Lane] = Position.Y;
		Block.Z[Lane] = Position.Z;
		++Count;
	}
	double NearestSquared(const FVector& Origin) const;
	/** May return any distance strictly inside the promotion radius. Outside it the
	 * nearest distance stays exact, including equality at the demotion boundary. */
	double DistanceForLOD(const FVector& Origin, double PromoteSquared) const;
private:
	template<bool bEarlyOut> double Query(const FVector& Origin, double PromoteSquared) const;
	struct FBlock { double X[4], Y[4], Z[4]; };
	TArray<FBlock> Blocks;
	int32 Count = 0;
};
