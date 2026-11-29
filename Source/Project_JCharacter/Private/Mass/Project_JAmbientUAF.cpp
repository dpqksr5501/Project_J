#include "Mass/Project_JAmbientUAF.h"

#if WITH_EDITOR
#include "Asset/UAFAnimGraphAssetData.h"
#include "Component/AnimNextComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Factory/AnimGraphFactory.h"
#include "Factory/AnimNextSimpleAnimGraphBuilder.h"
#include "Factory/SystemFactory.h"
#include "Fragments/MassUAFComponentFragment.h"
#include "GameFramework/Actor.h"
#include "Injection/InjectionUtils.h"
#include "MassCharacterTrajectoryFragments.h"
#include "MassEntityManager.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"
#include "MassProcessor.h"
#include "Module/ModuleTaskContext.h"
#include "Module/AnimNextModule.h"
#include "Module/UAFSystemAssetData.h"
#include "Traits/BlendSpacePlayerTraitData.h"
#include "Variables/AnimNextVariableReference.h"

FProjectJAmbientUAF::FProjectJAmbientUAF() = default;
FProjectJAmbientUAF::~FProjectJAmbientUAF() = default;

TOptional<float> FProjectJAmbientUAFReadback::GetPhase() const
{
	if (!Request || !Request->IsPlaying()) return {};
	const auto& Timeline = Request->GetTimelineState();
	if (!Timeline.IsFinite() || Timeline.GetDuration() <= UE_SMALL_NUMBER) return {};
	return Timeline.GetPositionRatio();
}

FMassEntityHandle FProjectJAmbientUAF::Register(FMassEntityManager& Entities, USkeletalMeshComponent& Mesh,
	const UBlendSpace& Space, float Speed, float Phase, UUAFComponent*& OutComponent, FProjectJAmbientUAFReadback& Readback)
{
	using namespace UE::UAF;
	AActor* Owner = Mesh.GetOwner();
	if (!Owner || Owner->FindComponentByClass<UUAFComponent>()) return {};
	if (!Archetype.IsValid())
	{
		// The installed plugin keeps its processor and const-shared configuration private.
		// Use reflected types and public Mass execution, with an explicit failure on API changes.
		auto* ProcessorType = FindObject<UClass>(nullptr, TEXT("/Script/UAFMass.CharacterTrajectoryToUAFProcessor"));
		auto* SharedType = FindObject<UScriptStruct>(nullptr, TEXT("/Script/UAFMass.CharacterTrajectoryUAFData"));
		WrapperType = FindObject<UScriptStruct>(nullptr, TEXT("/Script/UAFMass.MassUAFComponentWrapperFragment"));
		if (!ensureMsgf(ProcessorType && ProcessorType->IsChildOf(UMassProcessor::StaticClass()) && SharedType && WrapperType,
			TEXT("UAFMass trajectory bridge unavailable (processor=%s config=%s wrapper=%s)"),
			*GetNameSafe(ProcessorType), *GetNameSafe(SharedType), *GetNameSafe(WrapperType.Get()))) return {};
		const FInstancedStruct Defaults(SharedType);
		Shared.Add(Entities.GetOrCreateConstSharedFragment(*SharedType, Defaults.GetMemory()));
		Shared.Sort();
		FMassArchetypeCompositionDescriptor Composition;
		Composition.Add(FCharacterTrajectoryFragment::StaticStruct());
		Composition.Add(WrapperType.Get());
		Composition.Add(SharedType);
		Archetype = Entities.CreateArchetype(Composition);
		Bridge.Reset(NewObject<UMassProcessor>(Entities.GetOwner(), ProcessorType));
		Bridge->CallInitialize(Entities.GetOwner(), Entities.AsShared());
	}
	auto& Graph = Graphs.FindOrAdd(&Space);
	if (!Graph)
	{
		InputsType = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Project_JAnimationNodes.Project_JAmbientUAFInputs"));
		LocomotionType = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Project_JAnimationNodes.Project_JAmbientUAFLocomotion"));
		if (!ensureMsgf(InputsType && LocomotionType, TEXT("Project J UAF locomotion or input variables unavailable"))) return {};
		FBlendSpacePlayerData Player;
		Player.BlendSpace = &Space;
		Player.LoopMode = EAnimAssetLoopMode::ForceLoop;
		FAnimNextSimpleAnimGraphBuilder GraphBuilder;
		GraphBuilder.AddTraitStructView(0, ETraitVariableMapping::None, Player);
		GraphBuilder.AddVariableStruct(LocomotionType.Get());
		GraphBuilder.AddVariableMapping(FAnimNextVariableReference::FromName(TEXT("AmbientSpeed"), LocomotionType.Get()),
			0, 0, GET_MEMBER_NAME_CHECKED(FBlendSpacePlayerData, XAxisSamplePoint));
		GraphBuilder.AddVariableMapping(FAnimNextVariableReference::FromName(TEXT("AmbientStartPhase"), LocomotionType.Get()),
			0, 0, GET_MEMBER_NAME_CHECKED(FBlendSpacePlayerData, StartPosition));
		Graph.Reset(FAnimGraphFactory::BuildGraph(GraphBuilder));
		if (!ensureMsgf(Graph.IsValid(), TEXT("Unable to build the ambient UAF BlendSpace graph"))) return {};
	}
	if (!System)
	{
		InjectionSiteType = FindObject<UScriptStruct>(nullptr, TEXT("/Script/UAFAnimGraph.AnimNextInjectionSiteTraitSharedData"));
		const auto* InjectionComponentType = FindObject<UScriptStruct>(nullptr, TEXT("/Script/UAFAnimGraph.AnimNextModuleInjectionComponent"));
		if (!ensureMsgf(InjectionSiteType && InjectionComponentType, TEXT("UAF default graph host unavailable"))) return {};
		const FUAFGraphFactoryAsset_Graph Asset(Graph.Get());
		const auto Params = FSystemFactory::GetDefaultParamsForAsset(Asset);
		FUAFSimpleSystemBuilder Builder(static_cast<const FUAFSimpleSystemBuilder&>(Params.GetBuilder()));
		Builder.AddVariablesStruct(InputsType);
		TInstancedStruct<FUAFAssetInstanceComponent> InjectionComponent;
		InjectionComponent.InitializeAsScriptStruct(InjectionComponentType);
		Builder.AddComponentInstancedStruct(MoveTemp(InjectionComponent));
		System.Reset(FSystemFactory::BuildSystem(Builder));
		if (!ensureMsgf(System.IsValid(), TEXT("Unable to build ambient UAF locomotion for %s"), *Space.GetPathName())) return {};
	}
	auto* UAF = NewObject<UUAFComponent>(Owner, NAME_None, RF_Transient);
	UAF->SetAsset(TInstancedStruct<FUAFSystemFactoryAsset>::Make<FUAFSystemFactoryAsset_System>(System.Get()));
	if (!ensureMsgf(UAF->GetOutputSkeletalMeshComponent() == &Mesh, TEXT("UAF selected a different NPC mesh")))
	{
		UAF->DestroyComponent();
		return {};
	}
	UAF->RegisterComponent();
	const auto SpeedInput = FAnimNextVariableReference::FromName(TEXT("AmbientSpeed"), LocomotionType.Get());
	const auto PhaseInput = FAnimNextVariableReference::FromName(TEXT("AmbientStartPhase"), LocomotionType.Get());
	// A built system carries the variable layout. Attach the actual graph to
	// each instance and read its evaluated timeline when returning to the ABP.
	FInjectionRequestArgs RequestArgs;
	RequestArgs.Site = FInjectionSite(FAnimNextVariableReference::FromName(TEXT("Graph"), InjectionSiteType.Get()));
	RequestArgs.Object = const_cast<UUAFAnimGraph*>(Graph.Get());
	RequestArgs.LifetimeType = EAnimNextInjectionLifetimeType::ForcePersistent;
	RequestArgs.bTrackTimelineProgress = true;
	RequestArgs.BlendInSettings.Blend.BlendTime = 0.f;
	Readback.Request = FInjectionUtils::Inject(UAF, MoveTemp(RequestArgs));
	if (!Readback.Request)
	{
		UAF->DestroyComponent();
		return {};
	}
	Readback.Request->QueueTask([SpeedInput, PhaseInput, Speed, Phase](const FInstanceTaskContext& Context)
	{
		const bool bSetSpeed = Context.SetVariable(SpeedInput, Speed);
		const bool bSetPhase = Context.SetVariable(PhaseInput, Phase);
		ensureMsgf(bSetSpeed && bSetPhase, TEXT("Unable to seed the ambient UAF locomotion graph"));
	});
	const FMassEntityHandle Entity = Entities.CreateEntity(Archetype, Shared);
	const auto Wrapper = Entities.GetFragmentDataStruct(Entity, WrapperType);
	static_cast<FMassUAFComponentWrapperFragment*>(static_cast<void*>(Wrapper.GetMemory()))->Component = UAF;
	OutComponent = UAF;
	return Entity;
}

void FProjectJAmbientUAF::Update(FMassEntityManager& Entities, FMassEntityHandle Entity,
	const FTransform& Transform, const FVector& Velocity, float DeltaSeconds,
	const TSharedPtr<FProjectJAmbientUAFReadback>& Readback)
{
	using namespace UE::UAF;
	auto& Row = Entities.GetFragmentDataChecked<FCharacterTrajectoryFragment>(Entity);
	Row.MeshRootWorldTransform = Transform;
	Row.SteeringTarget = Transform.GetRotation();
	Row.Trajectory.Samples.SetNum(2);
	Row.Trajectory.Samples[0].SetTransform(Transform);
	Row.Trajectory.Samples[1].SetTransform(Transform);
	Row.Trajectory.Samples[1].TimeInSeconds = DeltaSeconds;
	Row.Trajectory.Samples[1].Position += Velocity * DeltaSeconds;
	const auto TrajectoryName = FAnimNextVariableReference::FromName(TEXT("Trajectory"), InputsType.Get());
	const auto SpeedInput = FAnimNextVariableReference::FromName(TEXT("AmbientSpeed"), LocomotionType.Get());
	Readback->Request->QueueTask([TrajectoryName, SpeedInput, WeakReadback = Readback.ToWeakPtr()](const FInstanceTaskContext& Context)
	{
		const auto Readback = WeakReadback.Pin();
		if (!Readback) return;
		float Speed = 0.f;
		bool bValidSample = false;
		Context.AccessVariable<FTransformTrajectory>(TrajectoryName, [&Speed, &bValidSample](FTransformTrajectory& Trajectory)
		{
			if (Trajectory.Samples.Num() != 2) return;
			const float Step = Trajectory.Samples[1].TimeInSeconds;
			if (Step <= UE_SMALL_NUMBER) return;
			Speed = FVector::Dist2D(Trajectory.Samples[1].Position, Trajectory.Samples[0].Position) / Step;
			bValidSample = true;
		});
		if (bValidSample && Context.SetVariable(SpeedInput, Speed))
		{
			Readback->Speed.Store(Speed);
			++Readback->InputFrames;
		}
	});
}

void FProjectJAmbientUAF::Run(FMassEntityManager& Entities, float DeltaSeconds) const
{
	if (!Bridge) return;
	UE::Mass::FProcessingContext Context(Entities.AsShared(), DeltaSeconds);
	UE::Mass::Executor::Run(*Bridge, Context);
}
#endif
