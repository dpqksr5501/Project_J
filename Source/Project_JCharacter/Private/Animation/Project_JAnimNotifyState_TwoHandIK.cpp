// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/Project_JAnimNotifyState_TwoHandIK.h"
#include "Components/Project_JWeaponPresentationComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Actor.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void UProject_JAnimNotifyState_TwoHandIK::NotifyBegin(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, float TotalDuration, const FAnimNotifyEventReference& EventReference)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_TwoHandIKNotify_Begin);
	Super::NotifyBegin(MeshComp, Animation, TotalDuration, EventReference);
	if (AActor* Owner = MeshComp ? MeshComp->GetOwner() : nullptr)
	{
		if (UProject_JWeaponPresentationComponent* Presentation = Owner->FindComponentByClass<UProject_JWeaponPresentationComponent>())
		{
			Presentation->BeginTwoHandGripNotify(EventReference.GetNotifyInstanceID(), SecondaryIKAlpha, PrimaryIKAlpha, bOverridePrimaryIK, ReachabilityOverride);
		}
	}
}

void UProject_JAnimNotifyState_TwoHandIK::NotifyEnd(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& EventReference)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_TwoHandIKNotify_End);
	if (AActor* Owner = MeshComp ? MeshComp->GetOwner() : nullptr)
	{
		if (UProject_JWeaponPresentationComponent* Presentation = Owner->FindComponentByClass<UProject_JWeaponPresentationComponent>())
		{
			Presentation->EndTwoHandGripNotify(EventReference.GetNotifyInstanceID());
		}
	}
	Super::NotifyEnd(MeshComp, Animation, EventReference);
}
