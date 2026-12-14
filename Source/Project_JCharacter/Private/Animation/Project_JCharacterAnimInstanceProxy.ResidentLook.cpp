#include "Animation/Project_JCharacterAnimInstanceProxy.h"

#include "Animation/AnimNodeBase.h"
#include "Components/SkeletalMeshComponent.h"
#include "Project_JResidentNPC.h"

void FProject_JCharacterAnimInstanceProxy::PrepareResidentLook(const UAnimInstance* Instance)
{
	const auto* Mesh = GetSkelMeshComponent();
	const auto* Resident = Mesh ? Cast<AProject_JResidentNPC>(Mesh->GetOwner()) : nullptr;
	if (!Resident || Resident->GetMesh() != Mesh || Mesh->GetAnimInstance() != Instance || Resident->GetNetMode() == NM_DedicatedServer)
	{
		ResidentLookAngles = FVector2D::ZeroVector;
		ResidentHeadMeshIndex = INDEX_NONE;
		return;
	}

	FVector2D Desired = FVector2D::ZeroVector;
	if (const APawn* Target = Resident->GetLookTarget(); IsValid(Target) && !Target->IsActorBeingDestroyed())
	{
		const FVector Offset = Resident->GetActorQuat().UnrotateVector(Target->GetPawnViewLocation() - Resident->GetPawnViewLocation());
		// A target can move beyond the server's cone between selection updates.
		if (Offset.X >= 0.0 && Offset.SizeSquared() <= FMath::Square(1200.0))
		{
			const FRotator Facing = Offset.Rotation();
			Desired = FVector2D(FMath::Clamp(Facing.Yaw, -55.0, 55.0), FMath::Clamp(Facing.Pitch, -22.0, 22.0));
		}
	}

	const double Delta = FMath::Clamp(static_cast<double>(ThreadSafeData.DeltaTime), 0.0, 0.125);
	ResidentLookAngles = FMath::Lerp(ResidentLookAngles, Desired, 1.0 - FMath::Exp(-9.0 * Delta));
	if (ResidentLookAngles.IsNearlyZero(0.05))
	{
		ResidentLookAngles = FVector2D::ZeroVector;
		ResidentHeadMeshIndex = INDEX_NONE;
		return;
	}

	static const FName HeadBoneName(TEXT("head"));
	ResidentHeadMeshIndex = Mesh->GetBoneIndex(HeadBoneName);
	const FQuat ActorBasisInMesh = Mesh->GetComponentQuat().Inverse() * Resident->GetActorQuat();
	const FQuat Look = FRotator(ResidentLookAngles.Y, ResidentLookAngles.X, 0.0).Quaternion();
	ResidentLookOffset = ActorBasisInMesh * Look * ActorBasisInMesh.Inverse();
}

bool FProject_JCharacterAnimInstanceProxy::Evaluate_WithRoot(FPoseContext& Output, FAnimNode_Base* Root)
{
	if (EvaluateRemotePose(Output, Root)) return true;
	if (ResidentHeadMeshIndex == INDEX_NONE || !Root || Root != GetRootNode()) return false;

	// Evaluate the authored pose once, then apply the view adjustment to its head only.
	EvaluateAnimationNode_WithRoot(Output, Root);
	const FCompactPoseBoneIndex Head = Output.Pose.GetBoneContainer().MakeCompactPoseIndex(FMeshPoseBoneIndex(ResidentHeadMeshIndex));
	if (!Output.Pose.IsValidIndex(Head)) return true;

	FQuat ParentRotation = FQuat::Identity;
	for (auto Bone = Output.Pose.GetParentBoneIndex(Head); Output.Pose.IsValidIndex(Bone); Bone = Output.Pose.GetParentBoneIndex(Bone))
	{
		ParentRotation = Output.Pose[Bone].GetRotation() * ParentRotation;
	}
	const FQuat LocalOffset = ParentRotation.Inverse() * ResidentLookOffset * ParentRotation;
	Output.Pose[Head].SetRotation((LocalOffset * Output.Pose[Head].GetRotation()).GetNormalized());
	return true;
}
