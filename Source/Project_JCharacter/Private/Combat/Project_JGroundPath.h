#pragma once

#include "CoreMinimal.h"
#include "Combat/Project_JGroundStrikeTypes.h"

class UNiagaraComponent;
class UStaticMesh;

namespace ProjectJGroundPath
{
	// Niagara primitive-data slots 16..31. Layout is shared with GroundLineMaterials.py.
	constexpr int32 DataIndex = 16;
	constexpr int32 Intervals = 8;
	constexpr double MaxBladeLiftCm = 72.;
	struct FSurfacePath
	{
		TArray<FVector, TInlineAllocator<Intervals + 1>> Points;
		float LateralSlope = 0.f;
		float Spacing = 0.f;
	};
	FProject_JCombatCueGroundContact Resolve(const AActor& Owner, EProject_JCombatGroundPlacement Placement, float Range, float Length);
	FSurfacePath Sample(const AActor& Owner, const FVector& Origin, const FVector& Heading, float Length);
	bool FindStart(const AActor& Owner, const FVector& Heading, float Range, FHitResult& Floor);
	void Apply(const AActor& Owner, UNiagaraComponent& Effect, const FVector& Origin, const FVector& Heading, float Length, const FSurfacePath* Cached = nullptr);
	// World-space lift sampled once at release for a locally visible blade accent.
	float BladeClearance(const AActor& Owner, const UStaticMesh& Mesh, const FTransform& WorldTransform);
	float BladeClearance(const AActor& Owner, TConstArrayView<FVector> WorldEdges);
	void ResetIfUsed(UNiagaraComponent& Effect);
}
