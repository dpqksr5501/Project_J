#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void UProject_JBudgetedSkeletalMeshComponent::SetSkinnedCapeWeight(float Weight)
{
	if (SkinnedCapeWeight == Weight) return;
	SkinnedCapeWeight = Weight;
	if (Weight > 0.f) return;
	SkinnedCapeDrag = FVector::ZeroVector;
	SkinnedCapeLastTime = -1.;
	bAppliedSkinnedCapeMotion = false;
}

void UProject_JBudgetedSkeletalMeshComponent::FinalizeBoneTransform()
{
	// Apply to the fresh component-space buffer, before the stock flip exposes
	// it to LeaderPose followers. Local bone transforms and ABA caches stay owned by animation.
	if (bNeedToFlipSpaceBaseBuffers && SkinnedCapeWeight > 0.f && IsInGameThread()) ApplySkinnedCapeMotion();
	Super::FinalizeBoneTransform();
}

bool UProject_JBudgetedSkeletalMeshComponent::CacheSkinnedCapeBones()
{
	USkeletalMesh* const Mesh = GetSkeletalMeshAsset();
	if (!Mesh) return false;
	UPhysicsAsset* const Physics = GetPhysicsAsset();
	if (SkinnedCapeMesh.Get() != Mesh || SkinnedCapePhysics.Get() != Physics)
	{
		SkinnedCapeMesh = Mesh;
		SkinnedCapePhysics = Physics;
		SkinnedCapeBones.Reset();
		const FReferenceSkeleton& Reference = Mesh->GetRefSkeleton();
		// Five cape-only leaf chains shared by the supported modular rig. Do not
		// retarget another skeleton or modify a bone used by a physics body.
		for (int32 Chain = 0; Chain < 5; ++Chain)
		{
			const int32 Anchor = Reference.FindBoneIndex(FName(*FString::Printf(TEXT("phy_anchor_cape_%d0"), Chain)));
			int32 Parent = Anchor;
			for (int32 Depth = 1; Anchor != INDEX_NONE && Depth <= 5; ++Depth)
			{
				const FName Name(*FString::Printf(TEXT("phy_cloth_cape_%d%d"), Chain, Depth));
				const int32 Index = Reference.FindBoneIndex(Name);
				if (Index == INDEX_NONE || Reference.GetParentIndex(Index) != Parent || (Physics && Physics->FindBodyIndex(Name) != INDEX_NONE)) break;
				SkinnedCapeBones.Add({Index, Anchor, .25f + .15f * Depth});
				Parent = Index;
			}
		}
		if (SkinnedCapeBones.Num() != 25) SkinnedCapeBones.Reset();
	}
	return !SkinnedCapeBones.IsEmpty();
}

void UProject_JBudgetedSkeletalMeshComponent::ApplySkinnedCapeMotion()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_SkinnedCapeMotion);
	bAppliedSkinnedCapeMotion = false;
	const auto* Pawn = Cast<APawn>(GetOwner());
	if (!IsValid(Pawn) || !GetWorld() || IsSimulatingPhysics() || !CacheSkinnedCapeBones()) return;

	const FVector Velocity = Pawn->GetVelocity();
	if (Velocity.ContainsNaN()) return;
	const FVector Horizontal(Velocity.X, Velocity.Y, 0.);
	const FVector Target = -Horizontal.GetClampedToMaxSize(750.) * (14. / 750.)
		+ Pawn->GetActorForwardVector() * FMath::Clamp(-Velocity.Z / 200., -3., 3.);
	const double Now = GetWorld()->GetTimeSeconds();
	const double Step = SkinnedCapeLastTime < 0. ? 1. / 60. : FMath::Clamp(Now - SkinnedCapeLastTime, 0., .1);
	SkinnedCapeLastTime = Now;
	SkinnedCapeDrag = FMath::Lerp(SkinnedCapeDrag, Target, 1. - FMath::Exp(-8. * Step));
	const FVector AxisDegrees = GetComponentTransform().InverseTransformVectorNoScale(FVector::CrossProduct(FVector::DownVector, SkinnedCapeDrag));
	const double Degrees = AxisDegrees.Size();
	if (Degrees < .05) return;
	const FVector Axis = AxisDegrees / Degrees;
	const double Radians = FMath::DegreesToRadians(Degrees) * SkinnedCapeWeight;
	auto& Pose = GetEditableComponentSpaceTransforms();
	for (const FCapeBone& Bone : SkinnedCapeBones)
	{
		if (!Pose.IsValidIndex(Bone.Index) || !Pose.IsValidIndex(Bone.Anchor)) continue;
		const FQuat Swing(Axis, Radians * Bone.Weight);
		FTransform& Transform = Pose[Bone.Index];
		const FVector Pivot = Pose[Bone.Anchor].GetTranslation();
		Transform.SetTranslation(Pivot + Swing.RotateVector(Transform.GetTranslation() - Pivot));
		Transform.SetRotation(Swing * Transform.GetRotation());
		bAppliedSkinnedCapeMotion = true;
	}
}
