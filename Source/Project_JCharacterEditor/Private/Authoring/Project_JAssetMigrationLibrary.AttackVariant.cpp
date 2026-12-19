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

bool UProject_JAssetMigrationLibrary::BuildAttackWindow(UAnimMontage* Montage, UAnimSequence* Clip, float Start, float End, float Blend)
{
    if (!Montage || !Clip || Montage->SlotAnimTracks.Num() != 1 || Montage->CompositeSections.IsEmpty() ||
        Montage->GetSkeleton() != Clip->GetSkeleton() || !Clip->HasRootMotion() ||
        !(Start >= 0 && End > Start + .18f && End <= Clip->GetPlayLength() + .0001f && Blend > 0 && Blend < .3f)) return false;
    Montage->Modify();
    Montage->Notifies.Reset();
    Montage->CompositeSections.SetNum(1);
    auto& Section = Montage->CompositeSections[0];
    Section.NextSectionName = NAME_None;
    auto& Segments = Montage->SlotAnimTracks[0].AnimTrack.AnimSegments;
    Segments.Reset();
    auto& Segment = Segments.AddDefaulted_GetRef();
    Segment.SetAnimReference(Clip, true);
    Segment.AnimStartTime = Start;
    Segment.AnimEndTime = FMath::Min(End, Clip->GetPlayLength());
    Segment.StartPos = 0.f;
    Segment.AnimPlayRate = 1.f;
    Segment.LoopingCount = 1;
    Montage->BlendIn.SetBlendTime(Blend);
    Montage->BlendOut.SetBlendTime(.115f);
    Montage->BlendOutTriggerTime = -1.f;
    Montage->RateScale = 1.f;
    Montage->SetCompositeLength(Montage->CalculateSequenceLength());
    Section.Link(Montage, 0.f);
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
