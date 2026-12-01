// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Math/Box.h"

class APlayerController;
class FNetworkGUID;
struct FInputKeyEventArgs;

// non ModelDef specific debug helpers
namespace NetworkPredictionDebug
{
	NETWORKPREDICTION_API void DrawDebugOutline(FTransform Transform, FBox BoundingBox, FColor Color, float Lifetime);
	NETWORKPREDICTION_API void DrawDebugText3D(const TCHAR* Str, FTransform Transform, FColor, float Lifetime);
	NETWORKPREDICTION_API UObject* FindReplicatedObjectOnPIEServer(UObject* ClientObject);
	NETWORKPREDICTION_API FNetworkGUID FindObjectNetGUID(UObject* Obj);
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	// Receives the local controller's raw keys before gameplay input mappings.
	NETWORKPREDICTION_API bool HandleDevMenuKey(APlayerController& Controller, const FInputKeyEventArgs& Params, bool bHasKeyboardModifiers);
#endif
};
