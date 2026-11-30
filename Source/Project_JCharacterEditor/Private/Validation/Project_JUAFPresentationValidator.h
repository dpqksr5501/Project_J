#pragma once

#include "EditorValidatorBase.h"
#include "Project_JUAFPresentationValidator.generated.h"

/** Checks the selected presentation layer and the one class referenced by a selected profile. */
UCLASS()
class UProject_JUAFPresentationValidator : public UEditorValidatorBase
{
	GENERATED_BODY()

protected:
	virtual bool CanValidateAsset_Implementation(const FAssetData&, UObject*, FDataValidationContext&) const override;
	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData&, UObject*, FDataValidationContext&) override;
};
