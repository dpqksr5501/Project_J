#pragma once
#include "Animation/Project_JAnimationBudgetTypes.h"
class APawn;
class UProject_JBudgetedSkeletalMeshComponent;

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
FProject_JAnimOptimizationPolicy ResolveSourceQuality(const FQualityObservation& Input);
struct FSecondaryMotionObservation
{
	bool bRouteAllows = true, bEnabled = true, bAssetOptIn = false, bLocal = false, bOptOut = false;
	TOptional<float> DistanceTier;
	int32 MinDisableTier = 1;
};
/** Accessory-only RigidBody admission. Never changes source pose, contact controls, visibility or cadence. */
bool ResolveSecondaryMotionQuality(const FSecondaryMotionObservation& Input);
// Read the live overrides even while the post-process instance is not updating.
bool KeepRemoteMidFootClearance();
bool CanSkipRemoteBodyPostProcess(UProject_JBudgetedSkeletalMeshComponent& Mesh);
float ResolveVisualInterval(bool bProtected, bool bHidden, float Significance, bool bSourceThrottled);
float ResolveAnimationDistanceTier(double DistanceSquared, const FProject_JAnimationBudgetSettings& Settings, bool* bValidRange = nullptr);

// Reserve enough work for one rotation of the visible population. Urgent
// animation is independent. A sustained attack must never starve bystanders.
inline int32 VisiblePoseAdmissions(int32 Count, float FrameSeconds, int32 MaxPerFrame)
{
 if (Count <= 0) return 0;
 // At 60 Hz sample each actor at least once every nine frames. Smooth
 // pressure at the caller so a single hitch cannot release the entire crowd.
 const float Step = FMath::Clamp(FrameSeconds, 1.f/120.f, 1.f/24.f);
 const int32 Frames = FMath::Clamp(FMath::FloorToInt(.155f / Step), 4, 10);
 return FMath::Min(FMath::Max(1, MaxPerFrame), FMath::DivideAndRoundUp(Count, Frames));
}

inline int32 ReserveAirWork(int32 Rotation, int32 AirUpdates)
{
 // Bound the effect of repeated waves. At least half the standard
 // rotation still advances, even when every frame has new air edges.
 return Rotation - FMath::Min(Rotation / 2, AirUpdates / 2);
}
}
