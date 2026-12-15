// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/** Main log category used across the project */
DECLARE_LOG_CATEGORY_EXTERN(LogProject_J, Log, All);

namespace ProjectJ::Network
{
    // Realtime RPC/replication wire contract. Bump for incompatible changes;
    // independent of marketing, persistence schema and backend API versions.
    // 19: replicated progression now includes the ordered active advancement stack.
    // 20: owner-only commerce capability on the MMO bridge.
    // 21: owner market pages and regional transfer RPCs.
    // 22: NetworkPrediction Iris deltas can realign resized state against a prior baseline.
    // 23 was used by a discarded experimental build.
    // 24: changed NP proxy frames may reuse the acknowledged Iris export table.
    // 25: compact, lossless Mover episode IDs and landing state.
    // 26: bounded XOR windows inside acknowledged NP word deltas.
    // 27: stable Mover locomotion block and built-in mode codes.
    // 28: dual-split middle-shift alignment for resized NetworkPrediction word deltas.
    inline constexpr uint32 RealtimeProtocolVersion = 28;
}
