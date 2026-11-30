#pragma once

#include "CoreMinimal.h"

class UAnimBlueprint;
class UAnimGraphNode_Slot;
class UEdGraphPin;

namespace ProjectJ::UAFPresentation
{
	enum class EScope : uint8 { Master, Combat, Rider };

	TArray<EScope> GetScopes(const UAnimBlueprint& Blueprint);
	bool Check(const UAnimBlueprint& Blueprint, EScope Scope, TArray<FString>& Issues);

	/** Returns the connected pose output, including a valid optional UAF evaluator. */
	UEdGraphPin* GetMontageSlotOutput(const UAnimGraphNode_Slot& Slot);
}
