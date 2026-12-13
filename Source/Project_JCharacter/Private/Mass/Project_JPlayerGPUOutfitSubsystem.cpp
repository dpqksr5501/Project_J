#include "Mass/Project_JPlayerGPUOutfitSubsystem.h"
#include "Components/Project_JModularMeshComponent.h"
#include "Engine/World.h"

#if PROJECT_J_WITH_AMBIENT_MASS
#include "Mass/Project_JGPUOutfitPose.h"
#include "AbilitySystemComponent.h"
#include "Async/ParallelFor.h"
#include "Algo/BinarySearch.h"
#include "Algo/Find.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimationPoseData.h"
#include "BoneContainer.h"
#include "Misc/MemStack.h"
#include "Animation/AnimSequenceTransformProviderBuilder.h"
#include "Animation/Project_JAnimationQualityPolicy.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Skeleton.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/Project_JAnimationUpdateCoordinatorComponent.h"
#include "Components/Project_JCombatPresentationComponent.h"
#include "Components/Project_JTargetScoringComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Project_JGameplayTags.h"
#include "Project_JPlayerCharacter.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/NaniteResources.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace ProjectJ::Outfit
{
TAutoConsoleVariable<int32> Mode(TEXT("ProjectJ.Player.GPUOutfit"), 0,
	TEXT("0: original player equipment. 1: instance live poses. 2: validate and sample matching attack segments on GPU. 3: direct clips only, native fallback and coordinated distant poses."));

struct FKey
{
	TWeakObjectPtr<USkeletalMesh> Asset;
	TWeakObjectPtr<UAnimSequence> Clip;
	uint32 Flags = 0;
	bool operator==(const FKey&) const = default;
	friend uint32 GetTypeHash(const FKey& Key)
	{
		return HashCombineFast(HashCombineFast(GetTypeHash(Key.Asset), GetTypeHash(Key.Clip)), Key.Flags);
	}
};

static FKey BatchKey(const UProject_JModularMeshComponent& Part, UAnimSequence* Clip)
{
	const uint32 Flags = Part.CastShadow | (Part.bCastDynamicShadow << 1) | (Part.bCastStaticShadow << 2)
		| (Part.bReceivesDecals << 3) | (Part.bVisibleInRayTracing << 4);
	return {Part.GetSkeletalMeshAsset(), Clip, Flags};
}

// One post-tick only. Match before packing without retaining borrowed
// bone views across provider or scene mutations.
struct FSubmission
{
	TWeakObjectPtr<UProject_JModularMeshComponent> Part;
	TWeakObjectPtr<USkeletalMeshComponent> Leader;
	TWeakObjectPtr<USkeletalMesh> Mesh;
	TWeakObjectPtr<UAnimSequence> Clip;
	uint32 Revision = 0;
	float Time = 0.f;
	FTransform Transform;
};

struct FPart
{
	TWeakObjectPtr<UInstancedSkinnedMeshComponent> Batch;
	TWeakObjectPtr<USkeletalMeshComponent> Leader;
	FPrimitiveInstanceId Instance;
	int32 Track = INDEX_NONE;
	uint32 Revision = 0;
	FTransform Previous = FTransform::Identity;
	bool bMoving = true;
	bool bClip = false;
	TWeakObjectPtr<UAnimSequence> Clip;
	float ClipTime = 0.f;
	// Manual track position may advance between two CPU reference poses.
	float SubmittedTime = 0.f;
	bool bCanPack = false;
	bool bPreparedFromEngine = false;
	int32 Offset = INDEX_NONE;
	uint32 PackedRevision = 0;
};

// Participants, render resources and completed leader poses are collected on
// the game thread. Jobs only see read-only arrays until the synchronous join.
// No provider allocation, component access or render commands on workers.
// Worker-local cache for a single completed leader revision. Followers keep
// their own indices, visibility, reference transforms and inverse bind matrices.
struct FLeaderMatrices
{
	TArrayView<FMatrix44f> Matrices;
	TBitArray<TInlineAllocator<16>> Ready;

	explicit FLeaderMatrices(TArrayView<FMatrix44f> Storage)
		: Matrices(Storage), Ready(false, Storage.Num()) {}

	bool Read(TConstArrayView<FTransform> Pose, int32 Source, FMatrix44f& Out)
	{
		if (!Matrices.IsValidIndex(Source)) return false;
		if (!Ready[Source])
		{
			if (!Pose[Source].IsRotationNormalized() || Pose[Source].ContainsNaN()) return false;
			Matrices[Source] = FMatrix44f(Pose[Source].ToMatrixWithScale());
			Ready[Source] = true;
		}
		Out = Matrices[Source];
		return true;
	}
};

struct FPalette
{
	TConstArrayView<FTransform> Pose;
	TConstArrayView<uint8> Visible;
	TConstArrayView<int32> BoneMap;
	TConstArrayView<FMatrix44f> Inverse;
	TConstArrayView<FBoneIndexType> Active;
	const TBitArray<>* Valid = nullptr;

	const FReferenceSkeleton* Skeleton = nullptr;
	bool bUseValidMask = true;
	bool bForceVisible = false;

	bool Encode(FCompressedBoneTransform* Out, TArrayView<FMatrix44f> Components, TConstArrayView<FMatrix44f> Reference = {},
		FLeaderMatrices* Shared = nullptr) const
	{
		if (Inverse.IsEmpty() || Active.IsEmpty() || BoneMap.Num() < Inverse.Num() ||
			Visible.Num() != Pose.Num() || !Valid || Components.Num() != Inverse.Num() ||
			(!Reference.IsEmpty() && Reference.Num() != Inverse.Num())) return false;
		// A follower can have extra bones. Preserve the unskinned parent matrix
		// until all children have inherited the same reference/hidden pose as UE.
		TBitArray<TInlineAllocator<16>> Written(false, Inverse.Num());
		for (const int32 Bone : Active)
		{
			if (!Inverse.IsValidIndex(Bone)) continue; // e.g. virtual bones
			if (Written[Bone]) return false;
			const int32 Source = BoneMap[Bone];
			const bool bMapped = Pose.IsValidIndex(Source) &&
				(!bUseValidMask || !Valid->Num() || (Source < Valid->Num() && (*Valid)[Source]));
			const bool bHidden = bMapped && !bForceVisible && Visible[Source] != BVS_Visible;
			if (!bMapped || bHidden)
			{
				if (!Skeleton || !Skeleton->GetRefBonePose().IsValidIndex(Bone)) return false;
				const int32 Parent = Skeleton->GetParentIndex(Bone);
				if (Parent != INDEX_NONE && (!Components.IsValidIndex(Parent) || !Written[Parent])) return false;
				if (!bMapped)
				{
					const FMatrix44f Local(Skeleton->GetRefBonePose()[Bone].ToMatrixWithScale());
					Components[Bone] = Parent == INDEX_NONE ? Local : Local * Components[Parent];
				}
				else if (Parent != INDEX_NONE) Components[Bone] = Components[Parent].ApplyScale(0.f);
				else Components[Bone] = FMatrix44f(Pose[Source].ToMatrixWithScale());
			}
			else if (Shared)
			{
				if (!Shared->Read(Pose, Source, Components[Bone])) return false;
			}
			else
			{
				if (!Pose[Source].IsRotationNormalized() || Pose[Source].ContainsNaN()) return false;
				Components[Bone] = FMatrix44f(Pose[Source].ToMatrixWithScale());
			}
			Written[Bone] = true;
		}
		FCompressedBoneTransform Identity{};
		StoreCompressedBoneTransform(Identity, FMatrix44f::Identity);
		for (int32 Bone = 0; Bone < Inverse.Num(); ++Bone)
		{
			if (!Written[Bone])
			{
				if (!Reference.IsEmpty() && !FMatrix44f::Identity.Equals(Reference[Bone], 0.f)) return false;
				Out[Bone] = Identity;
				continue;
			}
			FMatrix44f Matrix;
			VectorMatrixMultiply(&Matrix, &Inverse[Bone], &Components[Bone]);
			if (Matrix.ContainsNaN() || (!Reference.IsEmpty() && !Matrix.Equals(Reference[Bone], 0.f))) return false;
			StoreCompressedBoneTransform(Out[Bone], Matrix);
		}
		return true;
	}
};

static FPalette PaletteFor(const UProject_JModularMeshComponent& Part, const USkeletalMeshComponent& Leader)
{
	const auto* Asset = Part.GetSkeletalMeshAsset();
	const auto* Render = Asset && !Asset->IsCompiling() ? Asset->GetResourceForRendering() : nullptr;
	if (!Render || Render->LODRenderData.Num() != 1 || Part.GetRefPoseOverride()) return {};
	bool bForceVisible = false;
#if !UE_BUILD_SHIPPING
	bForceVisible = GSkinnedMeshForceShowHiddenBones;
#endif
	return {Leader.GetComponentSpaceTransforms(), Leader.GetBoneVisibilityStates(), Part.GetLeaderBoneMap(),
		Asset->GetRefBasesInvMatrix(), Render->LODRenderData[0].ActiveBoneIndices, &Leader.GetValidMeshPoseTransforms(),
		&Asset->GetRefSkeleton(), UE::Anim::bUseSafeMeshPoseIndices, bForceVisible};
}

struct FEncodeJob
{
	FPalette Input;
	int32 Offset = 0;
	FPart* Destination = nullptr;
	bool bFromEngine = false;
	bool bValid = false;
	int32 Next = INDEX_NONE;
};

struct FEncodeGroup
{
	int32 Head = INDEX_NONE;
	int32 Offset = 0;
	int32 MaxBones = 0;
	int32 TotalBones = 0;

	// Reuse only the storage saved by serially packing siblings. A singleton
	// uses its original workspace, even for leaders with a much larger rig.
	int32 CacheSize(const FEncodeJob& First) const
	{
		const int32 Size = First.Input.Pose.Num();
		return Size <= TotalBones - MaxBones ? Size : 0;
	}
};

struct FBatch
{
	TWeakObjectPtr<UInstancedSkinnedMeshComponent> Mesh;
	bool bRequested = false;
	bool bAttempted = false;
	bool bChanged = false;
};

struct FCounts : FProjectJGPUOutfitMetrics
{
	int32 Limited = 0, Near = 0, Leader = 0, Protected = 0, Incompatible = 0, NonNanite = 0, Material = 0;
	int32 NoMontage = 0, Stale = 0, NoAttack = 0, Blended = 0, Invalid = 0, Physics = 0, Mismatch = 0;
	int32 SampleFailed = 0, Unmapped = 0, Hidden = 0, SkippedProbe = 0;
	FName FirstMismatch;
	double PositionError = 0., RotationError = 0.;
	int32 PackedParts = 0, DirectParts = 0, NewParts = 0, Unchanged = 0;
	int32 ClipMatched = 0, ClipFallback = 0, Provider = 0, Pending = 0, Failed = 0;
};

bool Remote(const FVector& Location, TConstArrayView<FVector> Views, bool bActive)
{
	if (Views.IsEmpty() || Location.ContainsNaN()) return false;
	const double Limit = FMath::Square(bActive ? 1600. : 2000.);
	for (const auto& View : Views)
		if (View.ContainsNaN() || FVector::DistSquared(Location, View) < Limit) return false;
	return true;
}

bool CanRepresentPlayer(AProject_JPlayerCharacter& Player, UProject_JBudgetedSkeletalMeshComponent& Leader)
{
	if (Player.GetLocalRole() != ROLE_SimulatedProxy || Player.IsHidden() || Player.IsLocallyViewed()
		|| Player.IsLocallyControlled() || ProjectJ::Animation::IsClothExecutionProtected(&Player)
		|| Player.IsDead_Implementation() || Leader.GetOwner() != &Player || !Leader.IsRegistered()
		|| Leader.LeaderPoseComponent.IsValid() || Leader.IsRunningParallelEvaluation() || Leader.IsSimulatingPhysics()
		|| Leader.HasGameplayPoseDemand() || Leader.HasTimingOnlyDemand()
		|| (Leader.IsCombatCritical() && !Leader.HasRemoteVisualPoseDemand())) return false;
	const auto* Coordinator = Leader.GetCachedAnimationUpdateCoordinator();
	const auto* ASC = Player.GetAbilitySystemComponent();
	const auto& Tags = FProject_JGameplayTags::Get();
	return ASC && ASC->GetAvatarActor() == &Player && !ASC->HasMatchingGameplayTag(Tags.State_HitReacting)
		&& !ASC->HasMatchingGameplayTag(Tags.State_Mounted) && !ASC->HasMatchingGameplayTag(Tags.State_Dodging)
		&& (!Coordinator || !Coordinator->HasUrgentRemoteAnimationUpdate());
}

bool SupportedPart(const UProject_JModularMeshComponent& Part, const USkeletalMeshComponent& Leader, FCounts& Counts)
{
	auto* Asset = Part.GetSkeletalMeshAsset();
	if (Asset && !Asset->IsCompiling() && !Part.ShouldNaniteSkin()) { ++Counts.NonNanite; return false; }
	if (!Asset || Asset->IsCompiling() || !Part.IsRegistered() || !Part.IsVisible() || !Part.ShouldRender()
		|| Part.LeaderPoseComponent.Get() != &Leader || Part.GetAttachParent() != &Leader
		|| !Part.GetAttachSocketName().IsNone() || !Part.GetRelativeTransform().Equals(FTransform::Identity)
		|| Part.GetAnimInstance() || Part.GetPostProcessInstance() || Part.IsSimulatingPhysics()
		|| Part.GetOverlayMaterial() || Part.bRenderCustomDepth || !Part.GetCustomPrimitiveData().Data.IsEmpty()
		|| Part.GetMeshDeformerInstance() || !Part.ActiveMorphTargets.IsEmpty() || Part.GetRefPoseOverride()
		|| !Asset->GetMeshClothingAssets().IsEmpty() || !Asset->GetMorphTargets().IsEmpty()
		|| !Part.GetAttachChildren().IsEmpty() || Part.GetNumMaterials() != Asset->GetMaterials().Num()
		|| !Leader.GetSkeletalMeshAsset() || !Asset->GetSkeleton()
		|| Asset->GetSkeleton() != Leader.GetSkeletalMeshAsset()->GetSkeleton()) { ++Counts.Incompatible; return false; }
	const auto* Render = Asset->GetResourceForRendering();
	if (!Render || Render->LODRenderData.Num() != 1 || Asset->GetRefBasesInvMatrix().IsEmpty()
		|| Part.GetLeaderBoneMap().Num() != Asset->GetRefSkeleton().GetNum()) { ++Counts.Incompatible; return false; }
	for (int32 Slot = 0; Slot < Part.GetNumMaterials(); ++Slot)
	{
		const auto* Material = Part.GetMaterial(Slot);
		if (!Material || Material != Asset->GetMaterials()[Slot].MaterialInterface.Get() || Part.GetOverlayMaterial(true, Slot)
			|| !Material->GetUsageByFlag(MATUSAGE_Nanite) || !Material->GetUsageByFlag(MATUSAGE_SkeletalMesh))
			{ ++Counts.Material; return false; }
	}
	return true;
}

// Cache only inside one post-tick pass. The same segment at the same time
// on identical armor can be compared against multiple independent leaders.
// Never retain stack-allocated compact poses past this call.
struct FClipProbe
{
	FBoneContainer Bones;
	TArray<FTransform> Samples;
	TArray<int32> Weighted;
	bool PrepareInfluences(const FSkeletalMeshRenderData& Render)
	{
		// UE 5.9 SkeletalMeshBuilder encodes each non-assembly Nanite
		// influence from the same section BoneMap (or the unified map).
		// Hierarchy-only parents still participate in component-space
		// evaluation, but are not separate vertices of this garment.
		const auto& LOD = Render.LODRenderData[0];
		if (!Render.NaniteResourcesPtr || !Render.NaniteResourcesPtr->AssemblyTransforms.IsEmpty() ||
			!Render.NaniteResourcesPtr->AssemblyBoneAttachmentData.IsEmpty() ||
			Render.NaniteResourcesPtr->NumAssemblyTransforms || LOD.RenderSections.IsEmpty()) return false;
		Weighted.Reset();
		TBitArray<TInlineAllocator<16>> Used(false, LOD.RequiredBones.Num());
		for (const auto& Section : LOD.RenderSections)
		{
			if (Section.BoneMap.IsEmpty()) return false;
			for (const int32 Bone : Section.BoneMap)
			{
				const int32 Index = Algo::LowerBound(LOD.RequiredBones, Bone);
				if (!LOD.RequiredBones.IsValidIndex(Index) || LOD.RequiredBones[Index] != Bone) return false;
				if (!Used[Index]) { Weighted.Add(Index); Used[Index] = true; }
			}
		}
		return !Weighted.IsEmpty();
	}
	const UAnimSequence* Sequence = nullptr;
	float Position = -1.f;
	bool bUsed = false;
	// A garment with many independent, corrected UAF poses must not
	// decompress the same attack hundreds of times just to reject it.
	// This limits speculation only. A held or admitted track always
	// revalidates and the other parts keep the exact live palette.
	int32 FailedTrials = 0;
	static constexpr int32 MaxFailedTrials = 4;
	bool MayTry(bool bExisting) const { return bExisting || FailedTrials < MaxFailedTrials; }
	// Bound history by transforms rather than a fixed number of phases.
	// Keep the old 3 x 512 transform ceiling, with a short linear search for
	// small garments. The currently sampled pose is separate as before.
	static int32 PhaseCapacity(int32 Influences)
	{
		return Influences > 0 && Influences <= 512 ? FMath::Min(31, 1536 / Influences) : 0;
	}
	struct FSavedPhase
	{
		const UAnimSequence* Sequence = nullptr;
		float Position = -1.f;
		TArray<FTransform> Samples;
	};
	TArray<FSavedPhase, TInlineAllocator<3>> Saved;
	int32 Filled = 0;
	int32 Next = 0;
	bool bCacheHit = false;
	void FinishFrame()
	{
		bUsed = false;
		Sequence = nullptr;
		FailedTrials = Filled = Next = 0;
		for (auto& Entry : Saved) Entry.Sequence = nullptr;
	}

	bool Sample(const USkeletalMesh& Mesh, UAnimSequence& Clip, float Time)
	{
		const auto& Required = Mesh.GetResourceForRendering()->LODRenderData[0].RequiredBones;
		if (Required.IsEmpty() || Required[0] != 0 || !Clip.IsBoneCompressedDataValid()) return false;
		if (!bUsed)
		{
			const int32 PreviousSize = Weighted.Num();
			if (!PrepareInfluences(*Mesh.GetResourceForRendering())) return false;
			if (PreviousSize != Weighted.Num())
			{
				Saved.Reset();
				Samples.Empty();
			}
			Bones.InitializeTo(Required, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::None), Mesh);
			bUsed = true;
			Sequence = nullptr;
		}
		bCacheHit = true;
		if (Sequence == &Clip && Position == Time) return true;
		const int32 Capacity = PhaseCapacity(Weighted.Num());
		if (Sequence && Capacity)
		{
			auto History = MakeArrayView(Saved.GetData(), Filled);
			auto* Slot = Algo::FindByPredicate(History, [&](const FSavedPhase& Entry)
				{ return Entry.Sequence == &Clip && Entry.Position == Time; });
			const bool bFound = Slot != nullptr;
			if (!Slot)
			{
				if (Next == Saved.Num()) Saved.AddDefaulted();
				Slot = &Saved[Next];
				Filled = FMath::Max(Filled, Next + 1);
				Next = (Next + 1) % Capacity;
			}
			Swap(Sequence, Slot->Sequence);
			Swap(Position, Slot->Position);
			Swap(Samples, Slot->Samples);
			if (bFound) return true;
		}
		bCacheHit = false;
		// GetBoneTransform returns a raw track. The GPU provider retargets to
		// the mesh, so extract the full pose in that mesh's bone container.
		FMemMark Mark(FMemStack::Get());
		FCompactPose Pose;
		Pose.SetBoneContainer(&Bones);
		FBlendedCurve Curves;
		Curves.InitFrom(Bones);
		UE::Anim::FStackAttributeContainer Attributes;
		FAnimationPoseData PoseData(Pose, Curves, Attributes);
		Clip.GetAnimationPose(PoseData, FAnimExtractContext(double(Time), false));
		Pose[FCompactPoseBoneIndex(0)] = Mesh.GetRefSkeleton().GetRefBonePose()[0];
		FCSPose<FCompactPose> Component;
		Component.InitPose(MoveTemp(Pose));
		Samples.Reset(Weighted.Num());
		for (const int32 Index : Weighted)
			Samples.Add(Component.GetComponentSpaceTransform(Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Required[Index]))));
		Sequence = &Clip;
		Position = Time;
		return true;
	}
};
using FClipProbes = TMap<TWeakObjectPtr<USkeletalMesh>, TUniquePtr<FClipProbe>>;

static bool WithinPoseTolerance(const FTransform& Sample, const FTransform& Actual)
{
	// Same tolerances as the real UAF sequence test. Evaluate absolute bone
	// transforms so errors cannot accumulate down the hierarchy.
	return !Sample.ContainsNaN() && !Actual.ContainsNaN()
		&& FVector::DistSquared(Sample.GetTranslation(), Actual.GetTranslation()) <= .01
		&& Sample.GetRotation().AngularDistance(Actual.GetRotation()) <= FMath::DegreesToRadians(.1)
		&& Sample.GetScale3D().Equals(Actual.GetScale3D(), .0001);
}

// A common rigid offset can be represented by the instance transform.
// Every mapped bone is still checked independently after composition.
// Never infer a rotation from a nonuniform or invalid transform.
static bool RigidOffset(const FTransform& Sample, const FTransform& Actual, FTransform& Out)
{
	if (Sample.ContainsNaN() || Actual.ContainsNaN() || !Sample.IsRotationNormalized() || !Actual.IsRotationNormalized() ||
		!Sample.GetScale3D().Equals(FVector::OneVector, .00001) || !Actual.GetScale3D().Equals(FVector::OneVector, .00001))
		return false;
	const FQuat Rotation = (Actual.GetRotation() * Sample.GetRotation().Inverse()).GetNormalized();
	const FVector Translation = Actual.GetTranslation() - Rotation.RotateVector(Sample.GetTranslation());
	if (Rotation.AngularDistance(FQuat::Identity) > FMath::DegreesToRadians(5.) || Translation.SizeSquared() > 100.)
		return false;
	Out = FTransform(Rotation, Translation);
	return WithinPoseTolerance(Sample * Out, Actual);
}

// Compare the entire influence chain of this part with the current evaluated
// pose. A different skeleton, additive layer, IK correction or interpolation
// mismatch keeps the live-pose provider. Never drive the gameplay montage here.
UAnimSequence* MatchingClip(const UProject_JModularMeshComponent& Part, const USkeletalMeshComponent& Leader, float& Position, FCounts& Counts, FClipProbes& Probes, FTransform& InstanceWorld, const FPart& Row)
{
	const auto* Anim = Leader.GetAnimInstance();
	const auto* Montage = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
	if (!Montage || Anim->MontageInstances.Num() != 1 || Montage->SlotAnimTracks.Num() != 1)
		{ ++Counts.NoMontage; return nullptr; }
	const bool bStale = Leader.GetCurrentBoneTransformFrame() != uint32(GFrameCounter);
	if (bStale)
	{
		const auto* Source = Cast<UProject_JBudgetedSkeletalMeshComponent>(&Leader);
		if (!Source || !Source->HeldRemoteVisualPoseThisFrame() || !Row.bClip || Row.Leader.Get() != &Leader ||
			Row.Revision != Leader.GetBoneTransformRevisionNumber() || !Row.Clip.IsValid())
			{ ++Counts.Stale; return nullptr; }
	}
	const auto* Combat = Part.GetOwner()->FindComponentByClass<UProject_JCombatPresentationComponent>();
	if (!Combat || !Combat->GetActiveAttackTag().IsValid()) { ++Counts.NoAttack; return nullptr; }
	const auto& Slot = Montage->SlotAnimTracks[0];
	if (Anim->GetSlotMontageGlobalWeight(Slot.SlotName) < 1.f - UE_SMALL_NUMBER) { ++Counts.Blended; return nullptr; }
	const float Time = Anim->Montage_GetPosition(Montage);
	const auto* Segment = Slot.AnimTrack.GetSegmentAtTime(Time);
	auto* Clip = Segment ? Cast<UAnimSequence>(Segment->GetAnimReference().Get()) : nullptr;
	auto* Asset = Part.GetSkeletalMeshAsset();
	if (!Clip || !Clip->GetSkeleton() || Clip->IsValidAdditive()) { ++Counts.Invalid; return nullptr; }
	if (Asset->GetPhysicsAsset()) { ++Counts.Physics; return nullptr; }
	// Keep the prior manual phase only when the visual pose truly did not
	// change. Recheck influences against the current live pose even then.
	if (bStale && Clip != Row.Clip.Get()) { ++Counts.Stale; return nullptr; }
	Position = bStale ? Row.ClipTime : Segment->ConvertTrackPosToAnimPos(Time);
	if (!FMath::IsFinite(Position) || Position < 0.f || Position >= Clip->GetPlayLength()) return nullptr;
	auto& Probe = Probes.FindOrAdd(Asset);
	if (!Probe) Probe = MakeUnique<FClipProbe>();
	if (!Probe->MayTry(Row.bClip)) { ++Counts.SkippedProbe; return nullptr; }
	++Probe->FailedTrials;
	if (!Probe->Sample(*Asset, *Clip, Position)) { ++Counts.SampleFailed; return nullptr; }
	if (Probe->bCacheHit) ++Counts.SharedSamples;
	else ++Counts.Samples;
	const FPalette Palette = PaletteFor(Part, Leader);
	const auto& Map = Palette.BoneMap;
	const auto& Transforms = Palette.Pose;
	const auto& Required = Asset->GetResourceForRendering()->LODRenderData[0].RequiredBones;
	const auto& Visibility = Palette.Visible;
	if (!Palette.Valid) { ++Counts.Invalid; return nullptr; }
	const auto& Valid = *Palette.Valid;
	FTransform Offset = FTransform::Identity;
	for (int32 I = 0; I < Probe->Weighted.Num(); ++I)
	{
		const int32 Index = Required[Probe->Weighted[I]];
		if (!Map.IsValidIndex(Index) || !Transforms.IsValidIndex(Map[Index]) ||
			(Palette.bUseValidMask && Valid.Num() && (Map[Index] >= Valid.Num() || !Valid[Map[Index]])))
			{ ++Counts.Unmapped; return nullptr; }
		if (!Visibility.IsValidIndex(Map[Index]) || (!Palette.bForceVisible && Visibility[Map[Index]] != BVS_Visible))
			{ ++Counts.Hidden; return nullptr; }
		const auto& Sample = Probe->Samples[I];
		const auto& Actual = Transforms[Map[Index]];
		if (I == 0 && !WithinPoseTolerance(Sample, Actual) &&
			(!InstanceWorld.GetScale3D().Equals(FVector::OneVector, .00001) || !RigidOffset(Sample, Actual, Offset)))
			{ ++Counts.Mismatch; return nullptr; }
		if (!WithinPoseTolerance(Sample * Offset, Actual))
		{
			if (!Counts.Mismatch++)
			{
				Counts.FirstMismatch = Asset->GetRefSkeleton().GetBoneName(Index);
				Counts.PositionError = FVector::Distance(Sample.GetTranslation(), Actual.GetTranslation());
				Counts.RotationError = FMath::RadiansToDegrees(Sample.GetRotation().AngularDistance(Actual.GetRotation()));
			}
			return nullptr;
		}
	}
	// Set the offset only on successful admission. Fallback and previous
	// transforms continue to use the unmodified component pose.
	--Probe->FailedTrials;
	InstanceWorld = Offset * InstanceWorld;
	return Clip;
}

UAnimSequenceTransformProviderDataInstance* BuildSequenceProvider(UInstancedSkinnedMeshComponent& Batch, UAnimSequence& Clip)
{
	auto* Builder = UAnimSequenceTransformProviderBuilder::MakeBuilder(Batch.GetSkinnedAsset());
	if (!Builder) return nullptr;
	FAnimSequenceTransformProviderSequence Entry;
	Entry.Sequence = &Clip;
	Entry.RootMotionMode = EAnimSequenceRootMotionMode::RefPose;
	Builder->AddSequence(Entry);
	Builder->SetBoundsQuality(EAnimSequenceBoundsQuality::Conservative);
	TArray<FText> Errors;
	return Builder->Build(&Batch, Errors);
}

UInstancedSkinnedMeshComponent* CreateBatch(UWorld& World, const FKey& Key, const UProject_JModularMeshComponent& Part)
{
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	auto* Host = World.SpawnActor<AActor>(Params);
	if (!Host) return nullptr;
	auto* Batch = NewObject<UInstancedSkinnedMeshComponent>(Host);
	Host->SetRootComponent(Batch);
	Batch->SetSkinnedAssetAndUpdate(Key.Asset.Get());
	Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Batch->SetCanEverAffectNavigation(false);
	Batch->SetHasPerInstancePrevTransforms(true);
	Batch->SetCastShadow(Part.CastShadow);
	Batch->bCastDynamicShadow = Part.bCastDynamicShadow;
	Batch->bCastStaticShadow = Part.bCastStaticShadow;
	Batch->SetReceivesDecals(Part.bReceivesDecals);
	Batch->SetVisibleInRayTracing(Part.bVisibleInRayTracing);
	if (auto* Clip = Key.Clip.Get())
	{
		Batch->SetTransformProvider(BuildSequenceProvider(*Batch, *Clip));
	}
	else Batch->SetTransformProvider(UAnimRuntimeTransformProviderData::CreateAnimRuntimeTransformProviderData(Batch));
	if (!Batch->GetTransformProvider() || !Batch->ShouldNaniteSkin()) { Host->Destroy(); return nullptr; }
	Batch->RegisterComponent();
	return Batch;
}

void DestroyBatch(FBatch& Entry)
{
	if (auto* Batch = Entry.Mesh.Get())
		if (auto* Host = Batch->GetOwner(); IsValid(Host) && !Host->IsActorBeingDestroyed()) Host->Destroy();
	Entry.Mesh.Reset();
}
}

struct FProjectJGPUOutfitState
{
	TMap<TWeakObjectPtr<UProject_JModularMeshComponent>, ProjectJ::Outfit::FPart> Parts;
	TMap<ProjectJ::Outfit::FKey, ProjectJ::Outfit::FBatch> Batches;
	// Discard each frame. Several outfit slots share one ASC and one view owner.
	struct FPlayerCheck
	{
		bool bStay = false;
		bool bEnter = false;
		bool bAllowed = false;
		bool bDirect = false;
	};
	TMap<TWeakObjectPtr<AProject_JPlayerCharacter>, FPlayerCheck> PlayerEligibility;
	TArray<ProjectJ::Outfit::FSubmission> Submissions;
	TArray<FMatrix44f> Scratch;
	ProjectJ::Outfit::FCounts Counts;
	ProjectJ::Outfit::FClipProbes Probes;
	TArray<ProjectJ::Outfit::FEncodeJob> Jobs;
	TArray<ProjectJ::Outfit::FEncodeGroup> Groups;
	TMap<const FTransform*, int32> LeaderGroups;
	TArray<FCompressedBoneTransform> Packed;
	TArray<FMatrix44f> ComponentOrEngineMatrices;
	TArray<FCompressedBoneTransform> CheckPose;
	TArray<FMatrix44f> CheckComponents;

	struct FTarget
	{
		UAnimSequenceTransformProviderDataInstance* Sequence;
		ProjectJ::Outfit::FPart* Row;
		ProjectJ::Outfit::FBatch* Group;
	};

	static bool AdvanceTogether(TConstArrayView<FTarget> Targets, float Time)
	{
		if (Targets.IsEmpty() || !FMath::IsFinite(Time) || Time < 0.f) return false;
		for (int32 I = 0; I < Targets.Num(); ++I)
		{
			auto& Target = Targets[I];
			if (!Target.Sequence->SetManualPosition(Target.Row->Track, 0, Time))
			{
				// No uploads are submitted until the complete actor is ready.
				for (int32 J = 0; J < I; ++J)
				{
					auto& Old = Targets[J];
					Old.Sequence->SetManualPosition(Old.Row->Track, 0, Old.Row->SubmittedTime);
				}
				return false;
			}
		}
		for (auto& Target : Targets)
		{
			Target.Row->SubmittedTime = Time;
			Target.Group->bChanged = true;
		}
		return true;
	}

	// One coherent visible body, including all of its clothing. Only advance
	// an existing one-frame hold. Never start/extend a hold or infer hidden
	// consumers from distance. Mixed outfits keep the exact CPU reference.
	void AdvanceHeldBody(UProject_JBudgetedSkeletalMeshComponent& Source)
	{
		using namespace ProjectJ::Outfit;
		++Counts.SourcePoses;
		if (!Source.HeldRemoteVisualPoseThisFrame() || !Source.HasRemoteVisualPoseDemand() ||
			(Source.IsVisible() && !Source.bHiddenInGame) || Source.GetPostProcessInstance() ||
			!static_cast<const USkeletalMeshComponent&>(Source).GetLinkedAnimInstances().IsEmpty() || Source.IsRunningParallelEvaluation() ||
			Source.IsPlayingRootMotionFromEverything() || Source.IsPlayingRootMotion() ||
			Source.GetAttachChildren().Num() != Source.GetFollowerPoseComponents().Num()) return;
		auto* Anim = Source.GetAnimInstance();
		const auto* Montage = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
		if (!Montage || Anim->MontageInstances.Num() != 1 || Montage->SlotAnimTracks.Num() != 1 ||
			!Anim->Montage_IsPlaying(Montage) || Montage->HasRootMotion() || !Montage->SyncGroup.IsNone()) return;
		const auto& Slot = Montage->SlotAnimTracks[0];
		const float Clock = Anim->Montage_GetPosition(Montage);
		const auto* Segment = Slot.AnimTrack.GetSegmentAtTime(Clock);
		if (!Segment || Anim->GetSlotMontageGlobalWeight(Slot.SlotName) < 1.f - UE_SMALL_NUMBER) return;
		auto* Clip = Cast<UAnimSequence>(Segment->GetAnimReference().Get());
		const float Time = Segment->ConvertTrackPosToAnimPos(Clock);
		if (!Clip || !FMath::IsFinite(Time) || Time < 0.f || Time >= Clip->GetPlayLength()) return;
		TArray<FTarget, TInlineAllocator<12>> Targets;
		for (const auto& Follower : Source.GetFollowerPoseComponents())
		{
			auto* Part = Cast<UProject_JModularMeshComponent>(Follower.Get());
			auto* Row = Part ? Parts.Find(Part) : nullptr;
			if (!Row || !Part->IsGPUOutfitInstanced() || !Row->bClip || Row->Leader.Get() != &Source ||
				Row->Clip.Get() != Clip || !Part->GetAttachChildren().IsEmpty() || Part->GetAttachParent() != &Source ||
				!Part->GetAttachSocketName().IsNone() || !Row->Previous.Equals(Part->GetComponentTransform(), .00001) ||
				Row->Revision != Source.GetBoneTransformRevisionNumber() || !Row->Instance.IsValid()) return;
			auto* Batch = Row->Batch.Get();
			auto* Provider = Batch ? Cast<UAnimSequenceTransformProviderDataInstance>(Batch->GetTransformProvider()) : nullptr;
			if (!Provider || !Provider->IsEnabled() || !Batch->GetSceneProxy()) return;
			auto* Group = Batches.Find(BatchKey(*Part, Clip));
			if (!Group || Group->Mesh.Get() != Batch) return;
			Targets.Add(FTarget{Provider, Row, Group});
		}
		if (Targets.IsEmpty()) return;
		++Counts.FullSources;
		Counts.DrivenSources += AdvanceTogether(Targets, Time);
	}

	void PreparePalettes()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_PlayerOutfitPack);
		Jobs.Reset();
		Groups.Reset();
		LeaderGroups.Reset();
		ComponentOrEngineMatrices.Reset();
		int32 Total = 0;
		for (const auto& Submission : Submissions)
		{
			auto& Row = Parts.FindChecked(Submission.Part);
			Row.Offset = INDEX_NONE;
			if (Row.bClip || !Row.Instance.IsValid()) continue;
			auto* Leader = Row.Leader.Get();
			auto* Part = Submission.Part.Get();
			if (Submission.Clip.IsValid())
			{
				Counts.SkippedPacks += Leader && Row.Revision != Leader->GetBoneTransformRevisionNumber();
				continue;
			}
			if (!Part || !Leader || !Leader->IsRegistered() || Leader->IsRunningParallelEvaluation()
				|| Row.Revision == Leader->GetBoneTransformRevisionNumber() || !Part->IsRegistered()
				|| Part->LeaderPoseComponent.Get() != Leader || !Row.Batch.IsValid()
				|| Part->GetSkeletalMeshAsset() != Row.Batch->GetSkinnedAsset()) continue;
			const auto Input = ProjectJ::Outfit::PaletteFor(*Part, *Leader);
			const int32 Size = Input.Inverse.Num();
			const int64 PackedBytes = (int64(Total) + Size) * sizeof(FCompressedBoneTransform);
			const int64 MatrixBytes = (int64(Total) + Size) * sizeof(FMatrix44f);
			if (!Size || PackedBytes + MatrixBytes > 16 * 1024 * 1024) continue;
			int32 GroupIndex;
			if (Row.bCanPack)
			{
				const int32* Found = LeaderGroups.Find(Input.Pose.GetData());
				if (Found && Jobs[Groups[*Found].Head].Input.Pose.Num() == Input.Pose.Num()) GroupIndex = *Found;
				else
				{
					GroupIndex = Groups.AddDefaulted();
					LeaderGroups.Add(Input.Pose.GetData(), GroupIndex);
				}
			}
			else
			{
				// Preserve engine-specific fallback bones. Compression can
				// still run in parallel on this independent snapshot.
				Part->GetCurrentRefToLocalMatrices(Scratch, 0);
				if (Scratch.Num() != Size) continue;
				GroupIndex = Groups.AddDefaulted();
				Groups[GroupIndex].Offset = ComponentOrEngineMatrices.Num();
				ComponentOrEngineMatrices.Append(Scratch);
			}
			Row.PackedRevision = Leader->GetBoneTransformRevisionNumber();
			auto& Group = Groups[GroupIndex];
			Group.Head = Jobs.Add(ProjectJ::Outfit::FEncodeJob{Input, Total, &Row, !Row.bCanPack, false, Group.Head});
			Group.MaxBones = FMath::Max(Group.MaxBones, Size);
			Group.TotalBones += Size;
			Total += Size;
		}
		Packed.Reset(Total);
		if (!Total) return;
		Packed.AddUninitialized(Total);
		LeaderGroups.Reset();
		int32 MatrixCount = ComponentOrEngineMatrices.Num();
		for (auto& Group : Groups)
		{
			const auto& First = Jobs[Group.Head];
			if (First.bFromEngine) continue;
			Group.Offset = MatrixCount;
			MatrixCount += Group.MaxBones + Group.CacheSize(First);
		}
		check(MatrixCount <= Total);
		ComponentOrEngineMatrices.SetNumUninitialized(MatrixCount, EAllowShrinking::No);
		ParallelFor(Groups.Num(), [this](int32 Index)
		{
			const auto& Group = Groups[Index];
			auto& First = Jobs[Group.Head];
			auto* Work = ComponentOrEngineMatrices.GetData() + Group.Offset;
			if (First.bFromEngine)
			{
				auto* Out = Packed.GetData() + First.Offset;
				for (int32 I = 0; I < First.Input.Inverse.Num(); ++I)
				{
					if (Work[I].ContainsNaN()) return;
					StoreCompressedBoneTransform(Out[I], Work[I]);
				}
				First.bValid = true;
				return;
			}
			const int32 CacheSize = Group.CacheSize(First);
			ProjectJ::Outfit::FLeaderMatrices Shared(MakeArrayView(Work + Group.MaxBones, CacheSize));
			for (int32 J = Group.Head; J != INDEX_NONE; J = Jobs[J].Next)
			{
				auto& Job = Jobs[J];
				Job.bValid = Job.Input.Encode(Packed.GetData() + Job.Offset, MakeArrayView(Work, Job.Input.Inverse.Num()),
					{}, CacheSize ? &Shared : nullptr);
			}
		}, Groups.Num() < 4 ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None);
		Groups.Reset();
		for (auto& Job : Jobs)
		{
			if (!Job.bValid)
			{
				// A changed validity/visibility mask may invalidate a palette
				// admitted earlier. Use engine matrices for the rest of this lease.
				Job.Destination->bCanPack = false;
				continue;
			}
			Job.Destination->Offset = Job.Offset;
			Job.Destination->bPreparedFromEngine = Job.bFromEngine;
		}
		Jobs.Reset();
	}

	bool Upload(UProject_JModularMeshComponent& Part, USkeletalMeshComponent& Leader,
		UAnimRuntimeTransformProviderData& Runtime, ProjectJ::Outfit::FPart& Row, bool bNew, bool bReset)
	{
		const int32 Size = Part.GetSkeletalMeshAsset()->GetRefBasesInvMatrix().Num();
		if (!bNew && Row.Offset >= 0 && Row.Offset <= Packed.Num() - Size &&
			Row.PackedRevision == Leader.GetBoneTransformRevisionNumber())
		{
			const auto Allocation = Runtime.UpdateTrack(Row.Track, bReset
				? EPreviousBoneTransformUpdateMode::DuplicateCurrentToPrevious : EPreviousBoneTransformUpdateMode::None);
			if (!Allocation.IsValid() || Allocation.Current->Num() != Size) return false;
			Allocation.Current->SetRevisionNumber(GFrameNumber);
			FMemory::Memcpy(Allocation.Current->GetTransforms().GetData(), Packed.GetData() + Row.Offset,
				Size * sizeof(FCompressedBoneTransform));
			++Counts.PackedParts;
			Counts.DirectParts += !Row.bPreparedFromEngine;
			return true;
		}
		// Hidden or missing bones, changing leaders and incomplete evaluations
		// retain UE's reference-pose fallback. Compare each new track exactly
		// before it is admitted to subsequent batched frames.
		Part.GetCurrentRefToLocalMatrices(Scratch, 0);
		if (Scratch.Num() != Size || Scratch.ContainsByPredicate([](const FMatrix44f& M){ return M.ContainsNaN(); }))
			return false;
		if (bNew)
		{
			CheckPose.SetNumUninitialized(Size, EAllowShrinking::No);
			CheckComponents.SetNumUninitialized(Size, EAllowShrinking::No);
			Row.bCanPack = ProjectJ::Outfit::PaletteFor(Part, Leader).Encode(CheckPose.GetData(), CheckComponents, Scratch);
		}
		return ProjectJ::Crowd::WriteCrowdMontagePose(Runtime, Row.Track, Scratch, bReset);
	}

	void Restore(UProject_JModularMeshComponent* Part, ProjectJ::Outfit::FPart& Row)
	{
		if (Part) Part->SetGPUOutfitInstanced(false);
		if (auto* Batch = Row.Batch.Get())
		{
			if (Row.Instance.IsValid()) Batch->RemoveInstance(Row.Instance);
			if (auto* Runtime = Cast<UAnimRuntimeTransformProviderData>(Batch->GetTransformProvider()))
			{
				Runtime->SubmitChanges();
				Runtime->DeallocateTrack(Row.Track);
			}
			else if (auto* GPU = Cast<UAnimSequenceTransformProviderDataInstance>(Batch->GetTransformProvider()))
				GPU->DeallocateTrack(Row.Track);
		}
		Row = {};
	}

	bool Publish(UProject_JModularMeshComponent& Part, USkeletalMeshComponent& Leader, ProjectJ::Outfit::FPart& Row,
		UAnimSequence* Clip, const FTransform& Current, float Time)
	{
		using namespace ProjectJ::Outfit;
		const auto Key = BatchKey(Part, Clip);
		auto& Group = Batches.FindOrAdd(Key);
		Group.bRequested = true;
		if (!Group.bAttempted)
		{
			Group.bAttempted = true;
			Group.Mesh = CreateBatch(*Part.GetWorld(), Key, Part);
		}
		auto* Batch = Group.Mesh.Get();
		if (!Batch || !Batch->IsRegistered() || !Batch->ShouldNaniteSkin() || !Batch->GetTransformProvider()
			|| Batch->GetTransformProvider()->IsCompiling()) { ++Counts.Provider; return false; }
		if (Row.Instance.IsValid() && (Row.Batch.Get() != Batch || Row.Leader.Get() != &Leader)) Restore(&Part, Row);
		auto* Runtime = Cast<UAnimRuntimeTransformProviderData>(Batch->GetTransformProvider());
		auto* Sequence = Cast<UAnimSequenceTransformProviderDataInstance>(Batch->GetTransformProvider());
		if (!Runtime && !Sequence) return false;
		const bool bNew = !Row.Instance.IsValid();
		const bool bReset = bNew || Leader.GetPreviousBoneTransformRevisionNumber() + 1 != Leader.GetBoneTransformRevisionNumber();
		if (bNew)
		{
			++Counts.NewParts;
			Row.Track = Runtime ? Runtime->AllocateTrack() : Sequence->AllocateTrack();
			if (Row.Track == INDEX_NONE) return false;
			Row.Batch = Batch;
			Row.Leader = &Leader;
			Row.bClip = Sequence != nullptr;
		}
		if (!Batch->GetTransformProvider()->IsEnabled()) return false;
		if (Sequence)
		{
			FAnimSequenceTrackManualData Input;
			Input.SequenceIndex = 0;
			Input.Position = Time;
			Input.LoopMode = EAnimSequenceTrackLoopMode::Clamp;
			// The immutable clip belongs to the batch. A held source can move
			// in world space without changing its animation upload.
			if (bNew || Row.SubmittedTime != Time)
			{
				if (!(bNew ? Sequence->SetManualData(Row.Track, 0, Input) : Sequence->SetManualPosition(Row.Track, 0, Time))) return false;
				Group.bChanged = true;
			}
			else ++Counts.HeldInputs;
			Row.Clip = Clip;
			Row.SubmittedTime = Row.ClipTime = Time;
			Row.Revision = Leader.GetBoneTransformRevisionNumber();
		}
		else if (bNew || Row.Revision != Leader.GetBoneTransformRevisionNumber())
		{
			if (!Upload(Part, Leader, *Runtime, Row, bNew, bReset)) return false;
			Row.Revision = Leader.GetBoneTransformRevisionNumber();
			Group.bChanged = true;
		}
		else ++Counts.Unchanged;
		if (bNew)
		{
			Row.Instance = Batch->AddInstance(Current, Row.Track, true);
			if (!Row.Instance.IsValid()) return false;
		}
		else
		{
			const bool bMoved = !Row.Previous.Equals(Current, 0.) || !Batch->GetComponentTransform().Equals(FTransform::Identity, 0.);
			if ((bMoved || Row.bMoving) && !Batch->SetInstanceTransforms(Row.Instance, Current, bReset ? Current : Row.Previous, true))
				return false;
			Row.bMoving = bMoved;
		}
		Row.Previous = Current;
		Part.SetGPUOutfitInstanced(Batch->GetSceneProxy() != nullptr);
		if (!Part.IsGPUOutfitInstanced()) ++Counts.Pending;
		return true;
	}
};
#endif

bool UProject_JPlayerGPUOutfitSubsystem::CoordinatesRemotePoses()
{
#if PROJECT_J_WITH_AMBIENT_MASS
	return ProjectJ::Outfit::Mode.GetValueOnGameThread() == 3;
#else
	return false;
#endif
}

bool UProject_JPlayerGPUOutfitSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
#if PROJECT_J_WITH_AMBIENT_MASS
	return FApp::CanEverRender() && !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
#else
	return false;
#endif
}

bool UProject_JPlayerGPUOutfitSubsystem::DoesSupportWorldType(EWorldType::Type Type) const
{
	return Type == EWorldType::Game || Type == EWorldType::PIE;
}

void UProject_JPlayerGPUOutfitSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
#if PROJECT_J_WITH_AMBIENT_MASS
	TickHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &ThisClass::Update);
#endif
}

void UProject_JPlayerGPUOutfitSubsystem::Deinitialize()
{
	PoseCache.Reset();
#if PROJECT_J_WITH_AMBIENT_MASS
	FWorldDelegates::OnWorldPostActorTick.Remove(TickHandle);
	if (State)
	{
		for (auto& Pair : State->Parts) State->Restore(Pair.Key.Get(), Pair.Value);
		for (auto& Pair : State->Batches) ProjectJ::Outfit::DestroyBatch(Pair.Value);
		State.Reset();
	}
#endif
	Super::Deinitialize();
}

void UProject_JPlayerGPUOutfitSubsystem::RegisterPart(UProject_JModularMeshComponent& Part)
{
#if PROJECT_J_WITH_AMBIENT_MASS
	if (!Part.GetOwner() || !Part.GetOwner()->IsA<AProject_JPlayerCharacter>() || Part.GetWorld() != GetWorld()
		|| GetWorld()->GetNetMode() != NM_Client) return;
	if (!State) State = MakeShared<FProjectJGPUOutfitState>();
	State->Parts.FindOrAdd(&Part);
#endif
}

void UProject_JPlayerGPUOutfitSubsystem::RestorePart(UProject_JModularMeshComponent& Part)
{
#if PROJECT_J_WITH_AMBIENT_MASS
	if (State)
		if (auto* Row = State->Parts.Find(&Part)) State->Restore(&Part, *Row);
#endif
}

void UProject_JPlayerGPUOutfitSubsystem::UnregisterPart(UProject_JModularMeshComponent& Part)
{
#if PROJECT_J_WITH_AMBIENT_MASS
	RestorePart(Part);
	if (State) State->Parts.Remove(&Part);
#endif
}

int32 UProject_JPlayerGPUOutfitSubsystem::GetInstanceCount() const
{
	int32 Count = 0;
#if PROJECT_J_WITH_AMBIENT_MASS
	if (State)
		for (const auto& Pair : State->Parts)
			if (Pair.Key.IsValid() && Pair.Key->IsGPUOutfitInstanced()) ++Count;
#endif
	return Count;
}

int32 UProject_JPlayerGPUOutfitSubsystem::GetClipInstanceCount() const
{
	int32 Count = 0;
#if PROJECT_J_WITH_AMBIENT_MASS
	if (State)
		for (const auto& Pair : State->Parts)
			if (Pair.Value.bClip && Pair.Key.IsValid() && Pair.Key->IsGPUOutfitInstanced()) ++Count;
#endif
	return Count;
}

FProjectJGPUOutfitMetrics UProject_JPlayerGPUOutfitSubsystem::GetMetrics() const
{
#if PROJECT_J_WITH_AMBIENT_MASS
	if (State) return State->Counts;
#endif
	return {};
}

void UProject_JPlayerGPUOutfitSubsystem::Dump() const
{
#if PROJECT_J_WITH_AMBIENT_MASS
	int32 Attacking = 0, VisibleBatches = 0;
	if (State)
	{
		for (const auto& Pair : State->Parts)
		{
			auto* Leader = Pair.Value.Leader.Get();
			if (Leader && Pair.Key.IsValid() && Pair.Key->IsGPUOutfitInstanced()
				&& Leader->GetAnimInstance() && Leader->GetAnimInstance()->IsAnyMontagePlaying()) ++Attacking;
		}
		for (const auto& Pair : State->Batches)
			if (Pair.Value.Mesh.IsValid() && Pair.Value.Mesh->WasRecentlyRendered()) ++VisibleBatches;
		const auto& C = State->Counts;
		UE_LOG(LogTemp, Display, TEXT("PlayerGPUOutfit gates limited=%d near_or_no_view=%d leader=%d protected=%d incompatible=%d non_nanite=%d material=%d clip_match=%d clip_fallback=%d provider_wait=%d pending_proxy=%d upload_failure=%d packed=%d direct_matrices=%d new=%d unchanged=%d"),
			C.Limited, C.Near, C.Leader, C.Protected, C.Incompatible, C.NonNanite, C.Material,
			C.ClipMatched, C.ClipFallback, C.Provider, C.Pending, C.Failed, C.PackedParts, C.DirectParts, C.NewParts, C.Unchanged);
		UE_LOG(LogTemp, Display, TEXT("PlayerGPUOutfit saved_packs=%d held_inputs=%d sources=%d full=%d driven=%d"),
			C.SkippedPacks, C.HeldInputs, C.SourcePoses, C.FullSources, C.DrivenSources);
		if (C.ClipFallback)
			UE_LOG(LogTemp, Display, TEXT("PlayerGPUOutfit sequence missing=%d stale=%d attack_missing=%d blend=%d invalid=%d physics=%d pose=%d first=%s cm=%.4f degrees=%.4f sample_failed=%d unmapped=%d hidden=%d budget_skips=%d"),
				C.NoMontage, C.Stale, C.NoAttack, C.Blended, C.Invalid, C.Physics, C.Mismatch, *C.FirstMismatch.ToString(), C.PositionError, C.RotationError, C.SampleFailed, C.Unmapped, C.Hidden, C.SkippedProbe);
	}
	UE_LOG(LogTemp, Display, TEXT("PlayerGPUOutfit mode=%d candidates=%d instanced=%d montage_parts=%d gpu_clips=%d batches=%d recent_batches=%d"),
		ProjectJ::Outfit::Mode.GetValueOnGameThread(), State ? State->Parts.Num() : 0, GetInstanceCount(), Attacking,
		GetClipInstanceCount(), State ? State->Batches.Num() : 0, VisibleBatches);
#endif
}

void UProject_JPlayerGPUOutfitSubsystem::Update(UWorld* World, ELevelTick Tick, float DeltaSeconds)
{
#if PROJECT_J_WITH_AMBIENT_MASS
	if (World != GetWorld() || World->bIsTearingDown) return;
	if (PoseCache) RetireCrowdPoses();
	if (!State || Tick == LEVELTICK_TimeOnly) return;
	const int32 Policy = ProjectJ::Outfit::Mode.GetValueOnGameThread();
	const bool bEnabled = (Policy >= 1 && Policy <= 3) && World->GetNetMode() == NM_Client;
	// A failed clip probe may own samples even when no batch was created.
	if (!bEnabled && State->Batches.IsEmpty())
	{
		if (!State->Probes.IsEmpty()) State->Probes.Empty();
		State->Counts = {};
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_PlayerGPUOutfit);
	TArray<FVector, TInlineAllocator<4>> Views;
	TArray<const AActor*, TInlineAllocator<4>> Protected;
	if (bEnabled)
	{
		for (auto It = World->GetPlayerControllerIterator(); It; ++It)
		{
			const auto* Controller = It->Get();
			if (!Controller || !Controller->IsLocalController() || !Controller->GetViewTarget()) continue;
			FVector Origin;
			FRotator Rotation;
			Controller->GetPlayerViewPoint(Origin, Rotation);
			Views.Add(Origin);
			Protected.Add(Controller->GetViewTarget());
			if (const APawn* Pawn = Controller->GetPawn().Get())
			{
				Views.Add(Pawn->GetActorLocation());
				if (const auto* Scoring = Pawn->FindComponentByClass<UProject_JTargetScoringComponent>())
					Protected.Add(Scoring->GetLastScoredTarget());
			}
		}
	}
	for (auto& Pair : State->Batches) Pair.Value.bRequested = false;
	State->PlayerEligibility.Reset();
	auto& Counts = State->Counts;
	Counts = {};
	State->Submissions.Reset();
	if (!bEnabled || Policy == 3) { State->Packed.Empty(); State->ComponentOrEngineMatrices.Empty(); State->Jobs.Empty(); State->Groups.Empty(); State->LeaderGroups.Empty(); }
	int32 Admissions = 0;
	for (auto It = State->Parts.CreateIterator(); It; ++It)
	{
		auto* Part = It.Key().Get();
		auto& Row = It.Value();
		if (!Part)
		{
			State->Restore(nullptr, Row);
			It.RemoveCurrent();
			continue;
		}
		const bool bActive = Row.Instance.IsValid();
		if (!bActive && Admissions >= 24) { ++Counts.Limited; continue; }
		auto* Player = Cast<AProject_JPlayerCharacter>(Part->GetOwner());
		auto* Source = Player ? Cast<UProject_JBudgetedSkeletalMeshComponent>(Player->GetMesh()) : nullptr;
		auto* Leader = Cast<USkeletalMeshComponent>(Part->LeaderPoseComponent.Get());
		bool bEligible = false;
		if (!Source || !Leader || Leader->GetOwner() != Player || !Leader->IsRegistered()
			|| Leader->IsRunningParallelEvaluation() || Leader->LeaderPoseComponent.IsValid()) ++Counts.Leader;
		else
		{
			const auto* Cached = State->PlayerEligibility.Find(Player);
			if (!Cached)
			{
				const FVector Location = Player->GetActorLocation();
				const bool bStay = ProjectJ::Outfit::Remote(Location, Views, true);
				Cached = &State->PlayerEligibility.Add(Player, FProjectJGPUOutfitState::FPlayerCheck{
					bStay, bStay && ProjectJ::Outfit::Remote(Location, Views, false),
					bStay && (Policy != 3 || Source->HasRemoteVisualPoseDemand()) &&
					!Protected.Contains(Player) && ProjectJ::Outfit::CanRepresentPlayer(*Player, *Source)});
			}
			if (!(bActive ? Cached->bStay : Cached->bEnter)) ++Counts.Near;
			else if (!Cached->bAllowed) ++Counts.Protected;
			else bEligible = true;
		}
		if (!bEligible || !ProjectJ::Outfit::SupportedPart(*Part, *Leader, Counts) || Part->GetComponentTransform().ContainsNaN())
		{
			if (Row.Track != INDEX_NONE || Part->IsGPUOutfitInstanced()) State->Restore(Part, Row);
			continue;
		}
		auto& Request = State->Submissions.AddDefaulted_GetRef();
		Request.Part = Part;
		Request.Leader = Leader;
		Request.Mesh = Part->GetSkeletalMeshAsset();
		Request.Revision = Leader->GetBoneTransformRevisionNumber();
		Request.Transform = Part->GetComponentTransform();
		if (Policy >= 2)
		{
			Request.Clip = ProjectJ::Outfit::MatchingClip(*Part, *Leader, Request.Time, Counts, State->Probes, Request.Transform, Row);
			if (Request.Clip.IsValid()) ++Counts.ClipMatched;
			else
			{
				++Counts.ClipFallback;
				if (Policy == 3)
				{
					// A corrected pose already has a native follower. Do not
					// upload its whole skeleton to a second runtime provider.
					State->Submissions.Pop(EAllowShrinking::No);
					if (Row.Track != INDEX_NONE || Part->IsGPUOutfitInstanced()) State->Restore(Part, Row);
					continue;
				}
			}
		}
		if (!bActive) ++Admissions;
	}
	if (bEnabled && Policy != 3) State->PreparePalettes();
	for (const auto& Request : State->Submissions)
	{
		auto* Part = Request.Part.Get();
		auto* Leader = Request.Leader.Get();
		auto* Row = State->Parts.Find(Request.Part);
		if (!Row) continue;
		// Registering a batch can run engine callbacks. Do not consume
		// a plan after an equipment swap, reparent, or re-evaluation.
		if (!Part || !Leader || !Part->IsRegistered() || !Leader->IsRegistered() || Leader->IsRunningParallelEvaluation() ||
			Part->LeaderPoseComponent.Get() != Leader || !Request.Mesh.IsValid() || Request.Mesh.Get() != Part->GetSkeletalMeshAsset() ||
			Leader->GetBoneTransformRevisionNumber() != Request.Revision || Request.Clip.IsStale())
		{
			State->Restore(Part, *Row);
			continue;
		}
		auto* Clip = Request.Clip.Get();
		bool bPublished = State->Publish(*Part, *Leader, *Row, Clip, Request.Transform, Request.Time);
		if (!bPublished && Clip && Policy == 2)
		{
			// No speculative packing: a failed sequence uses engine matrices
			// on demand, with the original (uncorrected) component transform.
			if (Row->bClip) State->Restore(Part, *Row);
			bPublished = State->Publish(*Part, *Leader, *Row, nullptr, Part->GetComponentTransform(), 0.f);
			++Counts.ClipFallback;
		}
		if (bPublished && Policy == 3 && Row->bClip && Part->IsGPUOutfitInstanced())
		{
			if (auto* Player = Cast<AProject_JPlayerCharacter>(Leader->GetOwner()))
				if (auto* Check = State->PlayerEligibility.Find(Player)) Check->bDirect = true;
		}
		if (!bPublished)
		{
			if (Policy == 3) ++Counts.ClipFallback;
			++Counts.Failed;
			State->Restore(Part, *Row);
		}
	}
	State->Submissions.Reset();
	if (Policy == 3)
	{
		for (const auto& Pair : State->PlayerEligibility)
		{
			if (!Pair.Value.bDirect || !Pair.Key.IsValid()) continue;
			auto* Leader = Cast<UProject_JBudgetedSkeletalMeshComponent>(Pair.Key->GetMesh());
			if (Leader && ProjectJ::Outfit::CanRepresentPlayer(*Pair.Key.Get(), *Leader)) State->AdvanceHeldBody(*Leader);
		}
	}
	for (auto It = State->Probes.CreateIterator(); It; ++It)
	{
		if (!It.Value()->bUsed) It.RemoveCurrent();
		else It.Value()->FinishFrame();
	}
	for (auto It = State->Batches.CreateIterator(); It; ++It)
	{
		auto& Group = It.Value();
		auto* Batch = Group.Mesh.Get();
		if (!Group.bRequested)
		{
			ProjectJ::Outfit::DestroyBatch(Group);
			It.RemoveCurrent();
			continue;
		}
		if (!Batch || !Group.bChanged) continue;
		Group.bChanged = false;
		if (auto* Runtime = Cast<UAnimRuntimeTransformProviderData>(Batch->GetTransformProvider()))
			Runtime->SubmitChanges();
		if (Batch->GetInstanceCount() > 0) Batch->MarkTransformProviderDirty();
	}
#endif
}

#if PROJECT_J_WITH_AMBIENT_MASS
static FAutoConsoleCommandWithWorld GProjectJPlayerGPUOutfitDump(TEXT("ProjectJ.Player.GPUOutfit.Dump"),
	TEXT("Report actual local outfit handoffs and GPU sequence tracks."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (auto* GPU = World ? World->GetSubsystem<UProject_JPlayerGPUOutfitSubsystem>() : nullptr) GPU->Dump();
	}));

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJPlayerGPUOutfitTest, "ProjectJ.Crowd.PlayerGPUOutfit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJPlayerGPUOutfitTest::RunTest(const FString&)
{
	using ProjectJ::Outfit::Remote;
	const FVector Camera[] = {FVector::ZeroVector};
	const FVector DetachedCamera[] = {FVector::ZeroVector, FVector(3300., 0., 0.)};
	TestFalse(TEXT("No camera"), Remote(FVector(4000., 0., 0.), {}, false));
	TestFalse(TEXT("Near local pawn despite detached view"), Remote(FVector(4000., 0., 0.), DetachedCamera, false));
	TestTrue(TEXT("Remote admission"), Remote(FVector(3000., 0., 0.), Camera, false));
	TestFalse(TEXT("Do not enter in hysteresis band"), Remote(FVector(1800., 0., 0.), Camera, false));
	TestTrue(TEXT("Keep existing instance in band"), Remote(FVector(1800., 0., 0.), Camera, true));
	TestFalse(TEXT("Camera cuts restore immediately"), Remote(FVector(200., 0., 0.), Camera, true));

	{
		const FTransform Bones[] = {FTransform(FVector(3., 1., 0.)), FTransform::Identity};
		uint8 Visible[] = {BVS_Visible, BVS_Visible};
		int32 Map[] = {1, 0, INDEX_NONE};
		const FMatrix44f Inverse[] = {FMatrix44f::Identity, FMatrix44f::Identity};
		const FBoneIndexType Active[] = {0, 1, 2};
		TBitArray<> Valid(true, 2);
		ProjectJ::Outfit::FPalette View{Bones, Visible, Map, Inverse, Active, &Valid};
		FCompressedBoneTransform Out[2]{};
		FMatrix44f ComponentSpace[2];
		FMatrix44f Expected[] = {FMatrix44f::Identity, FMatrix44f(Bones[0].ToMatrixWithScale())};
		TestTrue(TEXT("Follower order, virtual bones and exact bind palette"), View.Encode(Out, ComponentSpace, Expected));
		FMatrix44f Cached[2];
		ProjectJ::Outfit::FLeaderMatrices Shared(Cached);
		FCompressedBoneTransform SharedOut[2]{};
		TestTrue(TEXT("Shared leader matches the engine reference"), View.Encode(SharedOut, ComponentSpace, Expected, &Shared));
		TestTrue(TEXT("Packing is byte exact"), FMemory::Memcmp(Out, SharedOut, sizeof(Out)) == 0);
		Swap(Map[0], Map[1]);
		FMatrix44f Swapped[] = {Expected[1], Expected[0]};
		TestTrue(TEXT("Second follower maps the same cached transforms independently"), View.Encode(SharedOut, ComponentSpace, Swapped, &Shared));
		Swap(Map[0], Map[1]);
		ProjectJ::Outfit::FEncodeJob First{View};
		ProjectJ::Outfit::FEncodeGroup Group{0, 0, 2, 3};
		TestEqual(TEXT("Do not exceed sibling storage"), Group.CacheSize(First), 0);
		Group.TotalBones = 4;
		TestEqual(TEXT("Reuse exactly the saved workspace"), Group.CacheSize(First), 2);
		TestFalse(TEXT("Different bind matrices cannot share admission"), View.Encode(Out, ComponentSpace, Inverse));
		Visible[1] = BVS_HiddenByParent;
		TestFalse(TEXT("Hidden bone uses UE fallback"), View.Encode(Out, ComponentSpace));
		Visible[1] = BVS_Visible;
		Valid[0] = false;
		TestFalse(TEXT("Invalid pose uses UE fallback"), View.Encode(Out, ComponentSpace));
		View.bUseValidMask = false;
		TestTrue(TEXT("Inactive safe-index policy uses mapped bones"), View.Encode(Out, ComponentSpace, Expected));
		View.bUseValidMask = true;
		Valid[0] = true;
		Map[1] = INDEX_NONE;
		TestFalse(TEXT("Missing map uses UE fallback"), View.Encode(Out, ComponentSpace));
	}
	auto* Outfit = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Spellblade/Meshes/SK_Spellblade_upper.SK_Spellblade_upper"));
	auto* Montage = LoadObject<UAnimMontage>(nullptr, TEXT("/Game/Anim_Assets/Spellblade/Animations/Sword/Montage/Longblade/CombatRevision/AM_Spellblade_Longblade_BasicCut01.AM_Spellblade_Longblade_BasicCut01"));
	if (!TestNotNull(TEXT("Player armor"), Outfit) || !TestNotNull(TEXT("Attack montage"), Montage)
		|| Montage->SlotAnimTracks.IsEmpty() || Montage->SlotAnimTracks[0].AnimTrack.AnimSegments.IsEmpty()) return false;
	auto* Clip = Cast<UAnimSequence>(Montage->SlotAnimTracks[0].AnimTrack.AnimSegments[0].GetAnimReference().Get());
	if (!TestNotNull(TEXT("Attack clip"), Clip)) return false;
	const ProjectJ::Outfit::FKey Live{Outfit, nullptr, 0};
	const ProjectJ::Outfit::FKey Attack{Outfit, Clip, 0};
	const ProjectJ::Outfit::FKey Shadow{Outfit, nullptr, 1};
	TestFalse(TEXT("Attack and live poses have independent tracks"), Live == Attack);
	TestFalse(TEXT("Shadow variants do not alias"), Live == Shadow);

	// Exercise the same UE provider pool under NullRHI. Swapping an item
	// before the end-of-frame upload must not retain a track or stale instance.
	{
		const FReferenceSkeleton& Skeleton = Outfit->GetRefSkeleton();
		if (!TestTrue(TEXT("Real outfit has a root and child"), Skeleton.GetNum() >= 2 && Skeleton.GetParentIndex(1) == 0)) return false;
		const FTransform Bones[] = {FTransform(FVector(3., 1., 0.)), FTransform::Identity};
		uint8 Visible[] = {BVS_Visible, BVS_Visible};
		int32 Map[] = {0, INDEX_NONE};
		const FMatrix44f Inverse[] = {FMatrix44f::Identity, FMatrix44f::Identity};
		const FBoneIndexType Active[] = {0, 1};
		TBitArray<> Valid(true, 2);
		ProjectJ::Outfit::FPalette View{Bones, Visible, Map, Inverse, Active, &Valid, &Skeleton};
		FCompressedBoneTransform Out[2]{};
		FMatrix44f Work[2];
		const FMatrix44f Root(Bones[0].ToMatrixWithScale());
		FMatrix44f Expected[] = {Root, FMatrix44f(Skeleton.GetRefBonePose()[1].ToMatrixWithScale()) * Root};
		TestTrue(TEXT("Outfit-only bone inherits the mapped parent in component space"), View.Encode(Out, Work, Expected));
		Map[1] = 1;
		Valid[1] = false;
		TestTrue(TEXT("Invalid safe index uses the outfit reference transform"), View.Encode(Out, Work, Expected));
		Valid[1] = true;
		Visible[1] = BVS_HiddenByParent;
		Expected[1] = Root.ApplyScale(0.f);
		TestTrue(TEXT("Hidden child uses the unskinned parent with zero scale"), View.Encode(Out, Work, Expected));
		const FBoneIndexType Orphan[] = {1};
		View.Active = MakeArrayView(Orphan);
		TestFalse(TEXT("Missing parent cannot read uninitialized memory"), View.Encode(Out, Work));
	}
	auto* Batch = NewObject<UInstancedSkinnedMeshComponent>();
	Batch->SetSkinnedAssetAndUpdate(Outfit);
	auto* Runtime = UAnimRuntimeTransformProviderData::CreateAnimRuntimeTransformProviderData(Batch);
	if (!TestNotNull(TEXT("Outfit provider"), Runtime)) return false;
	Batch->SetTransformProvider(Runtime);
	FProjectJGPUOutfitState Fixture;
	Fixture.Scratch.Init(FMatrix44f::Identity, Outfit->GetRefBasesInvMatrix().Num());
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		ProjectJ::Outfit::FPart Row;
		Row.Batch = Batch;
		Row.Track = Runtime->AllocateTrack();
		TestTrue(TEXT("Publish live armor pose"), ProjectJ::Crowd::WriteCrowdMontagePose(*Runtime, Row.Track, Fixture.Scratch, true));
		Row.Instance = Batch->AddInstance(FTransform::Identity, Row.Track, true);
		TestTrue(TEXT("Live GPU instance id"), Row.Instance.IsValid());
		if (Pass > 0) Runtime->SubmitChanges();
		Fixture.Restore(nullptr, Row);
		Fixture.Restore(nullptr, Row);
		Runtime->SubmitChanges();
		TestEqual(TEXT("No stale armor instance"), Batch->GetInstanceCount(), 0);
		TestEqual(TEXT("No stale track ownership"), Row.Track, INDEX_NONE);
	}
	// Verify a real segment independently of the pose equality gate. A
	// successful track allocation alone does not count as a rendered clip.
	ProjectJ::Outfit::FClipProbe Probe;
	if (!TestTrue(TEXT("Retarget actual clip onto armor"), Probe.Sample(*Outfit, *Clip, .15f))) return false;
	const auto& LOD = Outfit->GetResourceForRendering()->LODRenderData[0];
	TSet<int32> Expected;
	for (const auto& Section : LOD.RenderSections)
		for (const int32 Bone : Section.BoneMap) Expected.Add(Bone);
	TestEqual(TEXT("Sample once per garment influence"), Probe.Samples.Num(), Expected.Num());
	for (const int32 Slot : Probe.Weighted)
		TestEqual(TEXT("Sampled section bone exactly once"), Expected.Remove(LOD.RequiredBones[Slot]), 1);
	TestTrue(TEXT("No garment influence omitted"), Expected.IsEmpty());
	const auto Reference = Probe.Samples;
	TestTrue(TEXT("Independent attack phase"), Probe.Sample(*Outfit, *Clip, .2f) && !Probe.bCacheHit);
	TestTrue(TEXT("Nonadjacent exact phase shared"), Probe.Sample(*Outfit, *Clip, .15f) && Probe.bCacheHit);
	TestEqual(TEXT("Same influence count"), Probe.Samples.Num(), Reference.Num());
	for (int32 I = 0; I < Reference.Num() && Probe.Samples.IsValidIndex(I); ++I)
		TestTrue(TEXT("Reused phase is exact"), Reference[I].Equals(Probe.Samples[I], 0.));
	TestEqual(TEXT("Max history for small parts"), Probe.PhaseCapacity(1), 31);
	TestEqual(TEXT("Large part history stays bounded"), Probe.PhaseCapacity(512), 3);
	TestEqual(TEXT("No history beyond the influence limit"), Probe.PhaseCapacity(513), 0);
	const int32 Capacity = Probe.PhaseCapacity(Probe.Weighted.Num());
	TestTrue(TEXT("Transform budget"), Capacity * Probe.Weighted.Num() <= 1536);
	Probe.FinishFrame();
	const float Step = Clip->GetPlayLength() / (Capacity + 4);
	for (int32 Index = 1; Index <= Capacity + 1; ++Index)
		TestTrue(TEXT("Unique phase"), Probe.Sample(*Outfit, *Clip, Step * Index) && !Probe.bCacheHit);
	TestEqual(TEXT("No excess slots"), Probe.Filled, Capacity);
	TestTrue(TEXT("First phase still resident"), Probe.Sample(*Outfit, *Clip, Step) && Probe.bCacheHit);
	TestTrue(TEXT("Almost equal phase is distinct"), Probe.Sample(*Outfit, *Clip, Step + 1.e-6f) && !Probe.bCacheHit);
	TestTrue(TEXT("Evicted exact phase decodes again"), Probe.Sample(*Outfit, *Clip, Step * (Capacity + 1)) && !Probe.bCacheHit);
	Probe.FailedTrials = Probe.MaxFailedTrials;
	TestFalse(TEXT("A rejected mesh cannot monopolize new phase probes"), Probe.MayTry(false));
	TestTrue(TEXT("An existing clip must still validate its pose"), Probe.MayTry(true));
	Probe.FinishFrame();
	TestTrue(TEXT("Admission recovers on the next frame"), Probe.MayTry(false) && !Probe.Sequence && !Probe.bUsed);
	TestTrue(TEXT("Never reuse the previous frame"), Probe.Sample(*Outfit, *Clip, .15f) && !Probe.bCacheHit);
	const FTransform Root = Probe.Samples[0];
	TestTrue(TEXT("Unchanged pose"), ProjectJ::Outfit::WithinPoseTolerance(Root, Root));
	{
		const FTransform Bone(FRotator(0., 15., 0.), FVector(3., 12., 67.));
		const FTransform Shift(FRotator(0., .3, 0.), FVector(.1, 0., .1));
		FTransform Offset;
		TestTrue(TEXT("One common rigid offset"), ProjectJ::Outfit::RigidOffset(Bone, Bone * Shift, Offset));
		const FTransform Other(FRotator(5., 12., 3.), FVector(10., 18., 88.));
		TestTrue(TEXT("Second influence still agrees"), ProjectJ::Outfit::WithinPoseTolerance(Other * Offset, Other * Shift));
		TestFalse(TEXT("Independent bone motion cannot share the offset"), ProjectJ::Outfit::WithinPoseTolerance(Other * Offset, Other));
		TestFalse(TEXT("Offsets cannot compensate scaling"), ProjectJ::Outfit::RigidOffset(Bone, FTransform(FQuat::Identity, FVector::ZeroVector, FVector(1., 2., 1.)), Offset));
	}
	FTransform Moved = Root;
	Moved.AddToTranslation(FVector(0., 0., .11));
	TestFalse(TEXT("Retarget correction requires live pose"), ProjectJ::Outfit::WithinPoseTolerance(Root, Moved));
	auto* Sequence = ProjectJ::Outfit::BuildSequenceProvider(*Batch, *Clip);
	if (!TestNotNull(TEXT("Equipped item accepts the montage segment"), Sequence)) return false;
	Batch->SetTransformProvider(Sequence);
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		ProjectJ::Outfit::FPart Row;
		Row.Batch = Batch;
		Row.Track = Sequence->AllocateTrack();
		if (!TestTrue(TEXT("Track allocated"), Row.Track != INDEX_NONE)) return false;
		FAnimSequenceTrackManualData Data;
		Data.SequenceIndex = 0;
		Data.Position = Clip->GetPlayLength() * .25f;
		Data.LoopMode = EAnimSequenceTrackLoopMode::Clamp;
		TestTrue(TEXT("Sample attack segment"), Sequence->SetManualData(Row.Track, 0, Data));
		Row.Instance = Batch->AddInstance(FTransform::Identity, Row.Track, true);
		TestTrue(TEXT("Sequence instance"), Row.Instance.IsValid());
		Row.SubmittedTime = Data.Position;
		ProjectJ::Outfit::FBatch Group;
		ProjectJ::Outfit::FPart Other;
		Other.Track = Sequence->AllocateTrack();
		TestTrue(TEXT("Second part starts on same phase"), Sequence->SetManualData(Other.Track, 0, Data));
		Other.SubmittedTime = Data.Position;
		const FProjectJGPUOutfitState::FTarget Both[] = {{Sequence, &Row, &Group}, {Sequence, &Other, &Group}};
		const float Next = Clip->GetPlayLength() * .5f;
		TestTrue(TEXT("All tracks advance on one clock"), Fixture.AdvanceTogether(Both, Next));
		TestTrue(TEXT("One presentation decision"), Group.bChanged && Row.SubmittedTime == Next && Other.SubmittedTime == Next);
		Group.bChanged = false;
		TestTrue(TEXT("Remove one part before next publish"), Sequence->DeallocateTrack(Other.Track));
		TestFalse(TEXT("Stale second track cancels whole update"), Fixture.AdvanceTogether(Both, Data.Position));
		TestTrue(TEXT("Failed handoff preserves prior clock"), !Group.bChanged && Row.SubmittedTime == Next);
		const int32 ReleasedTrack = Row.Track;
		Fixture.Restore(nullptr, Row);
		TestEqual(TEXT("Restore sequence instance"), Batch->GetInstanceCount(), 0);
		// Provider capacity survives a release. Only active slots may be written.
		TestFalse(TEXT("Released slot rejects writes"), Sequence->SetManualPosition(ReleasedTrack, 0, 0.f));
		TestFalse(TEXT("Released slot cannot be freed twice"), Sequence->DeallocateTrack(ReleasedTrack));
	}
	return true;
}
#endif
#endif
