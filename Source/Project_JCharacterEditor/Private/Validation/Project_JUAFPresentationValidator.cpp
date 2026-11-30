#include "Validation/Project_JUAFPresentationValidator.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/Project_JRiderAnimationProfile.h"
#include "Animation/Project_JUAFPresentationAuthoring.h"
#include "Animation/Project_JWeaponAnimProfile.h"
#include "Misc/DataValidation.h"

namespace
{
using ProjectJ::UAFPresentation::EScope;

bool GetProfileLayer(const UObject* Asset, TSoftClassPtr<UAnimInstance>& Layer, EScope& Scope)
{
	if (const auto* Weapon = Cast<UProject_JWeaponAnimProfile>(Asset))
	{
		Layer = Weapon->CombatAnimationLayerClass;
		Scope = EScope::Combat;
	}
	else if (const auto* Rider = Cast<UProject_JRiderAnimationProfile>(Asset))
	{
		Layer = Rider->AnimationLayerClass;
		Scope = EScope::Rider;
	}
	return !Layer.IsNull();
}
}

bool UProject_JUAFPresentationValidator::CanValidateAsset_Implementation(const FAssetData&, UObject* Asset, FDataValidationContext&) const
{
	EScope Scope;
	if (const auto* Blueprint = Cast<UAnimBlueprint>(Asset))
	{
		return !ProjectJ::UAFPresentation::GetScopes(*Blueprint).IsEmpty();
	}
	TSoftClassPtr<UAnimInstance> Layer;
	return GetProfileLayer(Asset, Layer, Scope);
}

EDataValidationResult UProject_JUAFPresentationValidator::ValidateLoadedAsset_Implementation(const FAssetData&, UObject* Asset, FDataValidationContext&)
{
	EScope Scope;
	const auto* Blueprint = Cast<UAnimBlueprint>(Asset);
	TArray<EScope> Scopes;
	TArray<FString> Issues;
	if (!Blueprint)
	{
		TSoftClassPtr<UAnimInstance> Layer;
		if (!GetProfileLayer(Asset, Layer, Scope))
		{
			return EDataValidationResult::NotValidated;
		}
		const UClass* LayerClass = Layer.LoadSynchronous();
		Blueprint = LayerClass ? Cast<UAnimBlueprint>(LayerClass->ClassGeneratedBy) : nullptr;
		if (!Blueprint)
		{
			Issues.Add(FString::Printf(TEXT("Profile layer %s does not resolve to an animation blueprint."),
				*Layer.ToSoftObjectPath().ToString()));
		}
		Scopes.Add(Scope);
	}
	else
	{
		Scopes = ProjectJ::UAFPresentation::GetScopes(*Blueprint);
		if (Scopes.IsEmpty())
		{
			return EDataValidationResult::NotValidated;
		}
	}
	bool bValid = Blueprint != nullptr;
	if (Blueprint)
	{
		for (const EScope CheckScope : Scopes)
		{
			bValid &= ProjectJ::UAFPresentation::Check(*Blueprint, CheckScope, Issues);
		}
	}
	if (bValid)
	{
		AssetPasses(Asset);
		return EDataValidationResult::Valid;
	}
	for (const FString& Issue : Issues)
	{
		AssetFails(Asset, FText::FromString(Issue));
	}
	return EDataValidationResult::Invalid;
}
