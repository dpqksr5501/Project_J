#pragma once
#include "CoreMinimal.h"

class UProject_JCombatHitValidationComponent;
struct FProject_JHitQuerySpec;

namespace Project_J::Combat
{
	// Snapshot the same actor-origin key as the reference sort, before any validation callbacks.
	struct FAreaCandidate
	{
		AActor* Target;
		double DistanceSquared;
		uint32 Id;
		bool operator<(const FAreaCandidate& Other) const
		{
			return DistanceSquared == Other.DistanceSquared ? Id < Other.Id : DistanceSquared < Other.DistanceSquared;
		}
	};
	using FAreaCandidates = TArray<FAreaCandidate, TInlineAllocator<16>>;

	/** Consumes unique candidates until the eligible target cap is reached. */
	void ValidateAreaCandidates(const UProject_JCombatHitValidationComponent& Hit, const FProject_JHitQuerySpec& Query,
		FAreaCandidates& Candidates, TArray<AActor*>& Targets, TArray<FVector>& Contacts);

	/** Snapshot eligible bodies in the volume, with deterministic priority when the target cap is reached. */
	int32 CollectAreaContacts(const UProject_JCombatHitValidationComponent& Hit, const FProject_JHitQuerySpec& Query,
		const FVector& Extent, TArray<AActor*>& Targets, TArray<FVector>& Contacts,
		const TSet<TWeakObjectPtr<AActor>>* AlreadyHit = nullptr);
}
