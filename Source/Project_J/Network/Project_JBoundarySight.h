#pragma once

#include "Algo/BinarySearch.h"
#include "Network/Project_JRegionBoundarySubsystem.h"

namespace ProjectJ::BoundaryExchange
{
	// A single immutable marker view belongs to one successful exchange.
	// Limit the candidate search to the wider axis, then test the 3D sphere.
	class FSightIndex
	{
		using FMarker = FProject_JBoundaryMarker;
		static constexpr int32 Limit = MMO::Boundary::MaxVisible;
		TConstArrayView<FMarker> Markers;
		int32 Axis = 0;
		TArray<int32, TInlineAllocator<MMO::Boundary::MaxSamples>> Ordered;

	public:
		static constexpr int32 Budget = 96;
		static int32 Share(int32 Left, int32 Viewers)
		{
			return Left > 0 && Viewers > 0 ? FMath::Min(Limit, FMath::DivideAndRoundUp(Left, Viewers)) : 0;
		}

		explicit FSightIndex(TConstArrayView<FMarker> In) : Markers(In)
		{
			Ordered.Reserve(In.Num());
			FBox Bounds(ForceInit);
			for (int32 I = 0; I < In.Num(); ++I)
			{
				if (In[I].Position.ContainsNaN() || In[I].Flags > 3) continue;
				Ordered.Add(I);
				Bounds += In[I].Position;
			}
			if (Ordered.IsEmpty()) return;
			Axis = Bounds.GetSize().Y > Bounds.GetSize().X ? 1 : 0;
			Ordered.Sort([this](int32 A, int32 B) { return Markers[A].Position[Axis] < Markers[B].Position[Axis]; });
		}

		// A blocked nearest target must not consume a viewer's only slot
		// forever. Resume after a miss, return to the nearest on success.
		int32 Select(const FVector& Eye, int32 Quota, uint8& Resume, TArray<FMarker>& Visible,
			TFunctionRef<bool(const FVector&)> Clear) const
		{
			Visible.Reset();
			if (Quota <= 0 || Eye.ContainsNaN()) return 0;
			constexpr double Radius = MMO::Boundary::DisplayRadius;
			const auto Delta = [&](int32 I) { return Markers[I].Position[Axis] - Eye[Axis]; };
			const int32 Start = Algo::LowerBoundBy(Ordered, -Radius, Delta);
			const FVector Offset(0., 0., 40.);
			struct FEntry { double D2; int32 Id; };
			const auto Farther = [](const FEntry& A, const FEntry& B)
			{
				return A.D2 == B.D2 ? A.Id > B.Id : A.D2 > B.D2;
			};
			TArray<FEntry, TInlineAllocator<Limit>> Best;
			for (int32 I = Start; I < Ordered.Num() && Delta(Ordered[I]) <= Radius; ++I)
			{
				const int32 Id = Ordered[I];
				const double Dist = FVector::DistSquared(Eye, Markers[Id].Position + Offset);
				if (Dist > Radius * Radius) continue;
				const FEntry Entry{Dist, Id};
				if (Best.Num() == Limit)
				{
					if (!Farther(Best.HeapTop(), Entry)) continue;
					Best.HeapPopDiscard(Farther, EAllowShrinking::No);
				}
				Best.HeapPush(Entry, Farther);
			}
			if (Resume >= Best.Num()) Resume = 0;
			if (Best.IsEmpty()) return 0;
			Best.Sort([Farther](const FEntry& A, const FEntry& B) { return Farther(B, A); });
			const int32 Traces = FMath::Min(Quota, Best.Num());
			for (int32 I = 0; I < Traces; ++I)
			{
				const FMarker& Marker = Markers[Best[(Resume + I) % Best.Num()].Id];
				if (!Clear(Marker.Position + Offset)) continue;
				auto& Out = Visible.Add_GetRef(Marker);
				Out.Position = Marker.Position.GridSnap(100.);
			}
			Resume = Visible.IsEmpty() ? static_cast<uint8>((Resume + Traces) % Best.Num()) : 0;
			return Traces;
		}
	};
}
