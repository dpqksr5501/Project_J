#include "Components/Project_JAvatarAppearanceComponent.h"

#include "Components/Project_JEquipmentRuntimeComponent.h"
#include "Components/Project_JModularMeshComponent.h"
#include "Equipment/Project_JEquipmentItemDefinition.h"
#include "System/Project_JVisualAssetSubsystem.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Movement/Project_JMovementQueries.h"
#include "GameFramework/Pawn.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"
#include "Misc/App.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJAppearance, Log, All);

UProject_JAvatarAppearanceComponent::UProject_JAvatarAppearanceComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void UProject_JAvatarAppearanceComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	FDoRepLifetimeParams RequestedParams;
	RequestedParams.bIsPushBased = true;
	DOREPLIFETIME_WITH_PARAMS_FAST(UProject_JAvatarAppearanceComponent, Requested, RequestedParams);
}

bool UProject_JAvatarAppearanceComponent::Validate(const FProject_JAppearanceSnapshot& Snapshot) const
{
	// Bound both the wire data and the fanout of one application. Ownership,
	// entitlement and persistence are validated by the caller on the authority.
	if (Snapshot.Styles.Num() > 16 || Snapshot.Colors.Num() > 16 || Snapshot.Shapes.Num() > 32) return false;
	TSet<FName> Groups, Parts, Channels;
	TArray<const FProject_JAppearanceTint*, TInlineAllocator<16>> ActiveTints;
	for (FName Id : Snapshot.Styles)
	{
		const auto* Style = Styles.Find(Id);
		if (Id.IsNone() || !Style || Style->Group.IsNone() || Groups.Contains(Style->Group)) return false;
		Groups.Add(Style->Group);
		for (const auto& Part : Style->Parts)
		{
			if (Part.Part.IsNone() || Part.Part == TEXT("Body") || Part.Mesh.IsNull() || Parts.Contains(Part.Part)) return false;
			Parts.Add(Part.Part);
		}
		for (FName Region : Style->CoveredRegions)
			if (Region.IsNone() || !Regions.Contains(Region)) return false;
	}
	if (Parts.Num() > 16) return false;
	for (const auto& Entry : Snapshot.Colors)
	{
		const auto* Tint = Tints.Find(Entry.Key);
		if (!Tint || Entry.Key.IsNone() || Tint->Part.IsNone() || Tint->MaterialSlot.IsNone() ||
			Tint->VectorParameter.IsNone() || Channels.Contains(Entry.Key)) return false;
		if (ActiveTints.ContainsByPredicate([Tint](const auto* Other)
			{
				return Other->Part == Tint->Part && Other->MaterialSlot == Tint->MaterialSlot &&
					Other->VectorParameter == Tint->VectorParameter;
			})) return false;
		ActiveTints.Add(Tint);
		Channels.Add(Entry.Key);
	}
	Channels.Reset();
	for (const auto& Entry : Snapshot.Shapes)
	{
		const auto* Shape = Shapes.Find(Entry.Key);
		if (!Shape || Entry.Key.IsNone() || Shape->Morph.IsNone() || Channels.Contains(Shape->Morph) ||
			!FMath::IsFinite(Shape->Minimum) || !FMath::IsFinite(Shape->Maximum) ||
			Shape->Minimum > Shape->Maximum || Shape->Minimum < -1.f || Shape->Maximum > 1.f) return false;
		Channels.Add(Shape->Morph);
	}
	return true;
}

bool UProject_JAvatarAppearanceComponent::SetAppearance(const FProject_JAppearanceSelection& Selection)
{
	if (!IsValid(GetOwner()) || !GetOwner()->HasAuthority() || GetOwner()->IsActorBeingDestroyed()) return false;
	FProject_JAppearanceSnapshot Next;
	Next.Styles = Selection.Styles;
	for (const auto& It : Selection.Colors)
	{
		auto& Entry = Next.Colors.AddDefaulted_GetRef();
		Entry.Key = It.Key;
		Entry.Color = It.Value;
	}
	for (const auto& It : Selection.Shapes)
	{
		auto& Entry = Next.Shapes.AddDefaulted_GetRef();
		Entry.Key = It.Key;
		Entry.Value = It.Value;
	}
	if (!Validate(Next)) return false;
	// Stable wire order. Blueprint maps may enumerate in different orders after editing.
	Next.Styles.Sort(FNameLexicalLess());
	auto Ordered = [](const auto& A, const auto& B) { return A.Key.LexicalLess(B.Key); };
	Next.Colors.Sort(Ordered);
	Next.Shapes.Sort(Ordered);
	GetOwner()->FlushNetDormancy();
	Requested = MoveTemp(Next);
	MARK_PROPERTY_DIRTY_FROM_NAME(UProject_JAvatarAppearanceComponent, Requested, this);
	RefreshAppearance();
	return true;
}

FProject_JAppearanceSelection UProject_JAvatarAppearanceComponent::GetAppearance() const
{
	FProject_JAppearanceSelection Result;
	Result.Styles = Requested.Styles;
	for (const auto& Entry : Requested.Colors) Result.Colors.Add(Entry.Key, Entry.Color);
	for (const auto& Entry : Requested.Shapes) Result.Shapes.Add(Entry.Key, Entry.Value);
	return Result;
}

void UProject_JAvatarAppearanceComponent::BeginPlay()
{
	Super::BeginPlay();
	bActive = GetOwner()->GetNetMode()!=NM_DedicatedServer && FApp::CanEverRender();
	RefreshAppearance();
}

void UProject_JAvatarAppearanceComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	Stop();
	Super::EndPlay(Reason);
}

void UProject_JAvatarAppearanceComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	Stop();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void UProject_JAvatarAppearanceComponent::Stop()
{
	bActive = false;
	bRefreshPending = false;
	Cancel();
	if (IsValid(GetOwner()) && !GetOwner()->IsActorBeingDestroyed() && GetWorld() && !GetWorld()->bIsTearingDown)
	{
		RestoreDetails();
		RestoreParts();
	}
	InstalledParts.Reset();
	Materials.Reset();
	Morphs.Reset();
	Hidden.Reset();
	Applied = {};
}

void UProject_JAvatarAppearanceComponent::Cancel()
{
	++Generation;
	Waiting = 0;
	auto Leases = MoveTemp(Tokens);
	if (auto* Assets = Service.Get())
		for (const uint64 Token : Leases) Assets->Release(Token);
	Service.Reset();
}

USkeletalMeshComponent* UProject_JAvatarAppearanceComponent::ResolvePart(FName Key) const
{
	if (Key.IsNone() || !IsValid(GetOwner())) return nullptr;
	// Stable styling key for the animated body. Whole-part swaps are
	// intentionally restricted to modular pieces by the wardrobe transaction.
	if (Key == TEXT("Body"))
	{
		auto* Source = Project_J::Movement::FindPoseSource(Cast<APawn>(GetOwner()));
		return IsValid(Source) && Source->IsRegistered() && !Source->IsBeingDestroyed() ? Source : nullptr;
	}
	USkeletalMeshComponent* Result = nullptr;
	for (auto* Part : TInlineComponentArray<USkeletalMeshComponent*>(GetOwner()))
	{
		if (!IsValid(Part) || !Part->IsRegistered() || Part->IsBeingDestroyed() ||
			(Part->GetFName() != Key && !Part->ComponentHasTag(Key))) continue;
		if (Result) return nullptr;
		Result = Part;
	}
	return Result;
}

void UProject_JAvatarAppearanceComponent::RefreshAppearance()
{
	if (!bActive || !IsValid(GetOwner()) || !GetWorld() || GetWorld()->bIsTearingDown) return;
	if (bUpdating) { bRefreshPending = true; return; }
	Cancel();
	if (!Validate(Requested)) return;
	TArray<FSoftObjectPath> Paths;
	for (FName Id : Requested.Styles)
		for (const auto& Part : Styles.FindChecked(Id).Parts) Paths.AddUnique(Part.Mesh.ToSoftObjectPath());
	const uint64 Revision = Generation;
	if (Paths.IsEmpty()) { Commit(Revision); return; }
	auto* Assets = GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>();
	if (!Assets) return;
	Service = Assets;
	Waiting = Paths.Num();
	for (const FSoftObjectPath& Path : Paths)
	{
		const uint64 Token = Assets->Request(this, Path, [Weak = TWeakObjectPtr<UProject_JAvatarAppearanceComponent>(this), Revision](UObject* Asset)
		{
			auto* Self = Weak.Get();
			if (!Self || Self->Generation != Revision || !Self->bActive) return;
			if (!IsValid(Cast<USkeletalMesh>(Asset)))
			{
				UE_LOG(LogProjectJAppearance, Warning, TEXT("Appearance asset failed. Keeping the last complete outfit."));
				Self->Cancel();
				return;
			}
			if (--Self->Waiting == 0) Self->Commit(Revision);
		});
		if (!Token)
		{
			Cancel();
			UE_LOG(LogProjectJAppearance, Warning, TEXT("Appearance request rejected. Keeping the last complete outfit."));
			return;
		}
		Tokens.Add(Token);
	}
}

namespace
{
// A common USkeleton can contain a superset of the actual mesh bones.
// Same names alone do not prove the local bind transforms are compatible.
bool CanReplaceFollower(UProject_JModularMeshComponent& Part, USkeletalMesh* Mesh)
{
	auto* Source = Cast<USkeletalMeshComponent>(Part.LeaderPoseComponent.Get());
	if (!Mesh || !IsValid(Source) || !Source->IsRegistered() || Source->GetOwner()!=Part.GetOwner() ||
		Part.GetAttachParent()!=Source || !Part.bFollowAttachParentPose || Part.IsGPUOutfitInstanced() ||
		!Part.ClientPresentationMesh.IsNull() || Part.GetAnimClass() ||
		Part.HasRemotePresentationVariant() || Part.IsSimulatingPhysics() || !Part.GetSkeletalMeshAsset() ||
		Part.GetSkeletalMeshAsset()->GetPostProcessAnimBlueprint() ||
		Part.GetSkeletalMeshAsset()->HasActiveClothingAssets() || Mesh->HasActiveClothingAssets() ||
		Mesh->GetPostProcessAnimBlueprint() ||
		!UProject_JModularMeshComponent::CanShareLeaderPose(Source->GetSkeletalMeshAsset(), Mesh)) return false;
	const FReferenceSkeleton& From = Source->GetSkeletalMeshAsset()->GetRefSkeleton();
	const FReferenceSkeleton& To = Mesh->GetRefSkeleton();
	for (int32 I=0; I<To.GetRawBoneNum(); ++I)
	{
		const int32 J = From.FindRawBoneIndex(To.GetBoneName(I));
		if (J == INDEX_NONE || !From.GetRawRefBonePose()[J].Equals(To.GetRawRefBonePose()[I], 0.001f)) return false;
	}
	return true;
}
}

void UProject_JAvatarAppearanceComponent::Commit(uint64 Revision)
{
	if (!bActive || Generation != Revision || !IsValid(GetOwner()) || GetOwner()->IsActorBeingDestroyed()) return;
	// Validate the complete batch before changing any part. Distinct tags can
	// resolve to the same part. Do not let map order pick a winner.
	TArray<FProject_JAppearanceMeshOverride> Next;
	TSet<UProject_JModularMeshComponent*> Used;
	for (FName Id : Requested.Styles)
	{
		for (const auto& Change : Styles.FindChecked(Id).Parts)
		{
			auto* Part = Cast<UProject_JModularMeshComponent>(ResolvePart(Change.Part));
			auto* Mesh = Change.Mesh.Get();
			if (!Part || Used.Contains(Part) || !CanReplaceFollower(*Part, Mesh))
			{
				UE_LOG(LogProjectJAppearance, Warning, TEXT("Unsupported appearance target %s. Keeping previous outfit."), *Change.Part.ToString());
				Cancel();
				return;
			}
			Used.Add(Part);
			auto& Entry = Next.AddDefaulted_GetRef();
			Entry.Component = Part;
			Entry.Installed = Mesh;
			Entry.Original = Part->GetSkeletalMeshAsset();
			for (const auto& Old : InstalledParts)
				if (Old.Component == Part && Old.Installed == Entry.Original) Entry.Original = Old.Original;
		}
	}
	{
		TGuardValue<bool> Mutating(bUpdating, true);
		RestoreDetails();
		InstalledParts.RemoveAll([&](const auto& Old) { return Used.Contains(Old.Component.Get()); });
		RestoreParts();
		InstalledParts = MoveTemp(Next);
		Applied = Requested;
		// The registered component holds the new asset after SetSkeletalMesh.
		const uint64 Applying = Generation;
		const int32 Count = InstalledParts.Num();
		for (int32 Index=0; Index<Count; ++Index)
		{
			if (!bActive || Generation != Applying) return;
			const auto Entry = InstalledParts[Index];
			auto* Part = Entry.Component.Get();
			if (Part && Part->GetSkeletalMeshAsset() != Entry.Installed) Part->SetSkeletalMesh(Entry.Installed, false);
		}
		Cancel();
	}
	if (bRefreshPending) { bRefreshPending = false; RefreshAppearance(); }
	else RefreshEquipment();
}

void UProject_JAvatarAppearanceComponent::RestoreParts()
{
	auto Old = MoveTemp(InstalledParts);
	for (const auto& Entry : Old)
	{
		auto* Part = Entry.Component.Get();
		if (Part && !Part->IsBeingDestroyed() && Part->GetSkeletalMeshAsset()==Entry.Installed && Entry.Original!=Entry.Installed)
			Part->SetSkeletalMesh(Entry.Original, false);
	}
}

void UProject_JAvatarAppearanceComponent::RestoreDetails()
{
	for (const auto& Entry : Hidden)
	{
		auto* Part = Entry.Part.Get();
		if (!Part || Part->IsBeingDestroyed()) continue;
		if (Entry.Slot==INDEX_NONE)
		{
			if (Part->bHiddenInGame) Part->SetHiddenInGame(false, false);
		}
		else if (Entry.Mesh.IsValid() && Part->GetSkeletalMeshAsset()==Entry.Mesh.Get())
			Part->ShowMaterialSection(Entry.Slot, INDEX_NONE, true, Entry.LOD);
	}
	Hidden.Reset();
	for (const auto& Entry : Materials)
	{
		auto* Part = Entry.Component.Get();
		if (Part && !Part->IsBeingDestroyed() && Part->GetMaterial(Entry.Slot)==Entry.Installed)
			Part->SetMaterial(Entry.Slot, Entry.Previous);
	}
	Materials.Reset();
	for (const auto& Entry : Morphs)
	{
		auto* Part = Entry.Part.Get();
		if (Part && !Part->IsBeingDestroyed() && Part->GetSkeletalMeshAsset()==Entry.Mesh.Get() &&
			Part->GetMorphTarget(Entry.Key)==Entry.After) Part->SetMorphTarget(Entry.Key, Entry.Before);
	}
	Morphs.Reset();
}

void UProject_JAvatarAppearanceComponent::RefreshEquipment()
{
	if (!bActive || bUpdating || !IsValid(GetOwner()) || GetOwner()->IsActorBeingDestroyed()) return;
	{
		TGuardValue<bool> Mutating(bUpdating, true);
		// An equipment refresh changes coverage and morph recipients. Keep the
	// character's own tint instances when their mesh and slot are still current.
	TArray<FProject_JAppearanceMaterialOverride> Retained;
	for (const auto& Entry : Materials)
	{
		auto* Part = Entry.Component.Get();
		if (Part && !Part->IsBeingDestroyed() && Entry.Mesh.IsValid() && Part->GetSkeletalMeshAsset()==Entry.Mesh.Get() &&
			Part->GetMaterial(Entry.Slot)==Entry.Installed) Retained.Add(Entry);
	}
	Materials.RemoveAll([&](const auto& Entry)
	{
		return Retained.ContainsByPredicate([&](const auto& Keep){return Entry.Installed==Keep.Installed;});
	});
	RestoreDetails();
	Materials = MoveTemp(Retained);
	TSet<FName> Covered;
	for (FName Id : Applied.Styles)
		if (const auto* Style = Styles.Find(Id)) Covered.Append(Style->CoveredRegions);
	// Only a successfully registered item owns coverage. Pending/failed loads
	// leave the previous body intact. Two slots may cover the same region.
	if (const auto* Runtime = GetOwner()->FindComponentByClass<UProject_JEquipmentRuntimeComponent>())
	{
		for (const auto& Row : Runtime->RuntimeItems)
		{
			const auto& Item = Row.Value;
			if (IsValid(Item.SpawnedMesh) && Item.SpawnedMesh->IsRegistered() && IsValid(Item.ItemDef))
				Covered.Append(Item.ItemDef->CoveredAppearanceRegions);
		}
	}
	for (FName Key : Covered)
	{
		const auto* Region = Regions.Find(Key);
		auto* Part = Region ? ResolvePart(Region->Part) : nullptr;
		auto* Mesh = Part ? Part->GetSkeletalMeshAsset() : nullptr;
		const auto* Modular = Cast<UProject_JModularMeshComponent>(Part);
		if (!Mesh || Part->bHiddenInGame || Part->IsSimulatingPhysics() || Mesh->HasActiveClothingAssets() ||
			(Modular && Modular->IsGPUOutfitInstanced())) continue;
		if (Region->MaterialSlot.IsNone())
		{
			// Never hide a pose producer, child transforms, or a simulation.
			if (!Part->LeaderPoseComponent.IsValid() || Part->GetFollowerPoseComponents().Num()) continue;
			Hidden.Add({Part, Mesh, INDEX_NONE, INDEX_NONE});
			Part->SetHiddenInGame(true, false);
			continue;
		}
		const int32 Slot = Part->GetMaterialIndex(Region->MaterialSlot);
		if (Slot == INDEX_NONE) continue;
		// Material slots, not section ordinals, are the stable identity across LODs.
		// Pass INDEX_NONE since the material index is already resolved.
		for (int32 LOD = 0; LOD < Mesh->GetLODNum(); ++LOD)
		{
			if (!Part->IsMaterialSectionShown(Slot, LOD)) continue;
			Part->ShowMaterialSection(Slot, INDEX_NONE, false, LOD);
			Hidden.Add({Part, Mesh, Slot, LOD});
		}
	}
	for (const auto& Entry : Applied.Colors)
	{
		const auto* Binding = Tints.Find(Entry.Key);
		auto* Part = Binding ? ResolvePart(Binding->Part) : nullptr;
		if (!Part || !Part->GetSkeletalMeshAsset()) continue;
		const int32 Slot = Part->GetMaterialIndex(Binding->MaterialSlot);
		auto* Base = Slot != INDEX_NONE ? Part->GetMaterial(Slot) : nullptr;
		FLinearColor Original;
		if (!Base || !Base->GetVectorParameterValue(FMaterialParameterInfo(Binding->VectorParameter), Original)) continue;
		auto* Owned = Materials.FindByPredicate([Part,Slot](const auto& E){return E.Component==Part && E.Slot==Slot;});
		if (!Owned)
		{
			auto* MID = UMaterialInstanceDynamic::Create(Base, this);
			if (!MID) continue;
			Owned = &Materials.AddDefaulted_GetRef();
			Owned->Component = Part;
			Owned->Mesh = Part->GetSkeletalMeshAsset();
			Owned->Slot = Slot;
			Owned->Previous = Part->OverrideMaterials.IsValidIndex(Slot) ? Part->OverrideMaterials[Slot].Get() : nullptr;
			Owned->Installed = MID;
			Part->SetMaterial(Slot, MID);
		}
		Owned->Installed->SetVectorParameterValue(Binding->VectorParameter, FLinearColor::FromSRGBColor(Entry.Color));
	}
	if (!Applied.Shapes.IsEmpty())
	{
		TInlineComponentArray<USkeletalMeshComponent*> Parts(GetOwner());
		for (const auto& Entry : Applied.Shapes)
		{
			const auto* Binding = Shapes.Find(Entry.Key);
			if (!Binding) continue;
			const float Value = FMath::Lerp(Binding->Minimum, Binding->Maximum, Entry.Value / 255.f);
			for (auto* Part : Parts)
			{
				auto* Mesh = IsValid(Part) && Part->IsRegistered() ? Part->GetSkeletalMeshAsset() : nullptr;
				if (!Mesh || !Mesh->FindMorphTarget(Binding->Morph)) continue;
				Morphs.Add({Part, Mesh, Binding->Morph, Part->GetMorphTarget(Binding->Morph), Value});
				Part->SetMorphTarget(Binding->Morph, Value);
			}
		}
	}
	}
	if (bRefreshPending)
	{
		bRefreshPending = false;
		RefreshAppearance();
	}
}
