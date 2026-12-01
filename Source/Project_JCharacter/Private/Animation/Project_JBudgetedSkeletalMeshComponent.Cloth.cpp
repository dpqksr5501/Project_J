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
		SkinnedCapeChains.Reset();
		const FReferenceSkeleton& Reference = Mesh->GetRefSkeleton();
		// Five cape-only leaf chains shared by the supported modular rig. Do not
		// retarget another skeleton or modify a bone used by a physics body.
		for (int32 ChainIndex = 0; ChainIndex < CapeChainCount; ++ChainIndex)
		{
			FCapeChain Chain;
			Chain.Anchor = Reference.FindBoneIndex(FName(*FString::Printf(TEXT("phy_anchor_cape_%d0"), ChainIndex)));
			if (Chain.Anchor == INDEX_NONE)
			{
				SkinnedCapeChains.Reset();
				return false;
			}
			int32 Parent = Chain.Anchor;
			for (int32 Depth = 0; Depth < CapeChainLength; ++Depth)
			{
				const FName Name(*FString::Printf(TEXT("phy_cloth_cape_%d%d"), ChainIndex, Depth + 1));
				const int32 Index = Reference.FindBoneIndex(Name);
				if (Index == INDEX_NONE || Reference.GetParentIndex(Index) != Parent || (Physics && Physics->FindBodyIndex(Name) != INDEX_NONE))
				{
					SkinnedCapeChains.Reset();
					return false;
				}
				Chain.Bones[Depth] = Index;
				Parent = Index;
			}
			SkinnedCapeChains.Add(Chain);
		}
	}
	return !SkinnedCapeChains.IsEmpty();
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
	// Each chain uses the same rotation at a given depth. Share it while still
	// rotating every bone about its own chain's anchor.
	FQuat Swings[CapeChainLength];
	for (int32 Depth = 0; Depth < CapeChainLength; ++Depth)
	{
		const float Weight = .25f + .15f * (Depth + 1);
		Swings[Depth] = FQuat(Axis, Radians * Weight);
	}

	auto& Pose = GetEditableComponentSpaceTransforms();
	for (const FCapeChain& Chain : SkinnedCapeChains)
	{
		if (!Pose.IsValidIndex(Chain.Anchor)) continue;
		const FVector Pivot = Pose[Chain.Anchor].GetTranslation();
		for (int32 Depth = 0; Depth < CapeChainLength; ++Depth)
		{
			const int32 Bone = Chain.Bones[Depth];
			if (!Pose.IsValidIndex(Bone)) continue;
			const FQuat& Swing = Swings[Depth];
			FTransform& Transform = Pose[Bone];
			Transform.SetTranslation(Pivot + Swing.RotateVector(Transform.GetTranslation() - Pivot));
			Transform.SetRotation(Swing * Transform.GetRotation());
			bAppliedSkinnedCapeMotion = true;
		}
	}
}
