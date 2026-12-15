#pragma once

#include "CoreMinimal.h"

class APawn;
class USkeletalMesh;
class USkeletalMeshComponent;

namespace Project_J::Animation
{
    /** Cloth has a separate engine tick, independent of anim graph cadence. */
    bool UsesIndependentClothSimulation(const USkeletalMeshComponent& Mesh);
	/** Visual demand only. Gameplay pose/authority demand is evaluated separately. */
	bool WasCharacterVisualRecentlyRendered(const APawn& Character, float Tolerance);

	/** Validate the source hierarchy for the requested shared-buffer or independent copy path. */
	USkeletalMeshComponent* ResolveEquipmentPoseSource(const APawn& Character, const USkeletalMesh& EquipmentMesh, bool bCopyPose = false);

	USkeletalMeshComponent* ResolveWeaponAttachmentMesh(const APawn& Character, FName SourceSocket,
		FName& OutSocket);
}
