#include "Testing/Project_JRenderedCrowdFixture.h"

#include "Components/Project_JModularMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Project_JPlayerCharacter.h"
#if WITH_EDITOR
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalMeshMerge.h"
#endif

void UProject_JRenderedCrowdFixture::ReleaseObserverOutfits()
{
	auto Proxies = MoveTemp(MergedOutfits);
	auto Originals = MoveTemp(ConcealedOutfitParts);
	for (const auto& Item : Proxies)
		if (auto* Mesh = Item.Get()) Mesh->DestroyComponent();
	for (const auto& Item : Originals)
		if (auto* Mesh = Item.Get()) Mesh->SetVisibility(true, false);
}

bool UProject_JRenderedCrowdFixture::MergeObserverOutfits(const TArray<AProject_JPlayerCharacter*>& Actors)
{
#if WITH_EDITOR
	// One static outfit cohort in this observer only. Never merge on an equip
	// callback, in combat, or from a cooked mesh without resident CPU buffers.
	if (!MergedOutfits.IsEmpty() || Actors.Num() < 2) return false;
	const double MergeStart = FPlatformTime::Seconds();
	TArray<USkeletalMesh*> Sources;
	TArray<USkeletalMeshComponent*> Followers;
	auto* Leader = Actors[1]->GetMesh()->GetSkeletalMeshAsset();
	if (!Leader || !Leader->GetSkeleton()) return false;
	for (int32 ActorIndex = 1; ActorIndex < Actors.Num(); ++ActorIndex)
	{
		auto* Actor = Actors[ActorIndex];
		auto* Parent = Actor->GetMesh();
		if (Actor->GetLocalRole() != ROLE_SimulatedProxy || Parent->GetSkeletalMeshAsset() != Leader) return false;
		TInlineComponentArray<UProject_JModularMeshComponent*> Parts(Actor);
		Parts.Sort([](const auto& A, const auto& B) { return A.GetFName().LexicalLess(B.GetFName()); });
		int32 Slot = 0;
		for (auto* Part : Parts)
		{
			auto* Asset = Part->GetSkeletalMeshAsset();
			if (!Asset || !Part->IsRegistered() || !Part->IsVisible() || Part->bHiddenInGame ||
				Part->GetAttachParent() != Parent || Part->LeaderPoseComponent.Get() != Parent ||
				!Part->GetRelativeTransform().Equals(FTransform::Identity) || !Part->GetAttachSocketName().IsNone() ||
				Part->GetAnimInstance() || Part->GetPostProcessInstance() || Part->GetOverlayMaterial() ||
				Asset->IsCompiling() || Asset->GetSkeleton() != Leader->GetSkeleton() || Asset->GetPhysicsAsset() ||
				!Asset->GetMorphTargets().IsEmpty() || !Asset->GetMeshClothingAssets().IsEmpty() ||
				!Asset->GetMeshOnlySocketList().IsEmpty() || Asset->GetPostProcessAnimBlueprint() ||
				Part->GetNumOverrideMaterials() || !Part->GetAttachChildren().IsEmpty()) continue;
			// FSkeletalMeshMerge takes the minimum source LOD count. Multi-LOD
			// body and clothing must keep their own authored switch distances.
			if (Asset->GetLODNum() != 1) continue;
			if (ActorIndex == 1) Sources.Add(Asset);
			if (!Sources.IsValidIndex(Slot) || Sources[Slot++] != Asset) return false;
			Followers.Add(Part);
		}
		if (Slot != Sources.Num() || Slot < 2)
		{
			UE_LOG(LogTemp, Display, TEXT("OUTFIT_REJECT actor=%d eligible=%d total=%d"), ActorIndex, Slot, Parts.Num());
			return false;
		}
	}

	// Equal bone counts and a shared USkeleton do not imply equal reference
	// transforms. Pick the largest group compatible with its first source.
	// Compare the unique recipe once, never once per actor or per frame.
	auto Compatible = [](const USkeletalMesh* First, const USkeletalMesh* Other)
	{
		const auto& Ref = First->GetRefSkeleton();
		const auto& Skeleton = Other->GetRefSkeleton();
		if (Skeleton.GetRawBoneNum() != Ref.GetRawBoneNum()) return false;
		for (int32 Bone = 0; Bone < Ref.GetRawBoneNum(); ++Bone)
			if (Skeleton.GetBoneName(Bone) != Ref.GetBoneName(Bone) || Skeleton.GetParentIndex(Bone) != Ref.GetParentIndex(Bone) ||
				!Skeleton.GetRefBonePose()[Bone].Equals(Ref.GetRefBonePose()[Bone])) return false;
		return true;
	};
	TArray<USkeletalMesh*> Best;
	for (auto* Candidate : Sources)
	{
		TArray<USkeletalMesh*> Group{Candidate};
		for (auto* Asset : Sources)
			if (Asset != Candidate && Compatible(Candidate, Asset)) Group.Add(Asset);
		if (Group.Num() > Best.Num()) Best = MoveTemp(Group);
	}
	if (Best.Num() < 2) return false;
	Followers.RemoveAll([&](const auto* Part){ return !Best.Contains(Part->GetSkeletalMeshAsset()); });
	if (Followers.Num() != Best.Num() * (Actors.Num() - 1)) return false;
	UE_LOG(LogTemp, Display, TEXT("OUTFIT_COHORT actors=%d parts=%d compatible=%d"), Actors.Num() - 1, Sources.Num(), Best.Num());
	Sources = MoveTemp(Best);
	const int32 Levels = Sources[0]->GetLODNum();
	if (Levels <= 0) return false;
	TArray<int64> Triangles;
	Triangles.SetNumZeroed(Levels);
	int32 SectionsBefore = 0;
	for (auto* Asset : Sources)
	{
		const FSkeletalMeshRenderData* Render = Asset->GetResourceForRendering();
		UE_LOG(LogTemp, Display, TEXT("OUTFIT_SOURCE mesh=%s lod=%d"), *Asset->GetName(), Asset->GetLODNum());
		if (!Render || Render->LODRenderData.Num() != Levels || Asset->GetLODNum() != Levels) return false;
		for (int32 Level = 0; Level < Levels; ++Level)
		{
			const auto& LOD = Render->LODRenderData[Level];
			if (!LOD.GetNumVertices() || !LOD.GetNumTexCoords() || LOD.GetNumTexCoords() > 4) return false;
			if (Level == 0) SectionsBefore += LOD.RenderSections.Num();
			for (const auto& Section : LOD.RenderSections)
			{
				if (Section.bDisabled || !Asset->GetMaterials().IsValidIndex(Section.MaterialIndex)) return false;
				Triangles[Level] += Section.NumTriangles;
			}
		}
	}
	const TStrongObjectPtr<USkeletalMesh> OutputMesh(NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient));
	OutputMesh->SetSkeleton(Leader->GetSkeleton());
	const TArray<FSkelMeshMergeSectionMapping> DefaultSections;
	FSkeletalMeshMerge Builder(OutputMesh.Get(), Sources, DefaultSections, 0);
	if (!Builder.DoMerge()) return false;
	const auto* Merged = OutputMesh->GetResourceForRendering();
	if (!Merged || Merged->LODRenderData.Num() != Levels) return false;
	for (int32 Level = 0; Level < Levels; ++Level)
	{
		int64 Actual = 0;
		for (const auto& Section : Merged->LODRenderData[Level].RenderSections)
			Actual += Section.NumTriangles;
		if (!Actual || Actual != Triangles[Level]) return false;
	}
	const double Built = FPlatformTime::Seconds();
	for (int32 ActorIndex = 1; ActorIndex < Actors.Num(); ++ActorIndex)
	{
		auto* Actor = Actors[ActorIndex];
		auto* Parent = Actor->GetMesh();
		auto* Proxy = NewObject<USkeletalMeshComponent>(Actor, NAME_None, RF_Transient);
		MergedOutfits.Add(Proxy);
		Proxy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Proxy->SetCanEverAffectNavigation(false);
		Proxy->SetupAttachment(Parent);
		Proxy->SetSkeletalMesh(OutputMesh.Get());
		Proxy->SetLeaderPoseComponent(Parent);
		Proxy->RegisterComponent();
		if (!Proxy->IsRegistered() || Proxy->LeaderPoseComponent.Get() != Parent) return false;
	}
	for (auto* Part : Followers)
	{
		ConcealedOutfitParts.Add(Part);
		Part->SetVisibility(false, false);
	}
	UE_LOG(LogTemp, Display, TEXT("OUTFIT_MERGE actors=%d sources=%d levels=%d triangles0=%lld sections0=%d->%d build_ms=%.3f bind_ms=%.3f"),
		MergedOutfits.Num(), Sources.Num(), Levels, Triangles[0], SectionsBefore, Merged->LODRenderData[0].RenderSections.Num(),
		(Built - MergeStart) * 1000., (FPlatformTime::Seconds() - Built) * 1000.);
	return true;
#else
	return false;
#endif
}
