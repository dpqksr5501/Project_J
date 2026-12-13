#pragma once

#include "CoreMinimal.h"
#include "Algo/BinarySearch.h"

namespace ProjectJ::MMO::Boundary
{
	// Centimetres. This is permission to retain the current session briefly
	// past a shared edge, never a new world/encounter ownership rectangle.
	inline constexpr double Depth = 250.;
	inline constexpr double MaxExcursion = 650.;
	inline constexpr double SampleBand = 3000.;
	inline constexpr double DisplayRadius = 2000.;
	inline constexpr double ExclusionRadius = 750.;
	// Ordinary field NPCs wake on their home worker before ticket travel.
	// Contacts are positions only. They must never enter a target/aggro list.
	inline constexpr double EncounterRadius = 1500.;
	inline constexpr int32 MaxArrivals = 64;
	inline constexpr int32 MaxSamples = 96;
	inline constexpr int32 MaxNeighbors = 8;
	inline constexpr int32 MaxVisible = 12;

	struct FRect
	{
		FVector2D Min = FVector2D::ZeroVector;
		FVector2D Max = FVector2D::ZeroVector;

		bool Valid() const
		{
			return !Min.ContainsNaN() && !Max.ContainsNaN() && Min.X < Max.X && Min.Y < Max.Y;
		}

		bool Contains(const FVector& P) const
		{
			return P.X >= Min.X && P.Y >= Min.Y && P.X < Max.X && P.Y < Max.Y;
		}

		bool NearEdge(const FVector& P) const
		{
			return !P.ContainsNaN() && P.X >= Min.X - Depth && P.X < Max.X + Depth &&
				P.Y >= Min.Y - Depth && P.Y < Max.Y + Depth &&
				(P.X - Min.X <= SampleBand || Max.X - P.X <= SampleBand ||
				 P.Y - Min.Y <= SampleBand || Max.Y - P.Y <= SampleBand);
		}

		bool Allows(const FRect& Other, FVector P, FVector LastSafe) const
		{
			if (!Valid() || !Other.Valid() || P.ContainsNaN() || LastSafe.ContainsNaN() ||
				!Contains(LastSafe) || Contains(P) || !Other.Contains(P) ||
				FVector::DistSquared(P, LastSafe) > FMath::Square(MaxExcursion)) return false;
			// Both samples project onto the same shared span. Disallow corner
			// cutting, gaps, jumping over a third worker and unbounded travel.
			if (P.Y >= Min.Y && P.Y < Max.Y && LastSafe.Y >= Other.Min.Y && LastSafe.Y < Other.Max.Y)
				return (Max.X == Other.Min.X && P.X - Max.X < Depth) ||
					(Min.X == Other.Max.X && Min.X - P.X <= Depth);
			if (P.X >= Min.X && P.X < Max.X && LastSafe.X >= Other.Min.X && LastSafe.X < Other.Max.X)
				return (Max.Y == Other.Min.Y && P.Y - Max.Y < Depth) ||
					(Min.Y == Other.Max.Y && Min.Y - P.Y <= Depth);
			return false;
		}
	};

	// One immutable contact per observation. Combat, ordinary crossings and
	// NPC wake-up have different predicates and lifetimes, not separate copies.
	class FContacts
	{
		enum class EKind : uint8 { Local, Remote, RemoteNPC };
		struct FPoint
		{
			FVector Location;
			double WakeUntil;
			EKind Kind;
		};
		TArray<FPoint> Points;
		int32 Axis = INDEX_NONE;
		double LastWake = -DBL_MAX;
		bool bInvalid = false;
		bool CanAppend(const FVector& P)
		{
			bInvalid |= P.ContainsNaN() || Points.Num() >= MaxSamples * (MaxNeighbors + 1) + MaxArrivals;
			return !bInvalid;
		}

		template<typename Predicate>
		bool Any(const FVector& Origin, double Radius, Predicate Match) const
		{
			if (Axis == INDEX_NONE) return Points.ContainsByPredicate(Match);
			// Compare signed deltas to include both exact radius boundaries.
			const auto Delta = [&](const FPoint& Point) { return Point.Location[Axis] - Origin[Axis]; };
			for (int32 I = Algo::LowerBoundBy(Points, -Radius, Delta);
				I < Points.Num() && Delta(Points[I]) <= Radius; ++I)
				if (Match(Points[I])) return true;
			return false;
		}

	public:
		bool IsEmpty() const { return Points.IsEmpty(); }
		void AddLocal(const FVector& P)
		{
			Axis = INDEX_NONE;
			if (CanAppend(P)) Points.Add({P, -DBL_MAX, EKind::Local});
		}
		void Observe(const FVector& Location, uint8 Flags, double Deadline, bool bComplete = true)
		{
			// Incomplete peer frames still block crossing, but cannot wake AI.
			// An NPC must never feed demand back into another region.
			if (!CanAppend(Location)) return;
			const bool bWake = bComplete && (Flags == 0 || Flags == 2) && FMath::IsFinite(Deadline);
			const auto Kind = bComplete && (Flags & 1) ? EKind::RemoteNPC : EKind::Remote;
			Axis = INDEX_NONE;
			Points.Add({Location, bWake ? Deadline : -DBL_MAX, Kind});
			if (bWake) LastWake = FMath::Max(LastWake, Deadline);
		}

		void Prepare()
		{
			// Counts are bounded by the exchange (local + arrivals + each peer).
			// Avoid sorting small batches. Vertical seams usually span Y.
			if (Points.Num() < 32 || Axis != INDEX_NONE) return;
			FBox Bounds(ForceInit);
			for (const auto& Point : Points) Bounds += Point.Location;
			Axis = Bounds.GetSize().Y > Bounds.GetSize().X ? 1 : 0;
			Points.Sort([this](const FPoint& A, const FPoint& B)
				{ return A.Location[Axis] < B.Location[Axis]; });
		}

		bool Blocks(const FVector& P, bool bLocalCombat) const
		{
			if (bInvalid || P.ContainsNaN()) return true;
			return Any(P, bLocalCombat ? ExclusionRadius : EncounterRadius, [&](const FPoint& Point)
			{
				if (bLocalCombat && Point.Kind == EKind::Local) return false;
				if (FVector::DistSquared2D(P, Point.Location) <= FMath::Square(ExclusionRadius)) return true;
				return !bLocalCombat && Point.Kind == EKind::RemoteNPC &&
					FVector::DistSquared(P, Point.Location) <= FMath::Square(EncounterRadius);
			});
		}

		bool IsNearby(const FRect& Home, const FVector& Origin, double Radius, double Now) const
		{
			if (bInvalid || !(Now < LastWake) || !Home.Contains(Origin) || !Home.NearEdge(Origin) || !FMath::IsFinite(Now) ||
				!FMath::IsFinite(Radius) || Radius <= 0.) return false;
			const double Limit = FMath::Min(Radius, EncounterRadius);
			return Any(Origin, Limit, [&](const FPoint& Point)
			{
				return Now < Point.WakeUntil && FVector::DistSquared(Point.Location, Origin) <= FMath::Square(Limit);
			});
		}
	};

	struct FGrant
	{
		struct FMeeting
		{
			FVector Point;
			double Deadline;
		};
		bool bEngagement = false;
		TMap<FGuid, FMeeting> Meetings;
		FContacts Contacts;
		double Until = 0.;
		TMap<FGuid, int64> Sessions;
		TArray<FRect> Neighbors;

		bool IsCurrent(FGuid Character, int64 Epoch, double Now) const
		{
			return Now < Until && FMath::IsFinite(Now) && Epoch > 0 && Sessions.FindRef(Character) == Epoch;
		}

		// A local real fight may continue only on its original worker and only
		// through an otherwise empty edge, with a fresh peer frame.
		bool AllowsCombat(const FRect& Home, const FVector& P, const FVector& LastSafe, FGuid Character,
			int64 Epoch, double Now) const
		{
			return bEngagement && IsCurrent(Character, Epoch, Now) &&
				!Contacts.Blocks(P, true) &&
				Neighbors.ContainsByPredicate([&](const FRect& Neighbor) { return Home.Allows(Neighbor, P, LastSafe); });
		}

		// Only a real advance toward the same shared edge may request travel.
		// Never project toward a remote actor or outside the player's motion.
		bool ProjectMeeting(const FRect& Home, FVector P, FVector Previous, FGuid Character,
			int64 Epoch, double Now, FVector& Out) const
		{
			const FMeeting* Match = Meetings.Find(Character);
			if (!Match || !bEngagement || !IsCurrent(Character, Epoch, Now) || !(Now < Match->Deadline) ||
				!Home.Contains(P) || !Home.Contains(Previous) || P.ContainsNaN() || Previous.ContainsNaN() ||
				FVector::DistSquared(P, Match->Point) > FMath::Square(ExclusionRadius)) return false;
			const FVector Delta = P - Previous;
			if (Delta.SizeSquared2D() < 25. || Delta.SizeSquared() > FMath::Square(200.) || FMath::Abs(Delta.Z)>50.) return false;
			const FVector Direction = Delta.GetSafeNormal2D();
			if (FVector::DotProduct(Direction,(Match->Point - P).GetSafeNormal2D()) < .7) return false;
			// At most a single measured step, capped at 75 cm.
			const FVector Candidate = P + Direction * FMath::Min(75., Delta.Size2D());
			for (const FRect& Peer : Neighbors)
			{
				if (!Peer.Contains(Match->Point) || !Home.Allows(Peer, Candidate, P)) continue;
				Out = Candidate;
				return true;
			}
			return false;
		}

		bool Allows(const FRect& Home, const FVector& P, const FVector& LastSafe, FGuid Character,
			int64 Epoch, double Now) const
		{
			if (!IsCurrent(Character, Epoch, Now)) return false;
			if (Contacts.Blocks(P, false)) return false;
			return Neighbors.ContainsByPredicate([&](const FRect& Neighbor) { return Home.Allows(Neighbor, P, LastSafe); });
		}
	};
}
