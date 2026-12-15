#include "Animation/Project_JBodyAnimInstanceProxy.h"
#include "Animation/Project_JBodyAnimInstance.h"
#include "Animation/Project_JAnimNode_FootClearance.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JAnimNode_HandContactGoals.h"
#include "Animation/AnimClassInterface.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "UObject/UnrealType.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void FProject_JBodyAnimInstanceProxy::Initialize(UAnimInstance* Instance)
{
	CachedClass.Reset(); FootContactNodes.Reset(); bHasHandContactGoals = false;
	FAnimInstanceProxy::Initialize(Instance);
}

void FProject_JBodyAnimInstanceProxy::PreUpdate(UAnimInstance* Instance, float DeltaSeconds)
{
	HandContacts = {};
	Anchors.Reset();
	ContactMode = 0;
#if !UE_BUILD_SHIPPING
	bPreparedFoot = bSharedWrist = false;
#endif
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Body_GraphSetup);
		if (CachedClass.Get() != Instance->GetClass())
		{
			FootContactNodes.Reset();
			CachedClass = Instance->GetClass();
			bHasHandContactGoals = false;
			if (const auto* Interface = IAnimClassInterface::GetFromClass(Instance->GetClass()))
			{
				const auto& Properties = Interface->GetAnimNodeProperties();
				for (int32 Index = 0; Index < Properties.Num(); ++Index)
				{
					bHasHandContactGoals |= Properties[Index]->Struct == FProject_JAnimNode_HandContactGoals::StaticStruct();
					if (Properties[Index]->Struct == FProject_JAnimNode_FootClearance::StaticStruct()) FootContactNodes.Add(Index);
				}
			}
		}
	}
	if (auto* Mesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(Instance->GetSkelMeshComponent()))
		ContactMode = Mesh->GetRemoteMotionMode() & 6;
	if ((ContactMode & 2) && bHasHandContactGoals)
	{
		const auto* Body = CastChecked<UProject_JBodyAnimInstance>(Instance);
		auto& Shared = Anchors.Emplace();
		Shared.Calibration = Body->GetHandGripCalibration();
		for (int32 Side = 0; Side < 2; ++Side)
			Shared.Hands[Side] = Body->GetBodyHandContact(Side == 0, Shared.Calibration);
	}
	// Engine PreUpdate invokes the node's GT source capture and bound-curve lookup.
	FAnimInstanceProxy::PreUpdate(Instance, DeltaSeconds);
}

void FProject_JBodyAnimInstanceProxy::PreEvaluateAnimation(UAnimInstance* Instance)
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
