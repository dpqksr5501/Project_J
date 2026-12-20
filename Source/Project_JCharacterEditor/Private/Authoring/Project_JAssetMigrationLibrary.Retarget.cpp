#include "Authoring/Project_JAssetMigrationLibrary.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Editor.h"
#include "Engine/LocalPlayer.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/PlayerController.h"

bool UProject_JAssetMigrationLibrary::RepairOfflineLimbMarkers(UAnimSequence* Sequence, USkeletalMesh* Mesh)
{
    if ((GEditor && GEditor->PlayWorld) || !Sequence || !Mesh ||
        Sequence->GetSkeleton() != Mesh->GetSkeleton() || !Sequence->IsDataModelValid())
    {
        return false;
    }
    const auto& Ref = Mesh->GetRefSkeleton();
    const int32 FootRoot = Ref.FindBoneIndex(TEXT("ik_foot_root"));
    const int32 HandRoot = Ref.FindBoneIndex(TEXT("ik_hand_root"));
    if (FootRoot <= 0 || HandRoot <= 0 || Ref.GetParentIndex(FootRoot) != 0 || Ref.GetParentIndex(HandRoot) != 0)
    {
        return false;
    }
    const TPair<FName, FName> Names[] = {
        {TEXT("ik_foot_l"), TEXT("foot_l")}, {TEXT("ik_foot_r"), TEXT("foot_r")},
        {TEXT("ik_hand_l"), TEXT("hand_l")}, {TEXT("ik_hand_r"), TEXT("hand_r")}
    };
    TArray<TPair<int32, int32>> Markers;
    for (const auto& [Marker, Limb] : Names)
    {
        const int32 MarkerIndex = Ref.FindBoneIndex(Marker);
        const int32 LimbIndex = Ref.FindBoneIndex(Limb);
        if (MarkerIndex <= 0 || LimbIndex <= 0)
        {
            return false;
        }
        Markers.Emplace(MarkerIndex, LimbIndex);
    }
    const IAnimationDataModel* Model = Sequence->GetDataModel();
    const int32 NumKeys = Model->GetNumberOfKeys();
    if (NumKeys < 1)
    {
        return false;
    }
    TArray<FName> TrackNames;
    Model->GetBoneTrackNames(TrackNames);
    const TArray<FTransform>& Bind = Ref.GetRefBonePose();
    TArray<TArray<FTransform>> Tracks;
    Tracks.SetNum(Ref.GetNum());
    for (const FName Track : TrackNames)
    {
        const int32 Bone = Ref.FindBoneIndex(Track);
        if (Bone != INDEX_NONE && Bone != FootRoot && Bone != HandRoot)
        {
            Model->GetBoneTrackTransforms(Track, Tracks[Bone]);
            if (Tracks[Bone].Num() != NumKeys)
            {
                return false;
            }
        }
    }

    TMap<int32, TArray<FTransform>> Result;
    Result.Add(FootRoot).Init(Bind[FootRoot], NumKeys);
    Result.Add(HandRoot).Init(Bind[HandRoot], NumKeys);
    for (const auto& [Marker, Limb] : Markers)
    {
        Result.Add(Marker).Reserve(NumKeys);
    }
    TArray<FTransform> Component;
    Component.SetNum(Ref.GetNum());
    Component[0] = FTransform::Identity;
    for (int32 Key = 0; Key < NumKeys; ++Key)
    {
        for (int32 Bone = 1; Bone < Ref.GetNum(); ++Bone)
        {
            const FTransform& Local = Tracks[Bone].IsEmpty() ? Bind[Bone] : Tracks[Bone][Key];
            Component[Bone] = Local * Component[Ref.GetParentIndex(Bone)];
        }
        for (const auto& [Marker, Limb] : Markers)
        {
            FTransform Local = Component[Limb].GetRelativeTransform(Component[Ref.GetParentIndex(Marker)]);
            Local.SetScale3D(Bind[Marker].GetScale3D());
            if (Local.ContainsNaN())
            {
                return false;
            }
            Result.FindChecked(Marker).Add(Local);
        }
    }
    Sequence->Modify();
    auto& Controller = Sequence->GetController();
    IAnimationDataController::FScopedBracket Bracket(Controller,
        NSLOCTEXT("ProjectJLocomotion", "RepairOfflineLimbMarkers", "Bake IK markers from final FK limbs"), false);
    for (const auto& [Index, Keys] : Result)
    {
        const FName Bone = Ref.GetBoneName(Index);
        if (!TrackNames.Contains(Bone) && !Controller.AddBoneCurve(Bone, false))
        {
            return false;
        }
        TArray<FVector> Positions;
        TArray<FQuat> Rotations;
        TArray<FVector> Scales;
        Positions.Reserve(NumKeys);
        Rotations.Reserve(NumKeys);
        Scales.Reserve(NumKeys);
        for (const FTransform& Key : Keys)
        {
            Positions.Add(Key.GetTranslation());
            Rotations.Add(Key.GetRotation());
            Scales.Add(Key.GetScale3D());
        }
        if (!Controller.SetBoneTrackKeys(Bone, Positions, Rotations, Scales, false))
        {
            return false;
        }
    }
    Sequence->MarkPackageDirty();
    return true;
}

bool UProject_JAssetMigrationLibrary::InjectPIEInput(
    APlayerController* Controller, const UInputAction* Action, FVector Value)
{
    if (!Controller || !Action || Value.ContainsNaN() ||
        !Controller->GetWorld() || Controller->GetWorld()->WorldType != EWorldType::PIE)
    {
        return false;
    }
    auto* Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(Controller->GetLocalPlayer());
    if (!Input)
    {
        return false;
    }
    Input->InjectInputVectorForAction(Action, Value, {}, {});
    return true;
}
