#include "Authoring/Project_JAssetMigrationLibrary.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Project_JAnimNotify_EffectContact.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Misc/DataValidation.h"

bool UProject_JAssetMigrationLibrary::RebindAttackVariant(UProject_JAttackDefinition* Attack, UAnimMontage* Montage, UAnimSequence* Clip)
{
    if (!Attack || !Montage || !Clip || Montage->SlotAnimTracks.Num() != 1 ||
        !FProject_JMeleeTrajectory::HasDeclaredSkeletonCompatibility(Montage->GetSkeleton(), Clip->GetSkeleton()) ||
        !Clip->HasRootMotion()) return false;
    auto& Segments = Montage->SlotAnimTracks[0].AnimTrack.AnimSegments;
    if (Segments.IsEmpty()) return false;
    const UAnimSequenceBase* Previous = Segments[0].GetAnimReference();
    for (const auto& Segment : Segments)
    {
        if (!Previous || Previous->GetSkeleton() != Clip->GetSkeleton() || Segment.GetAnimReference().Get() != Previous ||
            !FMath::IsNearlyEqual(Previous->GetPlayLength(), Clip->GetPlayLength())) return false;
    }
    for (const auto& Event : Montage->Notifies)
    {
        if (const auto* Contact = Cast<UProject_JAnimNotify_EffectContact>(Event.Notify))
            if (!Contact->IsIn(Montage)) return false;
    }
    Montage->Modify();
    Attack->Modify();
    Attack->Montage = Montage;
    for (auto& Segment : Segments) Segment.SetAnimReference(Clip, false);
    for (auto& Event : Montage->Notifies)
    {
        if (auto* Contact = Cast<UProject_JAnimNotify_EffectContact>(Event.Notify))
        {
            Contact->Modify();
            Contact->Attack = Attack;
        }
    }
    Montage->UpdateLinkableElements();
    Montage->RefreshCacheData();
    Montage->PostEditChange();
    return true;
}

bool UProject_JAssetMigrationLibrary::ValidateCombatAsset(UDataAsset* Asset)
{
    if (!Asset) return false;
    FDataValidationContext Context;
    const EDataValidationResult Result = Asset->IsDataValid(Context);
    TArray<FText> Warnings, Errors;
    Context.SplitIssues(Warnings, Errors);
    for (const FText& Error : Errors)
        UE_LOG(LogTemp, Error, TEXT("%s: %s"), *Asset->GetName(), *Error.ToString());
    return Result != EDataValidationResult::Invalid;
}
