#include "Animation/Project_JPlayerAnimInstance.h"

#if WITH_EDITOR
#include "Chooser.h"
#include "PoseSearch/Chooser/PoseSearchChooserColumn.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchDerivedData.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJGroundPoseSearch, Log, All);

namespace
{
// Pose Match is the engine's experimental Chooser column used by the authored graph.
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
void CollectGroundPoseIndexes(const UChooserTable* Table, TSet<const UChooserTable*>& Visited,
	TArray<TWeakObjectPtr<UPoseSearchDatabase>>& Databases)
{
	if (!Table || Visited.Contains(Table))
		return;
	Visited.Add(Table);

	for (const FInstancedStruct& Column : Table->ColumnsStructs)
	{
		if (const auto* PoseColumn = Column.GetPtr<FPoseSearchColumn>())
		{
			const auto AddDatabase = [&](int32 Row)
			{
				if (auto* Database = PoseColumn->GetDatabase(Row))
					Databases.AddUnique(Database);
			};
			for (int32 Row = 0; Row < PoseColumn->GetNumRows(); ++Row)
				AddDatabase(Row);
			AddDatabase(ChooserColumn_SpecialIndex_Fallback);
		}
	}

	const auto VisitResult = [&](const FInstancedStruct& Result)
	{
		if (const auto* Nested = Result.GetPtr<FNestedChooser>())
			CollectGroundPoseIndexes(Nested->Chooser, Visited, Databases);
		else if (const auto* Evaluated = Result.GetPtr<FEvaluateChooser>())
			CollectGroundPoseIndexes(Evaluated->Chooser, Visited, Databases);
	};
	for (const FInstancedStruct& Result : Table->IsCookedData() ? Table->CookedResults : Table->ResultsStructs)
		VisitResult(Result);
	VisitResult(Table->FallbackResult);
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
}

void UProject_JPlayerAnimInstance::PrepareGroundPoseSearch()
{
	using namespace UE::PoseSearch;
	check(IsInGameThread());
	if (GroundPoseIndexStartup == EGroundPoseIndexStartup::Unrequested)
	{
		TSet<const UChooserTable*> Visited;
		CollectGroundPoseIndexes(GroundAnimationChooser, Visited, PendingGroundPoseIndexes);
		GroundPoseIndexStartup = EGroundPoseIndexStartup::Waiting;
	}

	// PostLoad already requested the indexes. Let the editor complete their DDC
	// and dependency work without blocking on assets that are still compiling.
	PendingGroundPoseIndexes.RemoveAllSwap([](const TWeakObjectPtr<UPoseSearchDatabase>& Entry)
	{
		auto* Database = Entry.Get();
		if (!Database)
			return true;
		const auto Status = FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(Database, ERequestAsyncBuildFlag::ContinueRequest);
		if (Status == EAsyncBuildIndexResult::Failed)
		{
			UE_LOG(LogProjectJGroundPoseSearch, Error, TEXT("Ground Pose Search indexing failed for %s"), *Database->GetPathName());
		}
		// A broken database must not keep other usable Chooser rows from being selected.
		return Status != EAsyncBuildIndexResult::InProgress;
	}, EAllowShrinking::No);
	if (PendingGroundPoseIndexes.IsEmpty())
	{
		PendingGroundPoseIndexes.Empty();
		GroundPoseIndexStartup = EGroundPoseIndexStartup::Settled;
	}
}
#endif
