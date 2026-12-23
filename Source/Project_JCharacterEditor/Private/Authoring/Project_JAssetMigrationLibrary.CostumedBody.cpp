#include "Authoring/Project_JAssetMigrationLibrary.h"
#include "Animation/Project_JPlayerLocomotionLibrary.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AnimationRuntime.h"
#include "AssetCompilingManager.h"
#include "Editor.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/SkeletalMesh.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "LODUtilities.h"
#include "MeshDescription.h"
#include "MeshElementRemappings.h"
#include "SkeletalMeshAttributes.h"
#include "SkeletalMeshOperations.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "Rendering/SkeletalMeshRenderData.h"

bool UProject_JAssetMigrationLibrary::ReplaceMotionTracks(UAnimSequence* Sequence, USkeletalMesh* Preview,
    const TArray<FName>& Bones, const TArray<float>& Keys)
{
    if ((GEditor && GEditor->PlayWorld) || !Sequence || !Preview || !Sequence->GetDataModel() ||
        !Sequence->GetSkeleton() || Sequence->GetSkeleton() != Preview->GetSkeleton() || Bones.IsEmpty()) return false;
    const auto& Ref = Preview->GetRefSkeleton();
    const int32 Frames = Sequence->GetDataModel()->GetNumberOfKeys();
    if (Frames < 2 || int64(Frames)*Bones.Num()*7 != Keys.Num() || Bones[0] != Ref.GetBoneName(0)) return false;
    TSet<FName> Names;
    for (const FName Bone : Bones)
    {
        if (Names.Contains(Bone) || Ref.FindBoneIndex(Bone) == INDEX_NONE) return false;
        Names.Add(Bone);
    }
    for (int32 I = 0; I < Keys.Num(); I += 7)
    {
        if (FVector3f(Keys[I], Keys[I+1], Keys[I+2]).ContainsNaN() ||
            !FQuat4f(Keys[I+3], Keys[I+4], Keys[I+5], Keys[I+6]).IsNormalized()) return false;
    }
    // Preserve timing and montage links. No sampled keys, additive curves, custom attributes
    // or file provenance from the previous performance may survive a source replacement.
    Sequence->Modify();
    Sequence->AssetImportData = NewObject<UAssetImportData>(Sequence);
    Sequence->SetPreviewMesh(Preview);
    IAnimationDataController& Controller = Sequence->GetController();
    IAnimationDataController::FScopedBracket Edit(Controller, NSLOCTEXT("ProjectJ", "MotionBake", "Replace motion tracks"), false);
    Controller.RemoveAllBoneTracks(false);
    Controller.RemoveAllAttributes(false);
    Controller.RemoveAllCurvesOfType(ERawCurveTrackTypes::RCT_Float, false);
    Controller.RemoveAllCurvesOfType(ERawCurveTrackTypes::RCT_Transform, false);
    TArray<FVector3f> Positions, Scales;
    TArray<FQuat4f> Rotations;
    Positions.SetNumUninitialized(Frames);
    Rotations.SetNumUninitialized(Frames);
    Scales.Init(FVector3f::OneVector, Frames);
    int32 Offset = 0;
    for (const FName Bone : Bones)
    {
        for (int32 I = 0; I < Frames; ++I, Offset += 7)
        {
            Positions[I] = FVector3f(Keys[Offset], Keys[Offset+1], Keys[Offset+2]);
            Rotations[I] = FQuat4f(Keys[Offset+3], Keys[Offset+4], Keys[Offset+5], Keys[Offset+6]);
        }
        if (!Controller.AddBoneCurve(Bone, false) ||
            !Controller.SetBoneTrackKeys(Bone, Positions, Rotations, Scales, false)) return false;
    }
    Controller.NotifyPopulated();
    Sequence->MarkPackageDirty();
    return true;
}

namespace ProjectJ::Calista
{
// The supplied body repeats whole triangles on the nails. Compare source
// vertex IDs (which own skin weights and morph offsets), winding and all
// split-corner data. Never weld by position or edit generated LODs.
static bool RemoveRepeatedFaces(USkeletalMesh* Mesh)
{
    const auto* Current = Mesh->GetMeshDescription(0);
    if (!Current) return false;
    FMeshDescription Copy(*Current);
    const FSkeletalMeshConstAttributes Attr(Copy);
    const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
    if (Attr.GetNumBones() != Ref.GetRawBoneNum()) return false;
    for (int32 I = 0; I < Attr.GetNumBones(); ++I)
        if (Attr.GetBoneNames()[FBoneID(I)] != Ref.GetBoneName(I) ||
            Attr.GetBoneParentIndices()[FBoneID(I)] != Ref.GetParentIndex(I)) return false;
    const auto Materials = Attr.GetPolygonGroupMaterialSlotNames();
    const auto UV = Attr.GetVertexInstanceUVs();
    const auto Normals = Attr.GetVertexInstanceNormals();
    const auto Tangents = Attr.GetVertexInstanceTangents();
    const auto Signs = Attr.GetVertexInstanceBinormalSigns();
    const auto Colors = Attr.GetVertexInstanceColors();
    const auto MorphNames = Attr.GetMorphTargetNames();
    if (!Materials.IsValid() || !UV.IsValid() || !Normals.IsValid() || !Tangents.IsValid() ||
        !Signs.IsValid() || !MorphNames.Contains(FName("nails"))) return false;
    auto SameCorner = [&](FVertexInstanceID A, FVertexInstanceID B)
    {
        if (A == B) return true;
        if (Normals[A] != Normals[B] || Tangents[A] != Tangents[B] || Signs[A] != Signs[B] ||
            (Colors.IsValid() && Colors[A] != Colors[B])) return false;
        for (int32 I = 0; I < UV.GetNumChannels(); ++I)
            if (UV.Get(A, I) != UV.Get(B, I)) return false;
        for (FName Name : MorphNames)
        {
            const auto Delta = Attr.GetVertexInstanceMorphNormalDelta(Name);
            if (Delta.IsValid() && Delta[A] != Delta[B]) return false;
        }
        return true;
    };
    struct FFace { FTriangleID Id; int32 First; };
    TMap<FIntVector, FFace> Seen;
    TArray<FTriangleID> Copies;
    for (const FTriangleID Id : Copy.Triangles().GetElementIDs())
    {
        const auto Group = Copy.GetTrianglePolygonGroup(Id);
        if (Materials[Group] != FName("MAT_CALISTA_BODY")) continue;
        const auto V = Copy.GetTriangleVertices(Id);
        int32 First = V[1].GetValue() < V[0].GetValue() ? 1 : 0;
        if (V[2].GetValue() < V[First].GetValue()) First = 2;
        const FIntVector Key(V[First].GetValue(), V[(First+1)%3].GetValue(), V[(First+2)%3].GetValue());
        const FFace* Prior = Seen.Find(Key);
        if (!Prior)
        {
            Seen.Add(Key, FFace{Id, First});
            continue;
        }
        if (Copy.GetTrianglePolygonGroup(Prior->Id) != Group ||
            Copy.GetPolygonTriangles(Copy.GetTrianglePolygon(Id)).Num() != 1) return false;
        const auto A = Copy.GetTriangleVertexInstances(Id);
        const auto B = Copy.GetTriangleVertexInstances(Prior->Id);
        for (int32 K = 0; K < 3; ++K)
        {
            const int32 I = (First + K) % 3, J = (Prior->First + K) % 3;
            if (!SameCorner(A[I], B[J])) return false;
            for (int32 L = 0; L < Copy.GetNumUVElementChannels(); ++L)
                if (Copy.GetTriangleUVIndices(Id, L)[I] != Copy.GetTriangleUVIndices(Prior->Id, L)[J]) return false;
        }
        Copies.Add(Id);
    }
    const int32 Faces = Copy.Triangles().Num(), Points = Copy.Vertices().Num(), Slots = Copy.PolygonGroups().Num();
    UE_LOG(LogTemp, Display, TEXT("Calista source: %d faces, %d body faces, %d repeated"), Faces, Seen.Num(), Copies.Num());
    if (Seen.IsEmpty()) return false;
    if (Copies.IsEmpty()) return true;
    // This is an import fix for the audited version. Fail closed on revisions.
    if (Copies.Num() != 1288 || Faces != 72287 || Mesh->HasActiveClothingAssets()) return false;
    // Skeletal meshes can store UVs exclusively on vertex instances. In
    // that case the optional triangle UV element references are INDEX_NONE.
    // Rebuild their reverse index at compaction instead of unlinking them.
    Copy.SuspendUVIndexing();
    Copy.DeleteTriangles(Copies);
    Copy.ResumeUVIndexing();
    FElementIDRemappings Remap;
    Copy.Compact(Remap);
    if (Copy.NeedsCompact() || Copy.Triangles().Num() != Faces - Copies.Num() || Copy.Vertices().Num() != Points ||
        Copy.PolygonGroups().Num() != Slots || FSkeletalMeshConstAttributes(Copy).GetMorphTargetNames().Num() != MorphNames.Num())
        return false;
    for (auto It = Remap.NewVertexIndexLookup.CreateConstIterator(); It; ++It)
        if (It.GetIndex() != *It) return false;
    for (auto It = Remap.NewPolygonGroupIndexLookup.CreateConstIterator(); It; ++It)
        if (It.GetIndex() != *It) return false;
    // Skin profiles and position morphs are vertex attributes. Compact may
    // renumber split corners, but every vertex stream must remain identical.
    TArray<FName> Streams;
    Current->VertexAttributes().GetAttributeNames(Streams);
    for (const FName Stream : Streams)
        if (Copy.VertexAttributes().GetHash(Stream) != Current->VertexAttributes().GetHash(Stream))
            return false;
    Mesh->ModifyMeshDescription(0);
    if (!Mesh->CreateMeshDescription(0, MoveTemp(Copy)) || !Mesh->CommitMeshDescription(0)) return false;
    Mesh->PostEditChange();
    FAssetCompilingManager::Get().FinishAllCompilation();
    return true;
}

static bool BuildDetail(USkeletalMesh* Mesh)
{
    const auto* Platform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
    if (Mesh->GetLODNum() == 1 && !FLODUtilities::RegenerateLOD(Mesh, Platform, 4, false, false)) return false;
    FAssetCompilingManager::Get().FinishAllCompilation();
    if (Mesh->GetLODNum() != 4) return false;
    constexpr float Triangles[] = {1.f, .58f, .30f, .135f};
    constexpr float Screen[] = {1.f, .36f, .16f, .068f};
    for (int32 L = 1; L < 4; ++L)
    {
        auto& Info = *Mesh->GetLODInfo(L);
        Info.ScreenSize.Default = Screen[L];
        Info.LODHysteresis = .012f;
        auto& Reduce = Info.ReductionSettings;
        Reduce.BaseLOD = 0;
        Reduce.NumOfTrianglesPercentage = Triangles[L];
        Reduce.TerminationCriterion = SMTC_NumOfTriangles;
        Reduce.bRemapMorphTargets = L == 1;
        Reduce.MaxBonesPerVertex = L == 1 ? 8 : 4;
        Reduce.bEnforceBoneBoundaries = true;
        FSkeletalMeshUpdateContext Context;
        Context.SkeletalMesh = Mesh;
        FLODUtilities::SimplifySkeletalMeshLOD(Context, L, Platform);
    }
    Mesh->PostEditChange();
    FAssetCompilingManager::Get().FinishAllCompilation();
    int32 Last = MAX_int32;
    const auto* Render = Mesh->GetResourceForRendering();
    if (!Render || Render->LODRenderData.Num() != 4) return false;
    for (const auto& Level : Render->LODRenderData)
    {
        int32 Count = 0;
        for (const auto& Section : Level.RenderSections) Count += Section.NumTriangles;
        UE_LOG(LogTemp, Display, TEXT("%s: %d triangles, %d sections, %d required bones"), *Mesh->GetName(),
            Count, Level.RenderSections.Num(), Level.RequiredBones.Num());
        if (Count <= 0 || Count >= Last) return false;
        Last = Count;
    }
    return true;
}

// Hair and mantle have independent solver gates in the post-process graph.
// Anchor to existing kinematic joints. Only simulate the weighted strands,
// never the head, shoulder or combat bones. All dimensions are bind-pose cm.
static bool BuildChains(USkeletalMesh* Mesh, UPhysicsAsset* Asset, bool Hair, const TArray<FName>& ChainBones, bool bFullCape)
{
    const auto& Ref = Mesh->GetRefSkeleton();
    TArray<FTransform> World;
    FAnimationRuntime::FillUpComponentSpaceTransforms(Ref, Ref.GetRefBonePose(), World);
    const auto& Active = Mesh->GetResourceForRendering()->LODRenderData[0].ActiveBoneIndices;
    Asset->Modify();
    Asset->CollisionDisableTable.Reset();
    Asset->ConstraintSetup.Reset();
    Asset->SkeletalBodySetups.Reset();
    Asset->bNotForDedicatedServer = true;
    Asset->SetPreviewMesh(Mesh);
    TMap<FName, int32> Bodies;
    auto Add = [&](int32 Index, bool Dynamic, float Radius, FVector Center)
    {
        const FName Bone = Ref.GetBoneName(Index);
        if (Bodies.Contains(Bone)) return;
        USkeletalBodySetup* Body = NewObject<USkeletalBodySetup>(Asset, NAME_None, RF_Transactional);
        Body->BoneName = Bone;
        Body->PhysicsType = Dynamic ? PhysType_Simulated : PhysType_Kinematic;
        Body->DefaultInstance.LinearDamping = Hair ? 6.f : 4.f;
        Body->DefaultInstance.AngularDamping = Hair ? 7.f : 5.f;
        Body->DefaultInstance.SetMassOverride(Hair ? .085f : .38f, true);
        auto& Sphere = Body->AggGeom.SphereElems.AddDefaulted_GetRef();
        Sphere.Center = Center;
        Sphere.Radius = Radius;
        Bodies.Add(Bone, Asset->SkeletalBodySetups.Add(Body));
    };
    TSet<int32> Colliders;
    for (const FName Bone : { FName("spine_04"), FName("spine_02"), FName("pelvis") })
    {
        const int32 I = Ref.FindBoneIndex(Bone);
        if (I == INDEX_NONE) return false;
        Add(I, false, Bone == TEXT("pelvis") ? 12.f : 10.f, FVector::ZeroVector);
        Colliders.Add(Bodies[Bone]);
    }
    if (!Hair)
    {
        if (bFullCape)
        {
            // A full back panel spans the belt and both hip pouches. Guard its
            // width in the local solver without adding simulated bodies.
            const int32 Hip = Ref.FindBoneIndex(TEXT("pelvis"));
            auto& Geometry = Asset->SkeletalBodySetups[Bodies.FindChecked(TEXT("pelvis"))]->AggGeom;
            auto& Belt = Geometry.SphylElems.AddDefaulted_GetRef();
            const FVector Across = World[Hip].InverseTransformVectorNoScale(FVector::ForwardVector);
            Belt.Center = World[Hip].InverseTransformVectorNoScale(FVector(0., -10., 1.));
            Belt.Rotation = FQuat::FindBetweenNormals(FVector::UpVector, Across).Rotator();
            Belt.Radius = 11.f;
            Belt.Length = 30.f;
        }
        // Follow the animated legs during a deep cut or sprint. These shapes
        // live only in the mantle's local solver, never in gameplay collision.
        auto GuardLeg = [&](FName Joint, FName End, float Radius)
        {
            const int32 A = Ref.FindBoneIndex(Joint);
            const int32 B = Ref.FindBoneIndex(End);
            if (A == INDEX_NONE || B == INDEX_NONE) return false;
            const FVector Span = World[A].InverseTransformPosition(World[B].GetLocation());
            if (Span.Size() <= 2.f * Radius) return false;
            Add(A, false, Radius, FVector::ZeroVector);
            const int32 Body = Bodies[Joint];
            auto& Geometry = Asset->SkeletalBodySetups[Body]->AggGeom;
            Geometry.SphereElems.Reset();
            auto& Capsule = Geometry.SphylElems.AddDefaulted_GetRef();
            Capsule.Center = Span * .5;
            Capsule.Rotation = FQuat::FindBetweenNormals(FVector::UpVector, Span.GetSafeNormal()).Rotator();
            Capsule.Radius = Radius;
            Capsule.Length = Span.Size() - 2.f * Radius;
            Colliders.Add(Body);
            return true;
        };
        if (!GuardLeg(TEXT("thigh_l"), TEXT("calf_l"), 8.5f) || !GuardLeg(TEXT("thigh_r"), TEXT("calf_r"), 8.5f) ||
            !GuardLeg(TEXT("calf_l"), TEXT("foot_l"), 6.f) || !GuardLeg(TEXT("calf_r"), TEXT("foot_r"), 6.f)) return false;
    }
    for (int32 I = 1; I < Ref.GetRawBoneNum(); ++I)
    {
        const FName Bone = Ref.GetBoneName(I);
        const FString Name = Bone.ToString();
        const bool Front = Name.StartsWith(TEXT("hair_front_"));
        if (!ChainBones.Contains(Bone) || !Active.Contains(I)) continue;
        // The fitted upper panel follows the spine via skin weights. The free hem
        // hinges at the waist, independent of the upper body's attack rotation.
        const int32 SkeletalParent = Ref.GetParentIndex(I);
        const bool WaistAnchor = bFullCape && !ChainBones.Contains(Ref.GetBoneName(SkeletalParent));
        const int32 Parent = WaistAnchor ? Ref.FindBoneIndex(TEXT("pelvis")) : SkeletalParent;
        const FName ParentName = Ref.GetBoneName(Parent);
        const bool Anchor = !Bodies.Contains(ParentName);
        if (Anchor) Add(Parent, false, 1.f, FVector::ZeroVector);
        const float Radius = Hair ? 1.7f : 4.f;
        FVector Center = FVector::ZeroVector;
        if (I + 1 < Ref.GetRawBoneNum() && Ref.GetParentIndex(I+1) == I)
            Center = Ref.GetRefBonePose()[I+1].GetTranslation() * .48;
        Add(I, true, Radius, Center);
        UPhysicsConstraintTemplate* Template = NewObject<UPhysicsConstraintTemplate>(Asset, NAME_None, RF_Transactional);
        auto& Joint = Template->DefaultInstance;
        Joint.JointName = Joint.ConstraintBone1 = Bone;
        Joint.ConstraintBone2 = ParentName;
        Joint.SetRefFrame(EConstraintFrame::Frame1, FTransform::Identity);
        Joint.SetRefFrame(EConstraintFrame::Frame2, World[I].GetRelativeTransform(World[Parent]));
        Joint.SetLinearXLimit(LCM_Locked, 0);
        Joint.SetLinearYLimit(LCM_Locked, 0);
        Joint.SetLinearZLimit(LCM_Locked, 0);
        const float Swing = Hair ? (Front ? 9.f : 12.f) : (Anchor || WaistAnchor ? 23.f : 15.f);
        Joint.SetAngularSwing1Limit(ACM_Limited, Swing);
        Joint.SetAngularSwing2Limit(ACM_Limited, Swing);
        Joint.SetAngularTwistLimit(ACM_Limited, Hair ? 5.f : 8.f);
        Joint.SetAngularDriveMode(EAngularDriveMode::SLERP);
        Joint.SetOrientationDriveSLERP(true);
        Joint.SetAngularVelocityDriveSLERP(true);
        Joint.SetAngularDriveParams(Hair ? 90.f : 50.f, Hair ? 14.f : 10.f, 0.f);
        Asset->ConstraintSetup.Add(Template);
    }
    for (int32 A = 0; A < Asset->SkeletalBodySetups.Num(); ++A)
        for (int32 B = 0; B < A; ++B)
            if (Colliders.Contains(A) == Colliders.Contains(B)) Asset->DisableCollision(A, B);
    Asset->UpdateBodySetupIndexMap();
    Asset->UpdateBoundsBodiesArray();
    Asset->PostEditChange();
    Asset->MarkPackageDirty();
    UE_LOG(LogTemp, Display, TEXT("%s: %d secondary joints"), *Asset->GetName(), Asset->ConstraintSetup.Num());
    return !Asset->ConstraintSetup.IsEmpty();
}
} // namespace ProjectJ::Calista

bool UProject_JAssetMigrationLibrary::ReadOutfitSurface(USkeletalMesh* Mesh, TArray<FVector>& Positions,
    TArray<int32>& Triangles, TArray<FName>& MaterialSlots)
{
    Positions.Reset();
    Triangles.Reset();
    MaterialSlots.Reset();
    const FMeshDescription* Source = Mesh ? Mesh->GetMeshDescription(0) : nullptr;
    if (!Source || Source->NeedsCompact()) return false;
    const FSkeletalMeshConstAttributes Attr(*Source);
    const auto Points = Attr.GetVertexPositions();
    const auto Slots = Attr.GetPolygonGroupMaterialSlotNames();
    if (!Points.IsValid() || !Slots.IsValid()) return false;
    Positions.Reserve(Source->Vertices().Num());
    for (const FVertexID Id : Source->Vertices().GetElementIDs()) Positions.Add(FVector(Points[Id]));
    Triangles.Reserve(3 * Source->Triangles().Num());
    MaterialSlots.Reserve(Source->Triangles().Num());
    for (const FTriangleID Id : Source->Triangles().GetElementIDs())
    {
        for (const FVertexID Vertex : Source->GetTriangleVertices(Id)) Triangles.Add(Vertex.GetValue());
        MaterialSlots.Add(Slots[Source->GetTrianglePolygonGroup(Id)]);
    }
    return !Triangles.IsEmpty();
}

namespace ProjectJ::Calista
{
// Keep all attributes on the original vertex and corner records. Only the
// visibility groups change. A source polygon cannot straddle two regions.
static bool Partition(FMeshDescription& Surface, const USkeletalMesh* Source,
    const TArray<int32>& Mapping, const TArray<FName>& SlotNames, TMap<FName, FSkeletalMaterial>& OutMaterials)
{
    if (Surface.NeedsCompact() || Mapping.Num() != Surface.Triangles().Num()) return false;
    auto Slots = FSkeletalMeshAttributes(Surface).GetPolygonGroupMaterialSlotNames();
    TMap<FName, FPolygonGroupID> Groups;
    TMap<FPolygonGroupID, const FSkeletalMaterial*> Bindings;
    for (const FPolygonGroupID Id : Surface.PolygonGroups().GetElementIDs())
    {
        const FName Slot = Slots[Id];
        const auto* Material = Source->GetMaterials().FindByPredicate([Slot](const FSkeletalMaterial& M)
        {
            return M.ImportedMaterialSlotName == Slot || M.MaterialSlotName == Slot;
        });
        if (!Material || !Material->MaterialInterface || Groups.Contains(Slot)) return false;
        Bindings.Add(Id, Material);
        Groups.Add(Slot, Id);
    }
    TArray<FTriangleID> Deleted;
    for (const FTriangleID Id : Surface.Triangles().GetElementIDs())
    {
        const int32 Index = Mapping[Id.GetValue()];
        const FPolygonID Polygon = Surface.GetTrianglePolygon(Id);
        if (Surface.GetPolygonTriangles(Polygon).Num() != 1) return false;
        if (Index == INDEX_NONE) { Deleted.Add(Id); continue; }
        if (!SlotNames.IsValidIndex(Index)) return false;
        const FName Name = SlotNames[Index];
        const FPolygonGroupID Old = Surface.GetTrianglePolygonGroup(Id);
        const auto& Original = *Bindings.FindChecked(Old);
        if (const auto* Used = OutMaterials.Find(Name))
        {
            if (Used->MaterialInterface != Original.MaterialInterface) return false;
        }
        else
        {
            FSkeletalMaterial& Material = OutMaterials.Add(Name, Original);
            Material.MaterialSlotName = Material.ImportedMaterialSlotName = Name;
        }
        if (Slots[Old] == Name) continue;
        if (!Groups.Contains(Name))
        {
            const FPolygonGroupID Group = Surface.CreatePolygonGroup();
            Groups.Add(Name, Group);
            Slots[Group] = Name;
        }
        Surface.SetPolygonPolygonGroup(Polygon, Groups.FindChecked(Name));
    }
    if (!Deleted.IsEmpty())
    {
        Surface.SuspendUVIndexing();
        Surface.DeleteTriangles(Deleted);
        Surface.ResumeUVIndexing();
    }
    TArray<FPolygonGroupID> Empty;
    for (const FPolygonGroupID Id : Surface.PolygonGroups().GetElementIDs())
        if (!Surface.GetNumPolygonGroupPolygons(Id)) Empty.Add(Id);
    for (const auto Id : Empty) Surface.DeletePolygonGroup(Id);
    FElementIDRemappings Remap;
    if (Surface.NeedsCompact()) Surface.Compact(Remap);
    return !Surface.NeedsCompact() && Surface.Triangles().Num() > 0;
}
}

bool UProject_JAssetMigrationLibrary::BuildOutfitSections(USkeletalMesh* Mesh, USkeletalMesh* Foundation,
    const TArray<FName>& SlotNames, const TArray<int32>& OutfitFaces, const TArray<int32>& FoundationFaces)
{
    if ((GEditor && GEditor->PlayWorld) || !Mesh || !Foundation || Mesh == Foundation ||
        !Mesh->GetMeshDescription(0) || !Foundation->GetMeshDescription(0) || Mesh->HasActiveClothingAssets() ||
        SlotNames.IsEmpty() || SlotNames.Contains(NAME_None)) return false;
    FMeshDescription Outfit(*Mesh->GetMeshDescription(0)), Base(*Foundation->GetMeshDescription(0));
    TMap<FName, FSkeletalMaterial> Slots;
    if (!ProjectJ::Calista::Partition(Outfit, Mesh, OutfitFaces, SlotNames, Slots) ||
        !ProjectJ::Calista::Partition(Base, Foundation, FoundationFaces, SlotNames, Slots) ||
        Slots.Num() != SlotNames.Num()) return false;
    const FSkeletalMeshConstAttributes Source(Base);
    const auto& Target = Mesh->GetRefSkeleton();
    // Retargeting aligned local axes on the target without moving any bind
    // point. Verify names, parents and bind positions before sharing weights.
    const auto& From = Foundation->GetRefSkeleton();
    if (Source.GetNumBones() != From.GetRawBoneNum()) return false;
    TArray<FTransform> SourcePose, TargetPose;
    FAnimationRuntime::FillUpComponentSpaceTransforms(From, From.GetRefBonePose(), SourcePose);
    FAnimationRuntime::FillUpComponentSpaceTransforms(Target, Target.GetRefBonePose(), TargetPose);
    FSkeletalMeshOperations::FSkeletalMeshAppendSettings Skin;
    Skin.SourceVertexIDOffset = Outfit.Vertices().Num();
    for (int32 I = 0; I < From.GetRawBoneNum(); ++I)
    {
        const FName Name = Source.GetBoneNames()[FBoneID(I)];
        const int32 J = Target.FindRawBoneIndex(Name), Parent = From.GetRawParentIndex(I);
        if (J == INDEX_NONE || Name != From.GetBoneName(I) ||
            Target.GetRawParentIndex(J) != (Parent == INDEX_NONE ? INDEX_NONE : Skin.SourceRemapBoneIndex[Parent]) ||
            !SourcePose[I].GetLocation().Equals(TargetPose[J].GetLocation(), .02)) return false;
        Skin.SourceRemapBoneIndex.Add(FBoneIndexType(J));
    }
    const int32 Faces = Outfit.Triangles().Num() + Base.Triangles().Num();
    const int32 MorphCount = FSkeletalMeshConstAttributes(Outfit).GetMorphTargetNames().Num();
    FStaticMeshOperations::FAppendSettings Geometry;
    for (auto& bMerge : Geometry.bMergeUVChannels) bMerge = true;
    FStaticMeshOperations::AppendMeshDescription(Base, Outfit, Geometry);
    FSkeletalMeshOperations::AppendSkinWeight(Base, Outfit, Skin);
    if (Outfit.Triangles().Num() != Faces || Outfit.Vertices().Num() != Skin.SourceVertexIDOffset + Base.Vertices().Num() ||
        FSkeletalMeshConstAttributes(Outfit).GetMorphTargetNames().Num() != MorphCount ||
        Outfit.PolygonGroups().Num() != Slots.Num()) return false;
    const auto Names = FSkeletalMeshConstAttributes(Outfit).GetPolygonGroupMaterialSlotNames();
    TArray<FSkeletalMaterial> Materials;
    for (const FPolygonGroupID Group : Outfit.PolygonGroups().GetElementIDs())
    {
        const auto* Material = Slots.Find(Names[Group]);
        if (!Material || Group.GetValue() != Materials.Num()) return false;
        Materials.Add(*Material);
    }
    Mesh->Modify();
    Mesh->ModifyMeshDescription(0);
    Mesh->SetMaterials(Materials);
    if (!Mesh->CreateMeshDescription(0, MoveTemp(Outfit)) || !Mesh->CommitMeshDescription(0)) return false;
    Mesh->PostEditChange();
    FAssetCompilingManager::Get().FinishAllCompilation();
    if (!ProjectJ::Calista::BuildDetail(Mesh)) return false;
    const auto* Render = Mesh->GetResourceForRendering();
    if (!Render || Render->LODRenderData.Num() != 4 || Mesh->GetMaterials().Num() != Materials.Num()) return false;
    for (const auto& Level : Render->LODRenderData)
    {
        TSet<int32> Drawn;
        for (const auto& Section : Level.RenderSections)
            if (Section.NumTriangles && !Section.bDisabled) Drawn.Add(Section.MaterialIndex);
        for (int32 I = 0; I < Materials.Num(); ++I)
            if (!Drawn.Contains(I)) UE_LOG(LogTemp, Warning, TEXT("Outfit: LOD omitted %s"), *Materials[I].MaterialSlotName.ToString());
    }
    UE_LOG(LogTemp, Display, TEXT("Outfit assembled: %d triangles, %d slots, %d source morphs"), Faces, Slots.Num(), MorphCount);
    return true;
}

static bool PrepareBody(USkeletalMesh* Mesh, USkeletalMesh* Foundation, UAnimBlueprint* PostProcess,
    UPhysicsAsset* Hair, UPhysicsAsset* Mantle, const TArray<FName>& HairBones, const TArray<FName>& MantleBones,
    bool bRepairCalista)
{
    if ((GEditor && GEditor->PlayWorld) || !Mesh || !Foundation || Mesh == Foundation ||
        !PostProcess || !PostProcess->GeneratedClass || !Hair || !Mantle || Hair == Mantle ||
        !Mesh->GetSkeleton() || Mesh->GetSkeleton() != PostProcess->TargetSkeleton ||
        Mesh->GetSkeleton() == Foundation->GetSkeleton() || !Foundation->GetPhysicsAsset() ||
        Hair == Foundation->GetPhysicsAsset() || Mantle == Foundation->GetPhysicsAsset()) return false;
    if (!Foundation->GetSkeleton() || HairBones.IsEmpty() || MantleBones.IsEmpty()) return false;
    const auto& Ref = Mesh->GetRefSkeleton();
    TSet<FName> Selected;
    for (const auto* Chain : { &HairBones, &MantleBones })
    {
        for (const FName Bone : *Chain)
        {
            if (Ref.FindBoneIndex(Bone) <= 0 || Selected.Contains(Bone) ||
                Foundation->GetSkeleton()->GetReferenceSkeleton().FindBoneIndex(Bone) != INDEX_NONE) return false;
            Selected.Add(Bone);
        }
    }
    if (!UProject_JPlayerLocomotionLibrary::PrepareCompatibleBody(Foundation, Mesh)) return false;
    auto* Skeleton = Mesh->GetSkeleton();
    Skeleton->Modify();
    Skeleton->UpdateReferencePoseFromMesh(Mesh);
    Skeleton->SetPreviewMesh(Mesh);
    const auto& Tree = Skeleton->GetReferenceSkeleton();
    for (int32 I = 0; I < Tree.GetRawBoneNum(); ++I)
    {
        const FName Name = Tree.GetBoneName(I);
        using namespace EBoneTranslationRetargetingMode;
        const auto Mode = (I == 0 || Name.ToString().StartsWith(TEXT("ik_"))) ? Animation :
            (Name == TEXT("pelvis") ? AnimationScaled : EBoneTranslationRetargetingMode::Skeleton);
        Mesh->GetSkeleton()->SetBoneTranslationRetargetingMode(I, Mode);
    }
    Mesh->Modify();
    Mesh->SetPhysicsAsset(Foundation->GetPhysicsAsset());
    Mesh->SetPostProcessAnimBlueprint(PostProcess->GeneratedClass.Get());
    if ((bRepairCalista && !ProjectJ::Calista::RemoveRepeatedFaces(Mesh)) || !ProjectJ::Calista::BuildDetail(Mesh)) return false;
    return ProjectJ::Calista::BuildChains(Mesh, Hair, true, HairBones, false) &&
           ProjectJ::Calista::BuildChains(Mesh, Mantle, false, MantleBones, !bRepairCalista);
}

bool UProject_JAssetMigrationLibrary::PrepareFullCapeBody(USkeletalMesh* Mesh, USkeletalMesh* Foundation,
    UAnimBlueprint* PostProcess, UPhysicsAsset* Hair, UPhysicsAsset* Mantle,
    const TArray<FName>& HairBones, const TArray<FName>& MantleBones)
{
    return PrepareBody(Mesh, Foundation, PostProcess, Hair, Mantle, HairBones, MantleBones, false);
}

bool UProject_JAssetMigrationLibrary::PrepareCalistaBody(USkeletalMesh* Mesh, USkeletalMesh* Foundation,
    UAnimBlueprint* PostProcess, UPhysicsAsset* Hair, UPhysicsAsset* Mantle)
{
    if (!Mesh) return false;
    const auto& Ref = Mesh->GetRefSkeleton();
    for (const FName Required : { FName("hair_back_01_mid"), FName("cloak_01_l"), FName("cloak_01_r") })
        if (Ref.FindBoneIndex(Required) == INDEX_NONE) return false;
    TArray<FName> HairBones, MantleBones;
    for (int32 I = 1; I < Ref.GetRawBoneNum(); ++I)
    {
        const FName Bone = Ref.GetBoneName(I);
        const FString Name = Bone.ToString();
        if (Name.StartsWith(TEXT("hair_front_")) || Name.StartsWith(TEXT("hair_back_"))) HairBones.Add(Bone);
        if (Name.StartsWith(TEXT("cloak_"))) MantleBones.Add(Bone);
    }
    return PrepareBody(Mesh, Foundation, PostProcess, Hair, Mantle, HairBones, MantleBones, true);
}
