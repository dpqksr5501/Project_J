#include "Mass/Project_JAmbientCrowdSubsystem.h"
#include "System/Project_JCharacterAnimationBudgetSubsystem.h"
#include "ProfilingDebugging/CsvProfiler.h"

#if PROJECT_J_WITH_AMBIENT_MASS
#include "AbilitySystemComponent.h"
#include "AI/Project_JThreatComponent.h"
#include "Components/Project_JCombatPresentationComponent.h"
#include "Components/Project_JEquipmentRuntimeComponent.h"
#include "Components/Project_JTargetScoringComponent.h"
#include "Components/Project_JWeaponPresentationComponent.h"
#include "Materials/MaterialInterface.h"
#include "Project_JAttributeSet.h"
#include "Project_JGameplayTags.h"
#if WITH_EDITOR
#include "Mass/Project_JAmbientUAF.h"
#include "Component/AnimNextComponent.h"
#include "Containers/Ticker.h"
#endif
#include "Animation/AnimClassInterface.h"
#include "Animation/AnimMontage.h"
#include "Mass/Project_JGPUOutfitPose.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderUtils.h"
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
#include "RenderTimer.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimSequence.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Engine/Engine.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#endif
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
TAutoConsoleVariable<int32> CombatCrowdMode(TEXT("ProjectJ.NPC.CombatCrowd"), 1,
	TEXT("Allow the verified unarmed GPU ground loop between actions on distant replicated combat NPCs. Requires AmbientCrowd=1."));
TAutoConsoleVariable<int32> MontageCrowdMode(TEXT("ProjectJ.NPC.CombatCrowdMontage"), 0,
	TEXT("Opt in to instance evaluated remote NPC attack poses on Nanite clients. Keeps source animation and notifies live."));
constexpr int32 LiveMontageBackend = 3;
TAutoConsoleVariable<float> AmbientAdmissionTargetMs(TEXT("ProjectJ.NPC.AmbientAdmissionTargetMs"), 1000.f / 60.f,
	TEXT("Prior CPU frame target for optional distant NPC transitions only. 0 keeps the fixed four admissions."));

constexpr int32 FullAdmissionBatch = 4;
int32 AmbientAdmissionLimit(double PriorMs, double TargetMs)
{
	// Preserve forward progress and the original ceiling even during sustained overload.
	if (TargetMs <= 0. || PriorMs <= TargetMs) return FullAdmissionBatch;
	return PriorMs < 1.5 * TargetMs ? 2 : 1;
}

struct FAmbientProviderLoad
{
	TSharedPtr<FStreamableHandle> Handle;
	int32 ResidentCount = 0;

	bool bWorldLease = false;

	// The streamable handle owns residency. A path lookup (including a pending
	// load) is shared for this frame only. Never cache per-actor eligibility.
	TWeakObjectPtr<UAnimSequenceTransformProviderData> FrameData;
	uint64 ResolvedFrame = MAX_uint64;
	bool bRequested = false;
	void Request(const FSoftObjectPath& Path)
	{
		if (bRequested) return;
		bRequested = true;
		Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(Path);
	}
	UAnimSequenceTransformProviderData* Resolve(const FSoftObjectPath& Path)
	{
		if (ResolvedFrame != GFrameCounter)
		{
			ResolvedFrame = GFrameCounter;
			// A soft path may resolve while dependencies are still loading.
			// Check completion once per provider, not once per actor.
			Request(Path);
			FrameData.Reset();
			if (!Handle)
				FrameData = Cast<UAnimSequenceTransformProviderData>(Path.ResolveObject());
			else if (Handle->HasLoadCompleted() && !Handle->WasCanceled())
				FrameData = Handle->GetLoadedAsset<UAnimSequenceTransformProviderData>();
			if (bWorldLease && !FrameData.IsValid() && (!Handle || Handle->WasCanceled() || Handle->HasLoadCompleted()))
			{
				// Give real demand one attempt after a failed preload.
				bWorldLease = bRequested = false;
				Handle.Reset();
				Request(Path);
			}
		}
		return FrameData.Get();
	}
};

struct FAmbientResident
{
	TWeakObjectPtr<UAbilitySystemComponent> ObservedASC;
	FDelegateHandle HealthChanged;
	FDelegateHandle StateChanged;
	uint64 InterruptedFrame = MAX_uint64;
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
	bool bSyncPrevious = true;

	bool PrepareTransformWrite(const FTransform& Current, const FTransform& BatchTransform)
	{
		// Always publish one stopped frame so velocity history no longer references the moving pose.
		// A rebased batch needs both world transforms converted to its current local frame.
		const bool bChanged = !Current.Equals(LastInstanceTransform, 0.) || !BatchTransform.Equals(FTransform::Identity, 0.);
		const bool bWrite = bChanged || bSyncPrevious;
		bSyncPrevious = bChanged;
		return bWrite;
	}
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
	bool bMontageRenderUnsupported = false;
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

const FSoftObjectPath& CombatProviderPath()
{
	static const FSoftObjectPath Path(TEXT("/Game/NPCs/Animation/ATP_NPC_Ambient.ATP_NPC_Ambient"));
	return Path;
}

bool MatchesCombatCrowdSource(const FSoftObjectPath& ProviderPath, const USkeletalMesh& Source, const UClass& AnimClass)
{
	static const FSoftObjectPath Original(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
	static const FSoftObjectPath Unarmed(TEXT("/Game/NPCs/Animation/ABP_NPC_Mover_Unarmed.ABP_NPC_Mover_Unarmed_C"));
	return ProviderPath == CombatProviderPath() && FSoftObjectPath(&Source) == Original && FSoftObjectPath(&AnimClass) == Unarmed;
}

// The provider duplicates a particular mesh and its two material instances
// (Configure-AmbientCrowdProvider.py). A common skeleton alone proves neither.
bool MatchesCombatCrowdAssets(const USkeletalMesh& Source, const UClass& AnimClass,
	const UAnimSequenceTransformProviderData& Data)
{
	static const FSoftObjectPath Visual(TEXT("/Game/NPCs/Crowd/SKM_NPC_Ambient.SKM_NPC_Ambient"));
	static const FSoftObjectPath Ground(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/BS_Idle_Walk_Run.BS_Idle_Walk_Run"));
	const auto* Instance = Cast<USkeletalMesh>(Data.GetSkinnedAsset());
	if (!Instance || FSoftObjectPath(Instance) != Visual || !MatchesCombatCrowdSource(FSoftObjectPath(&Data), Source, AnimClass)
		|| Data.GetBlendSpaces().Num() != 1 || FSoftObjectPath(Data.GetBlendSpaces()[0].BlendSpace.Get()) != Ground
		|| Source.GetMaterials().IsEmpty() || Source.GetMaterials().Num() != Instance->GetMaterials().Num())
		return false;
	for (int32 Index = 0; Index < Source.GetMaterials().Num(); ++Index)
	{
		const auto* OriginalMI = Source.GetMaterials()[Index].MaterialInterface.Get();
		const auto* VisualMI = Instance->GetMaterials()[Index].MaterialInterface.Get();
		if (!OriginalMI || !VisualMI) return false;
		const FString Name = TEXT("MI_Crowd_") + OriginalMI->GetName();
		if (VisualMI->GetPathName() != TEXT("/Game/NPCs/Crowd/") + Name + TEXT(".") + Name) return false;
	}
	return true;
}

const FGameplayTagContainer& CrowdPoseInterruptTags()
{
	static const FGameplayTagContainer Tags = []()
	{
		const auto& T = FProject_JGameplayTags::Get();
		FGameplayTagContainer Result;
		for (const FGameplayTag& Tag : {T.State_Attacking, T.State_HitReacting, T.State_Dead, T.State_Dodging,
			T.State_CombatTransition, T.State_CombatMode, T.State_Mounted, T.State_Movement_InAir, T.State_Movement_Landing})
			Result.AddTag(Tag);
		return Result;
	}();
	return Tags;
}

bool CanRepresentCombatProxy(ENetMode NetMode, ENetRole Role, bool bInstancedMesh, bool bReplicated,
	bool bProtected, bool bEquipped, bool bActiveAction)
{
	return NetMode == NM_Client && Role == ROLE_SimulatedProxy && bInstancedMesh && bReplicated
		&& !bProtected && !bEquipped && !bActiveAction;
}

// The current provider writes speed with direction zero. Never turn a strafe
// or backpedal into a forward run, even when a proxy changes course mid-track.
bool IsCrowdGroundVelocity(const FVector& Velocity, const FVector& Forward)
{
	return !Velocity.ContainsNaN() && (Velocity.SizeSquared2D() < 1.
		|| FVector::DotProduct(Velocity.GetSafeNormal2D(), Forward.GetSafeNormal2D()) >= .9999);
}

const FGameplayTagContainer& MontageInterruptTags()
{
	static const FGameplayTagContainer Tags = []()
	{
		auto Result = CrowdPoseInterruptTags();
		const auto& T = FProject_JGameplayTags::Get();
		Result.RemoveTag(T.State_Attacking);
		Result.RemoveTag(T.State_CombatMode);
		return Result;
	}();
	return Tags;
}

bool IsSupportedCrowdMontage(const UAnimMontage* Montage, const USkeletalMesh* Source, FGameplayTag Attack)
{
	// Both the replicated action and its actual local playback must be present.
	// The final pose includes slot blending, root motion extraction and IK.
	return Attack.IsValid() && Montage && Source && Source->GetSkeleton()
		&& Montage->GetSkeleton() == Source->GetSkeleton();
}

bool CanUploadMontage(const UProject_JBudgetedSkeletalMeshComponent& Mesh, const UAnimInstance& Anim, FGameplayTag Attack)
{
	return Mesh.CanInstanceMontageRendering()
		&& !Mesh.IsRunningParallelEvaluation() && Mesh.GetCurrentBoneTransformFrame() == uint32(GFrameCounter)
		&& Mesh.ActiveMorphTargets.IsEmpty() && !Mesh.GetRefPoseOverride() && !Mesh.GetMeshDeformerInstance()
		&& Anim.MontageInstances.Num() == 1
		&& IsSupportedCrowdMontage(Anim.GetCurrentActiveMontage(), Mesh.GetSkeletalMeshAsset(), Attack);
}

bool IsInstanceSourceEligible(AProject_JNPCCharacter& NPC, UProject_JBudgetedSkeletalMeshComponent& Mesh,
	bool bInstancedMesh, const FAmbientResident& Resident,
	const UProject_JCombatPresentationComponent* Combat, bool bMontage)
{
	const UAnimInstance* Anim = Mesh.GetAnimInstance();
	const auto* SourceMesh = Mesh.GetSkeletalMeshAsset();
	const auto* ClassMesh = NPC.GetClass()->GetDefaultObject<AProject_JNPCCharacter>()->GetMesh();
	if (!Anim || NPC.IsHidden() || NPC.IsPlayerControlled() || NPC.IsLocallyViewed() || NPC.HasCombatActions() || NPC.IsDead_Implementation()
		|| (bMontage ? (!Combat || !CanUploadMontage(Mesh, *Anim, Combat->GetActiveAttackTag()))
			: (Mesh.IsCombatCritical() || Mesh.HasAnimationUpdateRequirement()))
		|| !Mesh.IsVisible() || !Mesh.ShouldRender() || Mesh.LeaderPoseComponent.IsValid() || !Mesh.IsRegistered()
		|| Mesh.GetAttachParent() != NPC.GetRootComponent() || Mesh.IsUsingAbsoluteLocation() || Mesh.IsUsingAbsoluteRotation()
		|| Anim->IsA<UProject_JPlayerAnimInstance>() || (!bMontage && Anim->IsAnyMontagePlaying()) || Mesh.IsSimulatingPhysics()
		|| Anim->RootMotionMode == ERootMotionMode::RootMotionFromEverything
		|| !SourceMesh || !ClassMesh || SourceMesh != ClassMesh->GetSkeletalMeshAsset())
	{
		return false;
	}
	if (Combat)
	{
		const auto* ASC = NPC.GetAbilitySystemComponent();
		if (!CombatCrowdMode.GetValueOnGameThread() || !Combat->IsRegistered() || Combat->IsBeingDestroyed()
			|| !ASC || ASC->GetAvatarActor() != &NPC || (Resident.Backend && Resident.ObservedASC.Get() != ASC)
			|| Mesh.GetOverlayMaterial() || !Mesh.GetCustomPrimitiveData().Data.IsEmpty()
			|| Mesh.bPauseAnims || (!bMontage && !Anim->MontageInstances.IsEmpty()) || Mesh.GlobalAnimRateScale != 1.f || NPC.CustomTimeDilation != 1.f
			|| !NPC.GetRootComponent() || NPC.GetRootComponent()->GetAttachParent()
			|| (NPC.BrainDefinition && NPC.BrainDefinition->bIsGiantBoss)
			|| (!bMontage && !IsCrowdGroundVelocity(NPC.GetVelocity(), NPC.GetActorForwardVector())))
			return false;
		const auto* Equipment = NPC.FindComponentByClass<UProject_JEquipmentRuntimeComponent>();
		const auto* Weapon = NPC.FindComponentByClass<UProject_JWeaponPresentationComponent>();
		if (!CanRepresentCombatProxy(NPC.GetNetMode(), NPC.GetLocalRole(), bInstancedMesh,
			NPC.GetIsReplicated() && Combat->GetIsReplicated(), Mesh.bRenderCustomDepth,
			(Equipment && !Equipment->GetPublicEquipment().Items.IsEmpty()) || (Weapon && Weapon->GetSpawnedWeapon()),
			bMontage ? ASC->HasAnyMatchingGameplayTags(MontageInterruptTags())
				: (Combat->GetActiveAttackTag().IsValid() || ASC->HasAnyMatchingGameplayTags(CrowdPoseInterruptTags()))))
			return false;
	}
	else if (!NPC.bEnableAmbientCrowdPresentation || NPC.BrainDefinition || Resident.HealthChanged.IsValid())
		return false;
	if (bInstancedMesh)
	{
		if (!Mesh.bEnableAnimation || !Mesh.GetRequestedTickEnabled()
			|| (Mesh.IsUsingExternalTickRateControl() && !Mesh.IsManagedByBudget())) return false;
		const int32 MaterialCount = Mesh.GetNumMaterials();
		for (int32 Index = 0; Index < MaterialCount; ++Index)
		{
			const auto* Material = Mesh.GetMaterial(Index);
			if (ClassMesh->GetMaterial(Index) != Material) return false;
			if (Combat && (!SourceMesh->GetMaterials().IsValidIndex(Index)
				|| SourceMesh->GetMaterials()[Index].MaterialInterface.Get() != Material
				|| Mesh.GetOverlayMaterial(true, Index))) return false;
		}
	}
	for (const USceneComponent* Child : Mesh.GetAttachChildren())
		if (IsValid(Child) && (Child->IsA<USkinnedMeshComponent>() || !Child->GetAttachSocketName().IsNone())) return false;
	const auto* Mover = NPC.GetMover();
	return Mover && Mover->IsOnGround();
}

// Requesting the provider can start async mesh compilation and material
// loading. A replicated combat component alone is not a request for a pose.
bool IsInstanceAssetEligible(const UProject_JBudgetedSkeletalMeshComponent& Mesh,
	const UAnimSequenceTransformProviderData& Data, bool bInstancedMesh, bool bCheckCombatAssets)
{
	const auto* InstanceMesh = Data.GetSkinnedAsset();
	const auto* SourceMesh = Mesh.GetSkeletalMeshAsset();
	const auto* Anim = Mesh.GetAnimInstance();
	if (!InstanceMesh || !SourceMesh || !Anim || InstanceMesh->GetPhysicsAsset() ||
		SourceMesh->GetSkeleton() != InstanceMesh->GetSkeleton() || Data.GetBoundsQuality() != EAnimSequenceBoundsQuality::Conservative ||
		Data.GetBlendSpaces().Num() != 1 || !Data.GetBlendSpaces()[0].BlendSpace ||
		(bInstancedMesh && InstanceMesh->GetNumMaterials() != Mesh.GetNumMaterials())) return false;
	return !bCheckCombatAssets || MatchesCombatCrowdAssets(*SourceMesh, *Anim->GetClass(), Data);
}

}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJAmbientSubmissionTest, "ProjectJ.Crowd.AmbientSubmission",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJAmbientSubmissionTest::RunTest(const FString&)
{
	FAmbientResident Resident;
	const FTransform Stationary = FTransform::Identity;
	Resident.LastInstanceTransform = Stationary;
	TestTrue(TEXT("Initialize history"), Resident.PrepareTransformWrite(Stationary, Stationary));
	TestFalse(TEXT("Skip static dirty writes"), Resident.PrepareTransformWrite(Stationary, Stationary));
	const FTransform Moved(FVector(.0001, 0., 0.));
	TestTrue(TEXT("Preserve small movement"), Resident.PrepareTransformWrite(Moved, Stationary));
	Resident.LastInstanceTransform = Moved;
	TestTrue(TEXT("Clear motion after stop"), Resident.PrepareTransformWrite(Moved, Stationary));
	TestFalse(TEXT("Settled instance"), Resident.PrepareTransformWrite(Moved, Stationary));
	TestTrue(TEXT("Rebased batch"), Resident.PrepareTransformWrite(Moved, Moved));
	TestTrue(TEXT("Return to identity"), Resident.PrepareTransformWrite(Moved, Stationary));
	TestEqual(TEXT("No pressure"), AmbientAdmissionLimit(16., 16.), 4);
	TestEqual(TEXT("Over target"), AmbientAdmissionLimit(17., 16.), 2);
	TestEqual(TEXT("Preserve progress"), AmbientAdmissionLimit(45., 16.), 1);
	TestEqual(TEXT("Fixed cap"), AmbientAdmissionLimit(45., 0.), 4);
	return true;
}
#endif

struct FProjectJAmbientCrowdState
{
	// One GT scratch array per world. No per-actor pose buffers or clip copies.
	TArray<FMatrix44f> MontageMatrices;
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
	if (auto* ASC = Resident.ObservedASC.Get())
	{
		ASC->GetGameplayAttributeValueChangeDelegate(UProject_JAttributeSet::GetHealthAttribute()).Remove(Resident.HealthChanged);
		ASC->RegisterGenericGameplayTagEvent().Remove(Resident.StateChanged);
	}
	Resident.HealthChanged.Reset();
	Resident.StateChanged.Reset();
	Resident.ObservedASC.Reset();
	auto* Batch = Resident.Batch.Get();
	auto* Provider = Batch ? Cast<UAnimSequenceTransformProviderDataInstance>(Batch->GetTransformProvider()) : nullptr;
#if WITH_EDITOR
	if (Resident.Backend == 2) --State.ActiveUAF;
#endif
	if (auto* Mesh = Resident.Source.Get(); Resident.bMeshOverridden && IsValid(Mesh))
	{
		const bool bRestorePose = bSeedPose && Mesh->IsRegistered() && Mesh->GetAnimInstance() == Resident.SourceAnim.Get();
		if (Resident.Backend == LiveMontageBackend)
		{
			// Animation never stopped. Seeding or ticking here would double dispatch.
			Mesh->SetInstancedMontageRendering(false);
		}
		else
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
	if (Resident.Backend == LiveMontageBackend)
	{
		if (auto* Runtime = Batch ? Cast<UAnimRuntimeTransformProviderData>(Batch->GetTransformProvider()) : nullptr)
		{
			// DeallocateTrack clears the GT slot. Flush any unsubmitted pool
			// allocation before dropping it, including an interrupted first frame.
			Runtime->SubmitChanges();
			Runtime->DeallocateTrack(Resident.Track);
		}
	}
	else State.Entities->DestroyEntity(Resident.Entity);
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

// Only admitted combat proxies subscribe. The source is weak and InterruptInstance
// verifies ownership, so a retired lease cannot remove a different actor's track.
void ObserveCombat(UProject_JAmbientCrowdSubsystem& Crowd, FAmbientResident& Resident, UAbilitySystemComponent& ASC)
{
	Resident.ObservedASC = &ASC;
	const auto Interrupt = [Owner = &Crowd, Source = Resident.Source]()
	{
		if (auto* Mesh = Source.Get()) Owner->InterruptInstance(*Mesh);
	};
	Resident.HealthChanged = ASC.GetGameplayAttributeValueChangeDelegate(UProject_JAttributeSet::GetHealthAttribute())
		.AddWeakLambda(&Crowd, [Interrupt](const FOnAttributeChangeData& Change)
		{
			if (Change.NewValue < Change.OldValue) Interrupt();
		});
	Resident.StateChanged = ASC.RegisterGenericGameplayTagEvent().AddWeakLambda(&Crowd,
		[Interrupt, bMontage = Resident.Backend == LiveMontageBackend](const FGameplayTag Tag, int32 Count)
		{
			if (Count > 0 && Tag.MatchesAny(bMontage ? MontageInterruptTags() : CrowdPoseInterruptTags())) Interrupt();
		});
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

UInstancedSkinnedMeshComponent* CreateCrowdBatch(UWorld& World, UAnimSequenceTransformProviderData& Data, bool bMontage)
{
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags |= RF_Transient;
	auto* Host = World.SpawnActor<AActor>(Spawn);
	if (!Host) return nullptr;
	auto* Batch = NewObject<UInstancedSkinnedMeshComponent>(Host);
	Host->SetRootComponent(Batch);
	Batch->SetSkinnedAssetAndUpdate(Data.GetSkinnedAsset());
	Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Batch->SetCanEverAffectNavigation(false);
	Batch->SetVisibleInRayTracing(false);
	Batch->SetHasPerInstancePrevTransforms(true);
	if (bMontage)
		Batch->SetTransformProvider(UAnimRuntimeTransformProviderData::CreateAnimRuntimeTransformProviderData(Batch));
	else
		Batch->SetTransformProvider(UAnimSequenceTransformProviderDataInstance::CreateAnimSequenceTransformProviderDataInstance(&Data, Batch));
	if (!Batch->GetTransformProvider()) { Host->Destroy(); return nullptr; }
	Batch->RegisterComponent();
	return Batch;
}

bool MatchesCrowdBindPose(const USkinnedAsset& Source, const USkinnedAsset& Visual)
{
	const auto& A = Source.GetRefBasesInvMatrix();
	const auto& B = Visual.GetRefBasesInvMatrix();
	if (A.IsEmpty() || A.Num() != B.Num() || A.Num() > Source.GetRefSkeleton().GetNum()
		|| B.Num() > Visual.GetRefSkeleton().GetNum()) return false;
	for (int32 Index = 0; Index < A.Num(); ++Index)
		if (!A[Index].Equals(B[Index]) || Source.GetRefSkeleton().GetBoneName(Index) != Visual.GetRefSkeleton().GetBoneName(Index))
			return false;
	return true;
}

bool CoversCrowdBones(TConstArrayView<FBoneIndexType> Required, TConstArrayView<FBoneIndexType> Visual)
{
	// Both LOD lists are sorted in skeleton order. Never publish missing bones
	// as their reference pose when a remote source drops to a lower LOD.
	if (Visual.IsEmpty() || Visual.Num() > Required.Num()) return false;
	int32 Cursor = 0;
	for (const auto Bone : Visual)
	{
		while (Cursor < Required.Num() && Required[Cursor] < Bone) ++Cursor;
		if (Cursor == Required.Num() || Required[Cursor++] != Bone) return false;
	}
	return true;
}

bool ReadCrowdMontagePose(const USkeletalMeshComponent& Mesh, const USkinnedAsset& Visual, TArray<FMatrix44f>& Scratch)
{
	const auto* Source = Mesh.GetSkeletalMeshAsset();
	const auto* Render = Source ? Source->GetResourceForRendering() : nullptr;
	const auto* VisualRender = Visual.GetResourceForRendering();
	const int32 LOD = Mesh.GetPredictedLODLevel();
	if (!Render || !Render->LODRenderData.IsValidIndex(LOD) || !VisualRender || VisualRender->LODRenderData.IsEmpty()
		|| Mesh.GetComponentSpaceTransforms().Num() < Visual.GetRefBasesInvMatrix().Num()) return false;
	const auto& VisualBones = VisualRender->LODRenderData[0].ActiveBoneIndices;
	if (!CoversCrowdBones(Render->LODRenderData[LOD].RequiredBones, VisualBones)) return false;
	const auto& Valid = Mesh.GetValidMeshPoseTransforms();
	if (!Valid.IsEmpty())
		for (auto Bone : VisualBones)
			if (Bone >= Valid.Num() || !Valid[Bone]) return false;
	Mesh.GetCurrentRefToLocalMatrices(Scratch, LOD, &VisualBones);
	return Scratch.Num() == Visual.GetRefBasesInvMatrix().Num()
		&& !Scratch.ContainsByPredicate([](const FMatrix44f& M) { return M.ContainsNaN(); });
}

using ProjectJ::Crowd::WriteCrowdMontagePose;

bool UpdateMontageInstance(UProject_JAmbientCrowdSubsystem& Crowd, FAmbientResident& Resident,
	AProject_JNPCCharacter& NPC, UProject_JBudgetedSkeletalMeshComponent& Mesh,
	UInstancedSkinnedMeshComponent& Batch, TConstArrayView<FMatrix44f> Matrices)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CrowdMontageUpload);
	auto* Provider = Cast<UAnimRuntimeTransformProviderData>(Batch.GetTransformProvider());
	if (!Provider || !Batch.ShouldNaniteSkin()) return false;
	const bool bNew = Resident.Backend == 0;
	const FTransform Current = Mesh.GetComponentTransform();
	if (Current.ContainsNaN()) return false;
	if (bNew)
	{
		const int32 Track = Provider->AllocateTrack();
		if (Track == INDEX_NONE) return false;
		const auto Instance = Batch.AddInstance(Current, Track, true);
		if (!Instance.IsValid()) { Provider->DeallocateTrack(Track); return false; }
		Resident.Backend = LiveMontageBackend;
		Resident.Batch = &Batch;
		Resident.Track = Track;
		Resident.Instance = Instance;
		Resident.Source = &Mesh;
		Resident.SourceAnim = Mesh.GetAnimInstance();
		Resident.LastInstanceTransform = Current;
		Resident.bSyncPrevious = true;
		Resident.WaitingSince = NPC.GetWorld()->GetTimeSeconds();
		ObserveCombat(Crowd, Resident, *NPC.GetAbilitySystemComponent());
	}
	const bool bReset = bNew || Mesh.GetPreviousBoneTransformRevisionNumber() + 1 != Mesh.GetBoneTransformRevisionNumber();
	if (!Batch.GetTransformProvider()->IsEnabled() || !WriteCrowdMontagePose(*Provider, Resident.Track, Matrices, bReset)) return false;
	if (Resident.PrepareTransformWrite(Current, Batch.GetComponentTransform()))
	{
		if (!Batch.SetInstanceTransforms(Resident.Instance, Current, bReset ? Current : Resident.LastInstanceTransform, true))
			return false;
		Resident.LastInstanceTransform = Current;
	}
	if (Batch.GetSceneProxy())
	{
		if (!Resident.bMeshOverridden)
		{
			Mesh.SetInstancedMontageRendering(true);
			Resident.bMeshOverridden = true;
			++Resident.Swaps;
		}
	}
	else if (Resident.bMeshOverridden || NPC.GetWorld()->GetTimeSeconds() - Resident.WaitingSince > 1.)
	{
		Resident.bMontageRenderUnsupported = true;
		return false;
	}
	return true;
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

#if PROJECT_J_WITH_AMBIENT_MASS && WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJCombatCrowdEligibilityTest, "ProjectJ.Crowd.CombatProxyEligibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJCombatCrowdEligibilityTest::RunTest(const FString&)
{
	const auto Eligible = [](ENetMode Mode, ENetRole Role, bool bGPU = true, bool bReplicated = true,
		bool bProtected = false, bool bGear = false, bool bAction = false)
	{
		return CanRepresentCombatProxy(Mode, Role, bGPU, bReplicated, bProtected, bGear, bAction);
	};
	TestTrue(TEXT("Remote combat capability between actions"), Eligible(NM_Client, ROLE_SimulatedProxy));
	// World leases never authorize an instance.
	TestFalse(TEXT("Authority"), Eligible(NM_ListenServer, ROLE_Authority));
	TestFalse(TEXT("Player"), Eligible(NM_Client, ROLE_AutonomousProxy));
	TestFalse(TEXT("Experimental UAF"), Eligible(NM_Client, ROLE_SimulatedProxy, false));
	TestFalse(TEXT("Unreplicated"), Eligible(NM_Client, ROLE_SimulatedProxy, true, false));
	TestFalse(TEXT("Protected"), Eligible(NM_Client, ROLE_SimulatedProxy, true, true, true));
	TestFalse(TEXT("Equipment"), Eligible(NM_Client, ROLE_SimulatedProxy, true, true, false, true));
	TestFalse(TEXT("Attack cannot use the ground loop"), Eligible(NM_Client, ROLE_SimulatedProxy, true, true, false, false, true));
	TestTrue(TEXT("Idle"), IsCrowdGroundVelocity(FVector::ZeroVector, FVector::ForwardVector));
	TestTrue(TEXT("Run"), IsCrowdGroundVelocity(FVector(450, 0, 0), FVector::ForwardVector));
	TestFalse(TEXT("Backpedal"), IsCrowdGroundVelocity(FVector(-120, 0, 0), FVector::ForwardVector));
	TestFalse(TEXT("Strafe"), IsCrowdGroundVelocity(FVector(0, 200, 0), FVector::ForwardVector));

	auto* Class = LoadClass<AProject_JNPCCharacter>(nullptr, TEXT("/Game/NPCs/BP_NPC_Test.BP_NPC_Test_C"));
	if (!TestNotNull(TEXT("Authored NPC class"), Class)) return false;
	auto* Defaults = Class->GetDefaultObject<AProject_JNPCCharacter>();
	TestTrue(TEXT("Client preload matches the authored provider"), Defaults->AmbientCrowdProvider.ToSoftObjectPath() == CombatProviderPath());
	auto* Data = Defaults->AmbientCrowdProvider.LoadSynchronous();
	auto* Mesh = Defaults->GetMesh();
	if (!TestNotNull(TEXT("Authored GPU provider"), Data) || !TestNotNull(TEXT("NPC mesh"), Mesh)
		|| !TestNotNull(TEXT("NPC source"), Mesh->GetSkeletalMeshAsset())
		|| !TestNotNull(TEXT("Unarmed graph"), Mesh->GetAnimClass())) return false;
	TestTrue(TEXT("Authored mesh, materials, ABP and ground loop match"),
		MatchesCombatCrowdAssets(*Mesh->GetSkeletalMeshAsset(), *Mesh->GetAnimClass(), *Data));
	TestFalse(TEXT("Same mesh with an unsupported anim graph"),
		MatchesCombatCrowdAssets(*Mesh->GetSkeletalMeshAsset(), *UAnimInstance::StaticClass(), *Data));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJCombatMontageProviderTest, "ProjectJ.Crowd.CombatMontageProvider",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJCombatMontageProviderTest::RunTest(const FString&)
{
	const FBoneIndexType Complete[] = {0, 1, 3, 4, 7};
	const FBoneIndexType Skin[] = {0, 3, 7};
	const FBoneIndexType Reduced[] = {0, 1, 4, 7};
	TestTrue(TEXT("A complete LOD covers every rendered bone"), CoversCrowdBones(Complete, Skin));
	TestFalse(TEXT("Reject missing animated joint"), CoversCrowdBones(Reduced, Skin));
	TestFalse(TEXT("Reject unloaded skin"), CoversCrowdBones(Complete, {}));
	const auto& Tags = FProject_JGameplayTags::Get();
	TestTrue(TEXT("Live pose preserves hit reaction priority"), MontageInterruptTags().HasTagExact(Tags.State_HitReacting));
	TestFalse(TEXT("Montage can keep attack state"), MontageInterruptTags().HasTagExact(Tags.State_Attacking));
	TestTrue(TEXT("Ground replacement still vetoed during attacks"), CrowdPoseInterruptTags().HasTagExact(Tags.State_Attacking));
	auto* Attack = LoadObject<UProject_JAttackDefinition>(nullptr,
		TEXT("/Game/DataAssetSets/AttackDefinition/NPC/DA_Attack_NPC_PrototypeCleave.DA_Attack_NPC_PrototypeCleave"));
	if (!TestNotNull(TEXT("Authored cleave"), Attack) || !TestNotNull(TEXT("Authored montage"), Attack->Montage.Get())) return false;
	const auto* Montage = Attack->Montage.Get();
	if (!TestTrue(TEXT("Cleave slot exists"), !Montage->SlotAnimTracks.IsEmpty())
		|| !TestTrue(TEXT("Cleave contains an animation"), !Montage->SlotAnimTracks[0].AnimTrack.AnimSegments.IsEmpty())) return false;
	const auto* Clip = Cast<UAnimSequence>(Montage->SlotAnimTracks[0].AnimTrack.AnimSegments[0].GetAnimReference().Get());
	if (!TestNotNull(TEXT("Cleave sequence"), Clip)) return false;
	auto* Class = LoadClass<AProject_JNPCCharacter>(nullptr, TEXT("/Game/NPCs/BP_NPC_Test.BP_NPC_Test_C"));
	if (!TestNotNull(TEXT("Authored NPC"), Class)) return false;
	auto* NPC = Class->GetDefaultObject<AProject_JNPCCharacter>();
	auto* Data = NPC->AmbientCrowdProvider.LoadSynchronous();
	auto* Original = NPC->GetMesh()->GetSkeletalMeshAsset();
	auto* Visual = Data ? Data->GetSkinnedAsset() : nullptr;
	if (!TestNotNull(TEXT("Source"), Original) || !TestNotNull(TEXT("Visual"), Visual)
		|| !TestTrue(TEXT("Identical joint names, order and inverse bind pose"), MatchesCrowdBindPose(*Original, *Visual)))
		return false;
	TestTrue(TEXT("Cleave uses NPC skeleton"), Clip->GetSkeleton() == Original->GetSkeleton());
	TestTrue(TEXT("Replicated cleave and playback agree"), IsSupportedCrowdMontage(Montage, Original, Attack->AttackTag));
	TestFalse(TEXT("Action ended before blend out"), IsSupportedCrowdMontage(Montage, Original, {}));
	TestFalse(TEXT("Gameplay tag alone does not imply a pose"), IsSupportedCrowdMontage(nullptr, Original, Attack->AttackTag));

	// Exercise the UE runtime provider directly, even with NullRHI. No GPU
	// sequence or clip bake is needed to upload an already evaluated pose.
	auto* Batch = NewObject<UInstancedSkinnedMeshComponent>();
	Batch->SetSkinnedAssetAndUpdate(Visual);
	auto* Runtime = UAnimRuntimeTransformProviderData::CreateAnimRuntimeTransformProviderData(Batch);
	if (!TestNotNull(TEXT("Runtime provider created"), Runtime)) return false;
	Batch->SetTransformProvider(Runtime);
	TArray<FMatrix44f> Matrices;
	Matrices.Init(FMatrix44f::Identity, Visual->GetRefBasesInvMatrix().Num());
	FProjectJAmbientCrowdState State;
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		FAmbientResident Resident;
		Resident.Backend = LiveMontageBackend;
		Resident.Batch = Batch;
		const int32 Track = Resident.Track = Runtime->AllocateTrack();
		Resident.Instance = Batch->AddInstance(FTransform::Identity, Track, true);
		TestTrue(TEXT("Track has an instance"), Resident.Instance.IsValid());
		TestTrue(TEXT("First pose initializes both history buffers"), WriteCrowdMontagePose(*Runtime, Track, Matrices, true));
		if (Pass > 0)
		{
			Runtime->SubmitChanges();
			Matrices[0].M[3][0] += 1.f;
			TestTrue(TEXT("Moving pose reuses the track"), WriteCrowdMontagePose(*Runtime, Track, Matrices, false));
		}
		RestoreActor(State, Resident, false);
		RestoreActor(State, Resident, false);
		TestEqual(TEXT("No stale instance after interrupted upload"), Batch->GetInstanceCount(), 0);
		TestFalse(TEXT("Released track cannot accept a late pose"), WriteCrowdMontagePose(*Runtime, Track, Matrices, false));
		Runtime->SubmitChanges();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJCombatCrowdInterruptTest, "ProjectJ.Crowd.CombatProxyRestore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJCombatCrowdInterruptTest::RunTest(const FString&)
{
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->InitializeActorsForPlay(FURL());
	World->GetWorldSettings()->NotifyBeginPlay();
	World->GetWorldSettings()->NotifyMatchStarted();
	auto* NPC = World->SpawnActor<AProject_JNPCCharacter>();
	auto* Mesh = CastChecked<UProject_JBudgetedSkeletalMeshComponent>(NPC->GetMesh());
	auto* ASC = NPC->GetAbilitySystemComponent();
	auto* Crowd = World->GetSubsystem<UProject_JAmbientCrowdSubsystem>();
	// NullRHI does not install a rendering subsystem. Exercise real GAS and
	// Mass teardown without requiring a renderer or creating a fake GPU batch.
	const bool bInstalled = Crowd != nullptr;
	if (!Crowd) Crowd = NewObject<UProject_JAmbientCrowdSubsystem>(World);
	Crowd->State = MakeShared<FProjectJAmbientCrowdState>();
	auto& State = *Crowd->State;
	EnsureEntityManager(State, *Crowd);
	const UScriptStruct* Types[] = { FMassCharacterInstancedAnimationFragment::StaticStruct() };
	State.Archetype = State.Entities->CreateArchetype(Types);
	auto& Resident = State.Residents.Add(NPC);
	auto Admit = [&]()
	{
		Resident.Entity = State.Entities->CreateEntity(State.Archetype);
		Resident.Backend = 1;
		Resident.Source = Mesh;
		Resident.bMeshOverridden = true;
		Mesh->SetAmbientRepresentationActive(true);
		ObserveCombat(*Crowd, Resident, *ASC);
		return Resident.Entity;
	};
	ASC->SetNumericAttributeBase(UProject_JAttributeSet::GetMaxHealthAttribute(), 100.f);
	ASC->SetNumericAttributeBase(UProject_JAttributeSet::GetHealthAttribute(), 100.f);
	const auto First = Admit();
	ASC->SetNumericAttributeBase(UProject_JAttributeSet::GetHealthAttribute(), 90.f);
	TestFalse(TEXT("Damage releases the Mass entity synchronously"), State.Entities->IsEntityValid(First));
	TestFalse(TEXT("Retire both listeners"), Resident.HealthChanged.IsValid() || Resident.StateChanged.IsValid());
	TestEqual(TEXT("No immediate reacquisition"), Resident.InterruptedFrame, uint64(GFrameCounter));
	const auto Second = Admit();
	const auto Hit = FProject_JGameplayTags::Get().State_HitReacting;
	ASC->AddLooseGameplayTag(Hit);
	TestFalse(TEXT("Hit reaction interrupts a later lease"), State.Entities->IsEntityValid(Second));
	ASC->RemoveLooseGameplayTag(Hit);
	if (bInstalled)
	{
		const auto Third = Admit();
		Mesh->SetCombatCritical(true);
		TestFalse(TEXT("Direct combat restores source before next tick"), State.Entities->IsEntityValid(Third));
		Mesh->SetCombatCritical(false);
		const auto Fourth = Admit();
		Mesh->RequestAnimationUpdate(NPC, EProject_JAnimationUpdateRequirement::GameplayPose);
		TestFalse(TEXT("Gameplay pose request interrupts"), State.Entities->IsEntityValid(Fourth));
		Mesh->ReleaseAnimationUpdate(NPC);
	}
	Crowd->InterruptInstance(*Mesh);
	TestEqual(TEXT("Repeated interruption leaves actor active"), Crowd->GetBackend(*NPC), 0);
	const bool bTick = Mesh->IsComponentTickEnabled();
	Resident.Backend = LiveMontageBackend;
	Resident.Source = Mesh;
	Resident.bMeshOverridden = true;
	Mesh->SetInstancedMontageRendering(true);
	ObserveCombat(*Crowd, Resident, *ASC);
	TestEqual(TEXT("Rendering handoff keeps the source animation clock"), Mesh->IsComponentTickEnabled(), bTick);
	const auto AttackState = FProject_JGameplayTags::Get().State_Attacking;
	ASC->AddLooseGameplayTag(AttackState);
	TestEqual(TEXT("Late replicated attack state keeps live pose"), Crowd->GetBackend(*NPC), LiveMontageBackend);
	ASC->AddLooseGameplayTag(Hit);
	TestEqual(TEXT("Hit returns a live montage immediately"), Crowd->GetBackend(*NPC), 0);
	TestEqual(TEXT("Render-only return does not modify tick ownership"), Mesh->IsComponentTickEnabled(), bTick);
	ASC->RemoveLooseGameplayTag(Hit);
	ASC->RemoveLooseGameplayTag(AttackState);
	State.Residents.Remove(NPC);
	Crowd->State.Reset();
	World->BeginTearingDown();
	World->EndPlay(EEndPlayReason::Quit);
	World->DestroyWorld(false);
	GEngine->DestroyWorldContext(World);
	return true;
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

void UProject_JAmbientCrowdSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
#if PROJECT_J_WITH_AMBIENT_MASS
	// This is the sole provider the combat backend can consume. Start it
	// before the first combat action. No callback takes ownership of actors.
	if (InWorld.GetNetMode() != NM_Client || AmbientCrowdMode.GetValueOnGameThread() != 1 ||
		!CombatCrowdMode.GetValueOnGameThread() || !UseNanite(GMaxRHIShaderPlatform) || !NaniteSkinnedMeshesSupported()) return;
	const auto* Budget = InWorld.GetSubsystem<UProject_JCharacterAnimationBudgetSubsystem>();
	if (!Budget || !Budget->ShouldWarmNPCProviders()) return;
	if (!State) State = MakeShared<FProjectJAmbientCrowdState>();
	auto& Load = State->Providers.FindOrAdd(CombatProviderPath());
	if (!Load.bRequested)
	{
		CSV_EVENT_GLOBAL_NOLOG(TEXT("ProjectJ_NPC_WorldProviderRequest"));
		Load.Request(CombatProviderPath());
	}
	Load.bWorldLease = Load.Handle.IsValid();
	if (!Load.bWorldLease) Load.bRequested = false;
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
	for (auto* Map : {&Batches, &MontageBatches})
	{
		for (const auto& Pair : *Map)
			if (IsValid(Pair.Value))
				if (auto* Host = Pair.Value->GetOwner(); IsValid(Host) && !Host->IsActorBeingDestroyed()) Host->Destroy();
		Map->Reset();
	}
#endif
	Super::Deinitialize();
}

void UProject_JAmbientCrowdSubsystem::RegisterNPC(AProject_JNPCCharacter& NPC)
{
#if PROJECT_J_WITH_AMBIENT_MASS
	if (GetWorld()->GetNetMode() == NM_DedicatedServer || NPC.GetWorld() != GetWorld()
		|| (!NPC.bEnableAmbientCrowdPresentation && GetWorld()->GetNetMode() != NM_Client)
		|| NPC.AmbientCrowdProvider.IsNull()) return;
	if (!State) State = MakeShared<FProjectJAmbientCrowdState>();
	if (State->Residents.Contains(&NPC)) return;
	auto& Resident = State->Residents.Add(&NPC);
	Resident.ProviderPath = NPC.AmbientCrowdProvider.ToSoftObjectPath();
	auto& Load = State->Providers.FindOrAdd(Resident.ProviderPath);
	++Load.ResidentCount;
	// Keep authored resident preloading. A client waiting for a replicated
	// combat component should not pull GPU assets for ordinary companions.
	if (NPC.bEnableAmbientCrowdPresentation) Load.Request(Resident.ProviderPath);
#endif
}

void UProject_JAmbientCrowdSubsystem::InterruptInstance(UProject_JBudgetedSkeletalMeshComponent& Mesh)
{
#if PROJECT_J_WITH_AMBIENT_MASS
	check(IsInGameThread());
	auto* NPC = Cast<AProject_JNPCCharacter>(Mesh.GetOwner());
	auto* Resident = NPC && State ? State->Residents.Find(NPC) : nullptr;
	if (!Resident || (Resident->Backend != 1 && Resident->Backend != LiveMontageBackend) || Resident->Source.Get() != &Mesh) return;
	// A montage callback may already be inside the animation graph. Do not
	// re-enter evaluation or skip the event by re-admitting during this frame.
	Resident->InterruptedFrame = GFrameCounter;
	RestoreActor(*State, *Resident, false);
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

void UProject_JAmbientCrowdSubsystem::ReleaseProvider(FSoftObjectPath Path)
{
#if PROJECT_J_WITH_AMBIENT_MASS
	auto& Load = State->Providers.FindChecked(Path);
	if (--Load.ResidentCount != 0) return;
	if (auto* Data = Cast<UAnimSequenceTransformProviderData>(Path.ResolveObject()))
	{
		for (auto* Map : {&Batches, &MontageBatches})
		{
			TObjectPtr<UInstancedSkinnedMeshComponent> Batch;
			if (Map->RemoveAndCopyValue(Data, Batch) && IsValid(Batch))
				if (auto* Host = Batch->GetOwner(); IsValid(Host) && !Host->IsActorBeingDestroyed()) Host->Destroy();
		}
	}
	// Release scene batches immediately. Only the world lease may retain
	// data between successive groups. Deinitialize releases both.
	// Destruction can call back into the subsystem and change the map.
	if (State)
		if (const auto* Current = State->Providers.Find(Path); Current && !Current->bWorldLease && !Current->ResidentCount)
			State->Providers.Remove(Path);
#endif
}

int32 UProject_JAmbientCrowdSubsystem::GetInstanceCount() const
{
#if PROJECT_J_WITH_AMBIENT_MASS
	int32 Count = 0;
	for (const auto& Pair : Batches) if (IsValid(Pair.Value)) Count += Pair.Value->GetInstanceCount();
	for (const auto& Pair : MontageBatches) if (IsValid(Pair.Value)) Count += Pair.Value->GetInstanceCount();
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
	if (World != GetWorld() || !State || State->Residents.IsEmpty() || World->bIsTearingDown || TickType == LEVELTICK_TimeOnly) return;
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
	TArray<FVector, TInlineAllocator<2>> LocalPawns;
	TArray<const AActor*, TInlineAllocator<4>> ProtectedActors;
	for (auto ViewIt = World->GetPlayerControllerIterator(); ViewIt; ++ViewIt)
		if (const auto* Controller = ViewIt->Get(); Controller && Controller->IsLocalController() && Controller->GetViewTarget())
		{
			FVector Location;
			FRotator Rotation;
			Controller->GetPlayerViewPoint(Location, Rotation);
			Views.Add(Location);
			ProtectedActors.Add(Controller->GetViewTarget());
			if (const APawn* Pawn = Controller->GetPawn())
			{
				LocalPawns.Add(Pawn->GetActorLocation());
				if (const auto* Scoring = Pawn->FindComponentByClass<UProject_JTargetScoringComponent>())
					ProtectedActors.Add(Scoring->GetLastScoredTarget());
			}
		}
	const bool bEnabled = bRequested && !Views.IsEmpty();
	const bool bAllowMontage = Mode == 1 && MontageCrowdMode.GetValueOnGameThread() != 0;
	// Eligibility is independent of provider residency.
	const int32 AdmissionLimit = AmbientAdmissionLimit(
		FPlatformTime::ToMilliseconds(FMath::Max(GGameThreadTime, GRenderThreadTime)), AmbientAdmissionTargetMs.GetValueOnGameThread());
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
		// Never gate restoration or updates for existing instances.
		if (!bAlternate && (!bEnabled || Admitted >= AdmissionLimit || Resident.InterruptedFrame == GFrameCounter)) continue;
		const auto* Combat = NPC->FindComponentByClass<UProject_JCombatPresentationComponent>();
		const double Threshold = Combat ? (bAlternate ? 2800. : 3500.) : (bAlternate ? 1500. : 2200.);
		const auto IsNear = [&](const FVector& View)
		{
			return FVector::DistSquared(View, NPC->GetActorLocation()) < FMath::Square(Threshold);
		};
		// The normal demand path also serves clients without a startup lease.
		const bool bRemote = bEnabled && (Combat ? Mode == 1 && CombatCrowdMode.GetValueOnGameThread() != 0 : NPC->bEnableAmbientCrowdPresentation)
			&& !ProtectedActors.Contains(NPC) && NPC->AmbientCrowdProvider.ToSoftObjectPath() == Resident.ProviderPath
			&& !Views.ContainsByPredicate(IsNear) && (!Combat || !LocalPawns.ContainsByPredicate(IsNear));
		const bool bMontage = bAllowMontage && bRemote && Combat && Mesh &&
			Mesh->GetAnimInstance() && Mesh->GetAnimInstance()->IsAnyMontagePlaying();
		const bool bEligible = bRemote && Mesh && IsInstanceSourceEligible(*NPC, *Mesh, Mode == 1, Resident, Combat, bMontage);
		auto* Data = bEligible ? State->Providers.FindChecked(Resident.ProviderPath).Resolve(Resident.ProviderPath) : nullptr;
		const int32 RequestedBackend = bMontage ? LiveMontageBackend : Mode;
		if (!Data || !IsInstanceAssetEligible(*Mesh, *Data, Mode == 1, Combat && !bAlternate) ||
			(bAlternate && (Resident.Backend != RequestedBackend || Resident.Source.Get() != Mesh || Resident.SourceAnim.Get() != Mesh->GetAnimInstance() ||
				(Mode == 1 && (!Resident.Batch.IsValid() || !Resident.Batch->ShouldNaniteSkin() ||
					Resident.Batch->GetSkinnedAsset() != Data->GetSkinnedAsset() || !Data->IsEnabled()))
#if WITH_EDITOR
				|| (Mode == 2 && !Resident.UAF.IsValid())
#endif
				)))
		{
			RestoreActor(*State, Resident, true);
			continue;
		}
		if (bMontage)
		{
			const auto* Visual = Data->GetSkinnedAsset();
			if (Resident.bMontageRenderUnsupported || !Visual || !Data->IsEnabled() || Visual->IsCompiling()
				|| Mesh->GetSkeletalMeshAsset()->IsCompiling()
				|| (!bAlternate && !MatchesCrowdBindPose(*Mesh->GetSkeletalMeshAsset(), *Visual))
				|| !ReadCrowdMontagePose(*Mesh, *Visual, State->MontageMatrices))
			{
				RestoreActor(*State, Resident, false);
				continue;
			}
			auto& Batch = MontageBatches.FindOrAdd(Data);
			if (!IsValid(Batch)) Batch = CreateCrowdBatch(*World, *Data, true);
			if (!Batch || (bAlternate && Resident.Batch.Get() != Batch.Get())
				|| !UpdateMontageInstance(*this, Resident, *NPC, *Mesh, *Batch, State->MontageMatrices))
			{
				RestoreActor(*State, Resident, false);
				continue;
			}
			if (!bAlternate) ++Admitted;
			continue;
		}
		if (!bAlternate)
		{
			if (!Mesh->bEnableAnimation) continue;
#if WITH_EDITOR
			if (Mode == 2 && Resident.bUAFUnsupported) continue;
#endif
			if (Mode == 1 && Resident.bRenderUnsupported) continue;
			const auto* Space = Data->GetBlendSpaces()[0].BlendSpace.Get();
			auto* Player = FindGroundPlayer(*Mesh, Space);
			if (!Player || Player->GetCachedBlendWeight() < (Combat ? 1.f - UE_SMALL_NUMBER : .98f)) continue;
			if (Combat && (!FMath::IsNearlyZero(Player->GetPosition().Y) || !FMath::IsNearlyEqual(Player->GetPlayRate(), 1.f)
				|| !FMath::IsFinite(Player->GetCachedBlendWeight()) || Mesh->HasAnimationUpdateRequirement()
				|| Player->GetPosition().ContainsNaN() || !FMath::IsFinite(Player->GetAccumulatedTime()))) continue;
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
			if (!IsValid(Batch)) Batch = CreateCrowdBatch(*World, *Data, false);
			if (!Batch || !Batch->ShouldNaniteSkin()) continue;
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
			Resident.bSyncPrevious = true;
			Resident.Track = Track;
			if (Combat) ObserveCombat(*this, Resident, *NPC->GetAbilitySystemComponent());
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
	// One pose upload submission per visual mesh, including stationary instances.
	// Do not feed live poses into the Mass locomotion processor a second time.
	for (const auto& Pair : MontageBatches)
	{
		auto* Batch = Pair.Value.Get();
		if (!IsValid(Batch)) continue;
		if (auto* Runtime = Cast<UAnimRuntimeTransformProviderData>(Batch->GetTransformProvider()))
		{
			Runtime->SubmitChanges();
			if (Batch->GetInstanceCount() > 0) Batch->MarkTransformProviderDirty();
		}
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
		if (!Resident.Instance.IsValid() || Resident.Backend == LiveMontageBackend) continue;
		auto* Batch = Resident.Batch.Get();
		auto* Source = Resident.Source.Get();
		if (!Batch || !Source) { RestoreActor(*State, Resident, false); continue; }
		const auto& Layers = State->Entities->GetFragmentDataChecked<FMassRepresentationAnimationBlendSpaceLayersFragment>(Resident.Entity);
		const float Speed = Layers.BlendSpaceLayers[0].Data.BlendPosition.X;
		const FTransform Current = Source->GetComponentTransform();
		if (Resident.PrepareTransformWrite(Current, Batch->GetComponentTransform()))
		{
			if (!Batch->SetInstanceTransforms(Resident.Instance, Current, Resident.LastInstanceTransform, true))
			{
				RestoreActor(*State, Resident, true);
				continue;
			}
			Resident.LastInstanceTransform = Current;
		}
		auto* Provider = Cast<UAnimSequenceTransformProviderDataInstance>(Batch->GetTransformProvider());
		if (!Provider || !Provider->IsEnabled() || Provider->IsCompiling() || !FMath::IsFinite(Speed))
		{
			RestoreActor(*State, Resident, true);
			continue;
		}
		if (FMath::Abs(Resident.LastSpeed - Speed) >= 1.f)
		{
			if (!Provider->SetBlendSpacePosition(Resident.Track, 0, FVector2f(Speed, 0.f)))
			{
				RestoreActor(*State, Resident, true);
				continue;
			}
			Resident.LastSpeed = Speed;
		}
	}
#endif
}
