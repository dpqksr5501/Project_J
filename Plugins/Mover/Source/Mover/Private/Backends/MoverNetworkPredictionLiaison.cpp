// Copyright Epic Games, Inc. All Rights Reserved.

#include "Backends/MoverNetworkPredictionLiaison.h"
#include "NetworkPredictionModelDefRegistry.h"
#include "NetworkPredictionProxyInit.h"
#include "NetworkPredictionProxyWrite.h"
#include "GameFramework/Actor.h"
#include "InputContainerStruct.h"
#include "KinematicActorSimulation.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "DefaultMovementSet/Modes/SmoothWalkingState.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#endif
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverNetworkPredictionLiaison)


#define LOCTEXT_NAMESPACE "Mover"

// ----------------------------------------------------------------------------------------------------------
//	FMoverActorModelDef: the piece that ties everything together that we use to register with the NP system.
// ----------------------------------------------------------------------------------------------------------

class FMoverActorModelDef : public FNetworkPredictionModelDef
{
public:

	NP_MODEL_BODY();

	using Simulation = UMoverNetworkPredictionLiaisonComponent;
	using StateTypes = KinematicMoverStateTypes;
	using Driver = UMoverNetworkPredictionLiaisonComponent;

	// Independent interpolation consumes the final motion and gameplay state.
	// Its view has no input, and only the walk simulation advances the spring.
	static void NetSendInterpolated(const FNetSerializeParams& P, FMoverSyncState* State)
	{
		FMoverInputCmdContext EmptyInput;
		EmptyInput.NetSerialize(P);
		State->NetSerializeSync(P, FSmoothWalkingState::StaticStruct());
	}

#if !UE_BUILD_SHIPPING
 // Decode-storage coordinates, not guessed world coordinates. Based movement
 // serializes base-relative values; the base-use wire bit is not retained here.
 static void CaptureModelWireScalars(const FMoverSyncState* State,float* Out)
 {
  const auto* Data=State?State->SyncStateCollection.FindDataByType<FMoverDefaultSyncState>():nullptr;
  if(!Data) return;
  const FVector Position=Data->GetLocation_BaseSpace(), Velocity=Data->GetVelocity_BaseSpace();
  const float Values[4]={float(Position.X),float(Position.Y),float(Velocity.X),float(Velocity.Y)};
  for(float Value:Values) if(!FMath::IsFinite(Value)) return;
  for(int32 I=0;I<4;++I) Out[I]=Values[I];
 }
#endif
	static const TCHAR* GetName() { return TEXT("MoverActor"); }
	static constexpr int32 GetSortPriority() { return (int32)ENetworkPredictionSortPriority::PreKinematicMovers; }
};

NP_MODEL_REGISTER(FMoverActorModelDef);

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJInterpolatedMoverTest, "ProjectJ.NetworkPrediction.InterpolatedMover",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJInterpolatedMoverTest::RunTest(const FString&)
{
	FMoverSyncState Authority, Received;
	FMoverInputCmdContext Input;
	Input.InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>();
	Authority.MovementMode = TEXT("Falling");
	auto& Data = Authority.SyncStateCollection;
	const FVector Position(21, -42, 77);
	const FVector Velocity(123, 0, -234);
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		Data.Empty();
		if (Pass == 0) Data.FindOrAddMutableDataByType<FSmoothWalkingState>();
		Data.FindOrAddMutableDataByType<FMoverDefaultSyncState>().SetTransforms_WorldSpace(
			Position, FRotator::ZeroRotator, Velocity, FVector::ZeroVector);
		if (Pass == 1) Data.FindOrAddMutableDataByType<FSmoothWalkingState>();
		const auto* Spring = Data.FindDataByType<FSmoothWalkingState>();
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		FObjectAndNameAsStringProxyArchive Save(Writer, false);
		FMoverActorModelDef::NetSendInterpolated(FNetSerializeParams(Save), &Authority);
		TestTrue(TEXT("Authority retains its original spring"), Spring == Data.FindDataByType<FSmoothWalkingState>());
		if (!TestFalse(TEXT("Save succeeds"), Save.IsError())) return false;
		FMemoryReader Reader(Bytes);
		FObjectAndNameAsStringProxyArchive Load(Reader, false);
		Input.NetSerialize(FNetSerializeParams(Load));
		Received.NetSerialize(FNetSerializeParams(Load));
		TestTrue(TEXT("Normal decoder consumes the entire stream"), !Load.IsError() && Reader.AtEnd());
		TestEqual(TEXT("Mode"), Received.MovementMode, Authority.MovementMode);
		TestTrue(TEXT("Reused input is cleared"), Input.InputCollection.GetDataArray().IsEmpty());
		TestEqual(TEXT("Only presentation state remains"), Received.SyncStateCollection.GetDataArray().Num(), 1);
		const auto* Motion = Received.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
		if (!TestNotNull(TEXT("Motion retained"), Motion)) return false;
		TestTrue(TEXT("Position"), Motion->GetLocation_BaseSpace().Equals(Position, 0.01));
		TestTrue(TEXT("Velocity"), Motion->GetVelocity_BaseSpace().Equals(Velocity, 0.1));
	}
	return true;
}
#endif



UMoverNetworkPredictionLiaisonComponent::UMoverNetworkPredictionLiaisonComponent()
{
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
	PrimaryComponentTick.bCanEverTick = true;

	bWantsInitializeComponent = true;
	bAutoActivate = true;
	SetIsReplicatedByDefault(true);

	SimulationClass = UKinematicActorSimulation::StaticClass();
}

void UMoverNetworkPredictionLiaisonComponent::ProduceInput(const int32 DeltaTimeMS, FMoverInputCmdContext* Cmd)
{
	check(MoverComp);
	MoverComp->ProduceInput(DeltaTimeMS, Cmd);
}

bool UMoverNetworkPredictionLiaisonComponent::ShouldReconcile(const FMoverSyncState* PredictedState, const FMoverSyncState* AuthorityState) const
{
	return PredictedState->ShouldReconcile(*AuthorityState);
}

bool UMoverNetworkPredictionLiaisonComponent::ShouldReconcile(const FMoverAuxStateContext* PredictedState, const FMoverAuxStateContext* AuthorityState) const
{
	return PredictedState->ShouldReconcile(*AuthorityState);
}

void UMoverNetworkPredictionLiaisonComponent::RestoreFrame(const FMoverSyncState* SyncState, const FMoverAuxStateContext* AuxState)
{
	const UNetworkPredictionWorldManager& Manager = *UNetworkPredictionWorldManager::ActiveInstance;
	if (Manager.PreferredDefaultTickingPolicy() == ENetworkPredictionTickingPolicy::Independent)
	{
		const FVariableTickState& TickState = Manager.GetVariableTickState();
		const auto& Tick = TickState.Frames[TickState.ConfirmedFrame];
		RestoreFrame(SyncState, AuxState, FNetSimTimeStep{Tick.DeltaMS, Tick.TotalMS, TickState.ConfirmedFrame + 1});
	}
	else
	{
		RestoreFrame(SyncState, AuxState, Manager.GetFixedTickState().GetNextTimeStep());
	}
}

void UMoverNetworkPredictionLiaisonComponent::RestoreFrame(const FMoverSyncState* SyncState, const FMoverAuxStateContext* AuxState,
	const FNetSimTimeStep& FirstReplayStep)
{
	check(MoverComp);
	check(Simulation);
	FMoverTimeStep MoverTimeStep;
	MoverTimeStep.ServerFrame = FirstReplayStep.Frame;
	MoverTimeStep.BaseSimTimeMs = FirstReplayStep.TotalSimulationTime;
	MoverTimeStep.StepMs = 0;

	Simulation->RollbackToPriorState(MoverTimeStep, *SyncState, *AuxState);

	MoverComp->OnSimulationRollback(SyncState, AuxState, MoverTimeStep);
}

void UMoverNetworkPredictionLiaisonComponent::FinalizeFrame(const FMoverSyncState* SyncState, const FMoverAuxStateContext* AuxState)
{
	ensureMsgf(IsInGameThread(), TEXT("%hs must only be called on the game thread"), __FUNCTION__);

	check(MoverComp);

	const FNetworkPredictionSettings NetworkPredictionSettings = UNetworkPredictionWorldManager::ActiveInstance->GetSettings();
	if (MoverComp->GetOwnerRole() == ROLE_SimulatedProxy && NetworkPredictionSettings.SimulatedProxyNetworkLOD == ENetworkLOD::Interpolated)
	{
		FMoverInputCmdContext InputCmd;
		MoverComp->TickInterpolatedSimProxy(MoverComp->GetLastTimeStep(), InputCmd, MoverComp, MoverComp->GetSyncState(), *SyncState, *AuxState);
	}
	
	MoverComp->FinalizeFrame(SyncState, AuxState);
}

void UMoverNetworkPredictionLiaisonComponent::FinalizeSmoothingFrame(const FMoverSyncState* SyncState, const FMoverAuxStateContext* AuxState)
{
	check(MoverComp);
	MoverComp->FinalizeSmoothingFrame(SyncState, AuxState);
}

void UMoverNetworkPredictionLiaisonComponent::InitializeSimulationState(FMoverSyncState* OutSync, FMoverAuxStateContext* OutAux)
{
	check(MoverComp);
	check(Simulation);
	StartingOutSync = OutSync;
	StartingOutAux = OutAux;

	Simulation->InitializeSimulationState(*StartingOutSync, *StartingOutAux);

	MoverComp->OnSimulationStateInitialized(*OutSync, *OutAux);

}

void UMoverNetworkPredictionLiaisonComponent::SimulationTick(const FNetSimTimeStep& TimeStep, const TNetSimInput<KinematicMoverStateTypes>& SimInput, const TNetSimOutput<KinematicMoverStateTypes>& SimOutput)
{
	check(MoverComp);
	check(Simulation);

	if (!HasBegunPlay())	// If we're not ready to run yet, maintain the same simulation state
	{
		*SimOutput.Sync = *SimInput.Sync;
		*SimOutput.Aux.Get() = *SimInput.Aux;
		return;
	}

	FMoverSimContext SimContext;
	SimContext.Simulation = Simulation;
	SimContext.Blackboard = Simulation->GetRollbackBlackboardSimWrapper();
	SimContext.SimulationOwner = MoverComp;

	FMoverTickStartData StartData;
	FMoverTickEndData EndData;

	StartData.InputCmd  = *SimInput.Cmd;
	StartData.SyncState = *SimInput.Sync;
	StartData.AuxState  = *SimInput.Aux;

	// Ensure persistent SyncStates are present in the start state for a SimTick.
	// TODO: Consider moving this functionality to a common utility in the Simulation
	for (const FMoverDataPersistence& PersistentSyncEntry : MoverComp->PersistentSyncStateDataTypes)
	{
		StartData.SyncState.SyncStateCollection.FindOrAddDataByType(PersistentSyncEntry.RequiredType);
	}
	
	FMoverTimeStep MoverTimeStep;

	MoverTimeStep.ServerFrame	= TimeStep.Frame;
	MoverTimeStep.BaseSimTimeMs = TimeStep.TotalSimulationTime;
	MoverTimeStep.StepMs		= TimeStep.StepMS;

	MoverComp->OnPreSimulate(MoverTimeStep, StartData);

	Simulation->DoSimulationTick(MoverTimeStep, StartData, OUT EndData);

	MoverComp->OnPostSimulate(MoverTimeStep, StartData, EndData);

	*SimOutput.Sync = EndData.SyncState;
    *SimOutput.Aux.Get() = EndData.AuxState;
}


double UMoverNetworkPredictionLiaisonComponent::GetCurrentSimTimeMs()
{
	return NetworkPredictionProxy.GetTotalSimTimeMS();
}

int32 UMoverNetworkPredictionLiaisonComponent::GetCurrentSimFrame()
{
	return NetworkPredictionProxy.GetPendingFrame();
}


bool UMoverNetworkPredictionLiaisonComponent::ReadPendingSyncState(OUT FMoverSyncState& OutSyncState)
{
	if (const FMoverSyncState* PendingSyncState = NetworkPredictionProxy.ReadSyncState<FMoverSyncState>(ENetworkPredictionStateRead::Simulation))
	{
		OutSyncState = *PendingSyncState;
		return true;
	}

	return false;
}

bool UMoverNetworkPredictionLiaisonComponent::WritePendingSyncState(const FMoverSyncState& SyncStateToWrite)
{
	bool bDidWriteSucceed = NetworkPredictionProxy.WriteSyncState<FMoverSyncState>([&SyncStateToWrite](FMoverSyncState& PendingSyncStateRef)
		{
			PendingSyncStateRef = SyncStateToWrite;
		}) != nullptr;

	return bDidWriteSucceed;
}


bool UMoverNetworkPredictionLiaisonComponent::ReadPresentationSyncState(OUT FMoverSyncState& OutSyncState)
{
	if (const FMoverSyncState* PendingSyncState = NetworkPredictionProxy.ReadSyncState<FMoverSyncState>(ENetworkPredictionStateRead::Presentation))
	{
		OutSyncState = *PendingSyncState;
		return true;
	}

	return false;
}


bool UMoverNetworkPredictionLiaisonComponent::WritePresentationSyncState(const FMoverSyncState& SyncStateToWrite)
{
	bool bDidWriteSucceed = NetworkPredictionProxy.WritePresentationSyncState<FMoverSyncState>([&SyncStateToWrite](FMoverSyncState& PresentationSyncStateRef)
		{
			PresentationSyncStateRef = SyncStateToWrite;
		}) != nullptr;

	return bDidWriteSucceed;
}


bool UMoverNetworkPredictionLiaisonComponent::ReadPrevPresentationSyncState(FMoverSyncState& OutSyncState)
{
	if (const FMoverSyncState* PrevPresentationSyncState = NetworkPredictionProxy.ReadPrevPresentationSyncState<FMoverSyncState>())
	{
		OutSyncState = *PrevPresentationSyncState;
		return true;
	}

	return false;
}


bool UMoverNetworkPredictionLiaisonComponent::WritePrevPresentationSyncState(const FMoverSyncState& SyncStateToWrite)
{
	bool bDidWriteSucceed = NetworkPredictionProxy.WritePrevPresentationSyncState<FMoverSyncState>([&SyncStateToWrite](FMoverSyncState& PresentationSyncStateRef)
		{
			PresentationSyncStateRef = SyncStateToWrite;
		}) != nullptr;

	return bDidWriteSucceed;
}

void UMoverNetworkPredictionLiaisonComponent::ResetSimulation()
{
	SetupSimulation();
}


#if WITH_EDITOR
EDataValidationResult UMoverNetworkPredictionLiaisonComponent::ValidateData(FDataValidationContext& Context, const UMoverComponent& ValidationMoverComp) const
{
	if (const AActor* OwnerActor = ValidationMoverComp.GetOwner())
	{
		if (OwnerActor->IsReplicatingMovement())
		{
			Context.AddError(FText::Format(LOCTEXT("ConflictingReplicateMovementProperty", "The owning actor ({0}) has the ReplicateMovement property enabled. This will conflict with Network Prediction and cause poor quality movement. Please disable it."),
				FText::FromString(GetNameSafe(OwnerActor))));

			return EDataValidationResult::Invalid;
		}
	}

	return EDataValidationResult::Valid;
}
#endif // WITH_EDITOR

void UMoverNetworkPredictionLiaisonComponent::BeginPlay()
{
	Super::BeginPlay();

	if (StartingOutSync && StartingOutAux)
	{
		if (FMoverDefaultSyncState* StartingSyncState = StartingOutSync->SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>())
		{
			const FTransform UpdatedComponentTransform = MoverComp->GetUpdatedComponentTransform();
			// if our location has changed between initialization and begin play (ex: Actors sharing an exact start location and one gets "pushed" to make them fit) lets write the new location to avoid any disagreements
			if (!UpdatedComponentTransform.GetLocation().Equals(StartingSyncState->GetLocation_WorldSpace()))
			{
				StartingSyncState->SetTransforms_WorldSpace(UpdatedComponentTransform.GetLocation(),
													 UpdatedComponentTransform.GetRotation().Rotator(),
													 FVector::ZeroVector,
													 FVector::ZeroVector);	// no initial velocity
			}
		}
	}
}


void UMoverNetworkPredictionLiaisonComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	if (Simulation)
	{
		Simulation->Uninit();
		Simulation = nullptr;
	}

	MoverComp = nullptr;

	Super::EndPlay(Reason);
}

void UMoverNetworkPredictionLiaisonComponent::InitializeComponent()
{
	SetupSimulation();

	Super::InitializeComponent();
}


void UMoverNetworkPredictionLiaisonComponent::UninitializeComponent()
{
	NetworkPredictionProxy.EndPlay();

	if (Simulation)
	{
		Simulation->Uninit();
		Simulation = nullptr;
	}

	Super::UninitializeComponent();
}

void UMoverNetworkPredictionLiaisonComponent::RegisterComponentTickFunctions(bool bRegister)
{
	Super::RegisterComponentTickFunctions(bRegister);
}

void UMoverNetworkPredictionLiaisonComponent::InitializeNetworkPredictionProxy()
{
	MoverComp = GetOwner()->FindComponentByClass<UMoverComponent>();


	if (ensureAlwaysMsgf(MoverComp, TEXT("UMoverNetworkPredictionLiaisonComponent on actor %s failed to find associated Mover component. This actor's movement will not be simulated. Verify its setup."), *GetNameSafe(GetOwner())))
	{
		NetworkPredictionProxy.Init<FMoverActorModelDef>(GetWorld(), GetReplicationProxies(), this, this);
	}
}

void UMoverNetworkPredictionLiaisonComponent::SetupSimulation()
{
	MoverComp = GetOwner()->FindComponentByClass<UMoverComponent>();

	if (Simulation)
	{
		Simulation->Uninit();
		Simulation = nullptr;
	}

	if (ensureMsgf(MoverComp, TEXT("Use of UMoverNetworkPredictionLiaisonComponent requires a sibling UMoverComponent. No movement will occur.")))
	{
		Simulation = NewObject<UKinematicActorSimulation>(MoverComp, SimulationClass, *SimulationClass->GetName(), RF_Transient);

		UKinematicActorSimulation::FInitParams SimInitParams;
		// NetworkPrediction's TInstanceFrameState keeps 64 frames. Only client
		// prediction replays events that may already have reached presentation.
		SimInitParams.PredictionEventHistoryFrames = GetNetMode() == NM_Client ? 64 : 0;

		if (MoverComp)
		{
			MoverComp->SetSimulation(*Simulation);

			SimInitParams.StartingMovementMode = MoverComp->StartingMovementMode;
			SimInitParams.World = GetWorld();
			SimInitParams.MoverComp = MoverComp;
			SimInitParams.UpdatedComp = MoverComp->GetUpdatedComponent();

			for (const TPair<FName, TObjectPtr<UBaseMovementMode>>& Element : MoverComp->MovementModes)
			{
				if (Element.Key != NAME_None && Element.Value.Get() != nullptr)
				{
					SimInitParams.ModesToRegister.Add(Element.Key, TWeakObjectPtr<UBaseMovementMode>(Element.Value.Get()));
				}
			}

			for (const TObjectPtr<UBaseMovementModeTransition>& Transition : MoverComp->Transitions)
			{
				if (Transition != nullptr)
				{
					SimInitParams.TransitionsToRegister.Add(TWeakObjectPtr<UBaseMovementModeTransition>(Transition.Get()));
				}
			}
		}

		Simulation->Init(SimInitParams);
	}

}

#undef LOCTEXT_NAMESPACE
