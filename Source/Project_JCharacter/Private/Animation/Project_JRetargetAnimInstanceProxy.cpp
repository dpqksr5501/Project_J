#include "Animation/Project_JRetargetAnimInstanceProxy.h"
#include "Animation/Project_JRetargetAnimInstance.h"
#include "Animation/Project_JRetargetBodyProfile.h"
#include "Animation/Project_JAnimNode_FootClearance.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JAnimNode_HandContactGoals.h"
#include "Animation/AnimClassInterface.h"
#include "AnimNodes/AnimNode_RetargetPoseFromMesh.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "UObject/GCObject.h"
#include "UObject/UnrealType.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void FProject_JRetargetAnimInstanceProxy::Initialize(UAnimInstance* Instance)
{
	// Reinitializing the same instance must not promote an applied body override
	// into its authored defaults. Reinstanced classes own entirely new node storage.
	if (CachedClass.Get() == Instance->GetClass())
		if (const auto* Interface = IAnimClassInterface::GetFromClass(Instance->GetClass()))
			for (const auto& Entry : Nodes) if (Entry.bApplied && Interface->GetAnimNodeProperties().IsValidIndex(Entry.Index) &&
				Interface->GetAnimNodeProperties()[Entry.Index]->Struct == FAnimNode_RetargetPoseFromMesh::StaticStruct())
			{
				auto* Node = Interface->GetAnimNodeProperties()[Entry.Index]->ContainerPtrToValuePtr<FAnimNode_RetargetPoseFromMesh>(Instance);
				Node->IKRetargeterAsset = Entry.Asset; Node->bUseCustomOverrideSets = Entry.bOverrideSets; Node->OverrideSetsToApply = Entry.Sets;
			}
	CachedClass.Reset(); Nodes.Reset(); FootContactNodes.Reset(); bHasHandContactGoals = false;
	FAnimInstanceProxy::Initialize(Instance);
}

void FProject_JRetargetAnimInstanceProxy::AddReferencedObjects(UAnimInstance* Instance, FReferenceCollector& Collector)
{
	FAnimInstanceProxy::AddReferencedObjects(Instance, Collector);
	for (auto& Entry : Nodes) Collector.AddReferencedObject(Entry.Asset);
}

void FProject_JRetargetAnimInstanceProxy::PreUpdate(UAnimInstance* Instance, float DeltaSeconds)
{
	HandContacts = {};
	Anchors.Reset();
	ContactMode = 0;
#if !UE_BUILD_SHIPPING
	bPreparedFoot = bSharedWrist = false;
#endif
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_RetargetProfile_PreUpdate);
		const bool bClassChanged = CachedClass.Get() != Instance->GetClass();
		// The direct post-process graph still owns contacts, but has no retarget node.
		const auto* Interface = (bClassChanged || !Nodes.IsEmpty())
			? IAnimClassInterface::GetFromClass(Instance->GetClass()) : nullptr;
		if (bClassChanged)
		{
			Nodes.Reset(); FootContactNodes.Reset(); CachedClass = Instance->GetClass();
			bHasHandContactGoals = false;
			if (Interface)
			{
				const auto& Properties = Interface->GetAnimNodeProperties();
				for (int32 Index = 0; Index < Properties.Num(); ++Index)
				{
					bHasHandContactGoals |= Properties[Index]->Struct == FProject_JAnimNode_HandContactGoals::StaticStruct();
					if (Properties[Index]->Struct == FProject_JAnimNode_FootClearance::StaticStruct()) FootContactNodes.Add(Index);
					if (Properties[Index]->Struct != FAnimNode_RetargetPoseFromMesh::StaticStruct()) continue;
					const auto* Node = Properties[Index]->ContainerPtrToValuePtr<FAnimNode_RetargetPoseFromMesh>(Instance);
					Nodes.Add({Index, Node->IKRetargeterAsset.Get(), Node->bUseCustomOverrideSets, Node->OverrideSetsToApply});
				}
			}
		}
		const auto* Body = !Nodes.IsEmpty() ? CastChecked<UProject_JRetargetAnimInstance>(Instance)->GetRetargetBodyProfile() : nullptr;
		const auto* Family = Body ? Body->Family.Get() : nullptr;
		const auto* TargetMesh = Family ? Instance->GetSkelMeshComponent() : nullptr;
		// Losing the target must also release previously applied profile overrides.
		if (Interface) for (auto& Entry : Nodes)
		{
			if (!Family && !Entry.bApplied) continue;
			const auto& Properties = Interface->GetAnimNodeProperties();
			if (!Properties.IsValidIndex(Entry.Index) || Properties[Entry.Index]->Struct != FAnimNode_RetargetPoseFromMesh::StaticStruct()) continue;
			auto* Node = Properties[Entry.Index]->ContainerPtrToValuePtr<FAnimNode_RetargetPoseFromMesh>(Instance);
			const USkeletalMeshComponent* Source = Node->SourceMeshComponent.Get();
			if (TargetMesh && Node->RetargetFrom == ERetargetSourceMode::ParentSkeletalMeshComponent)
			{
				Source = nullptr;
				for (auto* Parent = TargetMesh->GetAttachParent(); Parent; Parent = Parent->GetAttachParent())
					if ((Source = Cast<USkeletalMeshComponent>(Parent))) break;
			}
			const bool bApply = TargetMesh && TargetMesh->GetSkeletalMeshAsset() &&
				Node->RetargetFrom != ERetargetSourceMode::SourcePosePin && Source &&
				Source->GetSkeletalMeshAsset() && Family->Matches(Source->GetSkeletalMeshAsset()->GetSkeleton(), TargetMesh->GetSkeletalMeshAsset()->GetSkeleton());
			if (!bApply && !Entry.bApplied) continue;
			auto* DesiredAsset = bApply ? Family->Retargeter.Get() : Entry.Asset.Get();
			if (Node->IKRetargeterAsset.Get() != DesiredAsset) Node->IKRetargeterAsset = DesiredAsset;
			Node->bUseCustomOverrideSets = bApply && Body->bOverrideRetargetSets ? true : Entry.bOverrideSets;
			const auto& Sets = bApply && Body->bOverrideRetargetSets ? Body->RetargetOverrideSets : Entry.Sets;
			if (Node->OverrideSetsToApply != Sets) Node->OverrideSetsToApply = Sets;
			Entry.bApplied = bApply;
		}
	}
	if (auto* Mesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(Instance->GetSkelMeshComponent()))
		ContactMode = Mesh->GetRemoteMotionMode() & 6;
	if ((ContactMode & 2) && bHasHandContactGoals)
	{
		const auto* Body = CastChecked<UProject_JRetargetAnimInstance>(Instance);
		auto& Shared = Anchors.Emplace();
		Shared.Calibration = Body->GetHandGripCalibration();
		for (int32 Side = 0; Side < 2; ++Side)
			Shared.Hands[Side] = Body->GetBodyHandContact(Side == 0, Shared.Calibration);
	}
	// Engine PreUpdate invokes the node's GT source capture and bound-curve lookup.
	FAnimInstanceProxy::PreUpdate(Instance, DeltaSeconds);
}

void FProject_JRetargetAnimInstanceProxy::PreEvaluateAnimation(UAnimInstance* Instance)
{
	FAnimInstanceProxy::PreEvaluateAnimation(Instance);
#if !UE_BUILD_SHIPPING
	bPreparedFoot = false;
#endif
	// DispatchParallelTickPose runs PreEvaluateAnimation with bDoEvaluation=false.
	// Contact planes are used only by the skeletal-control solve, never Update.
	if (FootContactNodes.IsEmpty()) return;
	const auto* Source = Cast<UProject_JBudgetedSkeletalMeshComponent>(Instance->GetSkelMeshComponent());
	if (Source && Source->IsPreparingUpdateOnly()) return;
	// Mover may tick animation early to extract motion. Contact admission, traces,
	// and component-space planes must instead observe the completed movement frame.
	// Publish values here before the worker starts; no world/UObject query in solve.
	if (CachedClass.Get() != Instance->GetClass()) return;
	if (const auto* Interface = IAnimClassInterface::GetFromClass(Instance->GetClass()))
	{
		const auto& Properties = Interface->GetAnimNodeProperties();
		for (int32 Index : FootContactNodes)
			if (Properties.IsValidIndex(Index) && Properties[Index]->Struct == FProject_JAnimNode_FootClearance::StaticStruct())
			{
				auto* Node = Properties[Index]->ContainerPtrToValuePtr<FProject_JAnimNode_FootClearance>(Instance);
				Node->PrepareContact(Instance, ContactMode);
#if !UE_BUILD_SHIPPING
				bPreparedFoot |= (ContactMode & 2) && Node->HasPreparedSupport();
#endif
			}
	}
}
