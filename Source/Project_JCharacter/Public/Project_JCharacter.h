#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class FProject_JCharacterModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

#if WITH_EDITOR
	static uint64 GetChooserAuthoringRevision() { return ChooserAuthoringRevision; }

private:
	inline static uint64 ChooserAuthoringRevision = 0;
	FDelegateHandle ChooserPropertyChangedHandle;
	FDelegateHandle ChooserTransactedHandle;
	FDelegateHandle ObjectsReplacedHandle;
#endif
};
