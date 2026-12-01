#include "Mass/Project_JAmbientCrowdSubsystem.h"

#if PROJECT_J_WITH_AMBIENT_MASS
#if WITH_EDITOR
#include "Mass/Project_JAmbientUAF.h"
#include "Component/AnimNextComponent.h"
#include "Containers/Ticker.h"
#endif
#include "Animation/AnimClassInterface.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Animation/BlendSpace.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "AnimNodes/AnimNode_BlendSpacePlayer.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "MassCharacterFragments.h"
#include "MassCharacterProcessors.h"
#include "MassEntityManager.h"
#include "MassEntityManagerStorage.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"
#include "MassRepresentationFragments.h"
#include "Misc/App.h"
#include "PoseSearch/AnimNode_MotionMatching.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Project_JNPCCharacter.h"
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "AIController.h"
#include "Camera/CameraActor.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "EngineUtils.h"
#include "ImageUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#endif

namespace
{
TAutoConsoleVariable<int32> AmbientCrowdMode(TEXT("ProjectJ.NPC.AmbientCrowd"), 1,
	TEXT("0: original NPC animation; 1: MassCharacters for opted-in residents; 2: editor UAFMass experiment."));

struct FAmbientProviderLoad
{
	TSharedPtr<FStreamableHandle> Handle;
	int32 ResidentCount = 0;
};

struct FAmbientResident
{
	TWeakObjectPtr<UProject_JBudgetedSkeletalMeshComponent> Source;
	TWeakObjectPtr<UAnimInstance> SourceAnim;
	TWeakObjectPtr<UInstancedSkinnedMeshComponent> Batch;
	FSoftObjectPath ProviderPath;
#if WITH_EDITOR
	TWeakObjectPtr<UUAFComponent> UAF;
	TSharedPtr<FProjectJAmbientUAFReadback> UAFReadback;
	uint32 InitialBoneRevision = 0;
	bool bUAFUnsupported = false;
#endif
	TWeakObjectPtr<const UBlendSpace> BlendSpace;
	FMassEntityHandle Entity;
	FPrimitiveInstanceId Instance;
	FTransform LastInstanceTransform;
	int32 Track = INDEX_NONE;
	float LastSpeed = 0.f;
	float LastPhaseError = 0.f;
	float LastPositionError = 0.f;
	double WaitingSince = 0.;
	uint32 Swaps = 0;
#if WITH_EDITOR
	bool bSavedMeshTick = false;
#endif
	bool bMeshOverridden = false;
	bool bRenderUnsupported = false;
	int32 Backend = 0;
};

FAnimNode_BlendSpacePlayerBase* FindGroundPlayer(USkeletalMeshComponent& Mesh, const UBlendSpace* BlendSpace)
{
	UAnimInstance* Anim = Mesh.GetAnimInstance();
	const IAnimClassInterface* AnimClass = Anim ? IAnimClassInterface::GetFromClass(Anim->GetClass()) : nullptr;
	if (!AnimClass || Anim->IsA<UProject_JPlayerAnimInstance>() || !BlendSpace) return nullptr;
	// Join the pose task before reading or seeding the graph's asset player.
	Mesh.HandleExistingParallelEvaluationTask(true, true);
	FAnimNode_BlendSpacePlayerBase* GroundPlayer = nullptr;
	for (const FStructProperty* Property : AnimClass->GetAnimNodeProperties())
	{
		if (Property->Struct->IsChildOf(FAnimNode_MotionMatching::StaticStruct())) return nullptr;
		if (!Property->Struct->IsChildOf(FAnimNode_BlendSpacePlayerBase::StaticStruct())) continue;
		auto* Player = Property->ContainerPtrToValuePtr<FAnimNode_BlendSpacePlayerBase>(Anim);
		if (Player->GetBlendSpace() == BlendSpace && (!GroundPlayer || Player->GetCachedBlendWeight() > GroundPlayer->GetCachedBlendWeight()))
			GroundPlayer = Player;
	}
	return GroundPlayer;
}

float CycleLength(const UBlendSpace& Space, float Speed)
{
	int32 Triangle = INDEX_NONE;
	TArray<FBlendSampleData> Samples;
	if (!Space.GetSamplesFromBlendInput(FVector(Speed, 0., 0.), Samples, Triangle, true)) return 0.f;
	return Space.GetAnimationLengthFromSampleData(Samples);
}

bool CanUseInstance(AProject_JNPCCharacter& NPC, UProject_JBudgetedSkeletalMeshComponent& Mesh, const UAnimSequenceTransformProviderData& Data, bool bInstancedMesh)
{
	const UAnimInstance* Anim = Mesh.GetAnimInstance();
	const auto* SourceMesh = Mesh.GetSkeletalMeshAsset();
	const auto* ClassMesh = NPC.GetClass()->GetDefaultObject<AProject_JNPCCharacter>()->GetMesh();
	const auto* InstanceMesh = Data.GetSkinnedAsset();
	if (!Anim || NPC.IsHidden() || NPC.IsPlayerControlled() || NPC.BrainDefinition || NPC.HasCombatActions() || NPC.IsDead_Implementation()
		|| Mesh.IsCombatCritical() || !Mesh.IsVisible() || !Mesh.ShouldRender() || Mesh.LeaderPoseComponent.IsValid() || !Mesh.IsRegistered()
		|| Mesh.GetAttachParent() != NPC.GetRootComponent() || Mesh.IsUsingAbsoluteLocation() || Mesh.IsUsingAbsoluteRotation()
		|| Anim->IsA<UProject_JPlayerAnimInstance>() || Anim->IsAnyMontagePlaying() || Mesh.IsSimulatingPhysics()
		|| Anim->RootMotionMode == ERootMotionMode::RootMotionFromEverything
		|| !SourceMesh || !ClassMesh || !InstanceMesh || InstanceMesh->GetPhysicsAsset() || SourceMesh != ClassMesh->GetSkeletalMeshAsset()
		|| SourceMesh->GetSkeleton() != InstanceMesh->GetSkeleton() || Data.GetBoundsQuality() != EAnimSequenceBoundsQuality::Conservative
		|| Data.GetBlendSpaces().Num() != 1 || !Data.GetBlendSpaces()[0].BlendSpace)
	{
		return false;
	}
	if (bInstancedMesh)
	{
		if (!Mesh.bEnableAnimation || !Mesh.GetRequestedTickEnabled()
			|| (Mesh.IsUsingExternalTickRateControl() && !Mesh.IsManagedByBudget())) return false;
		const int32 MaterialCount = Mesh.GetNumMaterials();
		if (InstanceMesh->GetNumMaterials() != MaterialCount) return false;
		for (int32 Index = 0; Index < MaterialCount; ++Index)
		{
			if (ClassMesh->GetMaterial(Index) != Mesh.GetMaterial(Index)) return false;
		}
	}
	for (const USceneComponent* Child : Mesh.GetAttachChildren())
		if (IsValid(Child) && (Child->IsA<USkinnedMeshComponent>() || !Child->GetAttachSocketName().IsNone())) return false;
	const auto* Mover = NPC.GetMover();
	return Mover && Mover->IsOnGround();
}

}

struct FProjectJAmbientCrowdState
{
	TMap<TWeakObjectPtr<AProject_JNPCCharacter>, FAmbientResident> Residents;
	TMap<FSoftObjectPath, FAmbientProviderLoad> Providers;
	TSharedPtr<FMassEntityManager> Entities;
	FMassArchetypeHandle Archetype;
#if WITH_EDITOR
	FProjectJAmbientUAF UAF;
	int32 ActiveUAF = 0;
#endif
};

namespace
{
#if WITH_EDITOR
void RestoreUAFSource(FAmbientResident& Resident, USkeletalMeshComponent& Mesh, bool bSeedPose)
{
	Mesh.SetEnableAnimation(true);
	Mesh.SetComponentTickEnabled(Resident.bSavedMeshTick);
	const TOptional<float> Phase = Resident.UAFReadback->GetPhase();
	if (!bSeedPose || !Phase.IsSet() || !Resident.bSavedMeshTick || !Mesh.IsRegistered()) return;

	// The engine applies SetEnableAnimation on the core ticker before this phase seed.
	FTSTicker::GetCoreTicker().AddTicker(TEXT("ProjectJAmbientUAFRestore"), 0.f,
		[WeakMesh = Resident.Source, WeakAnimation = Resident.SourceAnim, Space = Resident.BlendSpace, Phase = Phase.GetValue()](float)
	{
		auto* Source = WeakMesh.Get();
		if (!Source || !Source->IsRegistered() || !IsValid(Source->GetOwner()) || Source->GetOwner()->IsActorBeingDestroyed()) return false;
		const auto* World = Source->GetWorld();
		if (!World || World->bIsTearingDown || !Source->bEnableAnimation || !Source->GetRequestedTickEnabled()
			|| !WeakAnimation.IsValid() || Source->GetAnimInstance() != WeakAnimation.Get()) return false;
		if (auto* Player = FindGroundPlayer(*Source, Space.Get())) Player->SetAccumulatedTime(Phase);
		return false;
	});
}
#endif

void RestoreActor(FProjectJAmbientCrowdState& State, FAmbientResident& Resident, bool bSeedPose)
{
	if (!Resident.Backend) return;
	auto* Batch = Resident.Batch.Get();
	auto* Provider = Batch ? Cast<UAnimSequenceTransformProviderDataInstance>(Batch->GetTransformProvider()) : nullptr;
#if WITH_EDITOR
	if (Resident.Backend == 2) --State.ActiveUAF;
#endif
	if (auto* Mesh = Resident.Source.Get(); Resident.bMeshOverridden && IsValid(Mesh))
	{
		const bool bRestorePose = bSeedPose && Mesh->IsRegistered() && Mesh->GetAnimInstance() == Resident.SourceAnim.Get();
#if WITH_EDITOR
		if (Resident.Backend == 2)
		{
			RestoreUAFSource(Resident, *Mesh, bRestorePose);
		}
		else
#endif
		{
			if (bRestorePose && Provider)
			{
				const auto* Space = Resident.BlendSpace.Get();
				if (auto* Player = FindGroundPlayer(*Mesh, Space))
				{
					const float Cycle = CycleLength(*Space, Resident.LastSpeed);
					if (Cycle > UE_SMALL_NUMBER)
					{
						const float Phase = FMath::Fmod(Provider->GetPosition(Resident.Track, 0).TargetPosition / Cycle, 1.f);
						Player->SetAccumulatedTime(Phase);
						Resident.LastPhaseError = FMath::Abs(Player->GetAccumulatedTime() - Phase);
					}
				}
				FTransform Prior;
				if (Batch && Batch->GetInstanceTransform(Resident.Instance, Prior, true))
					Resident.LastPositionError = FVector::Distance(Prior.GetLocation(), Mesh->GetComponentLocation());
			}
			Mesh->SetAmbientRepresentationActive(false);
			if (bRestorePose && Mesh->GetRequestedTickEnabled())
			{
				Mesh->TickAnimation(0.f, false);
				Mesh->RefreshBoneTransforms();
			}
		}
	}
#if WITH_EDITOR
	if (auto* UAF = Resident.UAF.Get()) UAF->DestroyComponent();
	Resident.UAF.Reset();
	Resident.UAFReadback.Reset();
#endif
	if (Batch) Batch->RemoveInstance(Resident.Instance);
	if (Provider) Provider->DeallocateTrack(Resident.Track);
	State.Entities->DestroyEntity(Resident.Entity);
	Resident.Instance = {};
	Resident.Source.Reset();
	Resident.SourceAnim.Reset();
	Resident.BlendSpace.Reset();
	Resident.Batch.Reset();
	Resident.Entity = {};
	Resident.Track = INDEX_NONE;
	Resident.Swaps += Resident.bMeshOverridden;
	Resident.bMeshOverridden = false;
	Resident.Backend = 0;
}

void EnsureEntityManager(FProjectJAmbientCrowdState& State, UObject& Owner)
{
	if (State.Entities) return;
	State.Entities = MakeShared<FMassEntityManager>(&Owner);
	FMassEntityManagerStorageInitParams Params;
#if WITH_MASS_CONCURRENT_RESERVE
	Params.Emplace<FMassEntityManager_InitParams_Concurrent>(FMassEntityManager_InitParams_Concurrent{1024, 256});
#else
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Params.Emplace<FMassEntityManager_InitParams_SingleThreaded>();
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif
	State.Entities->Initialize(Params);
}

FAutoConsoleCommandWithWorldAndArgs AmbientCrowdDump(TEXT("ProjectJ.NPC.AmbientCrowd.Dump"),
	TEXT("Report local instance and mesh handoff observations."), FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (World)
			if (const auto* Crowd = World->GetSubsystem<UProject_JAmbientCrowdSubsystem>()) Crowd->DumpPresentation(Args.IsEmpty() ? TEXT("-") : *Args[0]);
	}));
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
bool IsAmbientCrowdPIE(UWorld* World)
{
	return World && World->WorldType == EWorldType::PIE && FParse::Param(FCommandLine::Get(), TEXT("ProjectJAmbientCrowdPIE"));
}

FAutoConsoleCommandWithWorld AmbientCrowdPrepareResident(TEXT("ProjectJ.NPC.AmbientCrowd.TestPrepareResident"),
	TEXT("Move the authored resident to the clear floor of the network presentation fixture."), FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (!IsAmbientCrowdPIE(World) || World->GetNetMode() == NM_Client) return;
		AProject_JNPCCharacter* Resident = nullptr;
		for (TActorIterator<AProject_JNPCCharacter> It(World); It; ++It)
		{
			if (!It->bEnableAmbientCrowdPresentation) continue;
			if (!ensureMsgf(!Resident, TEXT("Expected one authored ambient resident in the PIE fixture"))) return;
			Resident = *It;
		}
		if (!ensureMsgf(Resident && Resident->TeleportTo(FVector(-20100, -20100, 105), FRotator::ZeroRotator),
			TEXT("Could not prepare the authored ambient resident for PIE"))) return;
		if (Resident->GetController()) return;
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		if (auto* AI = World->SpawnActor<AAIController>(Params)) AI->Possess(Resident);
	}));

FAutoConsoleCommandWithWorldAndArgs AmbientCrowdView(TEXT("ProjectJ.NPC.AmbientCrowd.TestView"),
	TEXT("Follow the resident from the requested distance in the local fixture viewport."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!IsAmbientCrowdPIE(World) || Args.Num() != 2) return;
		auto* PC = World->GetFirstPlayerController();
		if (!PC || !PC->IsLocalController()) return;
		for (TActorIterator<AProject_JNPCCharacter> It(World); It; ++It)
		{
			if (It->GetName() != Args[1]) continue;
			FVector Origin = It->GetActorLocation() + FVector(0, 0, 55);
			const double Distance = FCString::Atod(*Args[0]);
			if (Distance < 200. || Distance > 6500.) return;
			const FVector Offset = FVector(-1., -0.45, 0.28).GetSafeNormal() * Distance;
			auto* Camera = Cast<ACameraActor>(PC->GetViewTarget());
			if (!Camera) Camera = World->SpawnActor<ACameraActor>(Origin + Offset, (-Offset).Rotation());
			if (!Camera) return;
			Camera->SetActorLocationAndRotation(Origin + Offset, (-Offset).Rotation());
			PC->SetViewTarget(Camera);
			return;
		}
	}));

FAutoConsoleCommandWithWorldAndArgs AmbientCrowdCapture(TEXT("ProjectJ.NPC.AmbientCrowd.TestCapture"),
	TEXT("Capture the active observer directly from this PIE world."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!IsAmbientCrowdPIE(World) || Args.Num() != 1) return;
		FString Path = FPaths::ConvertRelativePathToFull(Args[0]);
		const FString OutputRoot = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Validation"));
		if (!FPaths::CollapseRelativeDirectories(Path) || !FPaths::IsUnderDirectory(Path, OutputRoot) ||
			FPaths::GetExtension(Path) != TEXT("png") || FPaths::FileExists(Path)) return;
		const auto* PC = World->GetFirstPlayerController();
		const auto* View = PC ? Cast<ACameraActor>(PC->GetViewTarget()) : nullptr;
		if (!View) return;
		FActorSpawnParameters Params;
		Params.ObjectFlags = RF_Transient;
		auto* Capture = World->SpawnActor<ASceneCapture2D>(View->GetActorLocation(), View->GetActorRotation(), Params);
		if (!Capture) return;
		auto* Component = Capture->GetCaptureComponent2D();
		Component->bCaptureEveryFrame = false;
		Component->bCaptureOnMovement = false;
		Component->ShowFlags.SetMotionBlur(false);
		Component->CaptureSource = SCS_FinalColorLDR;
		Component->TextureTarget = NewObject<UTextureRenderTarget2D>(Capture);
		Component->TextureTarget->InitAutoFormat(960, 540);
		Component->CaptureScene();
		FImage Image;
		const bool bSaved = FImageUtils::GetRenderTargetImage(Component->TextureTarget, Image) &&
			FImageUtils::SaveImageByExtension(*Path, Image);
		Capture->Destroy();
		UE_LOG(LogTemp, Display, TEXT("AmbientCrowd capture=%s world=%s saved=%d"), *Path, *World->GetPathName(), bSaved);
	}));
#endif
}
#endif

bool UProject_JAmbientCrowdSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
#if PROJECT_J_WITH_AMBIENT_MASS
	return FApp::CanEverRender() && !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
#else
	return false;
#endif
}

bool UProject_JAmbientCrowdSubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UProject_JAmbientCrowdSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
#if PROJECT_J_WITH_AMBIENT_MASS
	TickHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &ThisClass::Update);
#endif
}

void UProject_JAmbientCrowdSubsystem::Deinitialize()
{
#if PROJECT_J_WITH_AMBIENT_MASS
	FWorldDelegates::OnWorldPostActorTick.Remove(TickHandle);
	if (State)
	{
		for (auto& Pair : State->Residents) RestoreActor(*State, Pair.Value, false);
		State.Reset();
	}
	for (const auto& Pair : Batches)
		if (IsValid(Pair.Value))
			if (auto* Host = Pair.Value->GetOwner(); IsValid(Host) && !Host->IsActorBeingDestroyed()) Host->Destroy();
	Batches.Reset();
#endif
	Super::Deinitialize();
}

void UProject_JAmbientCrowdSubsystem::RegisterNPC(AProject_JNPCCharacter& NPC)
{
#if PROJECT_J_WITH_AMBIENT_MASS
	if (GetWorld()->GetNetMode() == NM_DedicatedServer || NPC.GetWorld() != GetWorld()
		|| !NPC.bEnableAmbientCrowdPresentation || NPC.AmbientCrowdProvider.IsNull()) return;
	if (!State) State = MakeShared<FProjectJAmbientCrowdState>();
	if (State->Residents.Contains(&NPC)) return;
	auto& Resident = State->Residents.Add(&NPC);
	Resident.ProviderPath = NPC.AmbientCrowdProvider.ToSoftObjectPath();
	auto& Load = State->Providers.FindOrAdd(Resident.ProviderPath);
	if (++Load.ResidentCount == 1)
	{
		Load.Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(Resident.ProviderPath);
	}
#endif
}

void UProject_JAmbientCrowdSubsystem::UnregisterNPC(AProject_JNPCCharacter& NPC)
{
#if PROJECT_J_WITH_AMBIENT_MASS
	if (!State) return;
	if (auto* Resident = State->Residents.Find(&NPC))
	{
		RestoreActor(*State, *Resident, false);
		ReleaseProvider(Resident->ProviderPath);
		State->Residents.Remove(&NPC);
	}
#endif
}

void UProject_JAmbientCrowdSubsystem::ReleaseProvider(const FSoftObjectPath& Path)
{
#if PROJECT_J_WITH_AMBIENT_MASS
	auto& Load = State->Providers.FindChecked(Path);
	if (--Load.ResidentCount != 0) return;
	if (auto* Data = Cast<UAnimSequenceTransformProviderData>(Path.ResolveObject()))
	{
		TObjectPtr<UInstancedSkinnedMeshComponent> Batch;
		if (Batches.RemoveAndCopyValue(Data, Batch) && IsValid(Batch))
		{
			if (auto* Host = Batch->GetOwner(); IsValid(Host) && !Host->IsActorBeingDestroyed()) Host->Destroy();
		}
	}
	State->Providers.Remove(Path);
#endif
}

int32 UProject_JAmbientCrowdSubsystem::GetInstanceCount() const
{
#if PROJECT_J_WITH_AMBIENT_MASS
	int32 Count = 0;
	for (const auto& Pair : Batches) if (IsValid(Pair.Value)) Count += Pair.Value->GetInstanceCount();
	return Count;
#else
	return 0;
#endif
}

int32 UProject_JAmbientCrowdSubsystem::GetBackend(const AProject_JNPCCharacter& NPC) const
{
#if PROJECT_J_WITH_AMBIENT_MASS
	const auto* Resident = State ? State->Residents.Find(const_cast<AProject_JNPCCharacter*>(&NPC)) : nullptr;
	return Resident && Resident->bMeshOverridden ? Resident->Backend : 0;
#else
	return 0;
#endif
}

void UProject_JAmbientCrowdSubsystem::DumpPresentation(const TCHAR* Probe) const
{
#if PROJECT_J_WITH_AMBIENT_MASS
	if (!State) return;
	for (const auto& Pair : State->Residents)
		if (auto* NPC = Pair.Key.Get())
		{
			const auto& Row = Pair.Value;
			const auto* Batch = Row.Batch.Get();
			const auto* Mesh = NPC->GetMesh();
			uint32 UAFInputFrames = 0;
			float UAFSpeed = 0.f;
#if WITH_EDITOR
			if (Row.UAFReadback)
			{
				UAFInputFrames = Row.UAFReadback->InputFrames.Load();
				UAFSpeed = Row.UAFReadback->Speed.Load();
			}
#endif
			UE_LOG(LogTemp, Display, TEXT("AmbientCrowd probe=%s world=%s npc=%s instance=%d rendered=%d swaps=%u velocity=%.3f pos_delta=%.4f phase_delta=%.7f uaf_inputs=%u uaf_speed=%.3f source_proxy=%d source_visible=%d source_tick=%d"),
				Probe, *GetWorld()->GetPathName(), *NPC->GetName(), Row.bMeshOverridden ? Row.Backend : 0,
				Batch ? Batch->WasRecentlyRendered() : Mesh && Mesh->WasRecentlyRendered(),
				Row.Swaps, NPC->GetVelocity().Size2D(), Row.LastPositionError, Row.LastPhaseError,
				UAFInputFrames, UAFSpeed, Mesh && Mesh->GetSceneProxy(), Mesh && Mesh->IsVisible(), Mesh && Mesh->IsComponentTickEnabled());
		}
#endif
}

void UProject_JAmbientCrowdSubsystem::Update(UWorld* World, ELevelTick TickType, float DeltaSeconds)
{
#if PROJECT_J_WITH_AMBIENT_MASS
	if (World != GetWorld() || !State || World->bIsTearingDown || TickType == LEVELTICK_TimeOnly) return;
	const int32 Mode = AmbientCrowdMode.GetValueOnGameThread();
#if WITH_EDITOR
	const bool bRequested = Mode == 1 || Mode == 2;
	if (!bRequested && GetInstanceCount() == 0 && State->ActiveUAF == 0) return;
#else
	const bool bRequested = Mode == 1;
	if (!bRequested && GetInstanceCount() == 0) return;
#endif
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_AmbientMassCharacters);
	TArray<FVector, TInlineAllocator<2>> Views;
	for (auto It = World->GetPlayerControllerIterator(); It; ++It)
		if (const auto* Controller = It->Get(); Controller && Controller->IsLocalController() && Controller->GetPawn())
		{
			FVector Location;
			FRotator Rotation;
			Controller->GetPlayerViewPoint(Location, Rotation);
			Views.Add(Location);
		}
	const bool bEnabled = bRequested && !Views.IsEmpty();
	int32 Admitted = 0;
	for (auto It = State->Residents.CreateIterator(); It; ++It)
	{
		auto* NPC = It.Key().Get();
		auto& Resident = It.Value();
		if (!IsValid(NPC) || NPC->IsActorBeingDestroyed())
		{
			RestoreActor(*State, Resident, false);
			ReleaseProvider(Resident.ProviderPath);
			It.RemoveCurrent();
			continue;
		}
		auto* Mesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(NPC->GetMesh());
		const bool bAlternate = Resident.Backend != 0;
		const double Threshold = bAlternate ? 1500. : 2200.;
		const bool bRemote = bEnabled && !Views.ContainsByPredicate([&](const FVector& View)
			{ return FVector::DistSquared(View, NPC->GetActorLocation()) < FMath::Square(Threshold); });
		auto* Data = bRemote && Mesh ? Cast<UAnimSequenceTransformProviderData>(Resident.ProviderPath.ResolveObject()) : nullptr;
		if (!Data || !CanUseInstance(*NPC, *Mesh, *Data, Mode == 1) ||
			(bAlternate && (Resident.Backend != Mode || Resident.Source.Get() != Mesh || Resident.SourceAnim.Get() != Mesh->GetAnimInstance() ||
				(Mode == 1 && (!Resident.Batch.IsValid() || !Resident.Batch->ShouldNaniteSkin()))
#if WITH_EDITOR
				|| (Mode == 2 && !Resident.UAF.IsValid())
#endif
				)))
		{
			RestoreActor(*State, Resident, true);
			continue;
		}
		if (!bAlternate)
		{
			if (Admitted >= 4 || !Mesh->bEnableAnimation) continue;
#if WITH_EDITOR
			if (Mode == 2 && Resident.bUAFUnsupported) continue;
#endif
			if (Mode == 1 && Resident.bRenderUnsupported) continue;
			const auto* Space = Data->GetBlendSpaces()[0].BlendSpace.Get();
			auto* Player = FindGroundPlayer(*Mesh, Space);
			if (!Player || Player->GetCachedBlendWeight() < .98f) continue;
			const float Speed = Player->GetPosition().X;
			const float Cycle = CycleLength(*Space, Speed);
			if (Cycle <= UE_SMALL_NUMBER) continue;
#if WITH_EDITOR
			if (Mode == 2)
			{
				EnsureEntityManager(*State, *this);
				UUAFComponent* Component = nullptr;
				const float Phase = FMath::Clamp(Player->GetAccumulatedTime(), 0.f, 1.f);
				auto Readback = MakeShared<FProjectJAmbientUAFReadback>();
				const auto Entity = State->UAF.Register(*State->Entities, *Mesh, *Space, Speed, Phase, Component, *Readback);
				if (!Entity.IsSet() || !Component)
				{
					Resident.bUAFUnsupported = true;
					continue;
				}
				Resident.Entity = Entity;
				Resident.Source = Mesh;
				Resident.SourceAnim = Mesh->GetAnimInstance();
				Resident.UAF = Component;
				Resident.UAFReadback = MoveTemp(Readback);
				Resident.BlendSpace = Space;
				Resident.Backend = Mode;
				Resident.LastSpeed = Speed;
				Resident.WaitingSince = World->GetTimeSeconds();
				Resident.InitialBoneRevision = Mesh->GetBoneTransformRevisionNumber();
				Resident.bSavedMeshTick = Mesh->GetRequestedTickEnabled();
				Mesh->SetComponentTickEnabled(false);
				Resident.bMeshOverridden = true;
				++Resident.Swaps;
				Mesh->SetEnableAnimation(false);
				++State->ActiveUAF;
				++Admitted;
				continue;
			}
#endif
			auto& Batch = Batches.FindOrAdd(Data);
			if (!Batch)
			{
				FActorSpawnParameters Spawn;
				Spawn.ObjectFlags |= RF_Transient;
				auto* Host = World->SpawnActor<AActor>(Spawn);
				if (!Host) continue;
				Batch = NewObject<UInstancedSkinnedMeshComponent>(Host);
				Host->SetRootComponent(Batch);
				Batch->SetSkinnedAssetAndUpdate(Data->GetSkinnedAsset());
				Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Batch->SetCanEverAffectNavigation(false);
				Batch->SetVisibleInRayTracing(false);
				Batch->SetHasPerInstancePrevTransforms(true);
				Batch->SetTransformProvider(UAnimSequenceTransformProviderDataInstance::CreateAnimSequenceTransformProviderDataInstance(Data, Batch));
				Batch->RegisterComponent();
			}
			if (!Batch->ShouldNaniteSkin()) continue;
			auto* Provider = Cast<UAnimSequenceTransformProviderDataInstance>(Batch->GetTransformProvider());
			if (!Provider || !Data->IsEnabled() || Provider->IsCompiling()) continue;
			const int32 Track = Provider->AllocateTrack();
			FAnimSequenceTrackBlendSpaceData Blend;
			Blend.BlendPosition.X = Speed;
			Blend.Position = FMath::Clamp(Player->GetAccumulatedTime(), 0.f, 1.f) * Cycle;
			if (Track == INDEX_NONE || !Provider->IsEnabled() || !Provider->SetBlendSpaceData(Track, 0, Blend))
			{
				if (Track != INDEX_NONE) Provider->DeallocateTrack(Track);
				continue;
			}
			const auto Instance = Batch->AddInstance(Mesh->GetComponentTransform(), Track, true);
			if (!Instance.IsValid()) { Provider->DeallocateTrack(Track); continue; }
			EnsureEntityManager(*State, *this);
			if (!AnimationProcessor)
			{
				const UScriptStruct* Types[] = {FMassCharacterInstancedAnimationFragment::StaticStruct(), FMassRepresentationAnimationFragment::StaticStruct(),
					FMassRepresentationAnimationBlendSpaceLayersFragment::StaticStruct()};
				State->Archetype = State->Entities->CreateArchetype(Types);
				AnimationProcessor = NewObject<UMassCharacterInstancedAnimationProcessor>(this);
				AnimationProcessor->CallInitialize(this, State->Entities.ToSharedRef());
			}
			Resident.Source = Mesh;
			Resident.SourceAnim = Mesh->GetAnimInstance();
			Resident.BlendSpace = Space;
			Resident.Backend = Mode;
			Resident.Batch = Batch;
			Resident.Entity = State->Entities->CreateEntity(State->Archetype);
			Resident.Instance = Instance;
			Resident.LastInstanceTransform = Mesh->GetComponentTransform();
			Resident.Track = Track;
			Resident.LastSpeed = Speed;
			Resident.WaitingSince = World->GetTimeSeconds();
			++Admitted;
		}
#if WITH_EDITOR
		if (Mode == 2)
		{
			if ((!Resident.UAFReadback->InputFrames.Load() || !Resident.UAFReadback->GetPhase().IsSet()
				|| Mesh->GetBoneTransformRevisionNumber() == Resident.InitialBoneRevision)
				&& World->GetTimeSeconds() - Resident.WaitingSince > 1.)
			{
				RestoreActor(*State, Resident, false);
				Resident.bUAFUnsupported = true;
				continue;
			}
			State->UAF.Update(*State->Entities, Resident.Entity, Mesh->GetComponentTransform(), NPC->GetVelocity(),
				DeltaSeconds, Resident.UAFReadback);
			continue;
		}
#endif
		if (!Resident.bMeshOverridden)
		{
			if (const auto* Batch = Resident.Batch.Get(); Batch && Batch->GetSceneProxy())
			{
				Mesh->SetAmbientRepresentationActive(true);
				Resident.bMeshOverridden = true;
				++Resident.Swaps;
			}
			else if (World->GetTimeSeconds() - Resident.WaitingSince > 1.0)
			{
				RestoreActor(*State, Resident, false);
				Resident.bRenderUnsupported = true;
				continue;
			}
		}
		auto& Input = State->Entities->GetFragmentDataChecked<FMassCharacterInstancedAnimationFragment>(Resident.Entity);
		if (Input.BlendSpaceLayers.IsEmpty()) Input.BlendSpaceLayers.AddDefaulted();
		Input.BlendSpaceLayers[0].LayerIndex = 0;
		Input.BlendSpaceLayers[0].Data.BlendPosition.X = NPC->GetVelocity().Size2D();
	}
#if WITH_EDITOR
	if (State->ActiveUAF) State->UAF.Run(*State->Entities, DeltaSeconds);
#endif
	if (!State->Entities || !AnimationProcessor || GetInstanceCount() == 0) return;
	UE::Mass::FProcessingContext Context(State->Entities, DeltaSeconds);
	UE::Mass::Executor::Run(*AnimationProcessor, Context);
	for (auto& Pair : State->Residents)
	{
		auto& Resident = Pair.Value;
		if (!Resident.Instance.IsValid()) continue;
		auto* Batch = Resident.Batch.Get();
		auto* Source = Resident.Source.Get();
		if (!Batch || !Source) { RestoreActor(*State, Resident, false); continue; }
		const auto& Layers = State->Entities->GetFragmentDataChecked<FMassRepresentationAnimationBlendSpaceLayersFragment>(Resident.Entity);
		const float Speed = Layers.BlendSpaceLayers[0].Data.BlendPosition.X;
		const FTransform Current = Source->GetComponentTransform();
		Batch->SetInstanceTransforms(Resident.Instance, Current, Resident.LastInstanceTransform, true);
		Resident.LastInstanceTransform = Current;
		if (FMath::Abs(Resident.LastSpeed - Speed) >= 1.f)
		{
			auto* Provider = CastChecked<UAnimSequenceTransformProviderDataInstance>(Batch->GetTransformProvider());
			Provider->SetBlendSpacePosition(Resident.Track, 0, FVector2f(Speed, 0.f));
			Resident.LastSpeed = Speed;
		}
	}
#endif
}
