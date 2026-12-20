#include "Testing/Project_JRenderedCrowdFixture.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Project_JLocomotionAnimStateComponent.h"
#include "Movement/Project_JMovementQueries.h"
#include "Movement/Project_JMoverComponent.h"
#include "Movement/Project_JMoverLifecycle.h"
#include "DefaultMovementSet/Settings/CommonLegacyMovementSettings.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "DefaultMovementSet/Modes/SmoothWalkingMode.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/StaticMesh.h"
#include "Engine/CollisionProfile.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Testing/Project_JAuthoredAnimationFixture.h"
#include "Animation/Project_JBodyAnimInstance.h"
#include "UObject/UnrealType.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Equipment/Project_JWeaponPresentationProfile.h"
#include "Animation/Project_JHandContact.h"
#include "Animation/Project_JCharacterAnimInstance.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "Components/Project_JAnimationUpdateCoordinatorComponent.h"
#include "Project_JAbilitySystemComponent.h"
#include "Project_JGameplayTags.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PawnMovementComponent.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "DynamicRHI.h"
#include "RenderTimer.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/IConsoleManager.h"
#include "UnrealClient.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Components/Project_JModularMeshComponent.h"
#include "Mass/Project_JPlayerGPUOutfitSubsystem.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/PackageName.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "ClothingSimulationInstance.h"
#include "ClothingSimulationInteractor.h"
#include "SkeletalRenderPublic.h"
#if !WITH_EDITORONLY_DATA
#include "Rendering/SkeletalMeshRenderData.h"
#endif
#include "Components/Project_JWeaponPresentationComponent.h"
#include "Equipment/Project_JWeaponPresentationActor.h"
#include "Components/Project_JEquipmentRuntimeComponent.h"
#include "System/Project_JVisualAssetSubsystem.h"
#include "System/Project_JPresentationBudgetSubsystem.h"
#include "System/Project_JNPCDecisionSubsystem.h"
#include "EngineUtils.h"
#include "Project_JNPCCharacter.h"
#include "System/Project_JTargetScoringSubsystem.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonWriter.h"
#if WITH_EDITOR
#include "BoneControllers/AnimNode_RigidBody.h"
#include "Chooser.h"
#include "ObjectChooser_Asset.h"
#include "Animation/AnimationAsset.h"
#include "Animation/AnimClassInterface.h"
#include "PoseSearch/AnimNode_MotionMatching.h"
#include "PoseSearch/Chooser/PoseSearchChooserColumn.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "PoseSearch/PoseSearchDerivedData.h"
#include "UObject/UnrealType.h"
#include "UObject/Package.h"
#endif
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITOR
namespace
{
TObjectPtr<UPhysicsAsset>* FindHairTrialAssetSlot(UAnimInstance& Instance, const UPhysicsAsset* Match, bool bVerifyActive)
{
	const auto* Interface = IAnimClassInterface::GetFromClass(Instance.GetClass());
	if (!Interface) return nullptr;
	TObjectPtr<UPhysicsAsset>* Hair = nullptr;
	int32 SkirtNodes = 0;
	for (const FStructProperty* Property : Interface->GetAnimNodeProperties())
	{
		if (Property->Struct != FAnimNode_RigidBody::StaticStruct()) continue;
		auto* Node = Property->ContainerPtrToValuePtr<FAnimNode_RigidBody>(&Instance);
		const UPhysicsAsset* Asset = Node->OverridePhysicsAsset.Get();
		if (!Asset || (bVerifyActive && Node->GetPhysicsAsset() != Asset)) return nullptr;
		if (Asset == Match && !Hair && !Node->bUseDefaultAsSimulated &&
			!Node->bEnableWorldGeometry && !Node->bUseExternalClothCollision)
		{
			Hair = &Node->OverridePhysicsAsset;
		}
		else if (Asset->GetPathName() == TEXT("/Game/Characters/Spellblade/Physics/PA_Spellblade_Skirt.PA_Spellblade_Skirt"))
		{
			++SkirtNodes;
		}
		else return nullptr;
	}
	return SkirtNodes == 1 ? Hair : nullptr;
}
}
#endif

void UProject_JRenderedCrowdFixture::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
#if !UE_BUILD_SHIPPING
	bNetworkObserver = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedClientObserver"));
    const bool RequestedLeaderBoundsProof=FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedCrowdLeaderBoundsProof"));
    bSharedPhysicsBoundsProof=FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedCrowdSharedPhysicsBoundsProof"));
    bLeaderBoundsProof=RequestedLeaderBoundsProof || bSharedPhysicsBoundsProof;
    if (!bNetworkObserver && !bLeaderBoundsProof && !FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdFixture"))) { return; }
	Started = FPlatformTime::Seconds();
	bWithLocalPlayer = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdLocalPlayer"));
	bSimulateMovement = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdMovement"));
 bTrajectoryMetrics = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdTrajectoryMetrics"));
	bMixedWideView = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedMixedWideView"));
	bNPCMetrics = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdNPCMetrics"));
	bRequirePlayerPoseReadiness=FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedCrowdPlayerPoseReadiness"));
	FParse::Value(FCommandLine::Get(),TEXT("ProjectJRenderedCrowdNPCCombatCount="),NPCCombatCount);
	bNPCAuthoredPath=FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedCrowdNPCAuthoredPath"));
	bNPCMetrics |= NPCCombatCount>0;
	FXResourceCount=FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedCrowdMixedFX"))?132:0;
	if (bNPCMetrics)
	{
		NPCDecisionRows = TEXT("phase,frame_id,elapsed_s,phase_game_s,world_time_s,agents,targets,actions,outstanding,core_pending,launched_root_tasks,")
			TEXT("submitted_batches,submitted_decisions,applied_decisions,discarded_decisions,rejected_batches,capacity_deferrals,")
			TEXT("npc_full_tick_ms,npc_collect_apply_ms,npc_shared_capture_ms,npc_action_ms,oldest_ready_capture_age_ms,")
			TEXT("agent_visits,candidate_visits,snapshot_values,result_visits,target_reads,snapshot_builds,cells,linear_fallbacks,observers,observer_candidate_visits,importance_updates,promotions,incomplete_observers,action_visits,action_updates,")
			TEXT("completed_batches,completed_compute_us,completed_core_delivery_ms\n");
	}
	bClothExecutionExperiment=FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedCrowdClothExecutionExperiment"));
	bCloseView = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdCloseView"));
	bSecondaryMotionBudgetExperiment = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdSecondaryMotionBudgetExperiment"));
	bCanonicalProof = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdCanonicalProof"));
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdCount="), CrowdCount);
	CrowdCount = FMath::Clamp(CrowdCount, 1, 200);
	if (bNetworkObserver) { CrowdCount = 200; bWithLocalPlayer = true; bSimulateMovement = true; }
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdNanite="), ExpectedNaniteMode);
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdWeaponVisibility="), WeaponVisibility);
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdWeaponMesh="), ExpectedWeaponMesh);
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdOutput="), Output);
	if (Output.IsEmpty()) { Output = FPaths::ProjectSavedDir() / TEXT("Validation/RenderedCrowd"); }
	IFileManager::Get().MakeDirectory(*Output, true);
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdLayout="), CrowdLayout);
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdDistance="), CrowdDistance);
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdLocomotion="), CrowdLocomotion);
	bMeasureLocomotion = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdLocomotionMetrics"));
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedAmbientNPCMode="), AmbientNPCMode);
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedAmbientNPCCount="), AmbientNPCCount);
	bAmbientNPCOnly = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedAmbientNPCOnly"));
	bAmbientNPCBaseline = bAmbientNPCOnly && FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedAmbientNPCBaseline"));
	bAmbientNPCUAF = bAmbientNPCOnly && FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedAmbientNPCUAF"));
	if (bAmbientNPCOnly && ((bAmbientNPCUAF && !WITH_EDITOR) || AmbientNPCMode != TEXT("Independent") ||
		(AmbientNPCCount != 50 && AmbientNPCCount != 100 && AmbientNPCCount != 200)))
	{ Finish(false, TEXT("Ambient NPC only requires an Editor host and 50, 100 or 200 independent NPCs")); return; }
	if (bAmbientNPCOnly) CrowdCount = 1;
	Attackers = CrowdCount;
	const bool bCustomCount = FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedAttackers="), Attackers);
	const bool bCustomSpread = FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedAttackSpreadMs="), AttackSpreadMs);
	if ((bCustomCount || bCustomSpread) && (bNetworkObserver || !bSimulateMovement || CrowdLayout.IsEmpty() || !CrowdLocomotion.IsEmpty()
		|| bCanonicalProof || AmbientNPCCount || NPCCombatCount || FXResourceCount || bClothExecutionExperiment
		|| Attackers < 0 || Attackers > CrowdCount || AttackSpreadMs < 0 || AttackSpreadMs > 1000
		|| (AttackSpreadMs && Attackers < 2)))
	{
		Finish(false, TEXT("Invalid rendered attack cohort"));
		return;
	}
	ObservedAttacks.Init(false, CrowdCount);
	if (AmbientNPCCount < 0 || AmbientNPCCount > 200 ||
		(AmbientNPCCount > 0 && (CrowdDistance != TEXT("Far") || NPCCombatCount ||
			(AmbientNPCMode != TEXT("Independent") && AmbientNPCMode != TEXT("Shared")))) ||
		(AmbientNPCCount == 0 && !AmbientNPCMode.IsEmpty()))
	{ Finish(false, TEXT("Ambient NPC pose experiment requires a far layout and an independent or shared noncombat cohort")); return; }
	if ((!CrowdDistance.IsEmpty() && CrowdDistance != TEXT("Far")) ||
		(!CrowdLocomotion.IsEmpty() && CrowdLocomotion != TEXT("OTM")) ||
		(CrowdLayout.IsEmpty() && (!CrowdDistance.IsEmpty() || !CrowdLocomotion.IsEmpty() || (bMeasureLocomotion && !bNetworkObserver))))
	{ Finish(false, TEXT("Distance, locomotion and standalone pose-age observations require an explicit crowd layout")); return; }
	if (!CrowdLayout.IsEmpty() && ((CrowdLayout != TEXT("Dense") && CrowdLayout != TEXT("Dispersed")) ||
		(!bAmbientNPCOnly && CrowdCount != 50 && CrowdCount != 100 && CrowdCount != 200) || !bWithLocalPlayer || !bSimulateMovement || bNetworkObserver || bCloseView))
	{ Finish(false, TEXT("Explicit layout requires 50, 100 or 200 characters in standalone rendered movement with local ownership")); return; }
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedCloakTrial="), CloakTrial);
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedCloakHz="), CloakTestHertz);
	bCloakVideo = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCloakVideo"));
	bStaggerCloakCadence = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedStaggerCloakCadence"));
	if ((CloakTestHertz && CloakTestHertz != 10 && CloakTestHertz != 15 && CloakTestHertz != 20 && CloakTestHertz != 30) ||
		(bStaggerCloakCadence && (!CloakTestHertz || CrowdCount < 2 || bCloakVideo)) ||
		((CloakTestHertz || bCloakVideo) && (bNetworkObserver || !bSimulateMovement ||
			(CloakTrial != TEXT("Original") && CloakTrial != TEXT("PhysicsProxy") && (!bCloakVideo || CloakTrial != TEXT("Skinned"))))) ||
		(bCloakVideo && (!bCloseView || CrowdCount != 1 || !IFileManager::Get().MakeDirectory(*(Output / TEXT("ClipFrames")), true))))
	{ Finish(false, TEXT("Invalid cloth cadence or close-view recording workload")); return; }
	if (CloakTestHertz) CloakCadenceRows = TEXT("phase,phase_s,game_s,parts,ticks\n");
#endif
	bCloakGroundAttack = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCloakGroundAttack"));
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedHairTrial="), HairTrial);
	FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedMemoryReserveMiB="), MemoryReserveMiB);
	if (MemoryReserveMiB < 0 || MemoryReserveMiB > 65536 || (MemoryReserveMiB && bNetworkObserver))
	{
		Finish(false, TEXT("Memory reserve is for the standalone fixture and must be in 0..65536 MiB"));
		return;
	}
	if (!HairTrial.IsEmpty() && (!WITH_EDITOR || bNetworkObserver || bLeaderBoundsProof ||
		bSecondaryMotionBudgetExperiment || (CloakTrial != TEXT("Original") && CloakTrial != TEXT("ReducedBodyCollision")) || !bCloakGroundAttack ||
		(HairTrial != TEXT("Original") && HairTrial != TEXT("Reduced"))))
	{
		Finish(false, TEXT("Hair trial requires the standalone Editor workload with original or reduced-collision cloak"));
		return;
	}
	if (!CloakTrial.IsEmpty() && (bNetworkObserver || bLeaderBoundsProof || bClothExecutionExperiment || FXResourceCount ||
		(CloakTrial != TEXT("Original") && CloakTrial != TEXT("Constrained") && CloakTrial != TEXT("NoBodyCollision") &&
		CloakTrial != TEXT("ReducedBodyCollision") && CloakTrial != TEXT("Skinned") && CloakTrial != TEXT("PhysicsProxy"))))
	{
		Finish(false, TEXT("Cloak trial requires the standalone crowd and a supported cloak condition"));
		return;
	}
	if (bCloakGroundAttack && (CloakTrial.IsEmpty() || !bSimulateMovement))
	{
		Finish(false, TEXT("Cloak ground attack requires a movement-enabled cloak trial"));
		return;
	}
	bAvatarLoadout = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedAvatarLoadout"));
	if (bAvatarLoadout && (!FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedGroundCombat")) ||
		!CrowdLocomotion.IsEmpty() || CrowdLayout.IsEmpty() || WeaponVisibility >= 0 || bCanonicalProof ||
		AmbientNPCCount || NPCCombatCount || FXResourceCount))
	{
		Finish(false, TEXT("Avatar loadout requires standalone ground combat, a player layout and unmodified weapons"));
		return;
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedGroundCombat")))
	{
		if (!bCustomCount || Attackers != CrowdCount || AttackSpreadMs || !CloakTrial.IsEmpty() ||
			bCloakGroundAttack || !bWithLocalPlayer || !bSimulateMovement || bNetworkObserver)
		{
			Finish(false, TEXT("Ground combat requires a synchronous standalone movement cohort with ordinary assets"));
			return;
		}
		// Exercise the same authored ground input and Mover proof without a cloth override.
		bCloakGroundAttack = true;
	}
	if (bNetworkObserver && FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedNetworkGroundCombat")))
	{
		// Inputs remain on the two owners and the 198 server controllers.
		bCloakGroundAttack = true;
	}
	if (bRequirePlayerPoseReadiness)
	{
#if !WITH_EDITOR
		Finish(false,TEXT("Player PoseSearch readiness requires an Editor host; cooked Game mode is unsupported")); return;
#else
		if (bNetworkObserver) { Finish(false,TEXT("Player pose readiness opt-in does not alter the remote observer fixture")); return; }
		if (IFileManager::Get().FileExists(*(Output/TEXT("player-pose-readiness.json")))) { bFinished=true; UE_LOG(LogTemp,Error,TEXT("Preserve existing player-pose-readiness.json; use a fresh output")); FPlatformMisc::RequestExit(false); return; }
#endif
	}
    if (bLeaderBoundsProof)
    {
        if(RequestedLeaderBoundsProof && bSharedPhysicsBoundsProof)
        { Finish(false,TEXT("Leader and shared-physics bounds proof modes are mutually exclusive")); return; }
#if !WITH_EDITOR
        Finish(false,TEXT("Leader bounds proof requires an Editor host")); return;
#else
        if (bNetworkObserver || CrowdCount!=1 || !bSimulateMovement || !bCanonicalProof || !bRequirePlayerPoseReadiness ||
            bSecondaryMotionBudgetExperiment || bClothExecutionExperiment ||
            !FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedCrowdFixture")))
        { Finish(false,TEXT("Leader bounds proof requires standalone Count1 Movement CanonicalProof PlayerPoseReadiness without quality experiments")); return; }
#endif
    }
	if (bMixedWideView && (!FXResourceCount || CrowdLayout != TEXT("Dense") || CrowdDistance == TEXT("Far") ||
		!FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedRemoteVariants"))))
	{ Finish(false, TEXT("Wide view requires the dense mixed crowd with remote outfits")); return; }
	if (bNPCAuthoredPath && !NPCCombatCount) { Finish(false,TEXT("Authored NPC path requires the actual NPC combat cohort")); return; }
	if (NPCCombatCount<0 || NPCCombatCount>32 || (NPCCombatCount>0 && (!bSimulateMovement || bNetworkObserver || bLeaderBoundsProof || bCloseView || bSecondaryMotionBudgetExperiment || bClothExecutionExperiment)))
	{ Finish(false,TEXT("NPC combat cohort requires standalone Movement, Count0..32, without incompatible quality/proof/view modes")); return; }
	if (FXResourceCount && (CrowdCount!=200 || NPCCombatCount!=32 || !bWithLocalPlayer || !bSimulateMovement || bNetworkObserver || bLeaderBoundsProof || bCloseView || bCanonicalProof || bSecondaryMotionBudgetExperiment || bClothExecutionExperiment || ExpectedNaniteMode>=0 || WeaponVisibility>=0 || !ExpectedWeaponMesh.IsEmpty()))
	{ Finish(false,TEXT("Mixed FX requires the unchanged standalone 200-player/32-NPC local movement workload and ordinary quality")); return; }
	if (bNetworkObserver && FParse::Param(FCommandLine::Get(), TEXT("ProjectJNetworkMixedCombat")))
	{
		if (!bCloakGroundAttack || NPCCombatCount || FXResourceCount || !FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedNoScreenshots")))
		{ Finish(false, TEXT("Mixed network measurement requires the ground observer without captures")); return; }
		bMixedWideView = true;
		FXResourceCount = 132;
	}
	if(bCloseView && CrowdCount!=1){Finish(false,TEXT("Close-view quality review requires exactly one actor"));return;}
	if (ExpectedNaniteMode < -1 || ExpectedNaniteMode > 1)
	{
		Finish(false, TEXT("Nanite expectation must be -1, 0 or 1")); return;
	}
	if (WeaponVisibility < -1 || WeaponVisibility > 1)
	{
		Finish(false, TEXT("Weapon visibility must be -1, 0 or 1")); return;
	}
    if (bLeaderBoundsProof) StartLeaderBoundsProof();
	if (FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedFixtureTrace")))
	{
		// Bound the recording to this fixture. Do not append an earlier startup
		// buffer, replace an active session, or truncate existing evidence.
		const FString TracePath = Output / TEXT("Render.utrace");
		FTraceAuxiliary::FOptions Options;
		Options.bExcludeTail = true;
		if (!bMeasureLocomotion || bNetworkObserver || FTraceAuxiliary::IsConnected() ||
			IFileManager::Get().FileExists(*TracePath) || !FTraceAuxiliary::Start(FTraceAuxiliary::EConnectionType::File,
				*TracePath, TEXT("cpu,frame,bookmark,counters"), &Options))
		{
			Finish(false, TEXT("Could not start isolated fixture trace"));
			return;
		}
		OwnedTrace = FTraceAuxiliary::GetTraceDestinationString();
	}
	Handle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &ThisClass::Tick));
#endif
}
bool UProject_JRenderedCrowdFixture::CheckMemoryReserve()
{
	if (!MemoryReserveMiB) return true;
	const FPlatformMemoryStats Memory = FPlatformMemory::GetStats();
	MinimumFreePhysical = FMath::Min(MinimumFreePhysical, Memory.AvailablePhysical);
	MinimumFreeCommit = FMath::Min(MinimumFreeCommit, Memory.AvailableVirtual);
	const uint64 ReserveBytes = uint64(MemoryReserveMiB) * 1024 * 1024;
	if (Memory.AvailablePhysical >= ReserveBytes && Memory.AvailableVirtual >= ReserveBytes) return true;
	Finish(false, TEXT("Available physical or commit memory crossed the configured reserve"));
	return false;
}

bool UProject_JRenderedCrowdFixture::Setup()
{
	auto* World = GetWorld();
	if (GUsingNullRHI || World->GetNetMode() != NM_Standalone) { return false; }
	// Collision controls belong to an explicit garment experiment. The current
	// one-piece outfit uses post-process physics and ships no test garments.
	const auto LoadControl = [](const TCHAR* Option, const TCHAR* Root, UClass* AssetClass) -> UObject*
	{
		FString Package;
		if (!FParse::Value(FCommandLine::Get(), Option, Package) || !Package.StartsWith(Root) ||
			!FPackageName::IsValidLongPackageName(Package) || !FPackageName::DoesPackageExist(Package))
		{
			UE_LOG(LogTemp, Error, TEXT("Garment trial requires %s with an existing package under %s"), Option, Root);
			return nullptr;
		}
		const FString ObjectPath = Package + TEXT(".") + FPackageName::GetShortName(Package);
		return StaticLoadObject(AssetClass, nullptr, *ObjectPath);
	};
	USkeletalMesh* CollisionControl = nullptr;
	if (CloakTrial == TEXT("NoBodyCollision") || CloakTrial == TEXT("ReducedBodyCollision") || CloakTrial == TEXT("PhysicsProxy"))
	{
		CollisionControl = Cast<USkeletalMesh>(LoadControl(TEXT("ProjectJRenderedCloakControl="), TEXT("/Game/Tests/Cloth/"), USkeletalMesh::StaticClass()));
		if (!CollisionControl) return false;
	}
	FActorSpawnParameters Params; Params.ObjectFlags |= RF_Transient;
	if (bSimulateMovement)
	{
		auto* Floor=World->SpawnActor<AStaticMeshActor>(FVector(1710,900,-50),FRotator::ZeroRotator,Params);
		auto* Cube=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
		if(!Floor || !Cube) return false;
		Floor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
		Floor->GetStaticMeshComponent()->SetStaticMesh(Cube);Floor->SetActorScale3D(FVector(150,150,1));
		Floor->GetStaticMeshComponent()->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	}
#if WITH_EDITOR
	TObjectPtr<UPhysicsAsset>* HairDefault = nullptr;
	UPhysicsAsset* OriginalHair = nullptr;
	UPhysicsAsset* ActiveHair = nullptr;
	ON_SCOPE_EXIT { if (HairDefault) *HairDefault = OriginalHair; };
	if (!HairTrial.IsEmpty())
	{
		OriginalHair = LoadObject<UPhysicsAsset>(nullptr, TEXT("/Game/Characters/Spellblade/Physics/PA_Spellblade_Hair.PA_Spellblade_Hair"));
		ActiveHair = HairTrial == TEXT("Reduced")
			? Cast<UPhysicsAsset>(LoadControl(TEXT("ProjectJRenderedHairControl="), TEXT("/Game/Tests/Physics/"), UPhysicsAsset::StaticClass()))
			: OriginalHair;
		UClass* Class = LoadClass<UAnimInstance>(nullptr, TEXT("/Game/Characters/Spellblade/Animation/ABP_Spellblade_Body.ABP_Spellblade_Body_C"));
		if (!OriginalHair || !ActiveHair || !Class || (HairTrial == TEXT("Reduced") && ActiveHair == OriginalHair)) return false;
		HairDefault = FindHairTrialAssetSlot(*Class->GetDefaultObject<UAnimInstance>(), OriginalHair, false);
		if (!HairDefault) return false;
		// Test instances inherit the override before their initial physics setup.
		// Restore the in-memory class default as soon as the cohort is built.
		*HairDefault = ActiveHair;
	}
#endif
	const FVector CrowdCenter(1710, 900, 100);
	const int32 NearColumns = CrowdCount > 100 ? 16 : 12;
	const int32 NearRows = FMath::DivideAndRoundUp(CrowdCount, NearColumns);
	const double NearSpacing = CrowdLayout == TEXT("Dense") ? 90.0 : 175.0;
	for (int32 I = 0; I < CrowdCount; ++I)
	{
		if ((I % 16 == 0) && !CheckMemoryReserve()) return false;
		auto* Controller = World->SpawnActor<AAIController>(Params);
		auto* State = World->SpawnActor<AProject_JPlayerState>(Params);
		if (!Controller || !State) { return false; }
		Controller->SetPlayerState(State); State->SetOwner(Controller);
		FVector SpawnLocation((I % 20) * 180, (I / 20) * 200, 100);
		if (!CrowdLayout.IsEmpty())
		{
			const int32 Row = I / NearColumns;
			const int32 ColumnsInRow = FMath::Min(NearColumns, CrowdCount - Row * NearColumns);
			SpawnLocation = CrowdCenter + FVector((I % NearColumns - (ColumnsInRow - 1) * .5) * NearSpacing,
				(Row - (NearRows - 1) * .5) * NearSpacing, 0);
		}
		using ProjectJAuthoredAnimationFixture::ELoadout;
		auto* Player = ProjectJAuthoredAnimationFixture::SpawnWithLoadout(World, Controller, State, SpawnLocation,
			bAvatarLoadout ? ELoadout::AvatarDefault : ELoadout::ComparisonGreatsword, bSimulateMovement);
		if (!Player) { return false; }
		if (!bSimulateMovement) { Controller->UnPossess(); Player->SetPlayerState(State); }
		Player->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn,ECR_Ignore);
		if (I == 0 && bWithLocalPlayer)
		{
			// Keep the existing controlled-kinematics fixture, but exercise actual
			// local ownership in the same 200-body scene rather than faking a role.
			auto* Local = World->GetFirstPlayerController();
			if (!Local) return false;
			Controller->SetPlayerState(nullptr);
			State->SetOwner(Local); Local->SetPlayerState(State); Local->Possess(Player);
		}
		if (!bAvatarLoadout && CrowdLocomotion.IsEmpty())
		{
			CastChecked<UProject_JAbilitySystemComponent>(Player->GetAbilitySystemComponent())->AddLooseGameplayTag(FProject_JGameplayTags::Get().State_CombatMode);
		}
		if (bMeasureLocomotion && (I == 0 || I % 10 == 1))
		{
			State->SetSocialState(TEXT("CrowdFixtureParty"), NAME_None, FGuid(), FGuid());
		}
		Players.Add(Player);
		if (!CloakTrial.IsEmpty() && !ApplyCloakTrial(Player, CollisionControl)) return false;
#if WITH_EDITOR
		if (ActiveHair)
		{
			auto* Source = Player->GetMesh();
			auto* Body = Source->GetPostProcessInstance();
			if (!Body || !FindHairTrialAssetSlot(*Body, ActiveHair, true)) return false;
		}
#endif
#if WITH_DEV_AUTOMATION_TESTS
		if (I > 0 && bWithLocalPlayer && !CrowdLayout.IsEmpty() && !bNetworkObserver &&
			FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedRemoteVariants")))
		{
			TInlineComponentArray<UProject_JModularMeshComponent*> Parts(Player);
			for (auto* Part : Parts) Part->RequestRemoteVariantForFixture();
		}
#endif
		RegisterObservedPlayer(Player, I);
	}
#if WITH_EDITOR
	if (ActiveHair)
	{
		UE_LOG(LogTemp, Display, TEXT("PROJECT_J_HAIR_TRIAL mode=%s actors=%d asset=%s bodies=%d"),
			*HairTrial, Players.Num(), *ActiveHair->GetName(), ActiveHair->SkeletalBodySetups.Num());
	}
#endif
	if (!CloakTrial.IsEmpty())
	{
		UE_LOG(LogTemp, Display, TEXT("PROJECT_J_CLOAK_TRIAL mode=%s actors=%d"), *CloakTrial, Players.Num());
	}
	World->SpawnActor<ADirectionalLight>(FVector(0, 0, 500), FRotator(-40, -45, 0));
	const FVector Center = bMixedWideView ? FVector(1710, 2000, 100) :
		bAmbientNPCOnly ? FVector(1710, 1680, 100) : bCloseView ? Players[0]->GetActorLocation() : CrowdCenter;
	FVector Position = bCloseView ? Center + FVector(450,-450,220) : FVector(1710,-3000,3200);
	if (!CrowdLayout.IsEmpty())
	{
		Position = CrowdDistance == TEXT("Far") ? CrowdCenter + FVector(0,-1200,7200) : CrowdCenter + FVector(0,-540,1770);
	}
	if (bAmbientNPCOnly) Position = Center + FVector(0, -3200, 3600);
	if (bMixedWideView) Position = Center + FVector(0, -1050, 4800);
	auto* Camera = World->SpawnActor<ACameraActor>(Position, (Center - Position).Rotation());
	if (!Camera) { return false; }
	Camera->GetCameraComponent()->SetFieldOfView(CrowdLayout.IsEmpty() ? 65 : CrowdDistance == TEXT("Far") ? 58 : 78);
	World->GetFirstPlayerController()->SetViewTarget(Camera);
	if (!CrowdLayout.IsEmpty())
	{
		ReviewCamera = Camera;
		UE_LOG(LogTemp, Display, TEXT("PROJECT_J_NEAR_CROWD layout=%s actors=%d spacing_cm=%.0f camera=%s"),
			*CrowdLayout, CrowdCount, NearSpacing, *Position.ToString());
	}
	if(bCloseView) ReviewCamera=Camera;
	FString NPCFailure;
	if (!PrepareAsyncScreenshots(NPCFailure)) { Finish(false,*NPCFailure); return false; }
	if (!SetupFXResourceCohort(NPCFailure)) { Finish(false,*NPCFailure); return false; }
	if (!SetupNPCCombatCohort(NPCFailure)) { Finish(false,*NPCFailure); return false; }
	if (!SetupAmbientNPCs()) { Finish(false, TEXT("Ambient NPC cohort rejected its authored pose route")); return false; }
	return true;
}

bool UProject_JRenderedCrowdFixture::ApplyCloakTrial(AProject_JPlayerCharacter* Player, USkeletalMesh* CollisionControl)
{
	TInlineComponentArray<UProject_JModularMeshComponent*> Parts(Player);
	auto* const* Slot = Parts.FindByPredicate([](const UProject_JModularMeshComponent* Part)
	{
		return Part && Part->GetFName() == TEXT("Cloak");
	});
	if (!Slot)
	{
		UE_LOG(LogTemp, Error, TEXT("Cloak trial requires an avatar with an independent Chaos clothing component"));
		return false;
	}
	auto* Cloak = *Slot;
	const auto* Original = Cloak->GetSkeletalMeshAsset();
	const auto* Leader = Cloak->LeaderPoseComponent.Get();
	if (!Original || Cloak->IsUsingRemotePresentationMesh() || !Original->HasActiveClothingAssets() ||
		Leader != Player->GetMesh() || !Leader || Cloak->bDisableClothSimulation) return false;
	if (CloakTestHertz && (!bWithLocalPlayer || Players.Num() > 1)) CadenceCloaks.Add(Cloak);

	if (CollisionControl)
	{
		if (CollisionControl == Original || !UProject_JModularMeshComponent::CanShareLeaderPose(Player->GetMesh()->GetSkeletalMeshAsset(), CollisionControl) ||
			!CollisionControl->HasActiveClothingAssets()) return false;
		Cloak->SetSkeletalMesh(CollisionControl);
		if (CloakTrial == TEXT("PhysicsProxy")) Cloak->SetForcedLOD(1); // Compare the same visible render LOD0.
		return Cloak->GetSkeletalMeshAsset() == CollisionControl && Cloak->LeaderPoseComponent.Get() == Leader;
	}
	if (CloakTrial == TEXT("Constrained"))
	{
		const float OriginalScale = Cloak->GetClothMaxDistanceScale();
		if (!FMath::IsFinite(OriginalScale) || OriginalScale <= 0.f) return false;
		Cloak->SetClothMaxDistanceScale(0.5f * OriginalScale);
	}
	else if (CloakTrial == TEXT("Skinned"))
	{
		Cloak->bDisableClothSimulation = true;
		Cloak->RecreateClothingActors();
	}
	return Cloak->LeaderPoseComponent.Get() == Leader;
}
void UProject_JRenderedCrowdFixture::RestoreClothExecutionOverrides()
{
	const auto Previous=MoveTemp(ClothExecutionOriginals);
	ClothExecutionOriginals.Reset();
	if(Previous.IsEmpty()) return;
	int32 Restored=0,Missing=0,Mismatches=0;
	for(const auto& Original:Previous)
	{
		if(auto* Part=Original.Mesh.Get();IsValid(Part))
		{
			Part->SetClothExecutionBudgetAllowed(Original.bAllowed);
			++Restored;
			Mismatches+=Part->IsClothExecutionBudgetAllowed()!=Original.bAllowed ||
				Part->ClothBlendWeight!=Original.Blend || Part->IsClothingSimulationSuspended()!=Original.bSuspended ||
				Part->bDisableClothSimulation!=Original.bDisabled;
		}
		else ++Missing;
	}
	FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"parts\":%d,\"restored\":%d,\"missing\":%d,\"mismatches\":%d}"),
		Previous.Num(),Restored,Missing,Mismatches),*(Output/TEXT("cloth-execution-restore.json")));
}
int32 UProject_JRenderedCrowdFixture::CountRetargetNodes(const UAnimInstance* Instance)
{
	if (!Instance) return 0;
	const UClass* Class = Instance->GetClass();
	const FObjectKey Key(Class);
	if (const int32* Cached = RetargetNodeCounts.Find(Key)) return *Cached;
	// Counts compiled graph nodes, not calls of the IK Retarget processor.
	static const FName RetargetPose(TEXT("AnimNode_RetargetPoseFromMesh"));
	int32 Count = 0;
	for (TFieldIterator<FStructProperty> Prop(Class); Prop; ++Prop)
		Count += Prop->Struct->GetFName() == RetargetPose;
	RetargetNodeCounts.Add(Key, Count);
	return Count;
}

void UProject_JRenderedCrowdFixture::RegisterObservedPlayer(AProject_JPlayerCharacter* Player, int32 Index)
{
	if(bClothExecutionExperiment)
	{
		TInlineComponentArray<UProject_JModularMeshComponent*> Parts(Player);
		for(auto* Part:Parts) if(Part->GetSkeletalMeshAsset() && Part->GetSkeletalMeshAsset()->HasActiveClothingAssets())
		{
			FClothExecutionOriginal Original;
			Original.Mesh=Part; Original.Blend=Part->ClothBlendWeight;
			Original.bAllowed=Part->IsClothExecutionBudgetAllowed();
			Original.bSuspended=Part->IsClothingSimulationSuspended(); Original.bLocal=bWithLocalPlayer && Index==0;
			Original.bDisabled=Part->bDisableClothSimulation;
			ClothExecutionOriginals.Add(Original);
			Part->SetClothExecutionBudgetAllowed(true); // Transient fixture opt-in in both OFF/ON arms.
		}
	}
	// A separate canonical proof cohort fixes source pose admission, so a
	// faster cosmetic solver cannot alter adaptive ABA scheduling between runs.
	if (bCanonicalProof) if (auto* Source = Cast<UProject_JBudgetedSkeletalMeshComponent>(Player->GetMesh()))
		Source->RequestAnimationUpdate(this, EProject_JAnimationUpdateRequirement::GameplayPose);
	// Record the actual pose writers and Leader Pose consumers in both routes.
	// An AnimInstance class name alone cannot identify a direct body post process.
	TInlineComponentArray<USkeletalMeshComponent*> PoseMeshes(Player);
	for (const auto* Mesh : PoseMeshes)
	{
		const auto* Asset=Mesh->GetSkeletalMeshAsset();
		const auto* Main=Mesh->GetAnimInstance();
		const auto* Post=Mesh->GetPostProcessInstance();
		const bool bModular=Mesh->IsA<UProject_JModularMeshComponent>();
		ExpectedModularParts+=bModular;
        const auto* Leader=Mesh->LeaderPoseComponent.Get();
        // Registration-time metadata only. Keep the original eight route fields;
        // UObject names/asset paths use the existing unquoted, comma-free CSV contract.
        // HasActiveClothingAssets covers any bound LOD, not current-LOD execution.
        PoseRoutes+=FString::Printf(TEXT("%d,%s,%s,%s,%s,%s,%d,%d,%s,%.9g,%d,%d,%d,%s,%s,%s,%s,%.9g,%d,%d,%d,%d,%d,%d,%d,%d,%d\n"),Index,*Mesh->GetName(),
            *GetPathNameSafe(Asset),*GetPathNameSafe(Main?Main->GetClass():nullptr),
            *GetPathNameSafe(Post?Post->GetClass():nullptr),*GetNameSafe(Mesh->LeaderPoseComponent.Get()),
            Asset?Asset->GetRefSkeleton().GetNum():0,bModular,
            *GetPathNameSafe(Mesh->GetClass()),Mesh->BoundsScale,
            Mesh->bUseBoundsFromLeaderPoseComponent?1:0,Mesh->bUseAttachParentBound?1:0,Mesh->bComponentUseFixedSkelBounds?1:0,
            *GetPathNameSafe(Mesh->GetPhysicsAsset()),*GetPathNameSafe(Leader?Leader->GetSkinnedAsset():nullptr),
            *GetPathNameSafe(Leader?Leader->GetPhysicsAsset():nullptr),*GetPathNameSafe(Leader?Leader->GetClass():nullptr),
            Leader?Leader->BoundsScale:0.f,Leader && Leader->bComponentUseFixedSkelBounds?1:0,
            Mesh->GetRelativeTransform().Equals(FTransform::Identity)?1:0,Asset && Asset->HasActiveClothingAssets()?1:0,
            Mesh->GetNumLODs(),CountRetargetNodes(Main),CountRetargetNodes(Post),Mesh->bHiddenInGame?1:0,
            Mesh->bCastHiddenShadow?1:0,Mesh->GetMeshObject() && Mesh->GetMeshObject()->IsNaniteMesh()?1:0);
	}
	PreviousPositions.Add(Player->GetActorLocation());TravelDistances.Add(0.);Reversals.Add(0);Landings.Add(0);WasInAir.Add(false);LastDirection.Add(0.f);
	if (bMeasureLocomotion) LastPhysicalModeChangeFrame.Add(GFrameCounter);
}

void UProject_JRenderedCrowdFixture::DispatchCrowdAttack(double AgeSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CrowdFixture_AttackInputs);
	const auto& Tags = FProject_JGameplayTags::Get();
	const FGameplayTag Input = bCloakGroundAttack ? Tags.InputTag_Weapon_LMB : Tags.InputTag_Skill_R;
	// Uniformly sample the existing layout, keeping index zero (local) in each non-empty group.
	while (DispatchedAttackers < Attackers &&
		double(DispatchedAttackers * AttackSpreadMs) <= AgeSeconds * 1000.0 * FMath::Max(1, Attackers - 1))
	{
		const int32 Index = DispatchedAttackers * CrowdCount / Attackers;
		AProject_JPlayerCharacter* Player = Players[Index].Get();
		if (!IsValid(Player)) return; // The roster check reports a disappeared actor.
		++DispatchedAttackers;
		Player->HandleSkillInputTagPressed(Input);
		Player->HandleSkillInputTagReleased(Input);
	}
}

bool UProject_JRenderedCrowdFixture::Tick(float Delta)
{
	if (bFinished) { return false; }
	const double Now = FPlatformTime::Seconds();
	if (MemoryReserveMiB && Now >= NextMemoryCheckAt)
	{
		if (!CheckMemoryReserve()) return false;
		NextMemoryCheckAt = Now + 1.0;
	}
	if (Now - Started > (ExpectedNaniteMode >= 0 ? 600 : 180)) { Finish(false, TEXT("Bounded rendered fixture timeout")); return false; }
	auto* World = GetWorld();
	if (!World || !World->HasBegunPlay() || !World->GetFirstPlayerController()) { return true; }
	bool ScreenshotReady=false; FString ScreenshotError;
	if (!PollAsyncScreenshot(ScreenshotReady,ScreenshotError)) { Finish(false,*ScreenshotError); return false; }
	if (bNetworkObserver)
	{
		if (RequestedNetworkPhase == 0) return true;
		if (!NetworkObserver.IsValid() || NetworkObserver->GetWorld() != World || World->GetNetMode() != NM_Client)
		{ Finish(false, TEXT("Rendered network observer retired or changed world")); return false; }
		// Camera exists before appearance admission. No sample/pose/cloth counter
		// is collected until the exact real replicated 200-actor roster is bound.
		if (Players.Num() != CrowdCount || Phase == 0 || CompletedNetworkPhase == Phase) return true;
	}
	if (Phase == 0)
	{
		if (Now - Started < 2) { return true; }
		if (!Setup()) { Finish(false, TEXT("Real RHI/authored 200 body setup failed")); return false; }
		// Mover and montages advance on world time. Wall-time phases would finish
		// too early when the engine clamps game delta under a heavy crowd load.
		Phase = 1; PhaseAt = World->GetTimeSeconds();
		TRACE_BOOKMARK(TEXT("ProjectJ.RenderedCrowd Warmup Actors=%d"), Players.Num());
		return true;
	}
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(ProjectJRenderedCrowdObserver);
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_RenderedCrowd_Observer);
	const bool bHairCloseView = bCloseView && !HairTrial.IsEmpty();
	if(bCloseView && IsValid(ReviewCamera) && Players.Num()==1 && IsValid(Players[0]))
	{
		const FVector At = Players[0]->GetActorLocation();
		if (bHairCloseView)
		{
			const FVector Eye = At + FVector(132,-155,105);
			ReviewCamera->SetActorLocationAndRotation(Eye, (At + FVector(0,0,53) - Eye).Rotation());
		}
		else ReviewCamera->SetActorLocation(At + FVector(450,-450,220));
	}
	int32 Visible = 0, Montages = 0, Prediction30=0;
	int32 NearActors = 0, LocalActors = 0, OnScreenPlayers = 0;
	const float OnScreenSince = World->GetTimeSeconds() - .2f;
	double MaxNearViewDistanceSquared = 0.;
	const bool bMeasureNearLayout = !CrowdLayout.IsEmpty() && IsValid(ReviewCamera);
	const FVector NearViewLocation = bMeasureNearLayout ? ReviewCamera->GetActorLocation() : FVector::ZeroVector;
	bool bHairLandingFrame = false;
	int32 AirborneMontages = 0;
	int32 RemoteInterpolationRequests = 0;
	int32 RemotePoseHolds = 0, RemoteClockTicks = 0;
	CombatReceiptFrame = {};
	const double ReceiptClock = bCombatReceipts && Phase == 5 ? FPlatformTime::Seconds() : 0.;
	int32 GPUOutfitParts = 0;
 uint64 TrajectoryCalls = 0, TrajectoryCycles = 0, LocalTrajectoryCalls = 0, LocalTrajectoryCycles = 0;
 uint64 OldestTrajectoryUpdate = MAX_uint64, NewestTrajectoryUpdate = 0;
	int32 BodyLODs[4]={}, LocalLOD=INDEX_NONE;
	int32 NaniteCandidates=0, NaniteParts=0, ClothParts=0, ClothTickParts=0, ModularParts=0;
	int32 RetargetBodies=0, DirectBodies=0;
	int32 GameplayPoseDemands=0, SecondaryOptIns=0, SecondaryEnabled=0, SecondaryDisabled=0, LocalSecondaryDisabled=0;
	int32 ManagedCloths=0,ReducedCloths=0,LocalReducedCloths=0,RenderLODs[4]={},LocalRenderMax=INDEX_NONE;
	int64 ClothVertexCost=0;
	int32 UnknownClothCostParts=0,QualifiedClothNativeFrames=0;
	FProjectJClothExecutionStats ClothExecutionStats;
	int32 ClothExecutionOptedIn=0,ClothExecutionSuspended=0,LocalClothAuthoringMismatches=0;
	int32 SkinnedCapeMotionActors=0,LocalSkinnedCapeMotion=0;
	if(bClothExecutionExperiment) for(const auto& Original:ClothExecutionOriginals)
	{
		const auto* Part=Original.Mesh.Get();
		if(!IsValid(Part)) { Finish(false,TEXT("Experimental cloth part retired during observation")); return false; }
		ClothExecutionOptedIn+=Part->IsClothExecutionBudgetAllowed();
		ClothExecutionSuspended+=Part->IsClothingSimulationSuspended();
		if(Original.bLocal && (!FMath::IsNearlyEqual(Part->ClothBlendWeight,Original.Blend) ||
			Part->IsClothingSimulationSuspended()!=Original.bSuspended || Part->bDisableClothSimulation!=Original.bDisabled))
			++LocalClothAuthoringMismatches;
	}
	if(LocalClothAuthoringMismatches) { Finish(false,TEXT("Local cloth execution changed authored blend or simulation flags")); return false; }
	int32 ClothSimulations=0,ClothSubsteps1=0,ClothSubsteps3=0,RemoteMaxIterations=0,LocalClothSubsteps=0,LocalClothIterations=0;
	int32 WeaponMeshes=0, VisibleWeapons=0, RenderedWeapons=0, AutoLODWeapons=0, MatchingWeapons=0;
	const double PhaseAge = World->GetTimeSeconds() - PhaseAt;
#if WITH_EDITOR
	if (bNetworkObserver && (Phase == 4 || Phase == 5))
	{
		static const FString Path = [] {
			FString Value;
			FParse::Value(FCommandLine::Get(), TEXT("ProjectJCombatTaskTrace="), Value);
			return Value;
		}();
		if (!Path.IsEmpty() && Phase == 4 && PhaseAge >= 7.75 && OwnedTrace.IsEmpty())
		{
			// Exclude editor startup, roster creation and the trace tail from Task Graph Insights.
			FTraceAuxiliary::FOptions Options;
			Options.bExcludeTail = true;
			const TCHAR* Channels = FParse::Param(FCommandLine::Get(), TEXT("ProjectJCombatGpuTrace"))
				? TEXT("cpu,frame,bookmark,task,gpu") : TEXT("cpu,frame,bookmark,task");
			if (FTraceAuxiliary::IsConnected() || IFileManager::Get().FileExists(*Path) ||
				!FTraceAuxiliary::Start(FTraceAuxiliary::EConnectionType::File, *Path, Channels, &Options))
			{ Finish(false, TEXT("Could not start a separate combat task trace")); return false; }
			OwnedTrace = FTraceAuxiliary::GetTraceDestinationString();
			UE_LOG(LogTemp, Display, TEXT("COMBAT_TASK_TRACE opened frame=%llu"), GFrameCounter);
		}
		if (!Path.IsEmpty() && Phase == 5 && PhaseAge >= 3.0 && !OwnedTrace.IsEmpty())
		{
			if (!FTraceAuxiliary::IsConnected() || FTraceAuxiliary::GetTraceDestinationString() != OwnedTrace ||
				!FTraceAuxiliary::Stop())
			{ Finish(false, TEXT("Could not finalize combat task trace")); return false; }
			OwnedTrace.Reset();
			UE_LOG(LogTemp, Display, TEXT("COMBAT_TASK_TRACE closed frame=%llu"), GFrameCounter);
		}
	}
#endif
	int32 GameplayRequests = 0, RemoteVisualRequests = 0, EarlyVisualRequests = 0, TimingOnly = 0, Evaluated = 0, RemoteVariants = 0;
	int32 CompactCandidates = 0, CompactSlots = 0, CompactForecasts = 0, CompactAudits = 0, CompactMismatches = 0, CompactLocal = 0;
	int32 GroundGraphs = 0, BodyAnchors = 0, SharedWrists = 0, FootProjections = 0, MotionLocal = 0;
	int32 EarlyCloth = 0, CombatOverlap = 0, InvalidCrowdOwner = 0;
	if (Phase == 5 && AttackSpreadMs && DispatchedAttackers < Attackers) DispatchCrowdAttack(PhaseAge);
	if (!ObserveAmbientNPCs(PhaseAge)) { Finish(false, TEXT("Ambient NPC sharing or return to independent pose failed")); return false; }
	FString NPCFailure;
	if (!ObserveNPCCombatCohort(NPCFailure)) { Finish(false,*NPCFailure); return false; }
	if (bMixedWideView && bNetworkObserver && !ObserveReplicatedCasters(NPCFailure))
	{ Finish(false, *NPCFailure); return false; }
	if (!ObserveFXResourceCohort(NPCFailure)) { Finish(false,*NPCFailure); return false; }
	const int32 CanonicalStep = FMath::RoundToInt(PhaseAge * 60.0);
	const int64 CanonicalKey = int64(Phase) * 100000 + CanonicalStep;
	const bool bCaptureCanonical = bCanonicalProof && Phase > 1 && PhaseAge >= 2 && PhaseAge <= 7 &&
		(Phase == 5 || CanonicalStep % 6 == 0) && CanonicalKey != LastCanonicalKey;
	if (bCaptureCanonical) LastCanonicalKey = CanonicalKey;
	const bool bJumpWitness = !bNetworkObserver && bSimulateMovement && Phase == 4 && PhaseAge <= 1.2 && JumpWitnessRows < 32;
	int32 JumpAirCount = 0;
	FVector JumpPosition = FVector::ZeroVector, JumpVelocity = FVector::ZeroVector;
	const auto LogJumpWitness = [&](const TCHAR* Kind, int32 AirCount, const FVector& Position, const FVector& Velocity)
	{
		if (!bJumpWitness || JumpWitnessRows >= 32) { return; }
		const auto* Mover = Players[0]->GetMover();
		if (!Mover) { return; }
		const auto& Step = Mover->GetLastTimeStep(); // Public last physical timestep; not world time renamed as sim time.
		const auto* Life = Mover->GetSyncState().SyncStateCollection.FindDataByType<FProject_JMoverLifecycle>();
		const auto* Settings = Mover->FindSharedSettings<UCommonLegacyMovementSettings>();
		const FVector Gravity = Mover->GetGravityAcceleration();
		++JumpWitnessRows;
		UE_LOG(LogTemp, Display, TEXT("PROJECT_J_JUMP_WITNESS kind=%s row=%d cap=32 actor=0 actors=%d frame=%llu phase_game_s=%.9f world_s=%.9f wall_elapsed_s=%.9f last_sim_base_ms=%.9f last_sim_frame=%d last_sim_step_ms=%.9f mode=%s backend_async=%d air_count=%d z=%.9f vz=%.9f lifecycle_valid=%d jump_sequence=%u landing_sequence=%llu air_sequence=%llu settings_valid=%d jump_speed=%.9f gravity_x=%.9f gravity_y=%.9f gravity_z=%.9f"),
			Kind, JumpWitnessRows, Players.Num(), GFrameCounter, World->GetTimeSeconds() - PhaseAt, World->GetTimeSeconds(), FPlatformTime::Seconds() - Started,
			Step.BaseSimTimeMs, Step.ServerFrame, double(Step.StepMs), *Mover->GetMovementModeName().ToString(), Mover->IsBackendAsync(), AirCount,
			Position.Z, Velocity.Z, Life != nullptr, Life ? Life->JumpSequence : 0, Life ? Life->LandingSequence : 0, Life ? Life->AirSequence : 0,
			Settings != nullptr, Settings ? double(Settings->JumpUpwardsSpeed) : 0., Gravity.X, Gravity.Y, Gravity.Z);
	};
	for (int32 Index=0;Index<Players.Num();++Index)
	{
		auto* Player=Players[Index].Get();
		if (!IsValid(Player)) { Finish(false, TEXT("Authored actor disappeared")); return false; }
		if (const auto* Source = Cast<UProject_JBudgetedSkeletalMeshComponent>(Player->GetMesh()))
		{
			GameplayPoseDemands += Source->IsCombatCritical();
			GameplayRequests += Source->HasGameplayPoseDemand();
			RemoteVisualRequests += Source->HasRemoteVisualPoseDemand();
			RemoteInterpolationRequests += Source->RequestedRemoteInterpolationThisFrame();
			RemotePoseHolds += Source->HeldRemoteVisualPoseThisFrame();
			RemoteClockTicks += Source->AdvancedMontageOnlyThisFrame();
			CombatOverlap += Source->RanCombatOverlap();
			InvalidCrowdOwner += Source->RanCombatOverlap() && (!bNetworkObserver || Index == 0);
			EarlyVisualRequests += Source->HasRemoteVisualPoseDemand() && Source->PrimaryComponentTick.TickGroup < TG_PostUpdateWork;
			TimingOnly += Source->HasTimingOnlyDemand();
			if (Source->WasSkinnedCapeMotionApplied())
			{
				++SkinnedCapeMotionActors;
				LocalSkinnedCapeMotion+=bWithLocalPlayer && Index==0;
			}
		}
		if (bNetworkObserver && (Player->HasAuthority() || Player->GetWorld() != World ||
			Player->GetLocalRole() != (Index == 0 ? ROLE_AutonomousProxy : ROLE_SimulatedProxy) ||
			Player->IsLocallyControlled() != (Index == 0) || !Player->GetPlayerState() ||
			!Player->GetMesh()->GetAnimInstance() || !Player->GetCurrentCombatStyle() || !Player->GetCurrentWeaponPresentationProfile()))
		{ Finish(false, TEXT("Real network actor role, owner or representation changed")); return false; }
		if(const auto* Coordinator=Player->FindComponentByClass<UProject_JAnimationUpdateCoordinatorComponent>())
		{
			ManagedCloths+=Coordinator->GetManagedClothCount();ReducedCloths+=Coordinator->GetReducedClothCount();
			if (Coordinator->HasPrioritizedClothLaunch())
			{
				++EarlyCloth;
				InvalidCrowdOwner += !bWithLocalPlayer || Index != 0;
			}
			int32 UnknownParts=0;
			ClothVertexCost+=Coordinator->GetManagedClothVertexCost(UnknownParts);
			UnknownClothCostParts+=UnknownParts;
			QualifiedClothNativeFrames+=Coordinator->GetQualifiedClothNativeFrameCount(GFrameCounter);
			if (bMeasureLocomotion || bClothExecutionExperiment)
			{
				const auto Stats=Coordinator->GetClothExecutionStats();
				ClothExecutionStats.Eligible+=Stats.Eligible; ClothExecutionStats.Reserved+=Stats.Reserved; ClothExecutionStats.Protected+=Stats.Protected;
				ClothExecutionStats.Unknown+=Stats.Unknown; ClothExecutionStats.Active+=Stats.Active; ClothExecutionStats.FadeOut+=Stats.FadeOut;
				ClothExecutionStats.Parked+=Stats.Parked; ClothExecutionStats.Warming+=Stats.Warming; ClothExecutionStats.FadeIn+=Stats.FadeIn;
				ClothExecutionStats.Unmanaged+=Stats.Unmanaged; ClothExecutionStats.Draining+=Stats.Draining;
				ClothExecutionStats.Desired+=Stats.Desired; ClothExecutionStats.MayResume+=Stats.MayResume;
			}
			if(bWithLocalPlayer && Index==0) LocalReducedCloths=Coordinator->GetReducedClothCount();
		}
		if (WeaponVisibility >= 0 || bNetworkObserver)
		{
			const auto* Presentation=Player->FindComponentByClass<UProject_JWeaponPresentationComponent>();
			auto* Weapon=Presentation ? Cast<AProject_JWeaponPresentationActor>(Presentation->GetSpawnedWeapon()) : nullptr;
			const auto Visuals=Weapon ? Weapon->GetVisualMeshes() : TArray<UMeshComponent*>();
			auto* Mesh=Visuals.IsEmpty() ? nullptr : Visuals[0];
			if (Mesh)
			{
				const bool bShow=WeaponVisibility!=0;
				if (!bNetworkObserver) for (auto* Visual:Visuals) if (Visual->IsVisible()!=bShow) Visual->SetVisibility(bShow);
				++WeaponMeshes; VisibleWeapons+=Mesh->IsVisible(); RenderedWeapons+=Mesh->WasRecentlyRendered(.2f);
				const auto* Static=Cast<UStaticMeshComponent>(Mesh);
				const auto* Skinned=Cast<USkeletalMeshComponent>(Mesh);
				AutoLODWeapons+=Static ? Static->GetForcedLodModel()==0 : Skinned && Skinned->GetForcedLOD()==0;
				const UObject* Asset=Static ? static_cast<const UObject*>(Static->GetStaticMesh()) : Skinned ? Skinned->GetSkeletalMeshAsset() : nullptr;
				MatchingWeapons+=ExpectedWeaponMesh.IsEmpty() || (Asset && Asset->GetPathName()==ExpectedWeaponMesh);
			}
		}
		if (bSimulateMovement)
		{
			const double Age=PhaseAge;
			const float Direction=Phase==3 || Phase==4 ? (FMath::Fmod(Age,2.)<1.?1.f:-1.f):0.f;
			FVector WorldInput(Direction,0,0);
			if (Phase == 3 && CrowdLocomotion == TEXT("OTM"))
			{
				// Straight segments followed by a gentle turn, then a separate reversal.
				const double Yaw = Age < 4. ? 0. : 20. * FMath::Sin((Age - 4.) * UE_PI / 2.);
				WorldInput = FRotator(0, Yaw, 0).RotateVector(WorldInput);
			}
			const FVector Local=FRotator(0,Player->GetControlRotation().Yaw,0).UnrotateVector(WorldInput);
			if (!bNetworkObserver) // Network input belongs to each real owner/server AI, never this observer.
			{
				Player->GetLocomotionAnimStateComponent()->SetMoveInput(FVector2D(Local.Y,Local.X));
				if(Phase==4 && !bJumpRequested) Player->Jump();
				else if(Phase!=4 || Player->GetMover()->IsAirborne()) Player->StopJumping();
			}
			const FVector Position=Player->GetActorLocation();
			TravelDistances[Index]+=FVector::Dist2D(Position,PreviousPositions[Index]);PreviousPositions[Index]=Position;
			const FVector PhysicalVelocity=Player->GetVelocity();
			if (bNetworkObserver) ObserveNetworkMotion(Phase,Index,Player,Position,PhysicalVelocity,PhaseAge);
			const float Velocity=PhysicalVelocity.X;
			if(FMath::Abs(Velocity)>5.f) { const float Sign=FMath::Sign(Velocity);if(LastDirection[Index]!=0 && LastDirection[Index]!=Sign) ++Reversals[Index];LastDirection[Index]=Sign; }
			const bool bInAir=Project_J::Movement::IsInAir(Player);
			if (bMeasureLocomotion && WasInAir[Index] != bInAir) LastPhysicalModeChangeFrame[Index] = GFrameCounter;
			if (WasInAir[Index] && !bInAir)
			{
				++Landings[Index];
				bHairLandingFrame |= bHairCloseView;
			}
			WasInAir[Index]=bInAir;
			if (bNetworkObserver && Phase==4) NetworkSawJump[Index]=NetworkSawJump[Index] || bInAir;
			if (bJumpWitness)
			{
				JumpAirCount += bInAir;
				if (Index == 0)
				{
					JumpPosition = Position; JumpVelocity = PhysicalVelocity;
					// Jump() pressed the real input above; lifecycle sequence is separately accepted physical state.
					if (!bJumpRequested) { LogJumpWitness(TEXT("input_requested"), INDEX_NONE, Position, PhysicalVelocity); }
				}
			}
		}
		TInlineComponentArray<USkeletalMeshComponent*> Meshes(Player);
		const USkeletalMeshComponent* Body=nullptr;
		for (const auto* Mesh:Meshes)
		{
			if (!Project_J::Animation::FindBodyContactController(Mesh)) continue;
			if (Body) { Finish(false,TEXT("Ambiguous body contact pose producers"));return false; }
			Body=Mesh;
		}
		if (!Body) { Finish(false,TEXT("No body contact pose producer"));return false; }
		auto* Contact = Project_J::Animation::FindBodyContactController(Body);
		if (Contact)
		{
			// Diagnostic clones only, after external static proof. This does not save
			// or opt in the production body asset. Leave the first warmup frames out.
			if (bSecondaryMotionBudgetExperiment) Contact->bAllowSecondaryMotionBudget = true;
			SecondaryOptIns += Contact->bAllowSecondaryMotionBudget;
			SecondaryEnabled += Contact->bEnableSecondaryMotion;
			SecondaryDisabled += !Contact->bEnableSecondaryMotion;
			if (bWithLocalPlayer && Index == 0) LocalSecondaryDisabled += !Contact->bEnableSecondaryMotion;
		}
		// Optional paired fixed-step quality evidence, not part of a timing run.
		// Eight spatially distributed probes stay inside the actual 200-body workload.
		if (bCaptureCanonical && (Index < 2 || Index == CrowdCount / 4 || Index == CrowdCount / 2 ||
			Index == CrowdCount * 3 / 4 || Index >= CrowdCount - 3))
		{
			const auto* Source = Player->GetMesh();
			const auto* Anim = Source->GetAnimInstance();
			const auto* Montage = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
			const float MontageTime = Montage ? Anim->Montage_GetPosition(Montage) : -1.f;
			const auto Append = [&](FName Kind, bool bValid, const FTransform& Transform)
			{
				const FVector P = Transform.GetLocation(); const FQuat Q = Transform.GetRotation();
				CanonicalRows += FString::Printf(TEXT("%d,%d,%d,%.9f,%s,%d,%.9f,%.9f,%.9f,%.9f,%.9f,%.9f,%.9f\n"),
					Phase, CanonicalStep, Index, double(MontageTime), *Kind.ToString(), bValid ? 1 : 0, P.X, P.Y, P.Z, Q.X, Q.Y, Q.Z, Q.W);
				++CanonicalRowsCount;
			};
            const auto* Hit = Player->FindComponentByClass<UProject_JCombatHitValidationComponent>();
            FProject_JAuthoritativeSweepRecord TracePacket;
            const bool bPacket=Hit && Hit->FindAuthoritativeTracePacketAtTime(World->GetTimeSeconds(),0,FGameplayTag(),TracePacket);
            const int32 ExtraPieces=bPacket && TracePacket.bAtomicPath?TracePacket.Segments.Num():0;
			if (CanonicalRowsCount + 9 + 2*ExtraPieces > 65536) { Finish(false, TEXT("Bounded canonical quality probe capacity exceeded")); return false; }
			for (const FName Bone : {FName(TEXT("pelvis")), FName(TEXT("spine_03")), FName(TEXT("hand_l")), FName(TEXT("hand_r")), FName(TEXT("foot_l")), FName(TEXT("foot_r"))})
				Append(Bone, Source->DoesSocketExist(Bone), Source->GetSocketTransform(Bone, RTS_Component));
			const auto* Profile = Player->GetCurrentWeaponPresentationProfile();
			const FName Socket = Profile ? Profile->DrawnSocketName : FName(TEXT("WeaponSocket_R"));
			Append(TEXT("weapon_socket"), Source->DoesSocketExist(Socket), Source->GetSocketTransform(Socket, RTS_Component));
			FVector Start = FVector::ZeroVector, End = FVector::ZeroVector;
            const bool bTrace=bPacket && !TracePacket.bAtomicPath && TracePacket.Segments.Num()==1;
            if (bTrace) { Start=TracePacket.Segments[0].TraceStart; End=TracePacket.Segments[0].TraceEnd; }
			const FTransform SourceWorld = Source->GetComponentTransform();
			Append(TEXT("sweep_start"), bTrace, FTransform(FQuat::Identity, bTrace ? SourceWorld.InverseTransformPosition(Start) : FVector::ZeroVector));
			Append(TEXT("sweep_end"), bTrace, FTransform(FQuat::Identity, bTrace ? SourceWorld.InverseTransformPosition(End) : FVector::ZeroVector));
            // A path has no authoritative first-to-last chord. Keep the old
            // projection unavailable and expose every actual piece explicitly.
            for (int32 Piece=0;Piece<ExtraPieces;++Piece)
            {
                const auto& Segment=TracePacket.Segments[Piece];
                Append(FName(*FString::Printf(TEXT("sweep_piece_%d_start"),Piece)),true,FTransform(FQuat::Identity,SourceWorld.InverseTransformPosition(Segment.TraceStart)));
                Append(FName(*FString::Printf(TEXT("sweep_piece_%d_end"),Piece)),true,FTransform(FQuat::Identity,SourceWorld.InverseTransformPosition(Segment.TraceEnd)));
            }

		}
		const bool bHasRetarget = CountRetargetNodes(Body->GetAnimInstance()) > 0 ||
			CountRetargetNodes(Body->GetPostProcessInstance()) > 0;
		RetargetBodies += bHasRetarget;
		DirectBodies += !bHasRetarget && Cast<UProject_JPlayerAnimInstance>(Body->GetAnimInstance()) != nullptr &&
			Contact == Body->GetPostProcessInstance();
		const int32 BodyLOD=Body->GetPredictedLODLevel();
		if (BodyLOD >= 0 && BodyLOD < UE_ARRAY_COUNT(BodyLODs)) ++BodyLODs[BodyLOD];
		if(bWithLocalPlayer && Player==Players[0]) LocalLOD=BodyLOD;
		bool bVisible = false, bOnScreen = false;
		for (auto* Mesh : Meshes)
		{
			if(Mesh->GetNumLODs()>1 && Mesh->GetVisibleFlag() && !Mesh->bHiddenInGame)
			{
				const int32 LOD=Mesh->GetPredictedLODLevel();
				if (LOD >= 0 && LOD < UE_ARRAY_COUNT(RenderLODs)) ++RenderLODs[LOD];
				if(bWithLocalPlayer && Index==0) LocalRenderMax=FMath::Max(LocalRenderMax,LOD);
			}
			// Workload counters are useful even when no render-path override is requested.
			{
				if (const auto* Part = Cast<UProject_JModularMeshComponent>(Mesh))
				{
					++ModularParts;
					if (Part->IsGPUOutfitInstanced())
					{
						if (Player->GetLocalRole() != ROLE_SimulatedProxy || (bWithLocalPlayer && Index == 0))
						{ Finish(false, TEXT("GPU outfit changed a protected character")); return false; }
						++GPUOutfitParts;
					}
				}
				if (const auto* Asset = Mesh->GetSkeletalMeshAsset())
				{
#if WITH_EDITORONLY_DATA
					NaniteCandidates += Asset->GetNaniteSettings().bEnabled;
#else
					// Cooked assets have render data, not editor authoring settings.
					const auto* RenderData=Asset->GetResourceForRendering();
					NaniteCandidates += RenderData && RenderData->HasValidNaniteData();
#endif
					NaniteParts += Mesh->GetMeshObject() && Mesh->GetMeshObject()->IsNaniteMesh();
					if (Asset->HasActiveClothingAssets())
					{
						++ClothParts;
						if (const auto* Modular = Cast<UProject_JModularMeshComponent>(Mesh); Modular && Modular->IsUsingRemotePresentationMesh())
						{
							if (bWithLocalPlayer && Index == 0)
							{ Finish(false, TEXT("Local player lost authored garment")); return false; }
							++RemoteVariants;
						}
						ClothTickParts += Mesh->IsComponentTickEnabled() && !Mesh->bDisableClothSimulation && !Mesh->IsClothingSimulationSuspended();
						for(const auto& Simulation:Mesh->GetClothingSimulationInstances())
							if(const auto* Interactor=Simulation.GetClothingSimulationInteractor();Interactor && Interactor->GetNumCloths()>0)
							{
								++ClothSimulations;
								const int32 Substeps=Interactor->GetNumSubsteps(),Iterations=Interactor->GetNumIterations();
								ClothSubsteps1+=Substeps==1;ClothSubsteps3+=Substeps==3;
								if(bWithLocalPlayer && Index==0){LocalClothSubsteps=Substeps;LocalClothIterations=Iterations;}
								else RemoteMaxIterations=FMath::Max(RemoteMaxIterations,Iterations);
							}
					}
				}
			}
			if (Mesh==Body || Mesh->LeaderPoseComponent.Get()==Body)
			{
				bVisible |= Mesh->IsVisible() && !Mesh->bHiddenInGame && Mesh->WasRecentlyRendered(.2f);
				if (bMixedWideView && !bOnScreen && Mesh->IsVisible() && !Mesh->bHiddenInGame)
					bOnScreen = Mesh->GetLastRenderTimeOnScreen() >= OnScreenSince;
			}
		}
		Visible += bVisible;
		OnScreenPlayers += bOnScreen;
		const bool bMontagePlaying = Player->GetMesh()->GetAnimInstance()->IsAnyMontagePlaying();
		Montages += bMontagePlaying;
		if (Phase == 5 && bMontagePlaying && RemoteReceipts.IsValidIndex(Index) &&
			RemoteReceipts[Index].FirstMontageSeconds < 0.)
		{
			RemoteReceipts[Index].FirstMontageSeconds = PhaseAge;
			RemoteReceipts[Index].FirstMontageClock = FPlatformTime::Seconds();
		}
		if (bCombatReceipts && Phase == 5 && bMontagePlaying && Index > 0 && RemoteReceipts.IsValidIndex(Index))
			ObserveRemoteReceipt(Index, *Player, true);
		if (Phase == 5 && bMontagePlaying) ObservedAttacks[Index] = true;
		if (bCloakGroundAttack && Phase == 5 && bMontagePlaying && !Player->GetMover()->IsOnGround())
		{
			if (bNetworkObserver && !AirborneMontages && !AirborneAttackFrames)
			{
				const auto* Mover = Player->GetMover();
				const auto& Step = Mover->GetLastTimeStep();
				UE_LOG(LogTemp, Display, TEXT("PROJECT_J_FIRST_AIRBORNE_ATTACK actor=%d role=%d phase_s=%.6f mode=%s frame=%d sim_ms=%.3f z=%.2f vz=%.2f"),
					Index, int32(Player->GetLocalRole()), PhaseAge, *Mover->GetMovementModeName().ToString(),
					Step.ServerFrame, double(Step.BaseSimTimeMs), Player->GetActorLocation().Z, Player->GetVelocity().Z);
			}
			++AirborneMontages;
		}
		if(const auto* Anim=Cast<UProject_JPlayerAnimInstance>(Player->GetMesh()->GetAnimInstance()))
		{
			Prediction30+=Anim->GetTrajectoryPredictionRate()==30;
#if !UE_BUILD_SHIPPING
   if (bTrajectoryMetrics)
   {
    const auto Counters = Anim->GetTrajectoryDiagnosticCounters();
    TrajectoryCalls += Counters.Calls; TrajectoryCycles += Counters.Cycles;
    if (Counters.Calls)
    {
     OldestTrajectoryUpdate = FMath::Min(OldestTrajectoryUpdate, Counters.LastUpdateFrame);
     NewestTrajectoryUpdate = FMath::Max(NewestTrajectoryUpdate, Counters.LastUpdateFrame);
    }
    if (bWithLocalPlayer && Index == 0)
    { LocalTrajectoryCalls = Counters.Calls; LocalTrajectoryCycles = Counters.Cycles; }
   }
#endif
			const auto& Policy=Anim->GetCurrentOptimizationPolicy();
#if !UE_BUILD_SHIPPING
			Evaluated += Anim->GetLastLocomotionEvaluationFrame() == GFrameCounter;
			if (Anim->GetLastLocomotionEvaluationFrame() == GFrameCounter)
			{
				using ERoute = EProjectJRemotePose;
				const ERoute Result = Anim->GetCompactResult();
				CompactCandidates += Result != ERoute::Full;
				CompactSlots += Result >= ERoute::Slot;
				CompactForecasts += Result == ERoute::Compact;
				CompactAudits += Result == ERoute::Matched || Result == ERoute::Mismatch;
				CompactMismatches += Result == ERoute::Mismatch;
				CompactLocal += Result != ERoute::Full && bWithLocalPlayer && Index == 0;
				GroundGraphs += Anim->UsedGroundGraph();
				const auto* Post = Cast<UProject_JBodyAnimInstance>(Player->GetMesh()->GetPostProcessInstance());
				const uint8 Work = Post && Post->GetGripPoseEvaluationFrame() == GFrameCounter ? Post->GetRemoteContactWork() : 0;
				BodyAnchors += (Work & 1) != 0;
				SharedWrists += (Work & 2) != 0;
				FootProjections += (Work & 4) != 0;
				MotionLocal += (Work || Anim->UsedGroundGraph()) && bWithLocalPlayer && Index == 0;
			}
			if (bMeasureLocomotion && Phase > 1 && (GFrameCounter % 6 == 0 || LastPhysicalModeChangeFrame[Index] == GFrameCounter))
			{
				const uint64 EvaluatedFrame = Anim->GetLastLocomotionEvaluationFrame();
				const int64 Age = EvaluatedFrame == MAX_uint64 ? -1 : int64(GFrameCounter - EvaluatedFrame);
				const int32 EvaluatedAir = Age < 0 ? -1 : int32(Anim->GetLastLocomotionEvaluationMode() == EProject_JPlayerMovementMode::InAir);
				const auto* BudgetMesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(Player->GetMesh());
				const int32 DistanceTier = BudgetMesh ? int32(BudgetMesh->GetAnimationDistanceTier()) : INDEX_NONE;
				PoseAgeRows += FString::Printf(TEXT("%d,%.6f,%llu,%d,%d,%d,%lld,%d,%d,%llu,%d\n"), Phase, PhaseAge, GFrameCounter, Index,
					int32(Policy.Tier), bNetworkObserver ? -1 : int32(Index == 0 || Index % 10 == 1), Age, WasInAir[Index], EvaluatedAir,
					GFrameCounter - LastPhysicalModeChangeFrame[Index], DistanceTier);
			}
#endif
			if (bMeasureNearLayout)
			{
				NearActors += Policy.Tier == EProject_JAnimBudgetTier::Near;
				LocalActors += Policy.Tier == EProject_JAnimBudgetTier::Local;
				MaxNearViewDistanceSquared = FMath::Max(MaxNearViewDistanceSquared, FVector::DistSquared(NearViewLocation, Player->GetActorLocation()));
			}
			if(Anim->IsAnyMontagePlaying() && (!Policy.bEnableHandIK || !Policy.bEnableFootIK))
			{ Finish(false,TEXT("An active montage lost source IK/retarget quality"));return false; }
		}
	}
	if (bJumpWitness && JumpAirCount != LastJumpWitnessAirCount)
	{
		LastJumpWitnessAirCount = JumpAirCount;
		LogJumpWitness(TEXT("air_count_transition"), JumpAirCount, JumpPosition, JumpVelocity);
	}
 // Core ticker and mesh updates do not share a promised frame boundary. Report
 // exact cumulative-counter differences between ticker samples, with frame IDs;
 // never subtract these values from the delayed GGameThreadTime measurement.
 const uint64 SampleFrame = GFrameCounter;
 if (bTrajectoryMetrics && (TrajectoryCalls < PreviousTrajectoryCalls || TrajectoryCycles < PreviousTrajectoryCycles ||
  LocalTrajectoryCalls < PreviousLocalTrajectoryCalls || LocalTrajectoryCycles < PreviousLocalTrajectoryCycles))
 { Finish(false, TEXT("Trajectory diagnostic owner/counters changed during the workload")); return false; }
 const uint64 IntervalCalls = bTrajectoryMetrics && bHasTrajectoryCounters ? TrajectoryCalls - PreviousTrajectoryCalls : 0;
 const uint64 IntervalCycles = bTrajectoryMetrics && bHasTrajectoryCounters ? TrajectoryCycles - PreviousTrajectoryCycles : 0;
 const uint64 LocalIntervalCalls = bTrajectoryMetrics && bHasTrajectoryCounters ? LocalTrajectoryCalls - PreviousLocalTrajectoryCalls : 0;
 const uint64 LocalIntervalCycles = bTrajectoryMetrics && bHasTrajectoryCounters ? LocalTrajectoryCycles - PreviousLocalTrajectoryCycles : 0;
	if (bMeasureNearLayout)
		NearLayoutRows += FString::Printf(TEXT("%d,%.6f,%d,%d,%.2f\n"), Phase, PhaseAge, NearActors, LocalActors, FMath::Sqrt(MaxNearViewDistanceSquared));
	bool bCapture = Phase > 1 && !bShot && !bNoNetworkScreenshots && PhaseAge > 1;
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (CloakTestHertz && Phase > 1)
	{
		const double GameTime = World->GetTimeSeconds();
		int32 Ticks = 0;
		for (const auto& Cloak : CadenceCloaks)
		{
			if (!Cloak.IsValid()) { Finish(false, TEXT("A measured cloak retired")); return false; }
			Ticks += Cloak->GetLastClothIntervalTickForTest() > LastCloakCadenceSampleTime;
		}
		CloakCadenceRows += FString::Printf(TEXT("%d,%.6f,%.6f,%d,%d\n"), Phase, PhaseAge, GameTime, CadenceCloaks.Num(), Ticks);
		LastCloakCadenceSampleTime = GameTime;
	}
#endif
	if (bHairCloseView && !bShot)
	{
		if (Phase == 3) bCapture = PhaseAge > 1.26;
		if (Phase == 4) bCapture = bHairLandingFrame;
		if (Phase == 5) bCapture = PhaseAge > .32 && Montages == 1;
		if (bCapture)
			UE_LOG(LogTemp, Display, TEXT("PROJECT_J_HAIR_TRIAL_CAPTURE phase=%d phase_s=%.3f montage=%d landing=%d"),
				Phase, PhaseAge, Montages, bHairLandingFrame);
	}
	Rows += FString::Printf(TEXT("%d,%.5f,%.6f,%.6f,%d,%d,%d,%d,%d,%d,%d,%d,%.6f,%.6f,%.6f,%d,%d,%d,%d,%d,%d,%.6f,%d,%d,%d,%d,%d,%d,%d\n"), Phase, Now - Started, Delta * 1000,
		FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()), Players.Num(), Visible, Montages, bCapture,BodyLODs[0],BodyLODs[1],BodyLODs[2],LocalLOD,
		FPlatformTime::ToMilliseconds(GGameThreadTime),FPlatformTime::ToMilliseconds(GRenderThreadTime),FPlatformTime::ToMilliseconds(GRHIThreadTime),Prediction30,
		NaniteCandidates,NaniteParts,ClothParts,ClothTickParts,ModularParts,PhaseAge,
		WeaponMeshes,VisibleWeapons,RenderedWeapons,AutoLODWeapons,MatchingWeapons,DirectBodies,RetargetBodies);
	Rows.RemoveFromEnd(TEXT("\n"));
	Rows+=FString::Printf(TEXT(",%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n"),ManagedCloths,ReducedCloths,LocalReducedCloths,
		RenderLODs[0],RenderLODs[1],RenderLODs[2],LocalRenderMax,ClothSimulations,ClothSubsteps1,ClothSubsteps3,RemoteMaxIterations,LocalClothSubsteps,LocalClothIterations);
	Rows.RemoveFromEnd(TEXT("\n"));
	Rows += FString::Printf(TEXT(",%d,%d,%d,%d,%d\n"), GameplayPoseDemands, SecondaryOptIns, SecondaryEnabled, SecondaryDisabled, LocalSecondaryDisabled);
 Rows.RemoveFromEnd(TEXT("\n"));
 Rows += FString::Printf(TEXT(",%d,%llu,%llu,%llu,%.6f,%llu,%.6f,%llu,%llu\n"), bTrajectoryMetrics,
  bHasTrajectoryCounters ? PreviousTrajectorySampleFrame : SampleFrame, SampleFrame, IntervalCalls,
  FPlatformTime::ToMilliseconds64(IntervalCycles), LocalIntervalCalls, FPlatformTime::ToMilliseconds64(LocalIntervalCycles),
  OldestTrajectoryUpdate == MAX_uint64 ? 0 : OldestTrajectoryUpdate, NewestTrajectoryUpdate);
 if (bNetworkObserver)
 {
  Rows.RemoveFromEnd(TEXT("\n"));
  Rows += TEXT(",1,1,199,0,1\n"); // Every actor's actual role was checked above this same sample.
 }
 else { Rows.RemoveFromEnd(TEXT("\n")); Rows += TEXT(",0,0,0,0,0\n"); }
 Rows.RemoveFromEnd(TEXT("\n"));
 Rows+=FString::Printf(TEXT(",%lld,%d,%d\n"),ClothVertexCost,UnknownClothCostParts,QualifiedClothNativeFrames);
 Rows.RemoveFromEnd(TEXT("\n"));
 Rows+=FString::Printf(TEXT(",%d,%d,%d,%lld,%lld,%lld,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n"),
  ClothExecutionOptedIn,ClothExecutionSuspended,LocalClothAuthoringMismatches,
  ClothExecutionStats.Eligible,ClothExecutionStats.Reserved,ClothExecutionStats.Protected,ClothExecutionStats.Unknown,
  ClothExecutionStats.Active,ClothExecutionStats.FadeOut,ClothExecutionStats.Parked,ClothExecutionStats.Warming,ClothExecutionStats.FadeIn,
  ClothExecutionStats.Unmanaged,ClothExecutionStats.Draining,ClothExecutionStats.Desired,ClothExecutionStats.MayResume,
  SkinnedCapeMotionActors,LocalSkinnedCapeMotion, DispatchedAttackers, GameplayRequests, TimingOnly, Evaluated, RemoteVariants);
 Rows.RemoveFromEnd(TEXT("\n"));
	static const auto* OutfitPolicy = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectJ.Player.GPUOutfit"));
	const auto* Outfits = OutfitPolicy && OutfitPolicy->GetInt() > 0 ? World->GetSubsystem<UProject_JPlayerGPUOutfitSubsystem>() : nullptr;
	if (Outfits && Phase == 5 && Montages == CrowdCount && OutfitReports < 3 &&
		(OutfitPolicy->GetInt() != 3 || GPUOutfitParts > 0) && (OutfitReports == 0 || PhaseAge >= .35 * OutfitReports))
	{
		Outfits->Dump();
		++OutfitReports;
	}
	const auto GPU = Outfits ? Outfits->GetMetrics() : FProjectJGPUOutfitMetrics{};
	Rows+=FString::Printf(TEXT(",%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.9f,%d,%d,%d,%.6f\n"),RemoteVisualRequests,EarlyVisualRequests,
		AirborneMontages,RemoteInterpolationRequests,RemotePoseHolds,GPUOutfitParts,Outfits ? Outfits->GetClipInstanceCount() : 0,RemoteClockTicks,
		GPU.SkippedPacks, GPU.HeldInputs, GPU.SourcePoses, GPU.FullSources, GPU.DrivenSources, GPU.Samples, GPU.SharedSamples,
		ReceiptClock, CombatReceiptFrame.Observed, CombatReceiptFrame.Changed, CombatReceiptFrame.Over250, CombatReceiptFrame.PeakMS);
	Rows.RemoveFromEnd(TEXT("\n"));
	Rows += FString::Printf(TEXT(",%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n"), CompactCandidates, CompactSlots, CompactForecasts,
		CompactAudits, CompactMismatches, CompactLocal, GroundGraphs, BodyAnchors, SharedWrists, FootProjections, MotionLocal,
		EarlyCloth, CombatOverlap, InvalidCrowdOwner, BodyLODs[3], RenderLODs[3]);
	if (bMixedWideView && Phase == 5)
	{
		int32 OnScreenNPCs = 0;
		for (const auto& Caster : ReplicatedCasters)
			if (auto* Mesh = Caster.IsValid() ? Caster->GetMesh() : nullptr; Mesh && Mesh->IsVisible() &&
				!Mesh->bHiddenInGame && Mesh->GetLastRenderTimeOnScreen() >= OnScreenSince) ++OnScreenNPCs;
		for (const auto& Row : NPCCombatRows)
			if (auto* Mesh = Row.Mesh.Get(); Mesh && Mesh->IsVisible() && !Mesh->bHiddenInGame &&
				Mesh->GetLastRenderTimeOnScreen() >= OnScreenSince) ++OnScreenNPCs;
		MixedViewRows += FString::Printf(TEXT("%llu,%.6f,%d,%d\n"), GFrameCounter, PhaseAge, OnScreenPlayers, OnScreenNPCs);
	}
	if (bNPCMetrics)
	{
		const auto* Decisions = World->GetSubsystem<UProject_JNPCDecisionSubsystem>();
		const auto* Scoring = World->GetSubsystem<UProject_JTargetScoringSubsystem>();
		if (!Decisions || !Scoring) { Finish(false, TEXT("Opt-in NPC metrics subsystems unavailable")); return false; }
		const auto& NPC = Decisions->GetStats();
		// Latest completed NPC Tick at this sampler point, not an aligned per-frame CPU contribution.
		// Cumulative completion differences preserve real counts without repeating a last batch sample.
		NPCDecisionRows += FString::Printf(
			TEXT("%d,%llu,%.5f,%.5f,%.5f,%d,%d,%d,%d,%d,%llu,")
			TEXT("%llu,%llu,%llu,%llu,%llu,%llu,%.6f,%.6f,%.6f,%.6f,%.6f,")
			TEXT("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%llu,%.6f,%.6f\n"),
			Phase, SampleFrame, Now - Started, PhaseAge, World->GetTimeSeconds(), Decisions->GetAgentCount(), Decisions->GetTargetCount(),
			Decisions->GetActionCount(), Decisions->GetOutstandingCount(), Scoring->GetPendingCount(), Scoring->GetLaunchedTaskCount(),
			NPC.SubmittedBatches, NPC.SubmittedDecisions, NPC.AppliedDecisions, NPC.DiscardedDecisions, NPC.RejectedBatches, NPC.BatchCapacityDeferrals,
			NPC.LastFullTickMilliseconds, NPC.LastTickGameThreadMilliseconds, NPC.LastSharedSnapshotMilliseconds, NPC.LastTickActionMilliseconds, NPC.OldestReadyResultMilliseconds,
			NPC.LastTickAgentVisits, NPC.LastTickCandidateVisits, NPC.LastTickSnapshotValues, NPC.LastTickResults, NPC.LastTickTargetPositionReads,
			NPC.LastTickSnapshotBuilds, NPC.LastTickSpatialCells, NPC.LastTickLinearFallbacks, NPC.LastTickObservers, NPC.LastTickObserverCandidateVisits,
			NPC.LastTickImportanceUpdates, NPC.LastTickPromotions, NPC.bObserverCoverageIncomplete ? 1 : 0, NPC.LastTickActionVisits, NPC.LastTickActionUpdates,
			NPC.CompletedBatches, NPC.CompletedComputeMicroseconds, NPC.CompletedCoreDeliveryMilliseconds);
	}
	if (bCloakGroundAttack && Phase == 5)
	{
		const int32 Expected = bNetworkObserver ? ProjectJAuthoredAnimationFixture::NetworkAttackers() : CrowdCount;
		GroundAttackFrames += Montages == Expected && AirborneMontages == 0;
		AirborneAttackFrames += AirborneMontages > 0;
	}
 PreviousTrajectoryCalls = TrajectoryCalls; PreviousTrajectoryCycles = TrajectoryCycles;
 PreviousLocalTrajectoryCalls = LocalTrajectoryCalls; PreviousLocalTrajectoryCycles = LocalTrajectoryCycles;
 PreviousTrajectorySampleFrame = SampleFrame; bHasTrajectoryCounters = bTrajectoryMetrics;
	if ((WeaponVisibility >= 0 || bNetworkObserver) && Phase > 1 && PhaseAge > 2 &&
		(WeaponMeshes!=CrowdCount || VisibleWeapons!=((bNetworkObserver || WeaponVisibility) ? CrowdCount : 0) || MatchingWeapons!=CrowdCount))
	{ Finish(false,TEXT("Weapon comparison lost the equipped mesh or requested visibility"));return false; }
	if (ExpectedNaniteMode >= 0 && Phase > 1 && PhaseAge > 2)
	{
		if (NaniteCandidates == 0 || NaniteParts != (ExpectedNaniteMode ? NaniteCandidates : 0) ||
			DirectBodies != CrowdCount || RetargetBodies != 0 || ExpectedModularParts != 0 || ModularParts != 0 ||
			ClothParts != 0 || ClothTickParts != 0)
		{ Finish(false, TEXT("Actual Nanite path or one-piece direct-body workload did not match")); return false; }
	}
	if (bSimulateMovement && Phase==4) bJumpRequested=true;
	if (Phase > 1) { ++Samples; VisibleSamples += Visible == CrowdCount; }
	if (Phase > 1 && bWithLocalPlayer)
	{
		const auto* Local = Players[0].Get();
		const auto* Anim = Cast<UProject_JCharacterAnimInstance>(Local->GetMesh()->GetAnimInstance());
		const auto* Coordinator = Local->FindComponentByClass<UProject_JAnimationUpdateCoordinatorComponent>();
		if (LocalLOD!=0 || LocalRenderMax>0 || LocalReducedCloths!=0 || !Local->IsPlayerControlled() || !Local->IsLocallyControlled() || !Anim ||
			Anim->GetCurrentOptimizationPolicy().Tier != EProject_JAnimBudgetTier::Local ||
			!Anim->GetCurrentOptimizationPolicy().bEnableHandIK || !Anim->GetCurrentOptimizationPolicy().bEnableFootIK ||
			!Coordinator || Coordinator->GetVisualEvaluationInterval() != 0.f)
		{ Finish(false, TEXT("Local source/visual quality was reduced in the 200-body scene")); return false; }
		if(const auto* PlayerAnim=Cast<UProject_JPlayerAnimInstance>(Anim); !PlayerAnim || PlayerAnim->GetTrajectoryPredictionRate()!=60)
		{ Finish(false,TEXT("Local trajectory precision was reduced"));return false; }
		++LocalQualitySamples;
	}
	if (bCapture)
	{
        // One bounded witness at the existing screenshot boundary, outside the measured/screenshot-excluded window.
        // Function-owner CLASS_Native selects the actual generated dispatch branch; no mode/tuning is changed.
        int32 Walking = 0, Native = 0, Blueprint = 0, Missing = 0;
        FString FirstClass, FirstOwner;
        int32 ModeAvailable = 0, SameFirstClass = 0, SameFirstGenerateOwner = 0;
        int32 NativeGenerate = 0, BlueprintGenerate = 0, MissingGenerate = 0;
        const UClass* FirstModeClass = nullptr;
        const UClass* FirstGenerateOwner = nullptr;
        FName FirstModeName;
        for (const auto& Player : Players)
        {
            const auto* Mover = Player ? Player->GetMover() : nullptr;
            const auto* Mode = Mover ? Mover->GetMovementMode() : nullptr;
            if (Mode)
            {
                ++ModeAvailable;
                const UClass* ModeClass = Mode->GetClass();
                const auto* GenerateFunction = Mode->FindFunction(TEXT("GenerateMove"));
                const UClass* GenerateOwner = GenerateFunction ? GenerateFunction->GetOwnerClass() : nullptr;
                if (!FirstModeClass)
                {
                    FirstModeClass = ModeClass;
                    FirstGenerateOwner = GenerateOwner;
                    FirstModeName = Mover->GetMovementModeName();
                }
                SameFirstClass += ModeClass == FirstModeClass;
                SameFirstGenerateOwner += GenerateOwner == FirstGenerateOwner;
                if (!GenerateOwner) ++MissingGenerate;
                else if (GenerateOwner->HasAnyClassFlags(CLASS_Native)) ++NativeGenerate;
                else ++BlueprintGenerate;
            }
            else ++MissingGenerate;
            if (!Mode || !Mode->IsA<USmoothWalkingMode>()) { ++Missing; continue; }
            ++Walking;
            const auto* Function = Mode->FindFunction(TEXT("GenerateWalkMove"));
            if (!Function) { ++Missing; continue; }
            const auto* OwnerClass = Function->GetOwnerClass();
            if (OwnerClass->HasAnyClassFlags(CLASS_Native)) ++Native; else ++Blueprint;
            if (FirstClass.IsEmpty()) { FirstClass = Mode->GetClass()->GetPathName(); FirstOwner = OwnerClass->GetPathName(); }
        }
        const IConsoleVariable* WarpedMontage = IConsoleManager::Get().FindConsoleVariable(TEXT("a.PoseSearchTrajectory.UseWarpedMontage"));
        const IConsoleVariable* FlyingParamQueries = IConsoleManager::Get().FindConsoleVariable(TEXT("mover.Prediction.NativeFlyingParamsQueries"));
        UE_LOG(LogTemp, Display, TEXT("PROJECT_J_MOVEMENT_DISPATCH phase=%d actors=%d mode_available=%d same_first_class=%d same_first_generate_owner=%d native_generate=%d blueprint_generate=%d missing_generate=%d first_mode=%s first_class=%s first_generate_owner=%s warped_montage=%d native_flying_param_queries=%d"),
            Phase, Players.Num(), ModeAvailable, SameFirstClass, SameFirstGenerateOwner, NativeGenerate, BlueprintGenerate, MissingGenerate,
            *FirstModeName.ToString(), *GetPathNameSafe(FirstModeClass), *GetPathNameSafe(FirstGenerateOwner), WarpedMontage ? WarpedMontage->GetInt() : -1, FlyingParamQueries ? FlyingParamQueries->GetInt() : -1);
        UE_LOG(LogTemp, Display, TEXT("PROJECT_J_WALKING_DISPATCH phase=%d actors=%d walking=%d native=%d blueprint=%d missing=%d first_class=%s first_owner=%s"),
            Phase, Players.Num(), Walking, Native, Blueprint, Missing, *FirstClass, *FirstOwner);
		if (!RequestFixtureScreenshot(Output / FString::Printf(TEXT("phase%d.png"), Phase),ScreenshotError))
		{ Finish(false,*ScreenshotError); return false; }
		bShot = true;
	}
	if (bCloakVideo && !bCapture && GFrameCounter % 2 == 0 && ((Phase == 3 && PhaseAge >= .4 && PhaseAge < 2.4) ||
		((Phase == 4 || Phase == 5) && PhaseAge < 2.0)))
	{
		FScreenshotRequest::RequestScreenshot(Output / FString::Printf(TEXT("ClipFrames/%04d.png"), ++CloakVideoFrames), false, false);
	}
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	if (Phase == 1 && CloakTestHertz)
	{
		// Admit different garments on successive world ticks during warm-up.
		// The native interval and the measured motion are identical in both arms.
		const double Progress = bStaggerCloakCadence ? (PhaseAge - 8.) * CloakTestHertz + 1. : double(PhaseAge >= 8.);
		const int32 Ready = FMath::FloorToInt(FMath::Clamp(Progress, 0., 1.) * CadenceCloaks.Num());
		while (ConfiguredCadenceCloaks < Ready)
		{
			const auto& Cloak = CadenceCloaks[ConfiguredCadenceCloaks];
			if (!Cloak.IsValid() || !Cloak->SetClothTickRateForTest(CloakTestHertz))
			{ Finish(false, TEXT("Native cloak interval not admitted")); return false; }
			++ConfiguredCadenceCloaks;
		}
	}
#endif
	if (PhaseAge >= (bAmbientNPCOnly ? 4.0 : 8.0))
	{
		if (Phase == 1 && bAvatarLoadout)
		{
			// Exercise the real draw and transfer notify once, outside the
			// measured phases. A loose combat tag alone leaves the blade stowed.
			int32 PendingWeapons = 0, UnloadedClasses = 0;
			for (AProject_JPlayerCharacter* Player : Players)
			{
				const auto* Presentation = Player->FindComponentByClass<UProject_JWeaponPresentationComponent>();
				const auto* Actor = Presentation ? Presentation->GetSpawnedWeapon() : nullptr;
				const auto* Profile = Player->GetCurrentWeaponPresentationProfile();
				// Class loading and physical creation have separate, shared budgets.
				// Only an unspawned, configured weapon may still be pending. A bad
				// attachment or a failed draw must fail on the original schedule.
				if (!bDrawRequested && !Actor && Presentation && Profile && !Profile->WeaponActorClass.IsNull() &&
					!Player->IsCombatModeActive())
				{
					++PendingWeapons;
					UnloadedClasses += !Profile->WeaponActorClass.IsValid();
					continue;
				}
				const auto* Weapon = Cast<AProject_JWeaponPresentationActor>(Actor);
				const auto* Root = Weapon ? Weapon->GetRootComponent() : nullptr;
				const auto* OwnerMesh = Root ? Cast<USkeletalMeshComponent>(Root->GetAttachParent()) : nullptr;
				const auto Parts = Weapon ? Weapon->GetVisualMeshes() : TArray<UMeshComponent*>();
				if (!OwnerMesh || OwnerMesh->GetOwner() != Player || !OwnerMesh->DoesSocketExist(Root->GetAttachSocketName()) ||
					Weapon->IsPresentationDrawn() != bDrawRequested || Player->IsCombatModeActive() != bDrawRequested ||
					Parts.IsEmpty() || Parts.ContainsByPredicate([](const UMeshComponent* Part) { return !IsValid(Part) || !Part->IsVisible(); }))
				{
					UE_LOG(LogTemp, Error, TEXT("Avatar equipment mismatch player=%s expected_drawn=%d weapon=%s socket=%s parts=%d"),
						*GetNameSafe(Player), bDrawRequested, *GetNameSafe(Weapon), Root ? *Root->GetAttachSocketName().ToString() : TEXT("None"), Parts.Num());
					Finish(false, TEXT("Starting weapon or combat transition not ready"));
					return false;
				}
			}
			if (PendingWeapons)
			{
				const bool bExpired = PhaseAge >= UProject_JVisualAssetSubsystem::RequestLifetimeSeconds;
				if (bExpired || GFrameCounter % 60 == 0)
				{
					const auto* Assets = World->GetSubsystem<UProject_JVisualAssetSubsystem>();
					const auto* Budget = World->GetSubsystem<UProject_JPresentationBudgetSubsystem>();
					UE_LOG(LogTemp, Display, TEXT("PROJECT_J_AVATAR_WARMUP age_s=%.3f pending=%d class_pending=%d in_flight=%d queued=%d failed=%llu"),
						PhaseAge, PendingWeapons, UnloadedClasses, Assets ? Assets->GetStats().InFlight : -1,
						Budget ? Budget->GetStats().Pending : -1, Assets ? Assets->GetStats().Failed : uint64(0));
				}
				if (bExpired) { Finish(false, TEXT("Initial avatar weapon load or creation did not converge")); return false; }
				return true;
			}
			UE_LOG(LogTemp, Display, TEXT("PROJECT_J_AVATAR_LOADOUT actors=%d drawn=%d age_s=%.3f"), Players.Num(), bDrawRequested, PhaseAge);
			if (!bDrawRequested)
			{
				bDrawRequested = true;
				PhaseAt = World->GetTimeSeconds();
				for (AProject_JPlayerCharacter* Player : Players) Player->ToggleCombatMode();
				return true;
			}
		}
#if WITH_DEV_AUTOMATION_TESTS
		if (Phase == 1 && !bNetworkObserver && FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedRemoteVariants")))
		{
			// Cosmetic application is explicitly time-sliced. Record startup
			// independently, never include a half-converted crowd in the A/B.
			const bool bReady = RemoteVariants == CrowdCount - 1;
			const bool bExpired = PhaseAge >= 45.;
			if (bReady || bExpired || GFrameCounter % 60 == 0)
			{
				if (const auto* Assets = World->GetSubsystem<UProject_JVisualAssetSubsystem>())
				{
					const auto& Stats = Assets->GetStats();
					UE_LOG(LogTemp, Display, TEXT("PROJECT_J_REMOTE_WARMUP age_s=%.3f wall_s=%.3f variants=%d expected=%d leases=%d groups=%d rejected=%llu skipped_prefetch=%llu failed=%llu"),
						PhaseAge, Now - Started, RemoteVariants, CrowdCount - 1, Assets->GetLeaseCount(), Assets->GetGroupCount(),
						Stats.Rejected, Stats.SkippedPrefetch, Stats.Failed);
				}
			}
			if (!bReady && bExpired) { Finish(false, TEXT("Remote presentation did not converge")); return false; }
			if (!bReady) return true;
		}
#endif
		if (Phase == 5 && !bNetworkObserver && !CrowdLayout.IsEmpty() && CrowdLocomotion.IsEmpty() &&
			!AmbientNPCCount && !NPCCombatCount)
		{
			UE_LOG(LogTemp, Display, TEXT("PROJECT_J_RENDERED_ATTACK inputs=%d observed=%d spread_ms=%d"),
				DispatchedAttackers, ObservedAttacks.CountSetBits(), AttackSpreadMs);
			for (int32 Slot = 0; Slot < Attackers; ++Slot)
			{
				if (!ObservedAttacks[Slot * CrowdCount / Attackers])
				{ Finish(false, TEXT("Requested caster never played a montage")); return false; }
			}
			if (DispatchedAttackers != Attackers)
			{ Finish(false, TEXT("Incomplete attack input delivery")); return false; }
		}
		if (bCloakGroundAttack && Phase == 5)
		{
			UE_LOG(LogTemp, Display, TEXT("PROJECT_J_CLOAK_GROUND_ATTACK actors=%d all_grounded_frames=%d airborne_frames=%d"),
				CrowdCount, GroundAttackFrames, AirborneAttackFrames);
			if (GroundAttackFrames == 0 || AirborneAttackFrames > 0)
			{
				Finish(false, TEXT("Cloak ground attack did not maintain its grounded montage workload"));
				return false;
			}
		}
#if WITH_EDITOR
		if (bRequirePlayerPoseReadiness)
		{
			bool Ready=false; FString Failure;
			if (!AdvancePlayerPoseReadiness(Ready,Failure)) { Finish(false,*Failure); return false; }
			if (!Ready) { return true; }
		}
#endif
		// Class loading and bounded weapon application may span a few long frames.
		// Keep preparation outside measured phases until the unchanged workload is ready.
		if (Phase == 1 && WeaponVisibility >= 0)
		{
			if (WeaponMeshes != CrowdCount || VisibleWeapons != (WeaponVisibility ? CrowdCount : 0) || MatchingWeapons != CrowdCount) return true;
			UE_LOG(LogTemp, Display, TEXT("PROJECT_J_RENDERED_CROWD_READY actors=%d weapons=%d visible=%d matching=%d"), Players.Num(), WeaponMeshes, VisibleWeapons, MatchingWeapons);
		}
		if (Phase > 1 && (!Samples || VisibleSamples < Samples / 2))
		{ Finish(false, TEXT("All authored bodies were not observed rendered for half the measurement")); return false; }
		if (bNetworkObserver)
		{
			WriteNetworkMotionWitness(Phase,Output/FString::Printf(TEXT("motion-observer-phase%d.csv"),Phase));
			if (Phase == 5 && !RemoteReceipts.IsEmpty() && !WriteRemoteReceipts())
			{ Finish(false,TEXT("Could not persist remote receipt evidence")); return false; }
            // Opt-in observation only. The existing phase-completion guard makes
            // selection once, after phase3. The same capture closes on phase5 entry.
            if (Phase==3 && FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedDecodedEndpoints")))
            {
                const TStrongObjectPtr<UProject_JRenderedCrowdFixture> KeepSelf(this);
                const TStrongObjectPtr<UWorld> KeepWorld(World);
                const TStrongObjectPtr<APlayerController> KeepObserver(NetworkObserver.Get());
                const APawn* ObserverPawn=KeepObserver.IsValid() ? KeepObserver->GetPawn():nullptr;
                const auto* ObserverBridge=ObserverPawn ? UE::Net::FReplicationSystemUtil::GetActorReplicationBridge(ObserverPawn):nullptr;
                const uint64 ObserverId=ObserverBridge ? ObserverBridge->GetReplicatedRefHandle(ObserverPawn).GetId():0;
                if (!IsValid(ObserverPawn) || ObserverPawn->IsActorBeingDestroyed() || ObserverPawn->GetWorld()!=World
                    || ObserverPawn->GetLocalRole()!=ROLE_AutonomousProxy || Players.IsEmpty() || Players[0].Get()!=ObserverPawn || !ObserverId)
                { Finish(false,TEXT("Decoded endpoint observer identity unavailable")); return false; }
                FString Command;
                {
                    TArray<uint64,TInlineAllocator<3>> Selected;
                    const bool bFixed=FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedFixedEndpointSelection"));
                    FString Selection=FString::Printf(TEXT("{\"selection_phase\":3,\"observation_phase\":4,\"observer_pawn_actor_id\":\"%llu\",\"selector\":\"%s\",\"selected\":["),ObserverId,
                        bFixed?TEXT("fixed_npc_avatar_indices_2_3_4"):TEXT("negative_actor_dx_without_negative_vx_then_other_sp"));
                    if (NetworkMotionWitness.Num()==400)
                    for (int32 Pass=0;Pass<(bFixed?1:2);++Pass)
                    for (int32 I=bFixed?2:1;I<Players.Num() && (!bFixed || I<=4) && Selected.Num()<(bFixed?3:Pass==0?2:3);++I)
                    {
                        const auto& W=NetworkMotionWitness[I];
                        const auto* Candidate=Players[I].Get();
                        const bool bMismatch=W.NegativeDX>0 && W.NegativeVx==0 && W.PositiveVx>0;
                        if ((!bFixed && bMismatch!=(Pass==0)) || !W.bIdentityStable || W.InvalidSamples || !W.Samples ||
                            W.Role!=ROLE_SimulatedProxy || !W.ActorId || !IsValid(Candidate) || Candidate->IsActorBeingDestroyed() ||
                            Candidate->GetWorld()!=World || Candidate->GetLocalRole()!=ROLE_SimulatedProxy) continue;
                        const auto* Bridge=UE::Net::FReplicationSystemUtil::GetActorReplicationBridge(Candidate);
                        if (!Bridge || Bridge->GetReplicatedRefHandle(Candidate).GetId()!=W.ActorId) continue;
                        const auto* State=Candidate->GetPlayerState<AProject_JPlayerState>();
                        if(bFixed && (!State || State->GetPlayerId()!=10000+I)) continue;
                        Selection+=FString::Printf(TEXT("%s{\"actor_id\":\"%llu\",\"sample_index\":%d,\"canonical_player_id\":%d,\"kind\":\"%s\",\"negative_dx_samples\":%d,\"negative_vx_samples\":%d}"),
                            Selected.IsEmpty()?TEXT(""):TEXT(","),W.ActorId,I,State?State->GetPlayerId():-1,
                            bFixed?TEXT("fixed_npc_avatar"):bMismatch?TEXT("phase3_mismatch"):TEXT("other_sp"),W.NegativeDX,W.NegativeVx);
                        Selected.Add(W.ActorId);
                    }
                    Selection+=TEXT("],\"raw_basis_is_world_proven\":false,\"serial_gaps_are_unobserved_intermediate_codec_events\":true}");
                    if (Selected.IsEmpty() || (bFixed && Selected.Num()!=3) || !FFileHelper::SaveStringToFile(Selection,*(Output/TEXT("decoded-endpoint-selection.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
                    { Finish(false,TEXT("Bounded decoded endpoint selection unavailable")); return false; }
                    Command=TEXT("ProjectJ.CaptureMoverBuffers 120 RawReceive ActorIds=");
                    for (int32 I=0;I<Selected.Num();++I) Command+=FString::Printf(TEXT("%s%llu"),I?TEXT(","):TEXT(""),Selected[I]);
                }
                if (!GEngine || !GEngine->Exec(World,*Command))
                { Finish(false,TEXT("Existing bounded decoded endpoint command unavailable")); return false; }
                if (bFinished || bNetworkViewRetired || !bNetworkObserver || GetWorld()!=KeepWorld.Get() || KeepWorld->bIsTearingDown ||
                    !IsValid(KeepObserver.Get()) || KeepObserver->IsActorBeingDestroyed() || NetworkObserver.Get()!=KeepObserver.Get() || KeepObserver->GetWorld()!=KeepWorld.Get()) return false;
            }
			if (Phase == 6)
			{
				bool FXReady = false;
				if (!AdvanceFXResourceRetirement(FXReady, NPCFailure)) { Finish(false,*NPCFailure); return false; }
				if (!FXReady) return true;
				Finish(true, TEXT("200 real replicated avatars over two actual client connections"));
				// Publish only after Finish stores any async capture completion.
				CompletedNetworkPhase = Phase; return false;
			}
			CompletedNetworkPhase = Phase;
			return true; // Existing server stage/owner RPC advances the next phase.
		}
		if (Phase == (bSimulateMovement?6:3))
		{
			bool FXReady=false;
			if (!AdvanceFXResourceRetirement(FXReady,NPCFailure)) { Finish(false,*NPCFailure); return false; }
			if (!FXReady) return true;
			bool NPCReady=false;
			if (!AdvanceNPCCombatRetirement(NPCReady,NPCFailure)) { Finish(false,*NPCFailure); return false; }
			if (!NPCReady) return true; // Normal engine ticks drain owned work; never block/flush.
			if (!PollAsyncScreenshot(ScreenshotReady,ScreenshotError)) { Finish(false,*ScreenshotError); return false; }
			if (!ScreenshotReady) return true;
			Finish(true, TEXT("Actual authored bodies; real viewport; no remote connections")); return false;
		}
#if WITH_EDITOR
		if (bRequirePlayerPoseReadiness && Phase==1) { bPlayerPoseMeasurementAdmitted=true; PlayerPoseAdmissionFrame=GFrameCounter; PlayerPoseAdmissionAt=FPlatformTime::Seconds(); }
#endif
		if (Phase == 1 && CloakTestHertz)
		{
			if (!ConfiguredCadenceCloaks) { Finish(false, TEXT("No non-local cloaks for cadence trial")); return false; }
			UE_LOG(LogTemp, Display, TEXT("PROJECT_J_CLOAK_CADENCE hz=%d parts=%d staggered=%d"),
				CloakTestHertz, ConfiguredCadenceCloaks, bStaggerCloakCadence);
		}
		++Phase; PhaseAt = World->GetTimeSeconds(); Samples = VisibleSamples = 0; bShot = false;
		TRACE_BOOKMARK(TEXT("ProjectJ.RenderedCrowd Phase=%d Actors=%d"), Phase, Players.Num());
		if (Phase==5 && !BeginNPCCombatCohort(NPCFailure)) { Finish(false,*NPCFailure); return false; }
		if (Phase == (bSimulateMovement?5:3)) DispatchCrowdAttack(0.0);
	}
	return true;
}
void UProject_JRenderedCrowdFixture::Finish(bool bSuccess, const TCHAR* Reason)
{
	if (bFinished) return;
	bFinished = true;
#if WITH_EDITOR
	// End of sampling precedes replicated actor retirement. StopNetworkObservation
	// can run after pawns have already been destroyed by their server.
	if (!OmittedSections.IsEmpty()) ReleaseObserverOutfits();
#endif
	if (bNetworkObserver && bTrajectoryMetrics)
	{
		const auto Read = [](const TCHAR* Name)
		{
			const auto* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
			return Variable ? Variable->GetInt() : -1;
		};
		int32 Width = 0, Height = 0;
		if (const auto* Observer = NetworkObserver.Get()) Observer->GetViewportSize(Width, Height);
		UE_LOG(LogTemp, Display, TEXT("PROJECT_J_RENDERED_POLICY fall_queries=%d local_base_cap=%d local_max_cap=%d width=%d height=%d"),
			Read(TEXT("ProjectJ.Mover.PreparedFallCount")), Read(TEXT("ProjectJ.ClothBudget.LocalBaseIterationCap")),
			Read(TEXT("ProjectJ.ClothBudget.LocalMaxIterations")), Width, Height);
	}
	if (MemoryReserveMiB > 0 && MinimumFreePhysical != MAX_uint64)
	{
		UE_LOG(LogTemp, Display, TEXT("PROJECT_J_RENDERED_MEMORY_RESERVE reserve_mib=%d min_physical_mib=%llu min_commit_mib=%llu"),
			MemoryReserveMiB, MinimumFreePhysical / (1024 * 1024), MinimumFreeCommit / (1024 * 1024));
	}
	if (bSuccess && NPCCombatCount && (bAwaitingScreenshotPixels || ScreenshotWrite.IsValid() ||
		ScreenshotWritesStarted!=5 || ScreenshotWritesCompleted!=5 || ScreenshotCompletedMask!=0x7cu || !ScreenshotFailure.IsEmpty()))
	{ bSuccess=false; Reason=TEXT("Asynchronous screenshot writes incomplete or failed"); }
	ReleaseAsyncScreenshotCapture();
	CleanupFXResourceCohort();
	CleanupNPCCombatCohort();
	RestoreClothExecutionOverrides();
	ReleaseCanonicalProofDemands();
	const bool bReachedWorkloadEnd = bSuccess;
	FString WorkloadFailureDetails;
	FFileHelper::SaveStringToFile(PoseRoutes,*(Output/TEXT("pose_routes.csv")));
	if (bSimulateMovement)
	{
		FString Work=TEXT("actor,travel_cm,reversals,landings\n");
		int32 FailedTravel=0, FailedReversals=0, FailedLandings=0;
		for(int32 Index=0;Index<Players.Num();++Index)
		{
			Work+=FString::Printf(TEXT("%d,%.3f,%d,%d\n"),Index,TravelDistances[Index],Reversals[Index],Landings[Index]);
			bSuccess &= TravelDistances[Index]>100.f && Reversals[Index]>0 && Landings[Index]>0;
			FailedTravel+=!(TravelDistances[Index]>100.f); FailedReversals+=Reversals[Index]<=0; FailedLandings+=Landings[Index]<=0;
			if (bReachedWorkloadEnd && bNetworkObserver && (!NetworkSawJump.IsValidIndex(Index) || !NetworkSawJump[Index] || WasInAir[Index]))
			{ bSuccess=false; Reason=TEXT("A real replicated Avatar did not exhibit phase4 air and final landing"); }
		}
		FFileHelper::SaveStringToFile(Work,*(Output/TEXT("workload.csv")));
		if (bNetworkObserver && (FailedTravel || FailedReversals || FailedLandings))
			WorkloadFailureDetails=FString::Printf(TEXT("; travel_failed=%d reversal_failed=%d landing_failed=%d"),FailedTravel,FailedReversals,FailedLandings);
	}
	FFileHelper::SaveStringToFile(Rows, *(Output / TEXT("frames.csv")));
	if (bMixedWideView && !FFileHelper::SaveStringToFile(MixedViewRows, *(Output / TEXT("mixed-view.csv")))) bSuccess = false;
	if (bMixedWideView && bNetworkObserver)
	{
		FString Loads = TEXT("frame,phase,synchronous,package\n");
		for (const FMixedPackage& Row : MixedPackages)
			Loads += FString::Printf(TEXT("%llu,%d,%d,%s\n"), Row.Frame, Row.Stage, Row.bSynchronous, *Row.Package.ToString());
		if (!FFileHelper::SaveStringToFile(Loads, *(Output / TEXT("mixed-loads.csv")))) bSuccess = false;
	}
	if (!CrowdLayout.IsEmpty()) FFileHelper::SaveStringToFile(NearLayoutRows, *(Output / TEXT("near_layout.csv")));
	if (bMeasureLocomotion) FFileHelper::SaveStringToFile(PoseAgeRows, *(Output / TEXT("pose_age.csv")));
	if (!WriteAmbientNPCs() && bSuccess) { bSuccess = false; Reason = TEXT("Missing ambient NPC movement or telemetry"); }
	if (CloakTestHertz && !FFileHelper::SaveStringToFile(CloakCadenceRows, *(Output / TEXT("cloth-cadence.csv"))))
	{ bSuccess = false; Reason = TEXT("Could not write native interval evidence"); }
	if (bNPCMetrics && !FFileHelper::SaveStringToFile(NPCDecisionRows, *(Output / TEXT("npc_decisions.csv"))))
	{ bSuccess = false; Reason = TEXT("NPC decision metrics evidence write failed"); }
	if (bCanonicalProof && !FFileHelper::SaveStringToFile(CanonicalRows, *(Output / TEXT("canonical_pose.csv"))))
	{ bSuccess = false; Reason = TEXT("Canonical quality evidence write failed"); }
    if (bLeaderBoundsProof && !EndLeaderBoundsProof(bSuccess,Reason))
    { bSuccess=false; Reason=TEXT("Native bounds qualification incomplete or failed; see bounds_native_proof.json"); }
	if (bRequirePlayerPoseReadiness && !WritePlayerPoseReadiness(bSuccess,FString(Reason)+WorkloadFailureDetails))
	{ bSuccess=false; Reason=TEXT("Player pose readiness receipt write failed"); }
	if (!WriteFXResourceCohort(bSuccess,FString(Reason)+WorkloadFailureDetails))
	{ bSuccess=false; Reason=TEXT("Mixed FX resource evidence incomplete or failed; see fx-resource receipt"); }
	if (!WriteNPCCombatCohort(bSuccess,FString(Reason)+WorkloadFailureDetails))
	{ bSuccess=false; Reason=TEXT("NPC combat cohort evidence incomplete or failed; see npc-combat receipt"); }
	const FString DetailedReason=FString(Reason)+WorkloadFailureDetails;
	FFileHelper::SaveStringToFile(FString::Printf(TEXT("mode=%s\nstarted=%d\ncompleted=%d\ncompleted_phase_mask=%u\npending_write=%d\nfailure=%s\n"),
		NPCCombatCount?TEXT("ImageWriteQueue_single_inflight"):TEXT("Engine_default"),ScreenshotWritesStarted,ScreenshotWritesCompleted,
		ScreenshotCompletedMask,ScreenshotWrite.IsValid(),*ScreenshotFailure),*(Output/TEXT("screenshots.txt")));
	FFileHelper::SaveStringToFile(FString::Printf(TEXT("success=%d\ncooked=%d\nactors=%d\nlocal_player=%d\nlocal_quality_samples=%d\nreason=%s\n"), bSuccess,
		FPlatformProperties::RequiresCookedData(), Players.Num(), bWithLocalPlayer, LocalQualitySamples, *DetailedReason), *(Output / TEXT("result.txt")));
	if (bNetworkObserver)
	{
		bNetworkFailed = !bSuccess;
#if CSV_PROFILER
		if (FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedClientCSV")))
		{
			// EndCapture can broadcast native delegates. Finish is already
			// one-shot; pin this owner only during that synchronous call.
			const TStrongObjectPtr<UProject_JRenderedCrowdFixture> KeepSelf(this);
			NetworkCSVCompletion = FCsvProfiler::Get()->EndCapture();
		}
#endif
	}
	else FPlatformMisc::RequestExit(false); // The network server owns normal process completion.
}
void UProject_JRenderedCrowdFixture::ReleaseCanonicalProofDemands()
{
	if (!bCanonicalProof) return;
	for (const auto& Player : Players) if (IsValid(Player.Get()))
		if (auto* Source = Cast<UProject_JBudgetedSkeletalMeshComponent>(Player->GetMesh())) Source->ReleaseAnimationUpdate(this);
}
void UProject_JRenderedCrowdFixture::Deinitialize()
{
	ReleaseAsyncScreenshotCapture();
    if (bLeaderBoundsProof) EndLeaderBoundsProof(false,TEXT("Fixture deinitialized"));
	if (bRequirePlayerPoseReadiness && !bFinished) { WritePlayerPoseReadiness(false,TEXT("Fixture deinitialized before readiness/run completion")); }
	PlayerPoseReadinessPins.Reset();
	CleanupFXResourceCohort();
	CleanupNPCCombatCohort();
	RestoreClothExecutionOverrides();
	StopNetworkObservation();
	ReleaseCanonicalProofDemands();
	FTSTicker::GetCoreTicker().RemoveTicker(Handle);
#if !UE_BUILD_SHIPPING
	if (!OwnedTrace.IsEmpty() && FTraceAuxiliary::IsConnected() && FTraceAuxiliary::GetTraceDestinationString() == OwnedTrace)
		FTraceAuxiliary::Stop();
	OwnedTrace.Reset();
#endif
	Super::Deinitialize();
}

#if WITH_EDITOR
bool UProject_JRenderedCrowdFixture::CollectPlayerPoseInputs(FString& Signature,FString& SourceIdentity,TArray<FObjectKey>& Keys,TArray<UObject*>& Pins,TArray<UPoseSearchDatabase*>& Databases,FString& Failure) const
{
	check(IsInGameThread());
	const auto Pin=[&](UObject* Object) { if (Object) { Pins.AddUnique(Object); } };
	const auto Key=[&](const UObject* Object) { Keys.Add(Object ? FObjectKey(Object) : FObjectKey()); };
	TSharedRef<FJsonObject> Scope=MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Consumers,Membership,Classes,MeshInputs,SourceConsumers,PrimaryMeshes; TSet<UClass*> SeenClasses;
	const auto Bad=[&](const FString& Reason)
	{
		Failure=Reason; Scope->SetArrayField(TEXT("consumers"),Consumers); Scope->SetArrayField(TEXT("classes"),Classes); Scope->SetArrayField(TEXT("meshes"),MeshInputs); Scope->SetArrayField(TEXT("candidate_membership"),Membership);
		Scope->SetStringField(TEXT("partial_failure"),Reason); FJsonSerializer::Serialize(Scope,TJsonWriterFactory<>::Create(&Signature)); return false;
	};
	TArray<UChooserTable*> Roots,Tables; TSet<UChooserTable*> Visiting;
	int32 ChooserCanonicalRowCount=0,PoseRowVisits=0;
	TFunction<bool(UChooserTable*)> VisitTable;
	TFunction<bool(const FInstancedStruct&,const FString&)> VisitResult;
	const auto AddDatabase=[&](UPoseSearchDatabase* Database,const FString& Site)
	{
		if (!Database) { return true; } // Native PoseMatch rows/fallback may have no database.
		if (!IsValid(Database) || !IsValid(Database->Schema)) { return Bad(TEXT("Invalid PoseSearch database/schema at ")+Site+TEXT(" database=")+GetPathNameSafe(Database)); }
		if (!Databases.Contains(Database))
		{
			if (Databases.Num()>=128) { return Bad(TEXT("Player PoseSearch closure exceeds128 databases")); }
			Databases.Add(Database); Pin(Database); Pin(Database->Schema->GetOutermost()); Key(Database); Key(Database->Schema.Get());
		}
		return true;
	};
	VisitResult=[&](const FInstancedStruct& Result,const FString& Site)
	{
		if (!Result.IsValid()) { return true; }
		UObject* Asset=nullptr;
		if (Result.GetScriptStruct()==FEvaluateChooser::StaticStruct()) { Asset=Result.Get<FEvaluateChooser>().Chooser; }
		else if (Result.GetScriptStruct()==FNestedChooser::StaticStruct()) { Asset=Result.Get<FNestedChooser>().Chooser; }
		else if (Result.GetScriptStruct()==FAssetChooser::StaticStruct()) { Asset=Result.Get<FAssetChooser>().Asset; }
		else if (Result.GetScriptStruct()==FSoftAssetChooser::StaticStruct())
		{
			const auto& Soft=Result.Get<FSoftAssetChooser>().Asset; Asset=Soft.Get();
			if (!Soft.IsNull() && !IsValid(Asset)) { return Bad(TEXT("Unloaded soft chooser result (no synchronous load allowed) at ")+Site); }
		}
		else { return Bad(TEXT("Unsupported dynamic chooser result at ")+Site+TEXT(": ")+Result.GetScriptStruct()->GetPathName()); }
		Key(Asset); Pin(Asset);
		auto Edge=MakeShared<FJsonObject>(); Edge->SetStringField(TEXT("site"),Site); Edge->SetStringField(TEXT("result_type"),Result.GetScriptStruct()->GetPathName()); Edge->SetStringField(TEXT("result"),GetPathNameSafe(Asset)); Edge->SetStringField(TEXT("result_package"),Asset ? Asset->GetOutermost()->GetName() : TEXT("None")); Membership.Add(MakeShared<FJsonValueObject>(Edge));
		if (!Asset) { return true; }
		if (auto* Table=Cast<UChooserTable>(Asset)) { return VisitTable(Table); }
		if (auto* Database=Cast<UPoseSearchDatabase>(Asset)) { return AddDatabase(Database,Site); }
		return Asset->IsA<UAnimationAsset>() || Bad(TEXT("Unsupported chooser result asset at ")+Site+TEXT(": ")+Asset->GetPathName());
	};
	VisitTable=[&](UChooserTable* Table)
	{
		if (!IsValid(Table)) { return Bad(TEXT("Invalid player chooser table")); }
		if (Visiting.Contains(Table)) { return Bad(TEXT("Cyclic player chooser table: ")+Table->GetPathName()); }
		if (Tables.Contains(Table)) { return true; }
		if (Tables.Num()>=64) { return Bad(TEXT("Player chooser closure exceeds64 tables")); }
		Tables.Add(Table); Visiting.Add(Table); Pin(Table); Pin(Table->GetRootChooser()); Key(Table); Key(Table->GetRootChooser());
		const auto& Results=Table->IsCookedData() ? Table->CookedResults : Table->ResultsStructs;
		ChooserCanonicalRowCount+=Results.Num()+1; if (ChooserCanonicalRowCount>4096) { return Bad(TEXT("Player chooser closure exceeds4096 canonical rows/fallbacks")); }
		if (Table->ColumnsStructs.Num()>128) { return Bad(TEXT("Player chooser table exceeds128 columns: ")+Table->GetPathName()); }
		for (int32 ColumnIndex=0;ColumnIndex<Table->ColumnsStructs.Num();++ColumnIndex)
		{
			const auto* Column=Table->ColumnsStructs[ColumnIndex].GetPtr<FPoseSearchColumn>(); if (!Column) { continue; }
			if (Column->GetChooser()!=Table || Column->GetNumRows()!=Results.Num()) { return Bad(TEXT("PoseMatch table/row ownership mismatch: ")+Table->GetPathName()); }
			for (int32 Row=0;Row<=Results.Num();++Row)
			{
				if (++PoseRowVisits>8192) { return Bad(TEXT("Player PoseMatch closure exceeds8192 row/fallback visits")); }
				const bool Fallback=Row==Results.Num(); const int32 NativeRow=Fallback ? ChooserColumn_SpecialIndex_Fallback : Row;
				auto* Database=Column->GetDatabase(NativeRow); Key(Database);
				const FString Site=FString::Printf(TEXT("%s column%d %s"),*Table->GetPathName(),ColumnIndex,Fallback ? TEXT("fallback") : *FString::FromInt(Row));
				if (!AddDatabase(Database,Site)) { return false; }
				auto Member=MakeShared<FJsonObject>(); Member->SetStringField(TEXT("site"),Site); Member->SetStringField(TEXT("database"),GetPathNameSafe(Database)); Member->SetStringField(TEXT("database_outer"),Database ? GetPathNameSafe(Database->GetOuter()) : TEXT("None")); Member->SetStringField(TEXT("database_package"),Database ? Database->GetOutermost()->GetName() : TEXT("None")); Member->SetStringField(TEXT("chooser_root"),GetPathNameSafe(Table->GetRootChooser())); Member->SetStringField(TEXT("schema"),Database ? GetPathNameSafe(Database->Schema.Get()) : TEXT("None")); Membership.Add(MakeShared<FJsonValueObject>(Member));
			}
		}
		for (int32 Row=0;Row<Results.Num();++Row) if (!VisitResult(Results[Row],FString::Printf(TEXT("%s row%d"),*Table->GetPathName(),Row))) { return false; }
		if (!VisitResult(Table->FallbackResult,Table->GetPathName()+TEXT(" fallback"))) { return false; }
		Visiting.Remove(Table); return true;
	};
	if (!GetWorld() || GetWorld()->bIsTearingDown || GetWorld()->GetNetMode()!=NM_Standalone || Players.Num()!=CrowdCount) { return Bad(TEXT("Player pose readiness requires its current standalone roster")); }
	for (int32 ActorIndex=0;ActorIndex<Players.Num();++ActorIndex)
	{
		auto* Player=Players[ActorIndex].Get();
		if (!IsValid(Player) || Player->IsActorBeingDestroyed() || Player->GetWorld()!=GetWorld() || !IsValid(Player->GetMesh())) { return Bad(TEXT("Player/source mesh retired during readiness")); }
		Key(Player); Key(Player->GetMesh()); Key(Player->GetMesh()->GetSkeletalMeshAsset()); Key(Player->GetMesh()->LeaderPoseComponent.Get()); Pin(Player->GetMesh()->GetSkeletalMeshAsset()); bool FoundPlayerChooserConsumer=false;
		auto Primary=MakeShared<FJsonObject>(); Primary->SetNumberField(TEXT("actor"),ActorIndex); Primary->SetStringField(TEXT("player"),Player->GetPathName()); Primary->SetStringField(TEXT("component"),Player->GetMesh()->GetPathName());
		Primary->SetStringField(TEXT("asset"),GetPathNameSafe(Player->GetMesh()->GetSkeletalMeshAsset())); Primary->SetStringField(TEXT("leader"),GetPathNameSafe(Player->GetMesh()->LeaderPoseComponent.Get())); PrimaryMeshes.Add(MakeShared<FJsonValueObject>(Primary));
		TInlineComponentArray<USkeletalMeshComponent*> Meshes(Player);
		for (auto* Mesh:Meshes)
		{
			if (!IsValid(Mesh) || !Mesh->IsRegistered()) { return Bad(TEXT("Player skeletal component is not registered")); }
			auto MeshInput=MakeShared<FJsonObject>(); MeshInput->SetNumberField(TEXT("actor"),ActorIndex); MeshInput->SetStringField(TEXT("component"),Mesh->GetPathName());
			MeshInput->SetStringField(TEXT("asset"),GetPathNameSafe(Mesh->GetSkeletalMeshAsset())); MeshInput->SetStringField(TEXT("leader"),GetPathNameSafe(Mesh->LeaderPoseComponent.Get())); MeshInput->SetBoolField(TEXT("source_mesh"),Mesh==Player->GetMesh()); MeshInputs.Add(MakeShared<FJsonValueObject>(MeshInput));
			TArray<UAnimInstance*> Instances; if (auto* Anim=Mesh->GetAnimInstance()) Instances.Add(Anim); if (auto* Post=Mesh->GetPostProcessInstance()) Instances.AddUnique(Post);
			for (auto* Linked:static_cast<const USkeletalMeshComponent*>(Mesh)->GetLinkedAnimInstances()) if (Linked) Instances.AddUnique(Linked);
			for (auto* Instance:Instances)
			{
				if (!IsValid(Instance)) { return Bad(TEXT("Player anim instance retired during readiness")); }
				auto Consumer=MakeShared<FJsonObject>(); Consumer->SetNumberField(TEXT("actor"),ActorIndex); Consumer->SetStringField(TEXT("mesh"),Mesh->GetPathName()); Consumer->SetStringField(TEXT("instance"),Instance->GetPathName()); Consumer->SetStringField(TEXT("class"),Instance->GetClass()->GetPathName()); Consumer->SetStringField(TEXT("binding"),Instance==Mesh->GetAnimInstance() ? TEXT("main") : Instance==Mesh->GetPostProcessInstance() ? TEXT("post") : TEXT("linked"));
				if (!SeenClasses.Contains(Instance->GetClass()))
				{
					SeenClasses.Add(Instance->GetClass()); TArray<TSharedPtr<FJsonValue>> Nodes; bool HasMotionMatch=false;
					if (const auto* Interface=IAnimClassInterface::GetFromClass(Instance->GetClass())) for (const auto* Property:Interface->GetAnimNodeProperties())
					{
						if (!Property || !Property->Struct) { return Bad(TEXT("Invalid anim-node class metadata")); }
						Nodes.Add(MakeShared<FJsonValueString>(Property->Struct->GetPathName())); HasMotionMatch |= Property->Struct->IsChildOf(FAnimNode_MotionMatching::StaticStruct());
					}
					auto Class=MakeShared<FJsonObject>(); Class->SetStringField(TEXT("path"),Instance->GetClass()->GetPathName()); Class->SetArrayField(TEXT("node_types"),Nodes); Classes.Add(MakeShared<FJsonValueObject>(Class));
					if (HasMotionMatch) { Consumers.Add(MakeShared<FJsonValueObject>(Consumer)); return Bad(TEXT("Unsupported live MotionMatching-node consumer (no public candidate getter): ")+Instance->GetClass()->GetPathName()); }
				}
				if (auto* Native=Cast<UProject_JPlayerAnimInstance>(Instance))
				{
					if (!IsValid(Native->GroundAnimationChooser) || !IsValid(Native->AirAnimationChooser)) { return Bad(TEXT("Player Ground/Air chooser roots are missing")); }
					FoundPlayerChooserConsumer=true;
					Key(Mesh); Key(Mesh->GetSkeletalMeshAsset()); Key(Mesh->LeaderPoseComponent.Get()); Key(Instance); Key(Instance->GetClass()); Pin(Mesh->GetSkeletalMeshAsset()); Pin(Instance->GetClass());
					Consumer->SetStringField(TEXT("asset"),GetPathNameSafe(Mesh->GetSkeletalMeshAsset())); Consumer->SetStringField(TEXT("leader"),GetPathNameSafe(Mesh->LeaderPoseComponent.Get()));
					SourceConsumers.Add(MakeShared<FJsonValueObject>(Consumer));
					Roots.AddUnique(Native->GroundAnimationChooser); Roots.AddUnique(Native->AirAnimationChooser); Key(Native->GroundAnimationChooser); Key(Native->AirAnimationChooser);
					Consumer->SetStringField(TEXT("ground_root"),Native->GroundAnimationChooser->GetPathName()); Consumer->SetStringField(TEXT("air_root"),Native->AirAnimationChooser->GetPathName()); Consumer->SetStringField(TEXT("scope"),TEXT("source_player_chooser_input_candidates"));
				}
				else
				{
					// Known PP/contact/physics routes are observed, not certified as free of arbitrary script calls.
					Consumer->SetStringField(TEXT("scope"),TEXT("auxiliary_class_node_metadata_only; function_based_PoseSearch_not_certified"));
					for (TFieldIterator<FObjectPropertyBase> It(Instance->GetClass());It;++It) if (It->PropertyClass && It->PropertyClass->IsChildOf(UChooserTable::StaticClass()))
					{ return Bad(TEXT("Unsupported declared chooser on a non-player animation consumer: ")+Instance->GetClass()->GetPathName()); }
				}
				Consumers.Add(MakeShared<FJsonValueObject>(Consumer));
			}
		}
		if (!FoundPlayerChooserConsumer) { return Bad(FString::Printf(TEXT("Player%d has no actual PlayerAnimInstance chooser consumer"),ActorIndex)); }
	}
	for (auto* Root:Roots) if (!VisitTable(Root)) { return false; }
	if (Roots.IsEmpty() || Databases.IsEmpty()) { return Bad(TEXT("Expected player PoseSearch input closure is empty/unknown")); }
	Scope->SetArrayField(TEXT("consumers"),Consumers); Scope->SetArrayField(TEXT("classes"),Classes); Scope->SetArrayField(TEXT("meshes"),MeshInputs); Scope->SetArrayField(TEXT("candidate_membership"),Membership); Scope->SetNumberField(TEXT("table_count"),Tables.Num()); Scope->SetNumberField(TEXT("canonical_rows"),ChooserCanonicalRowCount); Scope->SetNumberField(TEXT("pose_match_row_visits"),PoseRowVisits);
	// Auxiliary PP/linked metadata may grow naturally. Only actual source consumers and their closed candidate inputs define readiness identity.
	auto Identity=MakeShared<FJsonObject>(); Identity->SetArrayField(TEXT("primary_meshes"),PrimaryMeshes); Identity->SetArrayField(TEXT("source_consumers"),SourceConsumers); Identity->SetArrayField(TEXT("candidate_membership"),Membership);
	if (!FJsonSerializer::Serialize(Identity,TJsonWriterFactory<>::Create(&SourceIdentity))) { return Bad(TEXT("Source candidate identity serialization failed")); }
	return FJsonSerializer::Serialize(Scope,TJsonWriterFactory<>::Create(&Signature));
}

bool UProject_JRenderedCrowdFixture::AdvancePlayerPoseReadiness(bool& Ready,FString& Failure)
{
	check(IsInGameThread()); Ready=false;
	FString Signature,SourceIdentity; TArray<FObjectKey> Keys; TArray<UObject*> Pins; TArray<UPoseSearchDatabase*> Databases;
	if (!CollectPlayerPoseInputs(Signature,SourceIdentity,Keys,Pins,Databases,Failure)) { PlayerPoseLatestScope=Signature; PlayerPoseFailureScope=Signature; bPlayerPoseMembershipUnchanged=false; return false; }
	PlayerPoseLatestScope=Signature;
	if (!bPlayerPosePreparationStarted)
	{
		bPlayerPosePreparationStarted=true; PlayerPosePreparationAt=FPlatformTime::Seconds(); PlayerPoseScope=Signature; PlayerPoseSourceIdentity=SourceIdentity; PlayerPoseScopeKeys=MoveTemp(Keys);
		for (auto* Object:Pins) { PlayerPoseReadinessPins.Add(Object); PlayerPoseOriginalDirty.Add(Object->GetOutermost()->IsDirty()); }
		for (auto* Database:Databases) { auto& Entry=PlayerPoseDatabases.AddDefaulted_GetRef(); Entry.Database=Database; }
	}
	else if (SourceIdentity!=PlayerPoseSourceIdentity || Keys!=PlayerPoseScopeKeys) { PlayerPoseFailureScope=Signature; bPlayerPoseMembershipUnchanged=false; Failure=TEXT("Player pose input/class/root/closure membership changed"); return false; }
	for (int32 Index=0;Index<PlayerPoseReadinessPins.Num();++Index)
		if (!IsValid(PlayerPoseReadinessPins[Index]) || PlayerPoseReadinessPins[Index]->GetOutermost()->IsDirty()!=PlayerPoseOriginalDirty[Index]) { Failure=TEXT("Player pose input package dirty state changed"); return false; }
	if (bPlayerPoseMeasurementAdmitted) { Ready=bPlayerPoseReadinessSuccess; return Ready; } // No build requests in measured phases.
	if (PlayerPoseLastPollFrame==GFrameCounter) { return true; } PlayerPoseLastPollFrame=GFrameCounter;
	const TStrongObjectPtr<UProject_JRenderedCrowdFixture> KeepSelf(this); const TStrongObjectPtr<UWorld> KeepWorld(GetWorld());
	bool AllSuccess=true, IssuedNew=false;
	for (int32 Index=0;Index<PlayerPoseDatabases.Num();++Index)
	{
		const TStrongObjectPtr<UPoseSearchDatabase> Database(PlayerPoseDatabases[Index].Database.Get()); if (!Database.IsValid()) { Failure=TEXT("Player PoseSearch DB retired"); return false; }
		const bool New=!PlayerPoseDatabases[Index].bRequested; PlayerPoseDatabases[Index].bRequested=true;
		if (New) { ++PlayerPoseDatabases[Index].NewRequests; IssuedNew=true; } else { ++PlayerPoseDatabases[Index].Continues; }
		const auto Status=UE::PoseSearch::FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(Database.Get(),New ? UE::PoseSearch::ERequestAsyncBuildFlag::NewRequest : UE::PoseSearch::ERequestAsyncBuildFlag::ContinueRequest);
		if (!IsValid(this) || bFinished || !KeepWorld.IsValid() || KeepWorld->bIsTearingDown || GetWorld()!=KeepWorld.Get() || !PlayerPoseDatabases.IsValidIndex(Index) || PlayerPoseDatabases[Index].Database.Get()!=Database.Get()) { Failure=TEXT("Readiness scope retired during async index request"); return false; }
		auto& Entry=PlayerPoseDatabases[Index];
		if (New || Entry.Status!=int32(Status)) Entry.Transitions.Add(FString::Printf(TEXT("%s:%s@%llu"),New ? TEXT("NewRequest") : TEXT("Continue"),Status==UE::PoseSearch::EAsyncBuildIndexResult::Success ? TEXT("Success") : Status==UE::PoseSearch::EAsyncBuildIndexResult::Failed ? TEXT("Failed") : TEXT("InProgress"),uint64(GFrameCounter)));
		Entry.Status=int32(Status);
		if (Status==UE::PoseSearch::EAsyncBuildIndexResult::Failed) { Failure=TEXT("Player PoseSearch build Failed: ")+Database->GetPathName(); return false; }
		AllSuccess &= Status==UE::PoseSearch::EAsyncBuildIndexResult::Success;
	}
	FString CurrentSignature,CurrentIdentity; TArray<FObjectKey> CurrentKeys; TArray<UObject*> CurrentPins; TArray<UPoseSearchDatabase*> CurrentDatabases;
	const bool CurrentCollected=CollectPlayerPoseInputs(CurrentSignature,CurrentIdentity,CurrentKeys,CurrentPins,CurrentDatabases,Failure);
	PlayerPoseLatestScope=CurrentSignature;
	if (!CurrentCollected || CurrentIdentity!=PlayerPoseSourceIdentity || CurrentKeys!=PlayerPoseScopeKeys)
	{ PlayerPoseFailureScope=CurrentSignature; bPlayerPoseMembershipUnchanged=false; if (Failure.IsEmpty()) Failure=TEXT("Player pose inputs changed during index requests"); return false; }
	for (int32 Index=0;Index<PlayerPoseReadinessPins.Num();++Index)
		if (!IsValid(PlayerPoseReadinessPins[Index]) || PlayerPoseReadinessPins[Index]->GetOutermost()->IsDirty()!=PlayerPoseOriginalDirty[Index]) { Failure=TEXT("Player pose input dirty state changed during index requests"); return false; }
	if (IssuedNew) { return true; } // A subsequent natural engine frame must confirm Continue/Success.
	if (AllSuccess) { PlayerPoseScope=CurrentSignature; } // Full metadata at admission; later observations are recorded separately.
	bPlayerPoseReadinessSuccess=AllSuccess; Ready=AllSuccess; return true;
}
#endif

bool UProject_JRenderedCrowdFixture::WritePlayerPoseReadiness(bool RunSuccess,const FString& Reason)
{
	if (!bRequirePlayerPoseReadiness || bPlayerPoseReceiptWritten) { return true; }
	bPlayerPoseReceiptWritten=true;
	auto Receipt=MakeShared<FJsonObject>(); Receipt->SetNumberField(TEXT("schema"),1); Receipt->SetStringField(TEXT("scope"),TEXT("source_player_chooser_input_candidates"));
	Receipt->SetBoolField(TEXT("run_success"),RunSuccess); Receipt->SetStringField(TEXT("reason"),Reason); Receipt->SetNumberField(TEXT("player_count"),Players.Num());
	Receipt->SetBoolField(TEXT("all_candidate_disk_hashes_known"),false); Receipt->SetBoolField(TEXT("actual_selection_proven"),false); Receipt->SetBoolField(TEXT("private_effective_build_key_known"),false); Receipt->SetBoolField(TEXT("all_animation_consumers_ready"),false);
	TArray<TSharedPtr<FJsonValue>> Databases;
#if WITH_EDITOR
	bool DirtyUnchanged=PlayerPoseReadinessPins.Num()==PlayerPoseOriginalDirty.Num();
	for (int32 Index=0;Index<PlayerPoseReadinessPins.Num();++Index) DirtyUnchanged &= IsValid(PlayerPoseReadinessPins[Index]) && PlayerPoseReadinessPins[Index]->GetOutermost()->IsDirty()==PlayerPoseOriginalDirty[Index];
	Receipt->SetBoolField(TEXT("dirty_unchanged"),DirtyUnchanged); Receipt->SetBoolField(TEXT("input_membership_unchanged"),bPlayerPoseMembershipUnchanged);
	Receipt->SetStringField(TEXT("input_identity_scope"),TEXT("Primary/source PlayerAnimInstance, mesh asset/leader, class, roots and static row/fallback/DB/schema candidates; auxiliary observations are separate"));
	Receipt->SetBoolField(TEXT("observed_metadata_changed_since_admission"),PlayerPoseLatestScope!=PlayerPoseScope);
	Receipt->SetBoolField(TEXT("readiness_success"),bPlayerPoseReadinessSuccess && bPlayerPoseMembershipUnchanged && DirtyUnchanged); Receipt->SetBoolField(TEXT("measurement_admitted"),bPlayerPoseMeasurementAdmitted);
	Receipt->SetStringField(TEXT("admission_frame"),LexToString(PlayerPoseAdmissionFrame)); Receipt->SetNumberField(TEXT("admission_phase"),bPlayerPoseMeasurementAdmitted ? 2 : 0);
	Receipt->SetNumberField(TEXT("preparation_wall_seconds"),bPlayerPosePreparationStarted ? (bPlayerPoseMeasurementAdmitted ? PlayerPoseAdmissionAt : FPlatformTime::Seconds())-PlayerPosePreparationAt : 0);
	TSharedPtr<FJsonObject> Scope; if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(PlayerPoseScope),Scope) && Scope.IsValid()) Receipt->SetObjectField(TEXT("configured_inputs"),Scope);
	TSharedPtr<FJsonObject> LatestScope; if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(PlayerPoseLatestScope),LatestScope) && LatestScope.IsValid()) Receipt->SetObjectField(TEXT("latest_observed_inputs"),LatestScope);
	TSharedPtr<FJsonObject> SourceIdentity; if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(PlayerPoseSourceIdentity),SourceIdentity) && SourceIdentity.IsValid()) Receipt->SetObjectField(TEXT("source_candidate_identity"),SourceIdentity);
	TSharedPtr<FJsonObject> FailureScope; if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(PlayerPoseFailureScope),FailureScope) && FailureScope.IsValid()) Receipt->SetObjectField(TEXT("failure_inputs"),FailureScope);
	for (const auto& Entry:PlayerPoseDatabases)
	{
		auto Database=MakeShared<FJsonObject>(); Database->SetStringField(TEXT("path"),GetPathNameSafe(Entry.Database.Get())); Database->SetStringField(TEXT("status"),Entry.Status==int32(UE::PoseSearch::EAsyncBuildIndexResult::Success) ? TEXT("Success") : Entry.Status==int32(UE::PoseSearch::EAsyncBuildIndexResult::Failed) ? TEXT("Failed") : Entry.bRequested ? TEXT("InProgress") : TEXT("NotRequested"));
		Database->SetNumberField(TEXT("new_requests"),Entry.NewRequests); Database->SetNumberField(TEXT("continues"),Entry.Continues); TArray<TSharedPtr<FJsonValue>> Transitions; for (const auto& Transition:Entry.Transitions) Transitions.Add(MakeShared<FJsonValueString>(Transition)); Database->SetArrayField(TEXT("transitions"),Transitions); Databases.Add(MakeShared<FJsonValueObject>(Database));
	}
#else
	Receipt->SetBoolField(TEXT("readiness_success"),false); Receipt->SetBoolField(TEXT("measurement_admitted"),false); Receipt->SetBoolField(TEXT("input_membership_unchanged"),false); Receipt->SetBoolField(TEXT("dirty_unchanged"),false);
#endif
	Receipt->SetNumberField(TEXT("database_count"),Databases.Num()); Receipt->SetArrayField(TEXT("databases"),Databases); FString Json;
	return FJsonSerializer::Serialize(Receipt,TJsonWriterFactory<>::Create(&Json)) && FFileHelper::SaveStringToFile(Json,*(Output/TEXT("player-pose-readiness.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,&IFileManager::Get(),FILEWRITE_NoReplaceExisting);
}

bool UProject_JRenderedCrowdFixture::PrepareNetworkView(APlayerController* Observer)
{
    if (!bNetworkObserver || bFinished || bNetworkViewRetired || GUsingNullRHI || !IsValid(Observer) ||
        Observer->GetWorld() != GetWorld() || GetWorld()->bIsTearingDown || Observer->IsActorBeingDestroyed() ||
        GetWorld()->GetNetMode() != NM_Client || !Observer->IsLocalController()) return false;
    if (NetworkObserver.IsValid()) return NetworkObserver == Observer && IsValid(ReviewCamera);
    const TStrongObjectPtr<UProject_JRenderedCrowdFixture> KeepSelf(this);
    const TStrongObjectPtr<APlayerController> KeepObserver(Observer);
    const TStrongObjectPtr<UWorld> World(GetWorld());
    NetworkObserver = Observer; NetworkWaitStarted = FPlatformTime::Seconds();
    PreviousViewTarget = Observer->GetViewTarget();
    const auto Current=[&]
    {
        return IsValid(this) && !bFinished && !bNetworkViewRetired && World.IsValid() && !World->bIsTearingDown &&
            GetWorld()==World.Get() && KeepObserver.IsValid() && !Observer->IsActorBeingDestroyed() &&
            Observer->GetWorld()==World.Get() && NetworkObserver==Observer;
    };
    FActorSpawnParameters Params; Params.ObjectFlags |= RF_Transient;
    const TStrongObjectPtr<AStaticMeshActor> Floor(World->SpawnActor<AStaticMeshActor>(FVector(1710,900,-50), FRotator::ZeroRotator, Params));
    if (!Floor.IsValid() || !Current())
    { if (IsValid(Floor.Get())) Floor->Destroy(); StopNetworkObservation(); return false; }
    NetworkFloor = Floor.Get();
    const TStrongObjectPtr<UStaticMesh> Cube(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    if (!Cube.IsValid() || !Current() || !IsValid(Floor.Get())) { StopNetworkObservation(); return false; }
    // Disable collision before assigning the mesh; physical floor already exists.
    Floor->GetStaticMeshComponent()->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
    if (!Current() || !IsValid(Floor.Get())) { StopNetworkObservation(); return false; }
    Floor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    if (!Current() || !IsValid(Floor.Get())) { StopNetworkObservation(); return false; }
    Floor->GetStaticMeshComponent()->SetStaticMesh(Cube.Get());
    if (!Current() || !IsValid(Floor.Get())) { StopNetworkObservation(); return false; }
    Floor->SetActorScale3D(FVector(150,150,1));
    if (!Current() || !IsValid(Floor.Get())) { StopNetworkObservation(); return false; }
    const auto* FloorMesh=Floor->GetStaticMeshComponent();
    UE_LOG(LogTemp,Display,TEXT("PROJECT_J_NETWORK_VISUAL_FLOOR profile=%s enabled=%d default_collision=%d registered=%d"),
        *FloorMesh->GetCollisionProfileName().ToString(),int32(FloorMesh->GetCollisionEnabled()),FloorMesh->bUseDefaultCollision!=0,FloorMesh->IsRegistered());
    if (!FloorMesh->IsRegistered() || FloorMesh->GetCollisionProfileName()!=UCollisionProfile::NoCollision_ProfileName ||
        FloorMesh->GetCollisionEnabled()!=ECollisionEnabled::NoCollision || FloorMesh->bUseDefaultCollision)
    { Finish(false,TEXT("Network visual floor did not preserve NoCollision profile")); StopNetworkObservation(); return false; }
    const TStrongObjectPtr<ADirectionalLight> Light(World->SpawnActor<ADirectionalLight>(FVector(0,0,500), FRotator(-40,-45,0), Params));
    if (!Light.IsValid() || !Current())
    { if (IsValid(Light.Get())) Light->Destroy(); StopNetworkObservation(); return false; }
    NetworkLight = Light.Get();
    const FVector Center(1710, bMixedWideView ? 1750 : 900, 100);
    const FVector Position = bMixedWideView ? Center + FVector(0,-1050,4800) : FVector(1710,-3000,3200);
    const TStrongObjectPtr<ACameraActor> Camera(World->SpawnActor<ACameraActor>(Position, (Center-Position).Rotation(), Params));
    if (!Camera.IsValid() || !Current())
    { if (IsValid(Camera.Get())) Camera->Destroy(); StopNetworkObservation(); return false; }
    ReviewCamera = Camera.Get();
    ReviewCamera->GetCameraComponent()->SetFieldOfView(bMixedWideView ? 84 : 65);
    if (!Current() || !IsValid(Camera.Get())) { StopNetworkObservation(); return false; }
    Observer->SetViewTarget(ReviewCamera);
    if (!Current() || Observer->GetViewTarget()!=Camera.Get()) { StopNetworkObservation(); return false; }
    return true;
}

bool UProject_JRenderedCrowdFixture::ObserveReplicatedCasters(FString& Failure)
{
    if (ReplicatedCasters.IsEmpty())
    {
        // Initial relevancy can take several packets. The same 32 identities
        // must survive from the end of warm-up through attack and recovery.
        for (TActorIterator<AProject_JNPCCharacter> It(GetWorld()); It; ++It)
            if (It->GetLocalRole() == ROLE_SimulatedProxy && It->GetMesh() && It->GetMesh()->GetSkeletalMeshAsset())
                ReplicatedCasters.Add(*It);
        if (ReplicatedCasters.Num() != 32)
        {
            Failure = FString::Printf(TEXT("Expected 32 replicated casters, observed %d"), ReplicatedCasters.Num());
            ReplicatedCasters.Reset();
            return Phase == 1;
        }
    }
    for (const auto& Caster : ReplicatedCasters)
    {
        if (!Caster.IsValid() || Caster->GetWorld() != GetWorld() || Caster->GetLocalRole() != ROLE_SimulatedProxy ||
            !Caster->GetMesh() || !Caster->GetMesh()->GetAnimInstance())
        { Failure = TEXT("Lost replicated caster, role or graph"); return false; }
    }
    return true;
}

bool UProject_JRenderedCrowdFixture::BindNetworkPlayers(const TArray<AProject_JPlayerCharacter*>& Actors)
{
    if (!bNetworkObserver || bFinished || !Players.IsEmpty() || Actors.Num() != 200 || !NetworkObserver.IsValid() || !ReviewCamera) return false;
    TSet<AProject_JPlayerCharacter*> Unique;
    for (int32 I=0; I<Actors.Num(); ++I)
    {
        auto* Player=Actors[I];
        const auto* ASC=IsValid(Player) ? Player->GetAbilitySystemComponent() : nullptr;
        const auto* Runtime=IsValid(Player) ? Player->FindComponentByClass<UProject_JEquipmentRuntimeComponent>() : nullptr;
        const auto* Presentation=IsValid(Player) ? Player->FindComponentByClass<UProject_JWeaponPresentationComponent>() : nullptr;
        const auto* Weapon=Presentation ? Cast<AProject_JWeaponPresentationActor>(Presentation->GetSpawnedWeapon()) : nullptr;
        const auto Visuals=Weapon ? Weapon->GetVisualMeshes() : TArray<UMeshComponent*>();
        if (!IsValid(Player) || Unique.Contains(Player) || Player->GetWorld()!=GetWorld() || Player->HasAuthority() ||
            Player->GetLocalRole()!=(I==0 ? ROLE_AutonomousProxy : ROLE_SimulatedProxy) || Player->IsLocallyControlled()!=(I==0) ||
            (I==0 && Player!=NetworkObserver->GetPawn()) || !Player->GetPlayerState() || !ASC ||
            ASC->GetOwnerActor()!=Player->GetPlayerState() || ASC->GetAvatarActor()!=Player ||
            !Runtime || !Runtime->GetPresentedItemInSlot(EProject_JEquipmentSlot::Weapon) || !Player->GetCurrentCombatStyle() ||
            !Player->GetCurrentWeaponPresentationProfile() || !Player->GetMesh()->GetAnimInstance() ||
            Visuals.IsEmpty()) return false;
        for (const auto* Visual:Visuals) if (!Visual || !Visual->IsVisible()) return false;
        Unique.Add(Player);
        int32 Bodies=0;
        TInlineComponentArray<USkeletalMeshComponent*> Meshes(Player);
        for (const auto* Mesh:Meshes)
            Bodies += Mesh->GetSkeletalMeshAsset() && Project_J::Animation::FindBodyContactController(Mesh)!=nullptr;
        if (Bodies!=1) return false;
    }
    for (int32 I=0; I<Actors.Num(); ++I) { Players.Add(Actors[I]); RegisterObservedPlayer(Actors[I], I); NetworkSawJump.Add(false); }
#if WITH_EDITOR
    FString OmittedMaterial;
    if (FParse::Value(FCommandLine::Get(), TEXT("ProjectJRenderedOmitMaterial="), OmittedMaterial) &&
        (FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedMergeOutfits")) || !OmitObserverMaterial(Actors, FName(*OmittedMaterial))))
    {
        ReleaseObserverOutfits();
        Finish(false, TEXT("Material diagnostic requires exactly one matching visible single-LOD section per remote player"));
        return false;
    }
#endif
    if (FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedMergeOutfits")) && !MergeObserverOutfits(Actors))
    {
        ReleaseObserverOutfits();
        Finish(false, TEXT("The remote outfit set is not eligible for a shared merged render mesh"));
        return false;
    }
    const auto* Visual=GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>();
    const auto* Presentation=GetWorld()->GetSubsystem<UProject_JPresentationBudgetSubsystem>();
    const auto V=Visual ? Visual->GetStats() : FProjectJVisualAssetStats{};
    const auto P=Presentation ? Presentation->GetStats() : FProjectJPresentationBudgetStats{};
    const auto* FlyingReuse=IConsoleManager::Get().FindConsoleVariable(TEXT("mover.Prediction.ReuseFlyingParams"));
    const FString Preparation=FString::Printf(TEXT("{\"actors\":200,\"autonomous\":1,\"simulated\":199,\"authority\":0,\"owner\":1,\"sample_index_zero_class_id\":\"%s\",\"flying_reuse_level\":%d,\"wait_wall_s\":%.9f,\"visual_leases\":%d,\"visual_groups\":%d,\"visual_in_flight\":%d,\"visual_peak_in_flight\":%d,\"visual_rejected\":%llu,\"presentation_pending\":%d,\"presentation_rejected\":%llu,\"sample_before_ready\":false}"),
        *Actors[0]->GetPlayerState<AProject_JPlayerState>()->GetPublicClassId().ToString(),FlyingReuse ? FlyingReuse->GetInt():-1,FPlatformTime::Seconds()-NetworkWaitStarted, Visual ? Visual->GetLeaseCount():0, Visual ? Visual->GetGroupCount():0,
        V.InFlight, V.PeakInFlight, V.Rejected, P.Pending, P.Rejected);
    if (!FFileHelper::SaveStringToFile(Preparation, *(Output/TEXT("network-preparation.json"))))
    { Finish(false,TEXT("Network appearance readiness evidence write failed")); return false; }
    FString FXFailure;
    if (!SetupFXResourceCohort(FXFailure)) { Finish(false, *FXFailure); return false; }
    if (bMixedWideView)
    {
        // Keep names only. String formatting and I/O belong after the capture.
        MixedPackages.Reserve(512);
        MixedLoadHandle = FCoreUObjectDelegates::OnEndLoadPackage.AddWeakLambda(this,
            [this](const FEndLoadPackageContext& Context)
            {
                if (!IsInGameThread() || (Phase != 4 && Phase != 5)) return;
                for (const auto* Package : Context.LoadedPackages)
                    if (Package) MixedPackages.Add(FMixedPackage{GFrameCounter, Package->GetFName(), Phase, Context.bSynchronous});
            });
    }
    Phase=RequestedNetworkPhase; PhaseAt=GetWorld()->GetTimeSeconds();
    return Phase==1;
}

void UProject_JRenderedCrowdFixture::SetNetworkPhase(int32 InPhase)
{
    if (!bNetworkObserver || bFinished || InPhase<1 || InPhase>6) return;
    if (RequestedNetworkPhase==InPhase) return;
    bNoNetworkScreenshots = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedNoScreenshots"));
    if(InPhase>=3 && InPhase<=5 && FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedDecodedEndpoints")))
    {
        const auto* Controller=NetworkObserver.Get();
        const APawn* Pawn=Controller ? Controller->GetPawn():nullptr;
        const auto* Camera=Controller ? Controller->PlayerCameraManager.Get():nullptr;
        if(Controller && Pawn && Camera)
        {
            FVector Location; FRotator Rotation;
            Controller->GetPlayerViewPoint(Location,Rotation);
            const auto View=MakeShared<FJsonObject>();
            View->SetNumberField(TEXT("phase"),InPhase);
            View->SetNumberField(TEXT("world_seconds"),GetWorld()->GetTimeSeconds());
            View->SetNumberField(TEXT("x"),Location.X); View->SetNumberField(TEXT("y"),Location.Y); View->SetNumberField(TEXT("z"),Location.Z);
            View->SetNumberField(TEXT("pitch"),Rotation.Pitch); View->SetNumberField(TEXT("yaw"),Rotation.Yaw);
            View->SetNumberField(TEXT("fov"),Camera->GetFOVAngle());
            View->SetStringField(TEXT("legacy_movement_component"),GetNameSafe(Pawn->GetMovementComponent()));
            View->SetBoolField(TEXT("mover_present"),Project_J::Movement::FindMover(Pawn)!=nullptr);
            View->SetBoolField(TEXT("use_client_side_camera_updates"),Camera->bUseClientSideCameraUpdates);
            View->SetBoolField(TEXT("should_send_client_side_camera_update"),Camera->bShouldSendClientSideCameraUpdate);
            FString Json;
            if(!FJsonSerializer::Serialize(View,TJsonWriterFactory<>::Create(&Json)) ||
                !FFileHelper::SaveStringToFile(Json,*(Output/FString::Printf(TEXT("client-view-phase%d.json"),InPhase))))
            { Finish(false,TEXT("Client view observation write failed")); return; }
        }
    }
    if (InPhase!=RequestedNetworkPhase+1 || (InPhase>1 && CompletedNetworkPhase!=InPhase-1))
    { Finish(false,TEXT("Network render phase skipped or advanced before measurement completion")); return; }
    if (InPhase==4 && FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedDecodedEndpoints")))
    {
        RemoteReceipts.SetNum(200);
        bDeliveryTiming = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedDeliveryTiming"));
        if (bDeliveryTiming) DeliverySamples.Reset(32768);
        bCombatReceipts = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCombatReceipts"));
        RemoteReceiptStart = FPlatformTime::Seconds();
    }
    if (InPhase==5 && FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedDecodedEndpoints")))
    {
        // Phase4 is eight GAME seconds; the existing capture has its separate
        // 120s WALL cap. Never use an8s wall timeout to claim full phase4 evidence.
        const TStrongObjectPtr<UProject_JRenderedCrowdFixture> KeepSelf(this);
        const TStrongObjectPtr<UWorld> KeepWorld(GetWorld());
        const TStrongObjectPtr<APlayerController> KeepObserver(NetworkObserver.Get());
        const int32 ExpectedPhase=RequestedNetworkPhase;
        if (!KeepWorld.IsValid() || KeepWorld->bIsTearingDown || !GEngine ||
            !GEngine->Exec(KeepWorld.Get(),TEXT("ProjectJ.CaptureMoverBuffers Stop")))
        { Finish(false,TEXT("Existing decoded endpoint capture stop unavailable")); return; }
        if (bFinished || bNetworkViewRetired || !bNetworkObserver || GetWorld()!=KeepWorld.Get() || KeepWorld->bIsTearingDown ||
            !IsValid(KeepObserver.Get()) || KeepObserver->IsActorBeingDestroyed() || NetworkObserver.Get()!=KeepObserver.Get() ||
            KeepObserver->GetWorld()!=KeepWorld.Get() || RequestedNetworkPhase!=ExpectedPhase || CompletedNetworkPhase!=4) return;
    }
    RequestedNetworkPhase=InPhase;
    if (Players.Num()==CrowdCount)
    {
        Phase=InPhase; PhaseAt=GetWorld()->GetTimeSeconds(); Samples=VisibleSamples=0; bShot=false; bJumpRequested=false;
    }
}

void UProject_JRenderedCrowdFixture::StopNetworkObservation()
{
    if (!bNetworkObserver) return;
    const TStrongObjectPtr<UProject_JRenderedCrowdFixture> KeepSelf(this);
	RestoreClothExecutionOverrides();
    bNetworkViewRetired=true; // One fixture view lease; cleanup callbacks cannot recreate it.
    FCoreUObjectDelegates::OnEndLoadPackage.Remove(MixedLoadHandle);
    MixedLoadHandle.Reset();
    CleanupFXResourceCohort();
    ReplicatedCasters.Reset();
    ReleaseObserverOutfits();
    const TStrongObjectPtr<ACameraActor> Camera(ReviewCamera.Get());
    const TStrongObjectPtr<AActor> Floor(NetworkFloor.Get()), Light(NetworkLight.Get());
    const TStrongObjectPtr<APlayerController> Observer(NetworkObserver.Get());
    const TStrongObjectPtr<AActor> Previous(PreviousViewTarget.Get());
    ReviewCamera=nullptr; NetworkFloor.Reset(); NetworkLight.Reset(); NetworkObserver.Reset();
    PreviousViewTarget.Reset();
    if (Observer.IsValid() && !Observer->IsActorBeingDestroyed() && Observer->GetViewTarget()==Camera.Get() && IsValid(Previous.Get()))
        Observer->SetViewTarget(Previous.Get());
    if (IsValid(Camera.Get())) Camera->Destroy();
    if (IsValid(Light.Get())) Light->Destroy();
    if (IsValid(Floor.Get())) Floor->Destroy();
    // Replicated Avatars belong to the server/real controllers, never this sampler.
}

void UProject_JRenderedCrowdFixture::ObserveNetworkMotion(int32 InPhase,int32 ActorIndex,
    const AProject_JPlayerCharacter* ObservedAvatar,const FVector& Position,const FVector& Velocity,double PhaseAge)
{
    static const bool bRequested=FParse::Param(FCommandLine::Get(),TEXT("ProjectJRenderedClientFixture"));
    const UWorld* ObservationWorld=GetWorld();
    if (!bRequested || InPhase<3 || InPhase>4 || ActorIndex<0 || ActorIndex>=200 || !IsValid(ObservedAvatar) ||
        !IsValid(ObservationWorld) || ObservedAvatar->GetWorld()!=ObservationWorld || ObservationWorld->bIsTearingDown) return;
    if (NetworkMotionWitness.IsEmpty()) NetworkMotionWitness.SetNum(400);
    auto& Witness=NetworkMotionWitness[(InPhase-3)*200+ActorIndex];
    if (InPhase == 4 && ActorIndex > 0 && RemoteReceipts.IsValidIndex(ActorIndex))
        ObserveRemoteReceipt(ActorIndex, *ObservedAvatar);
    if (!FMath::IsFinite(Position.X) || !FMath::IsFinite(Velocity.X) || !FMath::IsFinite(PhaseAge)) { ++Witness.InvalidSamples; return; }
    const auto* Mover=ObservedAvatar->GetMover();
    const uint64 QPC=FPlatformTime::Cycles64();
    if (Witness.Samples==0)
    {
        Witness.ObjectKey=FObjectKey(ObservedAvatar); Witness.Role=int32(ObservedAvatar->GetLocalRole());
        const auto* Bridge=UE::Net::FReplicationSystemUtil::GetActorReplicationBridge(ObservedAvatar);
        Witness.ActorId=Bridge ? Bridge->GetReplicatedRefHandle(ObservedAvatar).GetId():0;
        Witness.FirstQPC=QPC; Witness.FirstPhaseAge=PhaseAge; Witness.FirstWorldTime=ObservationWorld->GetTimeSeconds();
        Witness.FirstX=Position.X; Witness.MinVx=Witness.MaxVx=Velocity.X;
        if (Mover) { Witness.FirstSimFrame=Mover->GetLastTimeStep().ServerFrame; Witness.FirstSimMs=Mover->GetLastTimeStep().BaseSimTimeMs; Witness.FirstMode=Mover->GetMovementModeName(); }
    }
    else
    {
        if (Witness.ObjectKey!=FObjectKey(ObservedAvatar) || Witness.Role!=int32(ObservedAvatar->GetLocalRole())) { Witness.bIdentityStable=false; return; }
        const double DX=Position.X-Witness.LastX;
        Witness.MinDX=FMath::Min(Witness.MinDX,DX); Witness.MaxDX=FMath::Max(Witness.MaxDX,DX);
        Witness.PositiveDX+=DX>0.; Witness.NegativeDX+=DX<0.;
        if (DX>0.) Witness.SumPositiveDX+=DX; else Witness.SumNegativeDX+=DX;
    }
    ++Witness.Samples;
    // Exact existing reversal threshold, recorded only; this does not decide a pass.
    Witness.PositiveVx+=Velocity.X>5.; Witness.NegativeVx+=Velocity.X< -5.;
    Witness.MinVx=FMath::Min(Witness.MinVx,Velocity.X); Witness.MaxVx=FMath::Max(Witness.MaxVx,Velocity.X);
    Witness.LastX=Position.X; Witness.LastPhaseAge=PhaseAge; Witness.LastWorldTime=ObservationWorld->GetTimeSeconds(); Witness.LastQPC=QPC;
    if (Mover) { Witness.LastSimFrame=Mover->GetLastTimeStep().ServerFrame; Witness.LastSimMs=Mover->GetLastTimeStep().BaseSimTimeMs; Witness.LastMode=Mover->GetMovementModeName(); }
}

void UProject_JRenderedCrowdFixture::WriteNetworkMotionWitness(int32 InPhase,const FString& Filename) const
{
    if (InPhase<3 || InPhase>4 || NetworkMotionWitness.Num()!=400) return;
    FString Data=TEXT("phase,actor_id,sample_index,role,identity_stable,samples,invalid_samples,min_vx,max_vx,positive_vx_over5,negative_vx_below_minus5,min_actor_dx,max_actor_dx,positive_dx_samples,negative_dx_samples,sum_positive_dx_cm,sum_negative_dx_cm,first_actor_x,last_actor_x,first_phase_age,last_phase_age,first_world_s,last_world_s,first_qpc,last_qpc,first_sim_frame,last_sim_frame,first_sim_base_ms,last_sim_base_ms,first_mode,last_mode\n");
    for (int32 I=0; I<200; ++I)
    {
        const auto& W=NetworkMotionWitness[(InPhase-3)*200+I];
        if (W.Samples==0 && W.InvalidSamples==0) continue;
        Data+=FString::Printf(TEXT("%d,%llu,%d,%d,%d,%d,%d,%.9f,%.9f,%d,%d,%.9f,%.9f,%d,%d,%.9f,%.9f,%.9f,%.9f,%.9f,%.9f,%.9f,%.9f,%llu,%llu,%d,%d,%.9f,%.9f,%s,%s\n"),
            InPhase,W.ActorId,I,W.Role,W.bIdentityStable,W.Samples,W.InvalidSamples,W.MinVx,W.MaxVx,W.PositiveVx,W.NegativeVx,
            W.MinDX,W.MaxDX,W.PositiveDX,W.NegativeDX,W.SumPositiveDX,W.SumNegativeDX,W.FirstX,W.LastX,
            W.FirstPhaseAge,W.LastPhaseAge,W.FirstWorldTime,W.LastWorldTime,W.FirstQPC,W.LastQPC,W.FirstSimFrame,W.LastSimFrame,
            W.FirstSimMs,W.LastSimMs,*W.FirstMode.ToString(),*W.LastMode.ToString());
    }
    if (!FFileHelper::SaveStringToFile(Data,*Filename)) UE_LOG(LogTemp,Error,TEXT("Network motion witness write failed: %s"),*Filename);
}
