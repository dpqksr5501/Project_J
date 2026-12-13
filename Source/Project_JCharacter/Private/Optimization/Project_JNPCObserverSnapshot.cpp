#include "Optimization/Project_JNPCObserverSnapshot.h"
#include "Math/VectorRegister.h"

double FProjectJNPCObserverSnapshot::NearestSquared(const FVector& Origin) const
{
	return Query<false>(Origin, 0.);
}

double FProjectJNPCObserverSnapshot::DistanceForLOD(const FVector& Origin, double PromoteSquared) const
{
	return Query<true>(Origin, PromoteSquared);
}

template<bool bEarlyOut>
double FProjectJNPCObserverSnapshot::Query(const FVector& Origin, double PromoteSquared) const
{
	double Best = TNumericLimits<double>::Max();
	int32 Start = 0;
	// For a small party the scalar loop avoids setup and horizontal reduction.
	if (Count >= 16)
	{
		const auto X = VectorLoadDouble1(&Origin.X);
		const auto Y = VectorLoadDouble1(&Origin.Y);
		const auto Z = VectorLoadDouble1(&Origin.Z);
		auto Minima = VectorLoadDouble1(&Best);
		for (int32 Index = 0; Index < Count / 4; ++Index)
		{
			const FBlock& Block = Blocks[Index];
			const auto DX = VectorSubtract(X, VectorLoad(Block.X));
			const auto DY = VectorSubtract(Y, VectorLoad(Block.Y));
			const auto DZ = VectorSubtract(Z, VectorLoad(Block.Z));
			const auto XY = VectorAdd(VectorMultiply(DX, DX), VectorMultiply(DY, DY));
			Minima = VectorMin(Minima, VectorAdd(XY, VectorMultiply(DZ, DZ)));
			if constexpr (bEarlyOut)
			{
				if (VectorAnyGreaterThan(VectorLoadDouble1(&PromoteSquared), Minima)) break;
			}
		}
		double Lanes[4];
		VectorStore(Minima, Lanes);
		Best = FMath::Min(FMath::Min(Lanes[0], Lanes[1]), FMath::Min(Lanes[2], Lanes[3]));
		if constexpr (bEarlyOut)
		{
			if (Best < PromoteSquared) return Best;
		}
		Start = Count & ~3;
	}
	for (int32 Index = Start; Index < Count; ++Index)
	{
		const FBlock& Block = Blocks[Index / 4];
		const int32 I = Index & 3;
		Best = FMath::Min(Best, FVector::DistSquared(Origin, FVector(Block.X[I], Block.Y[I], Block.Z[I])));
		if constexpr (bEarlyOut)
		{
			if (Best < PromoteSquared) break;
		}
	}
	return Best;
}
