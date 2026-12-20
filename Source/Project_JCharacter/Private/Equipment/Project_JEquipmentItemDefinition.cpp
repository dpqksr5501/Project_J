#include "Equipment/Project_JEquipmentItemDefinition.h"

#if WITH_EDITOR
#include "GameplayEffect.h"
#include "Misc/DataValidation.h"
#include "Validation/Project_JDataValidation.h"

EDataValidationResult UProject_JEquipmentItemDefinition::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	bool bHasError = Result == EDataValidationResult::Invalid;
	if (!IntegratedAppearance.IsNone() && (!EquipmentMesh.IsNull() || !AttachSocketName.IsNone() ||
		PoseMode != EProject_JEquipmentPoseMode::LeaderPose || EquipmentSlot == EProject_JEquipmentSlot::Weapon ||
		EquipmentSlot == EProject_JEquipmentSlot::Mount))
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJEquipmentItemDefinition",
			"ConflictingAppearance", "Integrated clothing uses avatar sections. Do not assign a second mesh, socket, weapon, mount or Copy Pose driver."));
	}
	if(PoseMode == EProject_JEquipmentPoseMode::CopyPose && !AttachSocketName.IsNone())
	{
		Project_J::DataValidation::AddError(Context,bHasError,NSLOCTEXT("ProjectJEquipmentItemDefinition","CopyPoseSocket","CopyPose equipment follows a body mesh and must not specify AttachSocketName."));
	}

	if (EquipmentSlot == EProject_JEquipmentSlot::None)
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJEquipmentItemDefinition", "MissingEquipmentSlot", "EquipmentSlot must not be None."));
	}

	if (StatApplicationPolicy == EProject_JEquipmentStatApplicationPolicy::GameplayEffectsOnly && EquipmentEffects.IsEmpty())
	{
		Project_J::DataValidation::AddWarning(Context, NSLOCTEXT("ProjectJEquipmentItemDefinition", "EffectsOnlyNoEffects", "StatApplicationPolicy is GameplayEffectsOnly, but no EquipmentEffects are assigned."));
	}

	if (StatApplicationPolicy == EProject_JEquipmentStatApplicationPolicy::StatModifiersOnly && StatModifiers.IsEmpty())
	{
		Project_J::DataValidation::AddWarning(Context, NSLOCTEXT("ProjectJEquipmentItemDefinition", "StatsOnlyNoStats", "StatApplicationPolicy is StatModifiersOnly, but no StatModifiers are assigned."));
	}
	if (StatApplicationPolicy == EProject_JEquipmentStatApplicationPolicy::StatModifiersOnly)
	{
		Project_J::DataValidation::AddWarning(Context, NSLOCTEXT("ProjectJEquipmentItemDefinition", "LegacyStatModifiers", "StatModifiersOnly is a compatibility path. Prefer authored infinite GameplayEffects for new equipment."));
	}

	for (int32 EffectIndex = 0; EffectIndex < EquipmentEffects.Num(); ++EffectIndex)
	{
		if (!EquipmentEffects[EffectIndex])
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::Format(
				NSLOCTEXT("ProjectJEquipmentItemDefinition", "MissingEquipmentEffect", "EquipmentEffects[{0}] has no GameplayEffect class."),
				FText::AsNumber(EffectIndex)));
		}
		else if (EquipmentEffects[EffectIndex]->GetDefaultObject<UGameplayEffect>()->DurationPolicy == EGameplayEffectDurationType::Instant)
		{
			Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJEquipmentItemDefinition", "EffectLifetime", "EquipmentEffects must have a removable lifetime. Prefer Infinite equipment buffs; Instant equip actions require a separate execution path."));
		}
		else if (EquipmentEffects[EffectIndex]->GetDefaultObject<UGameplayEffect>()->DurationPolicy == EGameplayEffectDurationType::HasDuration)
		{
			Project_J::DataValidation::AddWarning(Context, NSLOCTEXT("ProjectJEquipmentItemDefinition", "TimedEquipment", "Timed equipment effects can expire while still equipped. Prefer Infinite unless expiry is intentional."));
		}
	}

	for (int32 ModifierIndex = 0; ModifierIndex < StatModifiers.Num(); ++ModifierIndex)
	{
		if (!FMath::IsFinite(StatModifiers[ModifierIndex].Value))
		{
			Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJEquipmentItemDefinition", "StatFinite", "Equipment stat modifiers must be finite."));
		}
		if (FMath::IsNearlyZero(StatModifiers[ModifierIndex].Value))
		{
			Project_J::DataValidation::AddWarning(Context, FText::Format(
				NSLOCTEXT("ProjectJEquipmentItemDefinition", "ZeroStatModifier", "StatModifiers[{0}] has a zero Value."),
				FText::AsNumber(ModifierIndex)));
		}
	}
	FProject_JEquipmentStatValues StatValues;
	if (!FProject_JEquipmentStatValues::TryResolve(StatModifiers, StatValues))
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJEquipmentItemDefinition", "InvalidStatTuple", "Equipment stats require known stat types, finite values and finite representable per-stat totals."));
	}

	if (EquipmentSlot == EProject_JEquipmentSlot::Weapon && !CombatStyleDefinition)
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJEquipmentItemDefinition", "MissingCombatStyle", "Weapon equipment requires a CombatStyleDefinition."));
	}

	if (EquipmentSlot == EProject_JEquipmentSlot::Weapon && !WeaponPresentationProfile)
	{
		Project_J::DataValidation::AddWarning(Context, NSLOCTEXT("ProjectJEquipmentItemDefinition", "MissingPresentation", "Weapon equipment has no WeaponPresentationProfile and will not display a drawn weapon actor."));
	}

	return Project_J::DataValidation::MakeResult(Result, bHasError);
}
#endif
