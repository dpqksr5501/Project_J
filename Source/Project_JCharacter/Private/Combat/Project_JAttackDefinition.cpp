#include "Combat/Project_JAttackDefinition.h"
#include "Animation/Project_JAnimNotify_GroundStrike.h"
#include "Animation/Project_JAnimNotify_EffectContact.h"
#include "Animation/Project_JAnimNotify_StrikePulse.h"
#include "Animation/Skeleton.h"
#include "GameplayEffect.h"
#include "GameplayEffectComponents/AdditionalEffectsGameplayEffectComponent.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Project_JAnimNotifyState_MeleeHit.h"
#include "Animation/Project_JAnimNotifyState_CombatPresentationCue.h"
#include "Engine/SkeletalMesh.h"

#if WITH_EDITOR
#include "Animation/Project_JAnimNotify_ReleaseAttack.h"
#include "Movement/Project_JMontageLocomotionHandoff.h"
#include "Movement/Project_JMontageVerticalMotion.h"
#include "Validation/Project_JDataValidation.h"
#endif

FName UProject_JAttackDefinition::GetPlaybackEntrySection() const
{
	if (MontageSectionName.IsNone() && WarningPolicy == EProject_JAttackWarningPolicy::MontageAttention && Montage)
		return Montage->GetSectionName(Montage->GetSectionIndexFromPosition(0.f));
	return MontageSectionName;
}

FString UProject_JAttackDefinition::GetWarningContractFailure() const
{
	if (WarningPolicy == EProject_JAttackWarningPolicy::GroundArea)
	{
		return !bMontageDriven && DamageEffect && AttackTag.IsValid() && MovementPolicy == EProject_JAttackMovementPolicy::InPlace
			? FString()
			: TEXT("GroundArea needs a non-montage, in-place attack with an attack tag and a damage effect.");
	}
	if (WarningPolicy != EProject_JAttackWarningPolicy::MontageAttention) return {};
	if (!bMontageDriven || !Montage || !RequiredWarningCue.IsValid())
		return TEXT("MontageAttention requires a montage-driven attack, its montage and RequiredWarningCue.");
	const float EffectiveRate = PlayRate * Montage->RateScale;
	if (!FMath::IsFinite(PlayRate) || PlayRate <= 0.f || !FMath::IsFinite(EffectiveRate) || EffectiveRate <= 0.f)
		return TEXT("The required warning needs finite forward montage playback.");
	const int32 Section = Montage->GetSectionIndex(GetPlaybackEntrySection());
	if (Section == INDEX_NONE) return TEXT("The required warning's entry section does not exist.");
	float EntryStart, EntryEnd;
	Montage->GetSectionStartAndEndTime(Section, EntryStart, EntryEnd);
	float FirstHit = EntryEnd;
	float WarningStart = EntryEnd;
	int32 Producers = 0;
	for (const FAnimNotifyEvent& Event : Montage->Notifies)
	{
		const float Time = Event.GetTime();
		if (!(Time >= EntryStart && Time < EntryEnd)) continue;
		if (Cast<UProject_JAnimNotifyState_MeleeHit>(Event.NotifyStateClass))
			FirstHit = FMath::Min(FirstHit, Event.GetTriggerTime());
		const auto* Cue = Cast<UProject_JAnimNotifyState_CombatPresentationCue>(Event.NotifyStateClass);
		if (!Cue || !Cue->IsGameplayWarning() || Cue->GetCueTag() != RequiredWarningCue) continue;
		if (const FString Failure = Cue->GetWarningEventFailure(Event); !Failure.IsEmpty()) return Failure;
		if (Event.GetTime() + Event.GetDuration() > EntryEnd + KINDA_SMALL_NUMBER)
			return TEXT("The required warning must finish within the attack entry section.");
		++Producers;
		WarningStart = Event.GetTriggerTime();
	}
	if (Producers != 1) return FString::Printf(TEXT("Expected one Gameplay Warning '%s' in the attack entry section; found %d."), *RequiredWarningCue.ToString(), Producers);
	if (!(WarningStart < FirstHit)) return TEXT("The required warning must begin before the first melee hit window.");
	return {};
}

FString UProject_JAttackDefinition::GetMeleeTrajectoryFailure(const USkeletalMesh* SourceMesh) const
{
    if (!MeleeTrajectory.bEnabled) return {};
    if (const FString Failure = GetMeleeTrajectoryFailure(SourceMesh, MeleeTrajectory); !Failure.IsEmpty()) return Failure;
    if (AdditionalMeleeTrajectories.Num() >= Montage->Notifies.Num())
        return TEXT("Enabled attack has too many additional melee paths.");
    int32 PreviousIndex = MeleeTrajectory.NotifyIndex;
    float PreviousEnd = MeleeTrajectory.WindowEnd;
    for (const auto& Path : AdditionalMeleeTrajectories)
    {
        if (Path.NotifyIndex <= PreviousIndex || Path.WindowStart < PreviousEnd)
            return TEXT("Additional melee paths require unique ordered and disjoint notify windows.");
        if (const FString Failure = GetMeleeTrajectoryFailure(SourceMesh, Path); !Failure.IsEmpty()) return Failure;
        PreviousIndex = Path.NotifyIndex;
        PreviousEnd = Path.WindowEnd;
    }
    return {};
}

const FProject_JMeleeTrajectory* UProject_JAttackDefinition::FindMeleeTrajectory(const FAnimNotifyEvent& Event) const
{
    if (!MeleeTrajectory.bEnabled || !Montage || Event.GetLinkedMontage() != Montage.Get()) return nullptr;
    const auto Matches = [&](const FProject_JMeleeTrajectory& Path)
    {
        return Path.bEnabled && Montage->Notifies.IsValidIndex(Path.NotifyIndex)
            && Montage->Notifies[Path.NotifyIndex].NotifyStateClass == Event.NotifyStateClass
            && Path.WindowStart == Event.GetTriggerTime() && Path.WindowEnd == Event.GetEndTriggerTime();
    };
    if (Matches(MeleeTrajectory)) return &MeleeTrajectory;
    return AdditionalMeleeTrajectories.FindByPredicate(Matches);
}

FString UProject_JAttackDefinition::GetMeleeTrajectoryFailure(const USkeletalMesh* SourceMesh, const FProject_JMeleeTrajectory& Path) const
{
    if (const FString Failure=Path.GetValidationFailure(); !Failure.IsEmpty()) return Failure;
    if (HitSpec.SlashReachCm > 0.f && Path.bUseBladeTipOffset &&
        Path.Keys.ContainsByPredicate([](const auto& Key){ return !Key.BladeDirection.IsNormalized(); }))
        return TEXT("An extended slash needs a baked blade direction at every sample.");
    if (!Path.bEnabled || !bMontageDriven || !Montage || !MontageSectionName.IsNone() ||
        MovementPolicy==EProject_JAttackMovementPolicy::RootMotionWarped || !FMath::IsFinite(PlayRate) || PlayRate<=0 ||
        !SourceMesh || Path.SourceMesh.ToSoftObjectPath()!=FSoftObjectPath(SourceMesh) || Path.SourceMontage.ToSoftObjectPath()!=FSoftObjectPath(Montage.Get()))
        return TEXT("Enabled melee path requires its selected mesh, montage and forward unwarped execution.");
    if (!Montage->Notifies.IsValidIndex(Path.NotifyIndex) || Montage->Notifies.Num()>64 || Montage->SlotAnimTracks.Num()!=1)
        return TEXT("Enabled melee path has an unsupported montage or missing notify.");
    const auto& Event=Montage->Notifies[Path.NotifyIndex];
    const auto* Notify=Cast<UProject_JAnimNotifyState_MeleeHit>(Event.NotifyStateClass.Get());
    const FAnimSegment* Segment = FProject_JMeleeTrajectory::FindWindowSegment(*Montage, Path.WindowStart, Path.WindowEnd);
    if (Event.IsBranchingPoint() || Event.GetLinkedMontage()!=Montage.Get() || !Notify || Notify->GetTraceSocketName()!=Path.SocketName ||
        Event.GetTriggerTime()!=Path.WindowStart || Event.GetEndTriggerTime()!=Path.WindowEnd ||
        Path.bUseBladeTipOffset!=HitSpec.bUseCanonicalBladeTipOffset || Path.BladeTipOffset!=(HitSpec.bUseCanonicalBladeTipOffset?HitSpec.CanonicalBladeTipOffset:FVector::ZeroVector) ||
        !Segment || Segment->LoopingCount!=1 || !FMath::IsFinite(Segment->AnimPlayRate) || Segment->AnimPlayRate<=0 ||
        Event.NotifyStateClass->GetClass()!=UProject_JAnimNotifyState_MeleeHit::StaticClass())
        return TEXT("Enabled melee path no longer matches its queued source window, segment, socket or tip.");
    const auto* Sequence=Cast<UAnimSequence>(Segment->GetAnimReference());
    if (!Sequence || Sequence->IsValidAdditive() ||
        !FProject_JMeleeTrajectory::HasDeclaredSkeletonCompatibility(Sequence->GetSkeleton(), SourceMesh->GetSkeleton()) ||
        !FProject_JMeleeTrajectory::HasDeclaredSkeletonCompatibility(Sequence->GetSkeleton(), Montage->GetSkeleton()))
        return TEXT("Enabled melee path requires a non-additive sequence compatible with the montage and mesh skeletons.");
    return {};
}

void UProject_JAttackSet::PostLoad()
{
	Super::PostLoad();
	CachedAttackCount = INDEX_NONE;
	AttackIndexByTag.Reset();
}

void UProject_JAttackSet::RebuildAttackIndex() const
{
	AttackIndexByTag.Reset();
	AttackIndexByTag.Reserve(Attacks.Num());
	for (int32 Index = 0; Index < Attacks.Num(); ++Index)
	{
		const UProject_JAttackDefinition* Attack = Attacks[Index];
		if (Attack && Attack->AttackTag.IsValid() && !AttackIndexByTag.Contains(Attack->AttackTag))
		{
			AttackIndexByTag.Add(Attack->AttackTag, Index);
		}
	}
	CachedAttackCount = Attacks.Num();
}

const UProject_JAttackDefinition* UProject_JAttackSet::FindAttack(const FGameplayTag AttackTag) const
{
	if (!AttackTag.IsValid())
	{
		return nullptr;
	}

	if (Attacks.Num() <= 8)
	{
		for (const UProject_JAttackDefinition* Attack : Attacks)
		{
			if (Attack && Attack->AttackTag.MatchesTagExact(AttackTag))
			{
				return Attack;
			}
		}
		return nullptr;
	}

	if (CachedAttackCount != Attacks.Num())
	{
		RebuildAttackIndex();
	}
	if (const int32* Index = AttackIndexByTag.Find(AttackTag))
	{
		if (Attacks.IsValidIndex(*Index) && Attacks[*Index] && Attacks[*Index]->AttackTag.MatchesTagExact(AttackTag))
		{
			return Attacks[*Index];
		}
		RebuildAttackIndex();
		if (const int32* Refreshed = AttackIndexByTag.Find(AttackTag))
		{
			return Attacks[*Refreshed];
		}
	}
	return nullptr;
}

#if WITH_EDITOR
EDataValidationResult UProject_JAttackDefinition::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	bool bHasError = Result == EDataValidationResult::Invalid;
	const bool bConfiguredTravel = !TravelCm.IsNearlyZero() || TravelEndPosition != 0.f ||
		TravelFrame != EProject_JTravelFrame::Camera || bRequireRightAngle || !TravelGroup.IsNone() || MaxConsecutiveTravel;
	if (bConfiguredTravel && (!HasAuthoredTravel() || !Montage || TravelEndPosition > Montage->GetPlayLength() ||
		TravelCm.ContainsNaN() || TravelCm.Size() < 1. || TravelCm.Size() > 3400. ||
		(TravelCm.X != 0. && TravelCm.Y != 0.) || TravelGroup.IsNone() != (MaxConsecutiveTravel == 0) ||
		(TravelFrame == EProject_JTravelFrame::SavedFacing && UseOrigin.IsNone()) ||
		(ReturnDistanceCm > 0.f && (TravelFrame != EProject_JTravelFrame::SavedFacing || TravelCm.X != -ReturnDistanceCm)) ||
		!PassageCornerCm.IsNearlyZero() || (!PassageEndCm.IsNearlyZero() && !PassageEndCm.Equals(TravelCm))))
		Project_J::DataValidation::AddError(Context,bHasError,NSLOCTEXT("ProjectJAttackDefinition","Travel","Invalid grounded travel axis, references, gate or motion end."));
	if (PassageEndCm.ContainsNaN() || PassageCornerCm.ContainsNaN() || PassageEndCm.Size() > (HasAuthoredTravel() ? 3400. : 3000.) ||
		PassageCornerCm.Size() > 3000. || (PassageEndCm.IsNearlyZero() && !PassageCornerCm.IsNearlyZero()))
		Project_J::DataValidation::AddError(Context,bHasError,NSLOCTEXT("ProjectJAttackDefinition","Passage","Invalid crossing path."));
	if (!(OriginForwardCm >= 0.f && OriginForwardCm <= 3000.f && ReturnDistanceCm >= 0.f && ReturnDistanceCm <= 3000.f)
		|| (SaveOrigin.IsNone() && OriginForwardCm > 0.f) || (!SaveOrigin.IsNone() && !UseOrigin.IsNone())
		|| (UseOrigin.IsNone() != (OriginCost == 0))
		|| (UseOrigin.IsNone() && (bChainTokenOnly || bAimFromOrigin || bRecallToOwner || ReturnDistanceCm > 0.f))
		|| (int32(bChainTokenOnly) + int32(bAimFromOrigin) + int32(bRecallToOwner) + int32(ReturnDistanceCm > 0.f) > 1))
		Project_J::DataValidation::AddError(Context,bHasError,NSLOCTEXT("ProjectJAttackDefinition","ChainOrigin","Invalid chain origin source, consumption or direction."));
	if (!(SharedCooldownSeconds >= 0.f && SharedCooldownSeconds <= 120.f) ||
		(SharedCooldownSeconds > 0.f && (CooldownBlockedTags.IsEmpty() || NodeCooldownEffect)) ||
		!(FrontalGuardSeconds >= 0.f && FrontalGuardSeconds <= 1.f) ||
		!(ResolveHealthFraction >= 0.f && ResolveHealthFraction <= .25f) ||
		(FrontalGuardSeconds > 0.f && ResolveHealthFraction > 0.f))
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "NodeEffectContract",
			"Timed cooldown needs tags and no separate cooldown effect. Guard and resolve are mutually exclusive and must be in range."));
	if (const FString Failure = GetWarningContractFailure(); !Failure.IsEmpty())
		Project_J::DataValidation::AddError(Context, bHasError, FText::FromString(Failure));
	if (WarningPolicy == EProject_JAttackWarningPolicy::Legacy &&
		(Context.GetValidationUsecase() == EDataValidationUsecase::Save || Context.GetValidationUsecase() == EDataValidationUsecase::PreSubmit))
	{
		Project_J::DataValidation::AddWarning(Context, NSLOCTEXT("ProjectJAttackDefinition", "UnclassifiedWarningPolicy",
			"WarningPolicy is Legacy. Classify this attack when editing its warning behavior; existing execution is preserved."));
	}
	if (const FString Failure=MeleeTrajectory.GetValidationFailure(); !Failure.IsEmpty())
	{ Project_J::DataValidation::AddError(Context,bHasError,FText::FromString(Failure)); }
	if (!MeleeTrajectory.bEnabled && !AdditionalMeleeTrajectories.IsEmpty())
	{ Project_J::DataValidation::AddError(Context,bHasError,NSLOCTEXT("ProjectJAttackDefinition", "MissingPrimaryTrajectory", "Additional melee windows require an enabled primary trajectory.")); }
	uint8 ContactMask = 0;
	if (Montage)
	{
		for (const auto& Event : Montage->Notifies)
		{
			const auto* Contact = Cast<UProject_JAnimNotify_EffectContact>(Event.Notify.Get());
			if (!Contact || Contact->Attack.Get() != this) continue;
			if (!Contact->IsGeometryValid() || !UsesWeaponSweep() || !DamageEffect || !Event.bTriggerOnDedicatedServer ||
				(ContactMask & (1u << Contact->SampleIndex)) ||
				(!MontageSectionName.IsNone() && Montage->GetSectionName(Montage->GetSectionIndexFromPosition(Event.GetTime())) != MontageSectionName))
			{
				Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "BadEffectContact",
					"Effect contact needs a damage sweep, valid geometry and a unique server-enabled sample in its own attack section."));
				break;
			}
			ContactMask |= 1u << Contact->SampleIndex;
		}
	}
	if (SeamAction != EProject_JCombatSeam::None && (SeamSample >= 8 || !(ContactMask & (1u << SeamSample))))
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "SeamContact",
			"A seam action requires its selected server contact sample."));
	uint8 PulseMask = 0;
	bool bInvalidPulses = !FMath::IsFinite(PulseRadiusCm) || PulseRadiusCm < 0 || PulseRadiusCm > 240.f
		|| !FMath::IsFinite(PulseForwardOffsetCm) || PulseForwardOffsetCm < 0.f || PulseForwardOffsetCm > 240.f;
	if (Montage)
		for (const auto& Event : Montage->Notifies)
			if (const auto* Pulse = Cast<UProject_JAnimNotify_StrikePulse>(Event.Notify.Get()); Pulse &&
				(MontageSectionName.IsNone() || Montage->GetSectionName(Montage->GetSectionIndexFromPosition(Event.GetTime())) == MontageSectionName))
			{
				if (Pulse->PulseIndex >= 8 || !Event.bTriggerOnDedicatedServer || (PulseMask & (1u << Pulse->PulseIndex))) bInvalidPulses = true;
				else PulseMask |= 1u << Pulse->PulseIndex;
			}
	if (bInvalidPulses || ((PulseRadiusCm > 0) != (PulseMask != 0)) || (PulseMask && GroundStrike.Placement != EProject_JCombatGroundPlacement::None))
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "StrikePulses",
			"Strike pulses need a valid radius, unique server-enabled beats and exclusive ownership of area damage."));
	if (GroundStrike.Placement != EProject_JCombatGroundPlacement::None)
	{
		int32 Releases = 0;
		if (Montage)
			for (const auto& Event : Montage->Notifies)
				if (Event.Notify && Event.Notify->IsA<UProject_JAnimNotify_GroundStrike>() && Event.bTriggerOnDedicatedServer &&
					(MontageSectionName.IsNone() || Montage->GetSectionName(Montage->GetSectionIndexFromPosition(Event.GetTime())) == MontageSectionName))
					++Releases;
		const bool bWave = GroundStrike.PathLengthCm > 0.f;
		if (Releases != 1 || !(GroundStrike.RangeCm > 0.f && GroundStrike.RangeCm <= 800.f) ||
			!(GroundStrike.RadiusCm > 0.f && GroundStrike.RadiusCm <= 400.f) ||
			!(GroundStrike.PathLengthCm >= 0.f && GroundStrike.PathLengthCm <= 480.f) ||
			!(GroundStrike.SpreadSeconds >= 0.f && GroundStrike.SpreadSeconds <= 1.f) || (bWave && GroundStrike.SpreadSeconds > 0.f) ||
			(bWave && (GroundStrike.Placement != EProject_JCombatGroundPlacement::Forward || GroundStrike.RangeCm > 120.f)))
			Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "InvalidGroundRelease",
				"Ground skills require one server-enabled Ground Strike in the active montage section and valid placement dimensions."));
	}
	if (!AttackTag.IsValid())
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "MissingTag", "AttackTag is required."));
	}
	if ((bMontageDriven || MovementPolicy != EProject_JAttackMovementPolicy::InPlace) && !Montage)
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "MissingMontage", "Montage is required."));
	}
	if (!FMath::IsFinite(PlayRate) || PlayRate <= 0.0f)
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "InvalidPlayRate", "PlayRate must be greater than zero."));
	}
	if (!MontageSectionName.IsNone())
	{
		const UAnimMontage* LoadedMontage = Montage.Get();
		if (!LoadedMontage || LoadedMontage->GetSectionIndex(MontageSectionName) == INDEX_NONE)
		{
			Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "MissingSection", "MontageSectionName does not exist in the referenced montage."));
		}
	}
	if (MovementPolicy == EProject_JAttackMovementPolicy::RootMotionWarped)
	{
		Project_J::DataValidation::AddWarning(Context, NSLOCTEXT("ProjectJAttackDefinition", "WarpExecutor", "RootMotionWarped requires an executor that configures Motion Warping targets; native Melee does not supply targets."));
	}
	if (Montage && MovementPolicy == EProject_JAttackMovementPolicy::RootMotionMontage && !Montage->HasRootMotion())
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "MissingMontageRootMotion",
			"RootMotionMontage requires a montage with an enabled root-motion animation sequence."));
	}
	if (const auto* Handoff = Montage ? Montage->FindMetaDataByClass<UProject_JMontageLocomotionHandoff>() : nullptr)
	{
		if (const FString Failure = Handoff->GetValidationFailure(*Montage); !Failure.IsEmpty())
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::FromString(Failure));
		}
		if (Handoff->RecoveryStart >= 0.f && Montage->Notifies.ContainsByPredicate([Handoff](const FAnimNotifyEvent& Notify)
		{
			return Notify.GetEndTriggerTime() > Handoff->RecoveryStart && Notify.NotifyStateClass
				&& (Notify.NotifyStateClass->IsA<UProject_JAnimNotifyState_MeleeHit>()
					|| Notify.NotifyStateClass->IsA<UProject_JAnimNotifyState_CombatPresentationCue>());
		}))
		{
			Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "EarlyRecovery",
				"Locomotion recovery must follow the melee hit and combat presentation windows."));
		}
	}
	if (Montage && UProject_JAnimNotify_ReleaseAttack::HasRelease(*Montage))
	{
		if (!bMontageDriven || bLockLocomotionDuringAction || bUseFlyingMovementModeForRootMotion
			|| MovementPolicy == EProject_JAttackMovementPolicy::RootMotionWarped
			|| Montage->FindMetaDataByClass<UProject_JMontageVerticalMotion>()
			|| Montage->FindMetaDataByClass<UProject_JMontageAirLift>())
		{
			Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "InvalidVisualRecoveryPolicy",
				"Visual recovery requires a grounded, montage-driven attack that can release locomotion."));
		}
		if (const FString Failure = UProject_JAnimNotify_ReleaseAttack::GetValidationFailure(*Montage); !Failure.IsEmpty())
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::FromString(Failure));
		}
	}
	float PreviousEnd = 0.f;
	for (const auto& Window : BladeWindows)
	{
		if (!Montage || !bMontageDriven || Window.Begin < PreviousEnd || !Window.IsValid(Montage->GetPlayLength()))
		{
			Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "BladeWindows", "Blade contact requires ordered, finite, non-overlapping windows within the montage."));
			break;
		}
		PreviousEnd = Window.End;
	}
	if (bOverrideGripIK && (!FMath::IsFinite(PrimaryGripIKAlpha) || PrimaryGripIKAlpha < 0.0f || PrimaryGripIKAlpha > 1.0f ||
		!FMath::IsFinite(SecondaryGripIKAlpha) || SecondaryGripIKAlpha < 0.0f || SecondaryGripIKAlpha > 1.0f))
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "InvalidGripAlpha", "Attack grip IK alphas must be between zero and one."));
	}
	if (!FMath::IsFinite(HitSpec.SlashReachCm) || HitSpec.SlashReachCm < 0.f || HitSpec.SlashReachCm > 60.f)
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "InvalidSlashReach", "Slash reach must be finite and between 0 and 60 cm."));
	}
	if (!FMath::IsFinite(HitSpec.TraceDistance) || HitSpec.TraceDistance <= 0.0f ||
		!FMath::IsFinite(HitSpec.TraceRadius) || HitSpec.TraceRadius < 0.0f)
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "InvalidTraceDimensions", "TraceDistance must be positive and TraceRadius must be non-negative; TraceDistance bounds submitted root travel per frame, not blade reach."));
	}
	if (NPCMaxMeleeTargets < 1 || NPCMaxMeleeTargets > MaxNPCMeleeTargets)
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "InvalidNPCTargetLimit",
			"NPCMaxMeleeTargets must be between 1 and 32; 1 retains the locked-target NPC attack."));
	}
	if (HitSpec.bUseCanonicalBladeTipOffset &&
		(HitSpec.CanonicalBladeTipOffset.IsNearlyZero() || HitSpec.CanonicalBladeTipOffset.ContainsNaN()))
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "InvalidCanonicalBladeTip", "CanonicalBladeTipOffset must be finite and non-zero when enabled; set it relative to the Melee Hit Notify Leader SocketName."));
	}
	if (DamageSetByCallerTag.IsValid() && !FMath::IsFinite(DamageMagnitude))
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "InvalidDamageMagnitude",
			"DamageMagnitude must be finite when DamageSetByCallerTag is set."));
	}
	if (!DamageEffect)
	{
		Project_J::DataValidation::AddWarning(Context, NSLOCTEXT("ProjectJAttackDefinition", "MissingDamageEffect", "DamageEffect is empty; this attack will not apply server damage."));
	}
	else if (const auto* Effect = DamageEffect->GetDefaultObject<UGameplayEffect>();
		Effect->Modifiers.IsEmpty() && Effect->Executions.IsEmpty() &&
		(!Effect->FindComponent<UAdditionalEffectsGameplayEffectComponent>() ||
			Effect->FindComponent<UAdditionalEffectsGameplayEffectComponent>()->OnApplicationGameplayEffects.IsEmpty()))
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJAttackDefinition", "NoDamagePayload",
			"DamageEffect has no modifier, execution or conditional effect. A persistent combat-state effect cannot serve as damage."));
	}
	return Project_J::DataValidation::MakeResult(Result, bHasError);
}

void UProject_JAttackSet::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	CachedAttackCount = INDEX_NONE;
	AttackIndexByTag.Reset();
	Super::PostEditChangeProperty(Event);
}

EDataValidationResult UProject_JAttackSet::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	bool bHasError = Result == EDataValidationResult::Invalid;
	TSet<FGameplayTag> SeenTags;
	for (int32 Index = 0; Index < Attacks.Num(); ++Index)
	{
		const UProject_JAttackDefinition* Attack = Attacks[Index];
		if (!Attack)
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::Format(NSLOCTEXT("ProjectJAttackSet", "NullAttack", "Attacks[{0}] is null."), FText::AsNumber(Index)));
			continue;
		}
		if (SeenTags.Contains(Attack->AttackTag))
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::Format(NSLOCTEXT("ProjectJAttackSet", "DuplicateAttack", "AttackTag '{0}' is duplicated."), FText::FromString(Attack->AttackTag.ToString())));
		}
		SeenTags.Add(Attack->AttackTag);
	}
	return Project_J::DataValidation::MakeResult(Result, bHasError);
}
#endif
