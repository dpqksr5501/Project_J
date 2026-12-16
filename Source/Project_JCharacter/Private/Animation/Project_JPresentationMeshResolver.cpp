#include "Animation/Project_JPresentationMeshResolver.h"

#include "Animation/Project_JBodyAnimInstance.h"
#include "Components/Project_JModularMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Pawn.h"
#include "Movement/Project_JMovementQueries.h"
#include "Movement/Project_JMoverPawn.h"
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
	// A visible, rendered body is sufficient evidence even if equipment or
	// pose-source tags have changed. Hidden leaders still need the full query.
	if (const auto* Avatar = Cast<AProject_JMoverPawn>(&Character))
	{
		const auto* Body = Avatar->GetMesh();
		if (IsValid(Body) && Body->GetOwner() == Avatar && Body->IsRegistered() &&
			Body->GetVisibleFlag() && !Body->bHiddenInGame && Body->WasRecentlyRendered(Tolerance))
			return true;
	}
	// Only the hidden leader's shadow timestamp is excluded. At most one
	// mesh is the leader, so only a lone hidden result needs role resolution.
	const USkeletalMeshComponent* HiddenCandidate = nullptr;
	for (const UActorComponent* Component : Character.GetComponents())
	{
		const USkeletalMeshComponent* Mesh = Cast<USkeletalMeshComponent>(Component);
		if (!IsValid(Mesh) || !Mesh->IsRegistered() || !Mesh->WasRecentlyRendered(Tolerance)) continue;
		if (HiddenCandidate || (!Mesh->bHiddenInGame && Mesh->GetVisibleFlag())) return true;
		HiddenCandidate = Mesh;
	}
	return HiddenCandidate && HiddenCandidate != Project_J::Movement::FindPoseSource(&Character);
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
