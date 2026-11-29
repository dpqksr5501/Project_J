#include "Authoring/Project_JSpellbladeBoneMigrationCommandlet.h"

#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "SkeletalMeshAttributes.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

namespace
{
bool ParseNames(const FString& Filename, TMap<FName, FName>& Names)
{
    TArray<FString> Rows;
    if (!FFileHelper::LoadFileToStringArray(Rows, *Filename) || Rows.IsEmpty() ||
        Rows[0] != TEXT("current_bone,proposed_bone"))
    {
        return false;
    }
    TSet<FName> Destinations;
    for (int32 Row = 1; Row < Rows.Num(); ++Row)
    {
        FString OldText, NewText;
        if (!Rows[Row].Split(TEXT(","), &OldText, &NewText) || !OldText.StartsWith(TEXT("Bip")) ||
            NewText.IsEmpty() || NewText.StartsWith(TEXT("Bip")))
        {
            return false;
        }
        const FName Old(*OldText), New(*NewText);
        if (Old.GetNumber() || New.GetNumber() || Names.Contains(Old) || Destinations.Contains(New))
        {
            return false;
        }
        Names.Add(Old, New);
        Destinations.Add(New);
    }
    return Names.Num() == 85;
}

bool IsLegacyPackage(const FString& Name)
{
    return Name.StartsWith(TEXT("/Game/Characters/Spellblade/Clothes/")) ||
        Name.StartsWith(TEXT("/Game/Characters/Spellblade/Spellblade_Woman")) ||
        Name == TEXT("/Game/Characters/Spellblade/IK_Spellblade_Woman");
}

void UpdateExportNames(const FReferenceSkeleton& Reference, const TMap<FName, FName>& Names)
{
    auto Update = [&Names](const TArray<FMeshBoneInfo>& Bones)
    {
        for (const FMeshBoneInfo& Bone : Bones)
        {
            if (const FName* Renamed = Names.Find(FName(*Bone.ExportName)); Renamed && Bone.Name == *Renamed)
            {
                const_cast<FMeshBoneInfo&>(Bone).ExportName = Renamed->ToString();
            }
        }
    };
    Update(Reference.GetRawRefBoneInfo());
    Update(Reference.GetRefBoneInfo());
}

bool UpdateMeshDescriptions(USkeletalMesh& Mesh, const TMap<FName, FName>& Names)
{
    for (int32 Lod = 0; Lod < Mesh.GetLODNum(); ++Lod)
    {
        FMeshDescription* Description = Mesh.GetMeshDescription(Lod);
        if (!Description)
        {
            continue;
        }
        FSkeletalMeshAttributes Attributes(*Description);
        if (!Attributes.HasBones())
        {
            continue;
        }
        auto BoneNames = Attributes.GetBoneNames();
        int32 Changed = 0;
        for (const FBoneID Bone : Attributes.Bones().GetElementIDs())
        {
            if (const FName* Renamed = Names.Find(BoneNames[Bone]))
            {
                BoneNames[Bone] = *Renamed;
                ++Changed;
            }
        }
        if (Changed > 0)
        {
            USkeletalMesh::FCommitMeshDescriptionParams Commit;
            Commit.bUpdateMorphTargets = false;
            Commit.bUpdateSkinWeightProfiles = false;
            Commit.bUpdateVertexAttributes = false;
            Commit.bUpdateVertexColors = false;
            Commit.bUpdateBuildVersion = false;
            if (!Mesh.CommitMeshDescription(Lod, Commit))
            {
                return false;
            }
            UE_LOG(LogTemp, Display, TEXT("BONE_MIGRATION source %s LOD%d %d"), *Mesh.GetPathName(), Lod, Changed);
        }
    }
    return true;
}
}

int32 UProject_JSpellbladeBoneMigrationCommandlet::Main(const FString& Params)
{
    FString MappingPath, PackagesPath, StageRoot;
    TMap<FName, FName> Names;
    TArray<FString> PackageNames;
    if (!FParse::Value(*Params, TEXT("Mapping="), MappingPath) ||
        !FParse::Value(*Params, TEXT("Packages="), PackagesPath) ||
        !FParse::Value(*Params, TEXT("Stage="), StageRoot) ||
        !ParseNames(MappingPath, Names) || !FFileHelper::LoadFileToStringArray(PackageNames, *PackagesPath) ||
        PackageNames.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("Provide the reviewed 85-name mapping, explicit package list and empty staging directory."));
        return 1;
    }
    FPaths::NormalizeDirectoryName(StageRoot);
    const FString AllowedStage = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir());
    if (!FPaths::IsUnderDirectory(StageRoot, AllowedStage) || IFileManager::Get().DirectoryExists(*StageRoot))
    {
        UE_LOG(LogTemp, Error, TEXT("Stage must be a new directory under project Intermediate."));
        return 1;
    }

    // Initialize all package linkers before loading any export. Their typed FNames are read from these
    // tables by Unreal's serializers. USkeleton, meshes and their consumers see the same names on load.
    // All files are saved separately by Unreal; the original packages remain available for comparison.
    TMap<FString, int32> ReplacementCounts;
    for (const FString& PackageName : PackageNames)
    {
        FPackagePath PackagePath;
        if (!PackageName.StartsWith(TEXT("/Game/")) || IsLegacyPackage(PackageName) ||
            !FPackagePath::TryFromMountedName(PackageName, PackagePath) || ReplacementCounts.Contains(PackageName))
        {
            UE_LOG(LogTemp, Error, TEXT("Invalid, duplicate, or legacy migration package: %s"), *PackageName);
            return 2;
        }
        FLinkerLoad* Linker = GetPackageLinker(nullptr, PackagePath,
            LOAD_NoVerify | LOAD_SkipLoadImportedPackages, nullptr);
        if (!Linker || Linker->ExportMap.ContainsByPredicate([](const FObjectExport& Export) { return Export.Object != nullptr; }))
        {
            UE_LOG(LogTemp, Error, TEXT("Expected an unloaded package with a valid linker: %s"), *PackageName);
            return 2;
        }
        int32 Count = 0;
        for (FNameEntryId& Entry : Linker->NameMap)
        {
            if (const FName* Renamed = Names.Find(FName::CreateFromDisplayId(Entry, 0)))
            {
                Entry = Renamed->GetDisplayIndex();
                ++Count;
            }
        }
        ReplacementCounts.Add(PackageName, Count);
    }

    TArray<UPackage*> Packages;
    Packages.Reserve(PackageNames.Num());
    for (const FString& PackageName : PackageNames)
    {
        UPackage* Package = LoadPackage(nullptr, *PackageName, LOAD_None);
        if (!Package || !Package->IsFullyLoaded())
        {
            UE_LOG(LogTemp, Error, TEXT("Could not load migration package: %s"), *PackageName);
            return 3;
        }
        UObject* Asset = FindObject<UObject>(Package, *FPackageName::GetShortName(PackageName));
        if (!Asset)
        {
            UE_LOG(LogTemp, Error, TEXT("Could not find migration asset: %s"), *PackageName);
            return 3;
        }
        if (USkeletalMesh* Mesh = Cast<USkeletalMesh>(Asset))
        {
            UpdateExportNames(Mesh->GetRefSkeleton(), Names);
            if (!UpdateMeshDescriptions(*Mesh, Names))
            {
                return 3;
            }
        }
        else if (USkeleton* Skeleton = Cast<USkeleton>(Asset))
        {
            UpdateExportNames(Skeleton->GetReferenceSkeleton(), Names);
        }
        else if (UPhysicsAsset* Physics = Cast<UPhysicsAsset>(Asset))
        {
            Physics->UpdateBodySetupIndexMap();
            Physics->UpdateBoundsBodiesArray();
        }
        UE_LOG(LogTemp, Display, TEXT("BONE_MIGRATION %s %s %d"), *Asset->GetClass()->GetName(),
            *PackageName, ReplacementCounts[PackageName]);
        Packages.Add(Package);
    }

    FSavePackageArgs SaveArgs;
    SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
    SaveArgs.SaveFlags = SAVE_NoError;
    for (UPackage* Package : Packages)
    {
        const FString Filename = StageRoot / Package->GetName().RightChop(6) + TEXT(".uasset");
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(Filename), true);
        if (!UPackage::SavePackage(Package, nullptr, *Filename, SaveArgs))
        {
            UE_LOG(LogTemp, Error, TEXT("Unreal could not stage %s"), *Package->GetName());
            return 4;
        }
    }
    UE_LOG(LogTemp, Display, TEXT("BONE_MIGRATION staged %d packages in %s"), Packages.Num(), *StageRoot);
    return 0;
}
