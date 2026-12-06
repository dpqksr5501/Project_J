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
    inline constexpr uint32 RealtimeProtocolVersion = 19;
}
