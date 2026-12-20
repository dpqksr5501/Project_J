#include "Combat/Project_JCombatPresentationSet.h"
#include "Sound/SoundBase.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "Engine/StaticMesh.h"
#include "NiagaraSystem.h"
#include "NiagaraEffectType.h"
#endif

const FProject_JCombatVFXCueDefinition* UProject_JAttackPresentationProfile::FindCue(const FGameplayTag CueTag) const
{
	if (!CueTag.IsValid())
	{
		return nullptr;
	}

	for (const FProject_JCombatVFXCueDefinition& Cue : Cues)
	{
		if (Cue.CueTag.MatchesTagExact(CueTag))
		{
			return &Cue;
		}
	}
	return nullptr;
}

void UProject_JCombatPresentationSet::PostLoad()
{
	Super::PostLoad();
	CachedEntryCount = INDEX_NONE;
	ProfileIndexByTag.Reset();
}

void UProject_JCombatPresentationSet::RebuildProfileIndex() const
{
	ProfileIndexByTag.Reset();
	ProfileIndexByTag.Reserve(AttackPresentations.Num());
	for (int32 Index = 0; Index < AttackPresentations.Num(); ++Index)
	{
		const FGameplayTag Tag = AttackPresentations[Index].AttackTag;
		if (Tag.IsValid() && !ProfileIndexByTag.Contains(Tag))
		{
			// Preserve first-entry semantics identical to the linear scan.
			ProfileIndexByTag.Add(Tag, Index);
		}
	}
	CachedEntryCount = AttackPresentations.Num();
}

const UProject_JAttackPresentationProfile* UProject_JCombatPresentationSet::FindProfile(const FGameplayTag AttackTag) const
{
	if (!AttackTag.IsValid())
	{
		return nullptr;
	}

	// Small sets are faster with linear scan; larger sets (e.g. 40+ attacks) use a self-validating hash index.
	if (AttackPresentations.Num() <= 8)
	{
		for (const FProject_JCombatAttackPresentationEntry& Entry : AttackPresentations)
		{
			if (Entry.AttackTag.MatchesTagExact(AttackTag))
			{
				return Entry.Profile;
			}
		}
		return nullptr;
	}

	if (CachedEntryCount != AttackPresentations.Num())
	{
		RebuildProfileIndex();
	}
	if (const int32* Index = ProfileIndexByTag.Find(AttackTag))
	{
		if (AttackPresentations.IsValidIndex(*Index) && AttackPresentations[*Index].AttackTag.MatchesTagExact(AttackTag))
		{
			return AttackPresentations[*Index].Profile;
		}
		// Array was mutated in-place (e.g. in unit tests); rebuild once and re-query.
		RebuildProfileIndex();
		if (const int32* Refreshed = ProfileIndexByTag.Find(AttackTag))
		{
			return AttackPresentations[*Refreshed].Profile;
		}
	}
	return nullptr;
}

#if WITH_EDITOR
EDataValidationResult UProject_JAttackPresentationProfile::IsDataValid(FDataValidationContext& Context) const
{
	const auto Parent = Super::IsDataValid(Context);
	bool bValid = Parent != EDataValidationResult::Invalid;
	FGameplayTagContainer Seen;
	for (const auto& Cue : Cues)
	{
		const FLinearColor& Light = Cue.SurfaceRadiance;
		if (!FMath::IsFinite(Cue.VanishSpeedCmPerSec) || Cue.VanishSpeedCmPerSec < 0.f ||
			(Cue.bDirectionalWake && Cue.EchoSpacingCm <= 0.f) ||
			(Cue.VanishSpeedCmPerSec > 0.f && (Cue.EchoSpacingCm <= 0.f || Cue.VanishSpeedCmPerSec < 750.f)) ||
			!FMath::IsFinite(Cue.EchoSpacingCm) || Cue.EchoSpacingCm < 0.f || Cue.EchoSpacingCm > 400.f ||
			(Cue.EchoSpacingCm > 0.f && (Cue.EchoSpacingCm < 65.f || !Cue.bLooping || Cue.NiagaraSystem.IsNull() ||
			 Cue.AttachmentTarget != EProject_JCombatVFXAttachmentTarget::CharacterMesh)) ||
			!FMath::IsFinite(Cue.EnergyRadiusCm) || Cue.EnergyRadiusCm < 0.f || Cue.EnergyRadiusCm > 400.f ||
			(Cue.bSurfaceOnlyRelease && (Cue.EnergyRadiusCm <= 0.f || Cue.GroundPlacement != EProject_JCombatGroundPlacement::None)) ||
			(Cue.EnergyRadiusCm > 0.f && (Cue.bLooping || Cue.NiagaraSystem.IsNull() ||
			 Cue.AttachmentTarget != EProject_JCombatVFXAttachmentTarget::World)))
		{
			Context.AddError(FText::FromString(TEXT("Echoes require a character loop with 65-400 cm spacing. Energy needs a world one-shot within 400 cm. Surface-only bursts require a positive radius and no ground placement override.")));
			bValid = false;
		}
		if (!FMath::IsFinite(Light.R) || !FMath::IsFinite(Light.G) || !FMath::IsFinite(Light.B) ||
			!FMath::IsFinite(Light.A) || Light.A < 0.f || Light.A > 1.f || Light.R < 0.f || Light.G < 0.f || Light.B < 0.f)
		{
			Context.AddError(FText::FromString(TEXT("Surface radiance must be finite, non-negative and have opacity in [0,1].")));
			bValid = false;
		}
		if (!FMath::IsFinite(Cue.GroundPathLengthCm) || Cue.GroundPathLengthCm < 0.f || Cue.GroundPathLengthCm > 480.f ||
			(Cue.GroundPathLengthCm > 0.f && (Cue.GroundPlacement != EProject_JCombatGroundPlacement::Forward || Cue.GroundRangeCm > 120.f)))
		{
			Context.AddError(FText::FromString(TEXT("A ground line starts within 120 cm in front of its owner and travels up to 480 cm.")));
			bValid = false;
		}
		if (Cue.GroundPlacement != EProject_JCombatGroundPlacement::None &&
			(Cue.bLooping || Cue.NiagaraSystem.IsNull() || Cue.AttachmentTarget != EProject_JCombatVFXAttachmentTarget::World ||
			 !(Cue.GroundRangeCm > 0.f && Cue.GroundRangeCm <= 800.f)))
		{
			Context.AddError(FText::FromString(TEXT("Ground placement requires a bounded, one-shot world Niagara effect.")));
			bValid = false;
		}
		if (Cue.bFinishTrailInPlace && (!Cue.bLooping || Cue.bDestroyImmediatelyOnStop ||
			Cue.AttachmentTarget != EProject_JCombatVFXAttachmentTarget::Weapon ||
			Cue.AttachSocketName.IsNone() || Cue.NiagaraSystem.IsNull()))
		{
			Context.AddError(FText::FromString(TEXT("Only a looping weapon socket effect can finish its trail in place.")));
			bValid = false;
		}
		if (!Cue.CueTag.IsValid() || Seen.HasTagExact(Cue.CueTag) || !Cue.HasAnyPayload()
			|| (Cue.bUseContactFrame && (Cue.bLooping || Cue.AttachmentTarget != EProject_JCombatVFXAttachmentTarget::World
				|| Cue.SampledBladeLengthCm > 0.f || Cue.GroundPlacement != EProject_JCombatGroundPlacement::None))
			|| (!Cue.NiagaraSystem.IsNull() && !Cue.WorldBurstMesh.IsNull()))
		{
			Context.AddError(FText::FromString(TEXT("Combat presentation cues require unique valid tags, at least one visual or audio payload, and at most one visual payload."))); bValid = false;
		}
		else if (!Cue.WorldBurstMesh.IsNull())
		{
			if (Cue.bLooping || Cue.AttachmentTarget != EProject_JCombatVFXAttachmentTarget::World
				|| !(Cue.BurstSeconds >= .05f && Cue.BurstSeconds <= FProject_JCombatVFXCueDefinition::MaxBurstSeconds)
				|| !FMath::IsFinite(Cue.SampledBladeLengthCm) || Cue.SampledBladeLengthCm < 0.f
				|| (Cue.SampledBladeLengthCm > 0.f && (Cue.BladeBaseSocket.IsNone() || Cue.AttachSocketName.IsNone()))
				|| !IsValid(Cue.WorldBurstMesh.LoadSynchronous()))
			{
				Context.AddError(FText::FromString(TEXT("Invalid world mesh burst.")));
				bValid = false;
			}
		}
		else if (!Cue.NiagaraSystem.IsNull())
		{
			if (const auto* System = Cue.NiagaraSystem.LoadSynchronous(); !IsValid(System))
			{
				// This is an explicit editor validation boundary, never a frame/cue
				// execution path. Retain the hard property's existence/type guarantee.
				Context.AddError(FText::FromString(FString::Printf(TEXT("Combat VFX system is missing or is not Niagara: %s"),
					*Cue.NiagaraSystem.ToSoftObjectPath().ToString()))); bValid = false;
			}
			else
			{
				const auto& Parameters = System->GetExposedParameters();
				for (const auto& Entry : Cue.ColorOverrides)
				{
					const FLinearColor& Color = Entry.Value;
					const bool bColorParameter = Parameters.IndexOf({FNiagaraTypeDefinition::GetColorDef(), Entry.Key}) != INDEX_NONE
						|| Parameters.IndexOf({FNiagaraTypeDefinition::GetVec3Def(), Entry.Key}) != INDEX_NONE;
					if (!bColorParameter ||
						!FMath::IsFinite(Color.R) || !FMath::IsFinite(Color.G) || !FMath::IsFinite(Color.B) || !FMath::IsFinite(Color.A))
					{
						Context.AddError(FText::FromString(FString::Printf(TEXT("Invalid Niagara color override: %s"), *Entry.Key.ToString())));
						bValid = false;
					}
				}
				for (const auto& Entry : Cue.FloatOverrides)
				{
					if (!Parameters.GetParameterOptionalValue<float>({FNiagaraTypeDefinition::GetFloatDef(), Entry.Key}).IsSet() || !FMath::IsFinite(Entry.Value))
					{
						Context.AddError(FText::FromString(FString::Printf(TEXT("Invalid Niagara float override: %s"), *Entry.Key.ToString())));
						bValid = false;
					}
				}
				// Scalability resume keeps the component registered after culling. A
				// one-shot has no tracked Niagara component for a matching notify or
				// attack end to retire, even when a scalar cue lease exists.
				// Reaction is EffectType-wide in UE5.8; current-platform culling being
				// disabled does not make this lifetime safe on another platform/quality.
				const auto* Type = System->GetEffectType();
				if (!Cue.bLooping && Type && (Type->CullReaction == ENiagaraCullReaction::DeactivateResume ||
					Type->CullReaction == ENiagaraCullReaction::DeactivateImmediateResume ||
					Type->CullReaction == ENiagaraCullReaction::PauseResume))
				{
					Context.AddError(FText::FromString(FString::Printf(
						TEXT("Combat VFX cue '%s' has no tracked notify-owned Niagara lifetime (bLooping=false), but system '%s' uses resumable EffectType '%s'. One-shots require a non-resuming policy."),
						*Cue.CueTag.ToString(), *System->GetPathName(), *Type->GetPathName())));
					bValid = false;
				}
			}
		}
		if (!Cue.Sound.IsNull())
		{
			if (!FMath::IsFinite(Cue.SoundVolumeMultiplier) || Cue.SoundVolumeMultiplier < 0.f || Cue.SoundVolumeMultiplier > 4.f
				|| !FMath::IsFinite(Cue.SoundPitchMultiplier) || Cue.SoundPitchMultiplier < 0.25f || Cue.SoundPitchMultiplier > 4.f
				|| !FMath::IsFinite(Cue.SoundPitchVariance) || Cue.SoundPitchVariance < 0.f || Cue.SoundPitchVariance > 0.5f
				|| !IsValid(Cue.Sound.LoadSynchronous()))
			{
				Context.AddError(FText::FromString(FString::Printf(TEXT("Combat cue '%s' has an invalid Sound asset or audio parameters."), *Cue.CueTag.ToString())));
				bValid = false;
			}
		}
		Seen.AddTag(Cue.CueTag);
	}
	return bValid ? EDataValidationResult::Valid : EDataValidationResult::Invalid;
}
void UProject_JCombatPresentationSet::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	CachedEntryCount = INDEX_NONE;
	ProfileIndexByTag.Reset();
	Super::PostEditChangeProperty(Event);
}

EDataValidationResult UProject_JCombatPresentationSet::IsDataValid(FDataValidationContext& Context) const
{
	const auto Parent = Super::IsDataValid(Context);
	bool bValid = Parent != EDataValidationResult::Invalid;
	FGameplayTagContainer Seen;
	for (const auto& Entry : AttackPresentations)
	{
		if (!Entry.AttackTag.IsValid() || Seen.HasTagExact(Entry.AttackTag) || !Entry.Profile)
		{
			Context.AddError(FText::FromString(TEXT("Combat presentation entries require unique valid attack tags and a profile."))); bValid = false;
		}
		Seen.AddTag(Entry.AttackTag);
	}
	return bValid ? EDataValidationResult::Valid : EDataValidationResult::Invalid;
}
#endif
