#pragma once
#include "Animation/Project_JAnimationBudgetTypes.h"
class APawn;

namespace ProjectJ::Animation
{
// Physical control moves to a mount; its local rider remains a protected avatar.
bool IsLocalPlayerAvatar(const APawn* Pawn);
/** Local/mounted/viewed and unresolved transition identities retain cosmetic cloth execution. */
bool IsClothExecutionProtected(const APawn* Pawn);
// Gather on GT using the existing role/visibility owners. Pure decisions below
// never look up the worker proxy, tick a mesh, or alter ABA registration.
// Discover immediately on first acquisition. Phase only the periodic rescan,
// not the initial binding or the owner's authored playback.
inline bool AdvanceMeshDiscovery(float& Elapsed, float Delta, uint32 OwnerId)
{
	constexpr float Period = .5f;
	if (Elapsed < 0.f)
	{
		Elapsed = float((OwnerId * 2654435761u) >> 24) * (Period / 256.f);
		return true;
	}
	Elapsed += FMath::Max(0.f, Delta);
	if (Elapsed < Period) return false;
	Elapsed = FMath::Fmod(Elapsed, Period);
	return true;
}

// Use a sustained overrun to admit smaller visible bodies inside the
// ordinary near tier. One slow streaming frame never starts a downgrade.
struct FCombatPressure
{
	float Debt = 0.f;
	bool bActive = false;
	void Observe(float Seconds)
	{
		if (!FMath::IsFinite(Seconds) || Seconds <= 0.f || Seconds > .125f) { *this = {}; return; }
		// Accumulate above the 30 Hz frame budget, recover below 36 Hz.
		if (Seconds > 1.f / 30.f) Debt = FMath::Min(.2f, Debt + FMath::Min(Seconds, .05f));
		else if (Seconds < 1.f / 36.f) Debt = FMath::Max(0.f, Debt - .5f * Seconds);
		if (Debt >= .2f) bActive = true;
		if (Debt <= 0.f) bActive = false;
	}
};

inline bool SmallInView(double ForwardDepth, double Height, double ProjectionScale, bool bWasEligible)
{
	if (!FMath::IsFinite(ForwardDepth) || !FMath::IsFinite(Height) || !FMath::IsFinite(ProjectionScale)
		|| ForwardDepth < 1500. || Height <= 0. || ProjectionScale <= 0.) return false;
	// Project the collision height to a fraction of the vertical viewport.
	return Height * ProjectionScale <= 2. * ForwardDepth * (bWasEligible ? .16 : .14);
}

struct FQualityObservation
{
	bool bHasOwner = false, bLocal = false, bGameplayPose = false, bRecentlyRendered = false, bHasSignificance = false;
	float Significance = 0.f;
	bool bVisualMontage = false;
};
FProject_JAnimOptimizationPolicy ResolveSourceQuality(const FQualityObservation& Input,
	const FProject_JAnimationBudgetSettings& Settings);
struct FSecondaryMotionObservation
{
	bool bRouteAllows = true, bEnabled = true, bAssetOptIn = false, bLocal = false, bOptOut = false;
	TOptional<float> DistanceTier;
};
/** Accessory-only RigidBody admission. Never changes source pose, contact controls, visibility or cadence. */
bool ResolveSecondaryMotionQuality(const FSecondaryMotionObservation& Input);
float ResolveVisualInterval(bool bProtected, bool bHidden, float Significance, bool bSourceThrottled);
float ResolveAnimationDistanceTier(double DistanceSquared, const FProject_JAnimationBudgetSettings& Settings, bool* bValidRange = nullptr);

// ABA shares one offscreen queue across distance tiers, including hidden
// leaders of visible bodies. Age more slowly at distance but let an overdue
// leader overtake a freshly evaluated nearer one without growing the budget.
inline float VisibleLeaderAgeBoost(float DistanceTier, uint64 Frame, uint64 LastEvaluation)
{
	constexpr uint64 MaxAge = 512;
	const uint64 Age = LastEvaluation <= Frame ? FMath::Min(Frame - LastEvaluation, MaxAge) : MaxAge;
	return float(Age) * .125f / (1.f + DistanceTier);
}
}
