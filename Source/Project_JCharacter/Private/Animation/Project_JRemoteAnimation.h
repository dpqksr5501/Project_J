#pragma once

#include "CoreMinimal.h"

namespace ProjectJ::Animation
{
/** A successful full-graph comparison is valid only inside one continuous slot interval.
 * A mismatch latches until exit. Neither the montage nor a previous pose is retained. */
struct FRemotePoseWindow
{
	int32 Instance = INDEX_NONE;
	uint64 Source = 0;
	int32 LOD = INDEX_NONE;
	bool bVerified = false;
	bool bMismatch = false;
	uint64 Frame = MAX_uint64;

	void BeginUpdate(uint64 Current, bool bPreviousWindow)
	{
		if (!bPreviousWindow || Frame == MAX_uint64 || Current != Frame + 1) *this = {};
		Frame = Current;
	}

	bool Admit(int32 InInstance, uint64 InSource, int32 InLOD, bool bAudit)
	{
		if (InInstance != Instance || InSource != Source || InLOD != LOD)
		{
			bVerified = bMismatch = false;
			Instance = InInstance;
			Source = InSource;
			LOD = InLOD;
		}
		return !bAudit && bVerified && !bMismatch && Instance != INDEX_NONE && Source != 0 && LOD != INDEX_NONE;
	}

	void Observe(bool bMatches)
	{
		bMismatch |= !bMatches;
		bVerified = bMatches && !bMismatch;
	}
};
}
