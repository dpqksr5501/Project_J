#pragma once

#if WITH_EDITOR
#include "Mass/EntityHandle.h"
#include "MassArchetypeTypes.h"
#include "MassEntityTypes.h"
#include "UObject/StrongObjectPtr.h"

class UBlendSpace;
class UMassProcessor;
class USkeletalMeshComponent;
class UUAFComponent;
class UUAFAnimGraph;
class UUAFSystem;
struct FMassEntityManager;
namespace UE::UAF { struct FInjectionRequest; }

struct FProjectJAmbientUAFReadback
{
	TAtomic<uint32> InputFrames{0};
	TAtomic<float> Speed{0.f};
	TSharedPtr<UE::UAF::FInjectionRequest> Request;
	TOptional<float> GetPhase() const;
};

struct FProjectJAmbientUAF
{
	FProjectJAmbientUAF();
	~FProjectJAmbientUAF();

	FMassEntityHandle Register(FMassEntityManager& Entities, USkeletalMeshComponent& Mesh, const UBlendSpace& Space,
		float Speed, float Phase, UUAFComponent*& OutComponent, FProjectJAmbientUAFReadback& Readback);
	void Update(FMassEntityManager& Entities, FMassEntityHandle Entity,
		const FTransform& Transform, const FVector& Velocity, float DeltaSeconds,
		const TSharedPtr<FProjectJAmbientUAFReadback>& Readback);
	void Run(FMassEntityManager& Entities, float DeltaSeconds) const;

private:
	FMassArchetypeHandle Archetype;
	FMassArchetypeSharedFragmentValues Shared;
	TObjectPtr<UScriptStruct> WrapperType;
	TObjectPtr<UScriptStruct> InputsType;
	TObjectPtr<UScriptStruct> LocomotionType;
	TObjectPtr<UScriptStruct> InjectionSiteType;
	TStrongObjectPtr<UMassProcessor> Bridge;
	TMap<const UBlendSpace*, TStrongObjectPtr<const UUAFAnimGraph>> Graphs;
	TStrongObjectPtr<const UUAFSystem> System;
};
#endif
