#include "Animation/Project_JPresentationMeshResolver.h"

#include "Animation/Project_JBodyAnimInstance.h"
#include "Components/Project_JModularMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Pawn.h"
#include "Movement/Project_JMovementQueries.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool Project_J::Animation::UsesIndependentClothSimulation(const USkeletalMeshComponent& Mesh)
{
	const auto* Asset = Mesh.GetSkeletalMeshAsset();
	// Metadata covers the interval before streamed cloth instances exist.
	return !Mesh.GetClothingSimulationInstances().IsEmpty() || (Asset && Asset->HasActiveClothingAssets());
}

bool Project_J::Animation::WasCharacterVisualRecentlyRendered(const APawn& Character, float Tolerance)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_VisualDemandResolve);
	const USkeletalMeshComponent* Leader = Project_J::Movement::FindPoseSource(&Character);
	// Pure GT visibility queries cannot mutate component ownership. Visit the
	// actor's same owned set directly and stop at demand, instead of collecting
	// every skeletal pointer into a temporary array before scanning it again.
	for (const UActorComponent* Component : Character.GetComponents())
	{
		const USkeletalMeshComponent* Mesh = Cast<USkeletalMeshComponent>(Component);
		if (!IsValid(Mesh) || !Mesh->IsRegistered()) { continue; }
		// A hidden leader's shadow timestamp is not presentation demand. Its
		// visible follower/equipment independently keeps the source pose awake.
		if (Mesh == Leader && (Mesh->bHiddenInGame || !Mesh->GetVisibleFlag())) { continue; }
		if (Mesh->WasRecentlyRendered(Tolerance)) { return true; }
	}
	return false;
}

USkeletalMeshComponent* Project_J::Animation::ResolveEquipmentPoseSource(const APawn& Character,
	const USkeletalMesh& EquipmentMesh, bool bCopyPose)
{
	const auto CanDrivePart = [&](const USkeletalMeshComponent* Candidate)
	{
		if (!IsValid(Candidate)) return false;
		const auto* Asset = Candidate->GetSkeletalMeshAsset();
		return bCopyPose ? UProject_JModularMeshComponent::CanCopyBasePose(Asset, &EquipmentMesh)
			: UProject_JModularMeshComponent::CanShareLeaderPose(Asset, &EquipmentMesh);
	};
	auto* Source = Project_J::Movement::FindPoseSource(&Character);
	return CanDrivePart(Source) ? Source : nullptr;
}

USkeletalMeshComponent* Project_J::Animation::ResolveWeaponAttachmentMesh(const APawn& Character,
	FName SourceSocket, FName& OutSocket)
{
	OutSocket = NAME_None;
	USkeletalMeshComponent* Source = Project_J::Movement::FindPoseSource(&Character);
	if (IsValid(Source) && !SourceSocket.IsNone() && Source->DoesSocketExist(SourceSocket))
	{
		OutSocket = SourceSocket;
		return Source;
	}
	return nullptr;
}
