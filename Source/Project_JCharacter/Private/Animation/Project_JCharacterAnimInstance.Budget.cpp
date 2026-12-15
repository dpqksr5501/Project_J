#include "Animation/Project_JCharacterAnimInstance.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JLocomotionProfile.h"
#include "Animation/Project_JAnimationQualityPolicy.h"
#include "Project_JBaseCharacter.h"
#include "Project_JPlayerCharacter.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/IConsoleManager.h"
#include "GameFramework/PlayerController.h"

namespace
{
TAutoConsoleVariable<int32> SourceQualityPolicy(TEXT("ProjectJ.AnimationQuality.SourcePolicy.Enabled"),1,
 TEXT("Publish Mover source quality and visual-space turn urgency. 0 reproduces the previous constant Local/actor-yaw presentation policy for comparison. Simulation is unchanged."));
}
FProject_JAnimOptimizationPolicy UProject_JCharacterAnimInstance::BuildOptimizationPolicy() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Project_J_AnimBuildOptimizationPolicy);
	if (!SourceQualityPolicy.GetValueOnGameThread()) return FProject_JAnimOptimizationPolicy();
	ProjectJ::Animation::FQualityObservation Input;
	Input.bHasOwner = OwningCharacter != nullptr;
	if (OwningCharacter)
	{
		Input.bLocal = ProjectJ::Animation::IsLocalPlayerAvatar(OwningCharacter);
		if (!Input.bLocal)
		{
			auto* Mesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(OwningCharacter->GetMesh());
			if (Mesh)
			{
				const bool bRemoteVisualOnly = Mesh->HasRemoteVisualPoseDemand() || Mesh->HasTimingOnlyDemand();
				Input.bGameplayPose = Mesh->HasGameplayPoseDemand() || (Mesh->IsCombatCritical() && !bRemoteVisualOnly);
				Input.bVisualMontage = !Input.bGameplayPose && Mesh->GetAnimInstance() == this &&
					(Mesh->HasRemoteQualityGrant() || Mesh->HasRemoteVisualPoseDemand());
			}
			if (!Input.bGameplayPose)
			{
				Input.bRecentlyRendered = Input.bVisualMontage || WasOwnerRecentlyRendered(RecentlyRenderedTolerance);
				if (Input.bRecentlyRendered)
					if (Mesh)
					{ Input.bHasSignificance = true; Input.Significance = Mesh->GetAnimationDistanceTier(); }
					else if (const auto* Base = Cast<AProject_JBaseCharacter>(OwningCharacter))
					{ Input.bHasSignificance = true; Input.Significance = Base->GetSignificance(); }
			}
		}
	}
	FProject_JAnimOptimizationPolicy Policy = ProjectJ::Animation::ResolveSourceQuality(Input);
	if (IsDedicatedServerAnimationContext())
	{
		// Headless dedicated servers never render cosmetic body IK.
		Policy.bEnableHandIK = false;
		Policy.bEnableFootIK = false;
	}
	return Policy;
}
void UProject_JCharacterAnimInstance::ApplyOptimizationPolicy(const FProject_JAnimOptimizationPolicy& NewPolicy)
{
	check(IsInGameThread());
	CurrentOptimizationPolicy = NewPolicy;
}

FProject_JAnimationBudgetSettings UProject_JCharacterAnimInstance::GetEffectiveAnimationBudgetSettings() const
{
 if(const auto* Profile=GetLocomotionProfile()) return Profile->GetResolvedAnimationBudgetSettings();
 return FProject_JAnimationBudgetSettings();
}
