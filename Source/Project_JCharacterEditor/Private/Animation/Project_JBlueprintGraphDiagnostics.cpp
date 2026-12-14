#include "EdGraphCompilerUtilities.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimClassInterface.h"
#include "K2Node_Event.h"
#include "UObject/UnrealType.h"
#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "HAL/IConsoleManager.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Logging/TokenizedMessage.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJGraphDiagnostics, Log, All);

namespace
{
class FProjectJGraphValidationContext : public FGraphCompilerContext
{
public:
	explicit FProjectJGraphValidationContext(FCompilerResultsLog& Log) : FGraphCompilerContext(Log) {}
	void CheckNode(const UEdGraphNode* Node) const { ValidateNode(Node); }
};

void ValidateBlueprintGraph(const TArray<FString>& Args)
{
	if (Args.Num() != 1 || !Args[0].StartsWith(TEXT("/Game/")))
	{
		UE_LOG(LogProjectJGraphDiagnostics, Error, TEXT("Usage: ProjectJ.Animation.ValidateBlueprintGraph /Game/Path/Asset.Asset"));
		return;
	}
	UBlueprint* Blueprint = Cast<UBlueprint>(StaticLoadObject(UBlueprint::StaticClass(), nullptr, *Args[0],
		nullptr, LOAD_NoWarn | LOAD_DisableCompileOnLoad));
	if (!Blueprint)
	{
		UE_LOG(LogProjectJGraphDiagnostics, Error, TEXT("Cannot load Blueprint %s"), *Args[0]);
		return;
	}
	TArray<UEdGraph*> Graphs;
	Blueprint->GetAllGraphs(Graphs);
	// Compiled node layout is independent of whether an authored branch ran.
	// Pair this inventory with a trace, never infer frame cost from node counts.
	if (const auto* Anim = Cast<UAnimBlueprint>(Blueprint))
	{
		const auto* Interface = Anim->GeneratedClass ? IAnimClassInterface::GetFromClass(Anim->GeneratedClass) : nullptr;
		if (!Interface)
		{
			UE_LOG(LogProjectJGraphDiagnostics, Warning, TEXT("Compiled animation layout unavailable for %s"), *Anim->GetPathName());
		}
		else
		{
			TMap<FString, int32> Counts;
			for (const FStructProperty* Property : Interface->GetAnimNodeProperties())
				if (Property && Property->Struct) ++Counts.FindOrAdd(Property->Struct->GetName());
			Counts.KeySort([](const FString& A, const FString& B) { return A < B; });
			UE_LOG(LogProjectJGraphDiagnostics, Display, TEXT("Animation layout asset=%s threadedUpdateAllowed=%d properties=%d"),
				*Anim->GetPathName(), Anim->bUseMultiThreadedAnimationUpdate, Interface->GetAnimNodeProperties().Num());
			for (const auto& Pair : Counts)
				UE_LOG(LogProjectJGraphDiagnostics, Display, TEXT("Animation node asset=%s type=%s count=%d"),
					*Anim->GetName(), *Pair.Key, Pair.Value);
		}
	}
	int32 Nodes = 0, ConnectedEvents = 0;
	int32 Errors = 0, Warnings = 0;
	for (const UEdGraph* Graph : Graphs)
	{
		if (!Graph) { continue; }
		for (const UEdGraphNode* Node : Graph->Nodes)
		{
			if (!Node) { continue; }
			++Nodes;
			if (const auto* Event = Cast<UK2Node_Event>(Node))
			{
				for (const UEdGraphPin* Pin : Event->Pins)
				{
					if (!Pin || Pin->Direction != EGPD_Output || Pin->LinkedTo.IsEmpty()) continue;
					++ConnectedEvents;
					UE_LOG(LogProjectJGraphDiagnostics, Display, TEXT("Connected event asset=%s graph=%s event=%s"),
						*Blueprint->GetName(), *Graph->GetName(), *Event->GetFunctionName().ToString());
					break;
				}
			}
			// Re-run the engine's structural validation without AnimGraph's
			// subsequent Messages.Empty(). Do not annotate nodes or save assets.
			FCompilerResultsLog Log;
			Log.bSilentMode = true;
			Log.bAnnotateMentionedNodes = false;
			FProjectJGraphValidationContext Context(Log);
			Context.CheckNode(Node);
			Errors += Log.NumErrors;
			Warnings += Log.NumWarnings;
			for (const TSharedRef<FTokenizedMessage>& Message : Log.Messages)
			{
				UE_LOG(LogProjectJGraphDiagnostics, Display, TEXT("asset=%s graph=%s node=%s class=%s severity=%d message=%s"),
					*Blueprint->GetPathName(), *Graph->GetName(), *Node->GetName(), *Node->GetClass()->GetName(),
					static_cast<int32>(Message->GetSeverity()), *Message->ToText().ToString());
			}
		}
	}
	UE_LOG(LogProjectJGraphDiagnostics, Display, TEXT("Graph inventory asset=%s parent=%s graphs=%d nodes=%d connectedEvents=%d"),
		*Blueprint->GetName(), *GetNameSafe(Blueprint->ParentClass), Graphs.Num(), Nodes, ConnectedEvents);
	UE_LOG(LogProjectJGraphDiagnostics, Display, TEXT("Structural validation finished: asset=%s errors=%d warnings=%d. No asset saved."),
		*Blueprint->GetPathName(), Errors, Warnings);
}

FAutoConsoleCommand ValidateBlueprintGraphCommand(
	TEXT("ProjectJ.Animation.ValidateBlueprintGraph"),
	TEXT("Read-only structural Blueprint graph diagnostics for one /Game asset. Does not save or annotate nodes."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&ValidateBlueprintGraph));
}
