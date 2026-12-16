#pragma once

#include "CoreTypes.h"

// Stable values shared with EffectsQuality presets and recorded experiments.
// 0x004 is retired. Never assign a new policy to a bit present in old presets.
namespace ProjectJ::CrowdWork
{
	inline constexpr uint16 PrioritizeClothLaunch = 1 << 0;
	inline constexpr uint16 LimitClothSolver = 1 << 1;
	inline constexpr uint16 Reserved = 1 << 2;
	inline constexpr uint16 OverlapRemoteCombat = 1 << 3;
	inline constexpr uint16 DeferFallPrediction = 1 << 4;
	inline constexpr uint16 IndexOnlyPoseAnnotations = 1 << 5;
	inline constexpr uint16 WarmNPCProviders = 1 << 6;
	inline constexpr uint16 BudgetAirAndVisiblePoses = 1 << 7;
	inline constexpr uint16 LimitClothSubsteps = 1 << 8;
	inline constexpr uint16 ExtendMontageClock = 1 << 9;

	// Preserve the exact frame snapshot, including the unused legacy bit.
	// Only the startup request is consumed independently of the frame.
	inline constexpr uint16 FrameMask = PrioritizeClothLaunch | LimitClothSolver | Reserved | OverlapRemoteCombat |
		DeferFallPrediction | IndexOnlyPoseAnnotations | BudgetAirAndVisiblePoses | LimitClothSubsteps | ExtendMontageClock;
	static_assert(FrameMask == (1023 & ~WarmNPCProviders));
}
