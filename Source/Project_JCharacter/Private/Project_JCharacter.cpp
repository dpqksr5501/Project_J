#include "Project_JCharacter.h"

#if WITH_EDITOR
#include "ChooserSignature.h"
#include "UObject/UObjectGlobals.h"
#endif

#define LOCTEXT_NAMESPACE "FProject_JCharacterModule"

void FProject_JCharacterModule::StartupModule()
{
#if WITH_EDITOR
	ChooserPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddLambda(
		[](UObject* Object, FPropertyChangedEvent&)
		{
			if (Object && Object->IsA<UChooserSignature>()) ++ChooserAuthoringRevision;
		});
	ChooserTransactedHandle = FCoreUObjectDelegates::OnObjectTransacted.AddLambda(
		[](UObject* Object, const FTransactionObjectEvent&)
		{
			if (Object && Object->IsA<UChooserSignature>()) ++ChooserAuthoringRevision;
		});
	ObjectsReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddLambda(
		[](const FCoreUObjectDelegates::FReplacementObjectMap&) { ++ChooserAuthoringRevision; });
#endif
}

void FProject_JCharacterModule::ShutdownModule()
{
#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectsReplaced.Remove(ObjectsReplacedHandle);
	FCoreUObjectDelegates::OnObjectTransacted.Remove(ChooserTransactedHandle);
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ChooserPropertyChangedHandle);
#endif
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FProject_JCharacterModule, Project_JCharacter)
