#include "Animation/AnimBlueprint.h"
#include "Animation/Project_JUAFPresentationAuthoring.h"
#include "AnimGraphNode_ApplyMeshSpaceAdditive.h"
#include "AnimGraphNode_BlendSpacePlayer.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_SequenceEvaluator.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "AnimGraphNode_Slot.h"
#include "Animation/Project_JAnimGraphNode_UAFSequenceSample.h"
#include "AnimationBlendStackGraph.h"
#include "AnimGraphNode_BlendStack.h"
#include "AnimGraphNode_BlendStackInput.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "HAL/IConsoleManager.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "FileHelpers.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Templates/Function.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogProjectJUAFSequencePreview, Log, All);

namespace
{
struct FPresentationLink
{
	FEdGraphPinReference Original;
	TArray<FEdGraphPinReference> Consumers;
	TWeakObjectPtr<UProject_JAnimGraphNode_UAFSequenceSample> Evaluator;
};

enum class EPresentationOutput : uint8 { Slot, AssetPlayer, MeshSpaceAdditive, BlendStack, SequenceSample };

bool ConnectPresentationEvaluator(UEdGraphNode& SourceNode, EPresentationOutput Kind, TArray<FPresentationLink>& Changes);
bool RestorePresentationLinks(const TArray<FPresentationLink>& Changes);

void InstallUAFPreview(bool bBlendStackOutput, bool bSave)
{
	if (!FParse::Param(FCommandLine::Get(), bSave ? TEXT("ProjectJUAFMasterInstall") : TEXT("ProjectJUAFMasterPreview")))
	{
		UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Start a separate editor with -ProjectJUAFMasterPreview for this unsaved comparison."));
		return;
	}
	if (!GEditor || GEditor->IsPlaySessionInProgress())
	{
		UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Install the preview before starting PIE."));
		return;
	}

	UAnimBlueprint* Blueprint = LoadObject<UAnimBlueprint>(nullptr,
		TEXT("/Game/Animation_Logic/ABPs/ABP_Player_Master.ABP_Player_Master"));
	if (!Blueprint || Blueprint->GetOutermost()->IsDirty())
	{
		UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("The preview requires the saved, unmodified player master."));
		return;
	}

	TArray<UEdGraph*> Graphs;
	Blueprint->GetAllGraphs(Graphs);
	TArray<UAnimationBlendStackGraph*> SampleGraphs;
	for (UEdGraph* Graph : Graphs)
	{
		if (auto* SampleGraph = Cast<UAnimationBlendStackGraph>(Graph))
		{
			SampleGraphs.Add(SampleGraph);
		}
	}
	if (SampleGraphs.Num() != 1)
	{
		UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Expected one Blend Stack sample graph in the player master."));
		return;
	}

	UAnimationBlendStackGraph& SampleGraph = *SampleGraphs[0];
	UAnimGraphNode_BlendStack* Stack = SampleGraph.GetTypedOuter<UAnimGraphNode_BlendStack>();
	TArray<UAnimGraphNode_BlendStackInput*> Inputs;
	SampleGraph.GetNodesOfClass(Inputs);
	UEdGraphNode* SourceNode = Stack;
	if (!bBlendStackOutput)
	{
		SourceNode = Inputs.Num() == 1 ? Inputs[0] : nullptr;
	}
	UEdGraphPin* Original = SourceNode ? SourceNode->FindPin(TEXT("Pose"), EGPD_Output) : nullptr;
	if (!Original || Original->LinkedTo.IsEmpty())
	{
		UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("The Blend Stack sample input or its consumers could not be resolved."));
		return;
	}

	UEdGraph& Graph = *SourceNode->GetGraph();
	if (bBlendStackOutput)
	{
		TArray<UProject_JAnimGraphNode_UAFSequenceSample*> ExistingNodes;
		Graph.GetNodesOfClass(ExistingNodes);
		for (auto* Existing : ExistingNodes)
		{
			const UEdGraphPin* Input = Existing->FindPin(TEXT("Source"), EGPD_Input);
			if (Existing->Node.bBlendStackOutput && Input && Input->LinkedTo.Contains(Original))
			{
				UE_LOG(LogProjectJUAFSequencePreview, Display, TEXT("Player master already has the UAF Blend Stack evaluator."));
				return;
			}
		}
	}
	TArray<FPresentationLink> Changes;
	const auto Kind = bBlendStackOutput ? EPresentationOutput::BlendStack : EPresentationOutput::SequenceSample;
	FCompilerResultsLog Results;
	if (ConnectPresentationEvaluator(*SourceNode, Kind, Changes))
	{
		FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipSave, &Results);
		if (!Results.NumErrors)
		{
			if (bSave)
			{
				UPackage* Package = Blueprint->GetOutermost();
				Package->MarkPackageDirty();
				if (UEditorLoadingAndSavingUtils::SavePackages({Package}, true))
				{
					UE_LOG(LogProjectJUAFSequencePreview, Display, TEXT("Saved the UAF Blend Stack evaluator in the player master. Warnings=%d."), Results.NumWarnings);
					return;
				}
			}
			else
			{
				UE_LOG(LogProjectJUAFSequencePreview, Display, TEXT("UAF preview installed in memory. BlendStackOutput=%d Graph=%s Warnings=%d. Do not save the master preview."),
					bBlendStackOutput, *Graph.GetName(), Results.NumWarnings);
				return;
			}
		}
	}

	const bool bRestored = RestorePresentationLinks(Changes);
	FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipSave);
	UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Could not install the UAF sequence preview. Original links restored: %d."), bRestored);
}

FAutoConsoleCommand PreviewUAFSequenceSamplesCommand(
	TEXT("ProjectJ.Animation.PreviewUAFSequenceSamples"),
	TEXT("Install a UAF sequence sample preview into the player master in memory for an isolated PIE session."),
	FConsoleCommandDelegate::CreateStatic(&InstallUAFPreview, false, false));

FAutoConsoleCommand PreviewUAFBlendStackCommand(
	TEXT("ProjectJ.Animation.PreviewUAFBlendStack"),
	TEXT("Install the UAF evaluator after the player master Blend Stack in memory for an isolated PIE session."),
	FConsoleCommandDelegate::CreateStatic(&InstallUAFPreview, true, false));

FAutoConsoleCommand InstallUAFBlendStackCommand(
	TEXT("ProjectJ.Animation.InstallUAFBlendStack"),
	TEXT("Connect and save the runtime UAF evaluator in the player master. Requires -ProjectJUAFMasterInstall."),
	FConsoleCommandDelegate::CreateStatic(&InstallUAFPreview, true, true));

bool HasOutputMode(const UProject_JAnimGraphNode_UAFSequenceSample& Node, EPresentationOutput Kind)
{
	return Node.Node.bMontageSlotOutput == (Kind == EPresentationOutput::Slot)
		&& Node.Node.bJobAnimationOutput == (Kind == EPresentationOutput::AssetPlayer)
		&& Node.Node.bMeshSpaceAdditiveOutput == (Kind == EPresentationOutput::MeshSpaceAdditive)
		&& Node.Node.bBlendStackOutput == (Kind == EPresentationOutput::BlendStack);
}

enum class EConnection : uint8 { Missing, Connected, Invalid };

EConnection CheckConnection(const UEdGraphPin& Source, EPresentationOutput Kind)
{
	EConnection Result = EConnection::Missing;
	for (const UEdGraphPin* Consumer : Source.LinkedTo)
	{
		if (const auto* Node = Cast<UProject_JAnimGraphNode_UAFSequenceSample>(Consumer->GetOwningNode()))
		{
			const UEdGraphPin* Output = Node->FindPin(TEXT("Pose"), EGPD_Output);
			if (!HasOutputMode(*Node, Kind) || Source.LinkedTo.Num() != 1 || Consumer->PinName != TEXT("Source")
				|| Consumer->LinkedTo.Num() != 1 || !Output || Output->LinkedTo.IsEmpty())
			{
				return EConnection::Invalid;
			}
			Result = EConnection::Connected;
		}
	}
	return Result;
}

bool ConnectPresentationEvaluator(UEdGraphNode& SourceNode, EPresentationOutput Kind, TArray<FPresentationLink>& Changes)
{
	UEdGraphPin* Original = SourceNode.FindPin(TEXT("Pose"), EGPD_Output);
	if (!Original || Original->LinkedTo.IsEmpty())
	{
		return false;
	}
	const EConnection Connection = CheckConnection(*Original, Kind);
	if (Connection != EConnection::Missing)
	{
		return Connection == EConnection::Connected;
	}
	UEdGraph& Graph = *SourceNode.GetGraph();
	FPresentationLink& Change = Changes.AddDefaulted_GetRef();
	// K2 reconstruction moves persistent pin IDs to the replacement pins.
	Change.Original.SetPin(Original);
	for (const UEdGraphPin* Consumer : Original->LinkedTo)
	{
		Change.Consumers.Emplace(Consumer);
	}
	FGraphNodeCreator<UProject_JAnimGraphNode_UAFSequenceSample> Creator(Graph);
	auto* Node = Creator.CreateNode(false);
	Change.Evaluator = Node;
	Node->Node.bMontageSlotOutput = Kind == EPresentationOutput::Slot;
	Node->Node.bJobAnimationOutput = Kind == EPresentationOutput::AssetPlayer;
	Node->Node.bMeshSpaceAdditiveOutput = Kind == EPresentationOutput::MeshSpaceAdditive;
	Node->Node.bBlendStackOutput = Kind == EPresentationOutput::BlendStack;
	Node->NodePosX = SourceNode.NodePosX + 220;
	Node->NodePosY = SourceNode.NodePosY;
	Creator.Finalize();
	UEdGraphPin* Input = Node->FindPin(TEXT("Source"), EGPD_Input);
	UEdGraphPin* Output = Node->FindPin(TEXT("Pose"), EGPD_Output);
	const UEdGraphSchema* Schema = Graph.GetSchema();
	if (!Input || !Output || !Schema || !Schema->TryCreateConnection(Original, Input))
	{
		return false;
	}
	for (const FEdGraphPinReference& ConsumerRef : Change.Consumers)
	{
		UEdGraphPin* Consumer = ConsumerRef.Get();
		Original = Change.Original.Get();
		Output = Node->FindPin(TEXT("Pose"), EGPD_Output);
		if (!Original || !Consumer || !Output)
		{
			return false;
		}
		Original->BreakLinkTo(Consumer);
		if (!Schema->TryCreateConnection(Output, Consumer))
		{
			return false;
		}
	}
	return true;
}

bool RestorePresentationLinks(const TArray<FPresentationLink>& Changes)
{
	const auto Resolve = [](const FEdGraphPinReference& Ref)
	{
		UEdGraphPin* Pin = Ref.Get();
		UEdGraphNode* Node = Pin ? Pin->GetOwningNode() : nullptr;
		const UEdGraph* Graph = Node ? Node->GetGraph() : nullptr;
		return Graph && Graph->Nodes.Contains(Node) && !Pin->bOrphanedPin ? Pin : nullptr;
	};
	bool bRestored = true;
	for (const FPresentationLink& Change : Changes)
	{
		UEdGraphPin* Original = Resolve(Change.Original);
		auto* Evaluator = Change.Evaluator.Get();
		const UEdGraphPin* Input = Evaluator ? Evaluator->FindPin(TEXT("Source"), EGPD_Input) : nullptr;
		const UEdGraphPin* Output = Evaluator ? Evaluator->FindPin(TEXT("Pose"), EGPD_Output) : nullptr;
		// If a compile/save callback removed an endpoint or changed its
		// incoming link, keep the surviving graph available for inspection.
		if (!Original || (Input && Input->LinkedTo.ContainsByPredicate([Original](const UEdGraphPin* Pin) { return Pin != Original; }))
			|| (Output && Output->LinkedTo.ContainsByPredicate([&](const UEdGraphPin* Pin)
			{
				return !Change.Consumers.Contains(FEdGraphPinReference(Pin));
			}))
			|| Change.Consumers.ContainsByPredicate([&](const FEdGraphPinReference& Ref)
		{
			const UEdGraphPin* Consumer = Resolve(Ref);
			return !Consumer || Consumer->LinkedTo.ContainsByPredicate([&](const UEdGraphPin* Pin)
			{
				return Pin != Original && Pin != Output;
			});
		}))
		{
			bRestored = false;
			continue;
		}
		if (UEdGraph* Graph = Evaluator ? Evaluator->GetGraph() : nullptr; Graph && Graph->Nodes.Contains(Evaluator))
		{
			Evaluator->DestroyNode();
		}
		for (const FEdGraphPinReference& Ref : Change.Consumers)
		{
			Original = Resolve(Change.Original);
			UEdGraphPin* Consumer = Resolve(Ref);
			if (!Original || !Consumer)
			{
				bRestored = false;
			}
			else if (!Original->LinkedTo.Contains(Consumer))
			{
				Original->MakeLinkTo(Consumer);
			}
		}
	}
	return bRestored;
}

void InstallUAFPresentation()
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("ProjectJUAFMasterInstall")) || !GEditor || GEditor->IsPlaySessionInProgress())
	{
		UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Install presentation before PIE with -ProjectJUAFMasterInstall."));
		return;
	}
	const TCHAR* Paths[] = {
		TEXT("/Game/Animation_Logic/ABPs/ABP_Player_Master.ABP_Player_Master"),
		TEXT("/Game/Animation_Logic/ABPs/Spellblade/ABP_Spellblade.ABP_Spellblade"),
		TEXT("/Game/Animation_Logic/ABPs/GreatSword/ABP_Greatsword_Basic.ABP_Greatsword_Basic")
	};
	const int32 ExpectedCounts[] = {3, 1, 1};
	TArray<UAnimBlueprint*> Blueprints;
	TArray<TArray<UEdGraphNode*>> Sources;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Paths); ++Index)
	{
		auto* Blueprint = LoadObject<UAnimBlueprint>(nullptr, Paths[Index]);
		if (!Blueprint || Blueprint->GetOutermost()->IsDirty())
		{
			UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Requires a saved animation blueprint: %s"), Paths[Index]);
			return;
		}
		Blueprints.Add(Blueprint);
		auto& Targets = Sources.AddDefaulted_GetRef();
		TArray<UEdGraph*> Graphs;
		Blueprint->GetAllGraphs(Graphs);
		for (UEdGraph* Graph : Graphs)
		{
			const bool bSelectedGraph = Graph->GetFName() == (Index == 0 ? FName(TEXT("AnimGraph")) : FName(TEXT("CombatUpperBody")));
			if (!bSelectedGraph)
			{
				continue;
			}
			for (UEdGraphNode* Node : Graph->Nodes)
			{
				const UEdGraphPin* Pose = Node->FindPin(TEXT("Pose"), EGPD_Output);
				if (!Pose || Pose->LinkedTo.IsEmpty())
				{
					continue;
				}
				if (Index == 0 ? Node->IsA<UAnimGraphNode_Slot>()
					: (Node->IsA<UAnimGraphNode_SequencePlayer>() || Node->IsA<UAnimGraphNode_BlendSpacePlayer>()))
				{
					Targets.Add(Node);
				}
			}
		}
		if (Targets.Num() != ExpectedCounts[Index])
		{
			UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Unexpected authored node count: %s found=%d expected=%d"),
				Paths[Index], Targets.Num(), ExpectedCounts[Index]);
			return;
		}
	}

	TArray<FPresentationLink> Changes;
	TArray<UPackage*> Packages;
	bool bSuccess = true;
	for (int32 Index = 0; Index < Blueprints.Num() && bSuccess; ++Index)
	{
		FCompilerResultsLog Baseline;
		FKismetEditorUtilities::CompileBlueprint(Blueprints[Index], EBlueprintCompileOptions::SkipSave, &Baseline);
		if (Baseline.NumErrors)
		{
			UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Original ABP failed to compile: %s"), Paths[Index]);
			bSuccess = false;
			break;
		}
		const int32 Before = Changes.Num();
		for (UEdGraphNode* Node : Sources[Index])
		{
			if (!ConnectPresentationEvaluator(*Node, Index == 0 ? EPresentationOutput::Slot : EPresentationOutput::AssetPlayer, Changes))
			{
				UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Failed to connect UAF on %s/%s"), Paths[Index], *Node->GetName());
				bSuccess = false;
				break;
			}
		}
		if (bSuccess && Changes.Num() != Before)
		{
			FCompilerResultsLog Results;
			FKismetEditorUtilities::CompileBlueprint(Blueprints[Index], EBlueprintCompileOptions::SkipSave, &Results);
			bSuccess = Results.NumErrors == 0 && Results.NumWarnings <= Baseline.NumWarnings;
			UE_LOG(LogProjectJUAFSequencePreview, Display, TEXT("Presentation compile %s errors=%d warnings=%d baseline_warnings=%d"),
				Paths[Index], Results.NumErrors, Results.NumWarnings, Baseline.NumWarnings);
			Packages.Add(Blueprints[Index]->GetOutermost());
		}
	}
	if (bSuccess)
	{
		for (UPackage* Package : Packages)
		{
			Package->MarkPackageDirty();
		}
		if (Packages.IsEmpty() || UEditorLoadingAndSavingUtils::SavePackages(Packages, true))
		{
			UE_LOG(LogProjectJUAFSequencePreview, Display, TEXT("UAF presentation ready. Saved %d animation blueprints."), Packages.Num());
			return;
		}
	}
	const bool bRestored = RestorePresentationLinks(Changes);
	for (UAnimBlueprint* Blueprint : Blueprints)
	{
		FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipSave);
	}
	UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Could not install UAF presentation. Original links restored in memory: %d."), bRestored);
}

FAutoConsoleCommand InstallPresentationCommand(
	TEXT("ProjectJ.Animation.InstallUAFPresentation"),
	TEXT("Connect UAF evaluators to the master slots and authored combat job layers."),
	FConsoleCommandDelegate::CreateStatic(&InstallUAFPresentation));

void InstallUAFProceduralPresentation()
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("ProjectJUAFMasterInstall")) || !GEditor || GEditor->IsPlaySessionInProgress())
	{
		UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Install procedural presentation before PIE with -ProjectJUAFMasterInstall."));
		return;
	}
	const TCHAR* Paths[] = {
		TEXT("/Game/Animation_Logic/ABPs/ABP_Player_Master.ABP_Player_Master"),
		TEXT("/Game/Animation_Logic/ABPs/ABP_Mounts/ABP_Rider_Dragon.ABP_Rider_Dragon")
	};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Paths); ++Index)
	{
		auto* Blueprint = LoadObject<UAnimBlueprint>(nullptr, Paths[Index]);
		if (!Blueprint || Blueprint->GetOutermost()->IsDirty())
		{
			UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Requires a saved animation blueprint: %s"), Paths[Index]);
			return;
		}

		TArray<TPair<UEdGraphNode*, EPresentationOutput>> Targets;
		int32 AdditiveCount = 0;
		TArray<UEdGraph*> Graphs;
		Blueprint->GetAllGraphs(Graphs);
		for (UEdGraph* Graph : Graphs)
		{
			const FName Name = Graph->GetFName();
			const bool bAdditiveGraph = Index == 0 && (Name == TEXT("AimOffset") || Name == TEXT("AdditiveLeans"));
			const bool bAssetGraph = Index == 0 ? Name == TEXT("Ragdoll In Air") || Name == TEXT("Ragdoll On Ground") : IsValid(Graph);
			for (UEdGraphNode* Node : Graph->Nodes)
			{
				const UEdGraphPin* Pose = Node->FindPin(TEXT("Pose"), EGPD_Output);
				if (!Pose || Pose->LinkedTo.IsEmpty())
				{
					continue;
				}
				if (bAdditiveGraph && Node->IsA<UAnimGraphNode_ApplyMeshSpaceAdditive>())
				{
					Targets.Emplace(Node, EPresentationOutput::MeshSpaceAdditive);
					++AdditiveCount;
				}
				if (bAssetGraph && (Node->IsA<UAnimGraphNode_SequenceEvaluator>() || Node->IsA<UAnimGraphNode_SequencePlayer>()
					|| Node->IsA<UAnimGraphNode_BlendSpacePlayer>()))
				{
					Targets.Emplace(Node, EPresentationOutput::AssetPlayer);
				}
			}
		}
		if ((Index == 0 && (AdditiveCount != 3 || Targets.Num() != 13)) || (Index == 1 && Targets.IsEmpty()))
		{
			UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Unexpected procedural graph inventory: %s additive=%d total=%d"),
				Paths[Index], AdditiveCount, Targets.Num());
			return;
		}

		FCompilerResultsLog Baseline;
		FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipSave, &Baseline);
		bool bReady = Baseline.NumErrors == 0;
		TArray<FPresentationLink> Changes;
		for (const auto& Target : Targets)
		{
			if (!bReady || !ConnectPresentationEvaluator(*Target.Key, Target.Value, Changes))
			{
				bReady = false;
				break;
			}
		}
		if (bReady && !Changes.IsEmpty())
		{
			FCompilerResultsLog Results;
			FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipSave, &Results);
			if (Results.NumErrors == 0 && Results.NumWarnings <= Baseline.NumWarnings)
			{
				UPackage* Package = Blueprint->GetOutermost();
				Package->MarkPackageDirty();
				bReady = UEditorLoadingAndSavingUtils::SavePackages({Package}, true);
			}
			else
			{
				bReady = false;
			}
		}
		if (!bReady)
		{
			const bool bRestored = RestorePresentationLinks(Changes);
			FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipSave);
			UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Procedural presentation failed on %s. Original links restored: %d."), Paths[Index], bRestored);
			return;
		}
		UE_LOG(LogProjectJUAFSequencePreview, Display, TEXT("Procedural presentation ready: %s targets=%d installed=%d"),
			Paths[Index], Targets.Num(), Changes.Num());
	}
}

FAutoConsoleCommand InstallProceduralPresentationCommand(
	TEXT("ProjectJ.Animation.InstallUAFProceduralPresentation"),
	TEXT("Connect UAF presentation to the master aim/lean and ragdoll clips, and the dragon rider layer."),
	FConsoleCommandDelegate::CreateStatic(&InstallUAFProceduralPresentation));
}

namespace ProjectJ::UAFPresentation
{
namespace
{
const FName CombatInterface(TEXT("/Game/Animation_Logic/Anim_Layer_Interf/ALI_HumanoidCombat"));
const FName RiderInterface(TEXT("/Game/Animation_Logic/ABPs/Mount_ALI/ALI_HumanoidMount"));
const FName MasterPackage(TEXT("/Game/Animation_Logic/ABPs/ABP_Player_Master"));
const FName CombatLayer(TEXT("CombatUpperBody"));
const FName RiderLayer(TEXT("MountedLocomotion"));

const UAnimBlueprint* GetParentBlueprint(const UAnimBlueprint& Blueprint)
{
	return Blueprint.ParentClass ? Cast<UAnimBlueprint>(Blueprint.ParentClass->ClassGeneratedBy) : nullptr;
}

bool ImplementsLayerInterface(const UAnimBlueprint& Blueprint, FName InterfacePackage)
{
	for (const UAnimBlueprint* Current = &Blueprint; Current; Current = GetParentBlueprint(*Current))
	{
		for (const FBPInterfaceDescription& Interface : Current->ImplementedInterfaces)
		{
			if (Interface.Interface && Interface.Interface->GetOutermost()->GetFName() == InterfacePackage)
			{
				return true;
			}
		}
	}
	return false;
}

struct FTarget
{
	UEdGraphPin* Source;
	EPresentationOutput Kind;
	EConnection Connection;
};

void CollectGraphTargets(const UEdGraph& Graph, EPresentationOutput Kind, TArray<FTarget>& Targets)
{
	for (UEdGraphNode* Node : Graph.Nodes)
	{
		const bool bEligible = Kind == EPresentationOutput::BlendStack ? Node->IsA<UAnimGraphNode_BlendStack>()
			: Kind == EPresentationOutput::Slot ? Node->IsA<UAnimGraphNode_Slot>()
			: Kind == EPresentationOutput::MeshSpaceAdditive ? Node->IsA<UAnimGraphNode_ApplyMeshSpaceAdditive>()
			: (Node->IsA<UAnimGraphNode_SequencePlayer>() || Node->IsA<UAnimGraphNode_SequenceEvaluator>()
				|| Node->IsA<UAnimGraphNode_BlendSpacePlayer>());
		UEdGraphPin* Pose = bEligible ? Node->FindPin(TEXT("Pose"), EGPD_Output) : nullptr;
		if (Pose && !Pose->LinkedTo.IsEmpty())
		{
			Targets.Add({Pose, Kind, CheckConnection(*Pose, Kind)});
		}
	}
}

void Collect(const UAnimBlueprint& Blueprint, EScope Scope, TArray<FTarget>& Targets, TArray<FString>& Issues)
{
	if (Scope == EScope::Master)
	{
		TArray<UEdGraph*> Graphs;
		Blueprint.GetAllGraphs(Graphs);
		int32 Movement = 0;
		int32 Slots = 0;
		int32 Additives = 0;
		for (const UEdGraph* Graph : Graphs)
		{
			const FName Name = Graph->GetFName();
			if (Name == TEXT("AnimGraph"))
			{
				const int32 Before = Targets.Num();
				CollectGraphTargets(*Graph, EPresentationOutput::BlendStack, Targets);
				Movement += Targets.Num() - Before;
				const int32 BeforeSlots = Targets.Num();
				CollectGraphTargets(*Graph, EPresentationOutput::Slot, Targets);
				Slots += Targets.Num() - BeforeSlots;
			}
			else if (Name == TEXT("AimOffset") || Name == TEXT("AdditiveLeans"))
			{
				const int32 Before = Targets.Num();
				CollectGraphTargets(*Graph, EPresentationOutput::MeshSpaceAdditive, Targets);
				Additives += Targets.Num() - Before;
			}
			else if (Name == TEXT("Ragdoll In Air") || Name == TEXT("Ragdoll On Ground"))
			{
				CollectGraphTargets(*Graph, EPresentationOutput::AssetPlayer, Targets);
			}
		}
		if (Movement == 0 || Slots == 0 || Additives == 0)
		{
			Issues.Add(TEXT("Production master must have connected movement, combat slots and mesh-space additives."));
		}
		return;
	}

	const FName Interface = Scope == EScope::Combat ? CombatInterface : RiderInterface;
	const FName Layer = Scope == EScope::Combat ? CombatLayer : RiderLayer;
	if (Blueprint.BlueprintType == BPTYPE_Interface || !ImplementsLayerInterface(Blueprint, Interface))
	{
		Issues.Add(FString::Printf(TEXT("Expected the project animation layer interface %s."), *Interface.ToString()));
		return;
	}
	for (const UAnimBlueprint* Current = &Blueprint; Current; Current = GetParentBlueprint(*Current))
	{
		TArray<UEdGraph*> Graphs;
		Current->GetAllGraphs(Graphs);
		const auto* Match = Graphs.FindByPredicate([Layer](const UEdGraph* Graph) { return Graph->GetFName() == Layer; });
		if (!Match)
		{
			continue;
		}
		const bool bConnectedRoot = (*Match)->Nodes.ContainsByPredicate([](const UEdGraphNode* Node)
		{
			const UEdGraphPin* Result = Node->IsA<UAnimGraphNode_Root>() ? Node->FindPin(TEXT("Result"), EGPD_Input) : nullptr;
			return Result && !Result->LinkedTo.IsEmpty();
		});
		if (!bConnectedRoot)
		{
			Issues.Add(FString::Printf(TEXT("%s does not have a connected layer result pose."), *Layer.ToString()));
			return;
		}
		TArray<UEdGraph*> LayerGraphs{*Match};
		(*Match)->GetAllChildrenGraphs(LayerGraphs);
		for (const UEdGraph* Graph : LayerGraphs)
		{
			CollectGraphTargets(*Graph, EPresentationOutput::AssetPlayer, Targets);
		}
		return;
	}
	Issues.Add(FString::Printf(TEXT("No %s layer implementation was found in this blueprint or its parents."), *Layer.ToString()));
}

bool CheckTargets(const TArray<FTarget>& Targets, TArray<FString>& Issues, bool bAllowMissing)
{
	for (const FTarget& Target : Targets)
	{
		if (Target.Connection == EConnection::Invalid || (!bAllowMissing && Target.Connection == EConnection::Missing))
		{
			const UEdGraphNode* Node = Target.Source->GetOwningNode();
			Issues.Add(FString::Printf(TEXT("%s/%s: %s UAF output."), *Node->GetGraph()->GetName(), *Node->GetName(),
				Target.Connection == EConnection::Missing ? TEXT("missing") : TEXT("malformed or bypassed")));
		}
	}
	return Issues.IsEmpty();
}

bool SavePreparedPackage(UPackage& Package)
{
	return UEditorLoadingAndSavingUtils::SavePackages({&Package}, true);
}

bool Prepare(UAnimBlueprint& Blueprint, TConstArrayView<EScope> Scopes, TArray<FString>& Issues,
	TFunctionRef<bool(UPackage&)> Save = SavePreparedPackage)
{
	TArray<FTarget> Targets;
	for (const EScope Scope : Scopes)
	{
		Collect(Blueprint, Scope, Targets, Issues);
	}
	if (!CheckTargets(Targets, Issues, true))
	{
		return false;
	}
	const bool bNeedsChanges = Targets.ContainsByPredicate([](const FTarget& Target)
	{
		return Target.Connection == EConnection::Missing;
	});
	if (!bNeedsChanges)
	{
		return true;
	}
	for (const FTarget& Target : Targets)
	{
		if (Target.Connection == EConnection::Missing
			&& FBlueprintEditorUtils::FindBlueprintForNode(Target.Source->GetOwningNode()) != &Blueprint)
		{
			Issues.Add(TEXT("The missing connection is authored in a parent. Select the owning blueprint explicitly."));
			return false;
		}
	}

	const bool bWasDirty = Blueprint.GetOutermost()->IsDirty();
	FCompilerResultsLog Baseline;
	FKismetEditorUtilities::CompileBlueprint(&Blueprint, EBlueprintCompileOptions::SkipSave, &Baseline);
	if (Baseline.NumErrors != 0)
	{
		Issues.Add(TEXT("The original blueprint failed to compile."));
		return false;
	}
	// Compile can reconstruct exposed pins. Take the links to edit from the
	// post-compile graph and keep the original links for rollback.
	Targets.Reset();
	for (const EScope Scope : Scopes)
	{
		Collect(Blueprint, Scope, Targets, Issues);
	}
	if (!CheckTargets(Targets, Issues, true))
	{
		return false;
	}
	TArray<FPresentationLink> Changes;
	bool bReady = true;
	for (const FTarget& Target : Targets)
	{
		if (Target.Connection == EConnection::Missing && !ConnectPresentationEvaluator(*Target.Source->GetOwningNode(), Target.Kind, Changes))
		{
			Issues.Add(TEXT("Could not connect the UAF evaluator to all original consumers."));
			bReady = false;
			break;
		}
	}
	if (bReady)
	{
		FCompilerResultsLog Results;
		FKismetEditorUtilities::CompileBlueprint(&Blueprint, EBlueprintCompileOptions::SkipSave, &Results);
		bReady = Results.NumErrors == 0 && Results.NumWarnings <= Baseline.NumWarnings;
		for (const EScope Scope : Scopes)
		{
			bReady &= Check(Blueprint, Scope, Issues);
		}
		if (bReady)
		{
			UPackage* Package = Blueprint.GetOutermost();
			Package->MarkPackageDirty();
			if (Save(*Package))
			{
				return true;
			}
		}
		Issues.Add(TEXT("The edited blueprint failed compilation, validation or save."));
	}
	if (!RestorePresentationLinks(Changes))
	{
		Issues.Add(TEXT("The original pose links could not all be restored. The package remains dirty for inspection."));
		Blueprint.GetOutermost()->MarkPackageDirty();
		return false;
	}
	FCompilerResultsLog Restored;
	FKismetEditorUtilities::CompileBlueprint(&Blueprint, EBlueprintCompileOptions::SkipSave, &Restored);
	if (Restored.NumErrors || Restored.NumWarnings > Baseline.NumWarnings)
	{
		Issues.Add(TEXT("The restored blueprint failed compilation. The package remains dirty for inspection."));
		Blueprint.GetOutermost()->MarkPackageDirty();
		return false;
	}
	Blueprint.GetOutermost()->SetDirtyFlag(bWasDirty);
	return false;
}

void RunLayerCommand(const TArray<FString>& Args, bool bPrepare)
{
	if (Args.Num() != 1 || !Args[0].StartsWith(TEXT("/Game/")) || !FPackageName::IsValidObjectPath(Args[0]))
	{
		UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Supply one full /Game/Package.Asset animation blueprint path."));
		return;
	}
	if (bPrepare && (!GEditor || GEditor->IsPlaySessionInProgress()
		|| !FParse::Param(FCommandLine::Get(), TEXT("ProjectJUAFMasterInstall"))))
	{
		UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Prepare before PIE with -ProjectJUAFMasterInstall."));
		return;
	}
	auto* Blueprint = LoadObject<UAnimBlueprint>(nullptr, *Args[0]);
	const TArray<EScope> Scopes = Blueprint ? GetScopes(*Blueprint) : TArray<EScope>();
	if (Scopes.IsEmpty() || (bPrepare && Blueprint->GetOutermost()->IsDirty()))
	{
		UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("Select a project master, combat or rider animation blueprint. Preparation requires a saved package."));
		return;
	}
	TArray<FString> Issues;
	bool bPassed = true;
	if (bPrepare)
	{
		bPassed = Prepare(*Blueprint, Scopes, Issues);
	}
	else
	{
		for (const EScope Scope : Scopes)
		{
			bPassed &= Check(*Blueprint, Scope, Issues);
		}
	}
	for (const FString& Issue : Issues)
	{
		UE_LOG(LogProjectJUAFSequencePreview, Error, TEXT("%s: %s"), *Args[0], *Issue);
	}
	UE_LOG(LogProjectJUAFSequencePreview, Display, TEXT("UAF authoring %s: %s"), bPassed ? TEXT("passed") : TEXT("failed"), *Args[0]);
}

FAutoConsoleCommand CheckLayersCommand(TEXT("ProjectJ.Animation.CheckUAFLayers"),
	TEXT("Check one project animation blueprint's UAF output connections without editing it."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&RunLayerCommand, false));
FAutoConsoleCommand PrepareLayersCommand(TEXT("ProjectJ.Animation.PrepareUAFLayers"),
	TEXT("Connect UAF outputs on one saved project animation blueprint before PIE. Requires -ProjectJUAFMasterInstall."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&RunLayerCommand, true));
}

TArray<EScope> GetScopes(const UAnimBlueprint& Blueprint)
{
	if (Blueprint.GetOutermost()->GetFName() == MasterPackage)
	{
		return {EScope::Master};
	}
	if (Blueprint.BlueprintType == BPTYPE_Interface)
	{
		return {};
	}
	TArray<EScope> Scopes;
	if (ImplementsLayerInterface(Blueprint, CombatInterface))
	{
		Scopes.Add(EScope::Combat);
	}
	if (ImplementsLayerInterface(Blueprint, RiderInterface))
	{
		Scopes.Add(EScope::Rider);
	}
	return Scopes;
}

bool Check(const UAnimBlueprint& Blueprint, EScope Scope, TArray<FString>& Issues)
{
	TArray<FTarget> Targets;
	Collect(Blueprint, Scope, Targets, Issues);
	return CheckTargets(Targets, Issues, false);
}

UEdGraphPin* GetMontageSlotOutput(const UAnimGraphNode_Slot& Slot)
{
	UEdGraphPin* AuthoredOutput = Slot.FindPin(TEXT("Pose"), EGPD_Output);
	if (!AuthoredOutput)
	{
		return nullptr;
	}
	switch (CheckConnection(*AuthoredOutput, EPresentationOutput::Slot))
	{
	case EConnection::Connected:
		return AuthoredOutput->LinkedTo[0]->GetOwningNode()->FindPin(TEXT("Pose"), EGPD_Output);
	case EConnection::Missing:
		return AuthoredOutput;
	default:
		return nullptr;
	}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJUAFRiderAuthoringTest, "ProjectJ.Animation.UAF.LayerAuthoring",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJUAFRiderAuthoringTest::RunTest(const FString&)
{
	auto* Original = LoadObject<UAnimBlueprint>(nullptr,
		TEXT("/Game/Animation_Logic/ABPs/ABP_Mounts/ABP_Rider_Dragon.ABP_Rider_Dragon"));
	if (!TestNotNull(TEXT("Production rider layer loads"), Original))
	{
		return false;
	}
	IAssetTools& Tools = FAssetToolsModule::GetModule().Get();
	FString TestPackage, CopyName;
	const FString Suffix = TEXT("_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	Tools.CreateUniqueAssetName(TEXT("/Game/ABP_UAFLayerAuthoringTest"), Suffix, TestPackage, CopyName);
	auto* Copy = Cast<UAnimBlueprint>(Tools.DuplicateAsset(CopyName, FPackageName::GetLongPackagePath(TestPackage), Original));
	if (!TestNotNull(TEXT("An unsaved copy with its own generated class was created"), Copy))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		FAssetRegistryModule::AssetDeleted(Copy);
		Copy->ClearFlags(RF_Public | RF_Standalone);
		Copy->GetOutermost()->SetDirtyFlag(false);
		Copy->MarkAsGarbage();
	};
	const EScope Scope[] = { EScope::Rider };
	TArray<FString> Issues;
	TArray<FTarget> Targets;
	Collect(*Copy, EScope::Rider, Targets, Issues);
	if (!TestTrue(TEXT("A new copy resolves the rider contract by interface, with one authored evaluator"),
		Issues.IsEmpty() && Targets.Num() == 1 && Targets[0].Connection == EConnection::Connected))
	{
		return false;
	}

	UEdGraphPin* Source = Targets[0].Source;
	auto* Wrapper = CastChecked<UProject_JAnimGraphNode_UAFSequenceSample>(Source->LinkedTo[0]->GetOwningNode());
	const TArray<UEdGraphPin*> Consumers = Wrapper->FindPinChecked(TEXT("Pose"), EGPD_Output)->LinkedTo;
	for (UEdGraphPin* Consumer : Consumers)
	{
		Source->MakeLinkTo(Consumer);
	}
	TestFalse(TEXT("A direct path bypassing a UAF node fails the check"), Check(*Copy, EScope::Rider, Issues));
	Wrapper->DestroyNode();
	Issues.Reset();
	TestFalse(TEXT("An unwired rider sample fails the check"), Check(*Copy, EScope::Rider, Issues));

	const FEdGraphPinReference OriginalSource(Source);
	TArray<FEdGraphPinReference> OriginalConsumers;
	for (const UEdGraphPin* Consumer : Source->LinkedTo)
	{
		OriginalConsumers.Emplace(Consumer);
	}
	Copy->GetOutermost()->SetDirtyFlag(false);
	Issues.Reset();
	bool bSaveAttempted = false;
	const auto RejectSaveAfterReconstruction = [&](UPackage&)
	{
		bSaveAttempted = true;
		const UEdGraphPin* Before = OriginalSource.Get();
		if (TestNotNull(TEXT("The source pin exists after compilation"), Before))
		{
			Before->GetOwningNode()->ReconstructNode();
			TestTrue(TEXT("Reconstruction replaces the source pin and retains its ID"),
				OriginalSource.Get() && OriginalSource.Get() != Before);
		}
		for (const FEdGraphPinReference& ConsumerRef : OriginalConsumers)
		{
			const UEdGraphPin* BeforeConsumer = ConsumerRef.Get();
			if (TestNotNull(TEXT("The consumer pin exists after compilation"), BeforeConsumer))
			{
				BeforeConsumer->GetOwningNode()->ReconstructNode();
				TestTrue(TEXT("Reconstruction replaces the consumer pin and retains its ID"),
					ConsumerRef.Get() && ConsumerRef.Get() != BeforeConsumer);
			}
		}
		return false;
	};
	TestFalse(TEXT("Preparation propagates the save failure"), Prepare(*Copy, Scope, Issues, RejectSaveAfterReconstruction));
	TestTrue(TEXT("Preparation reached save after compilation and validation"), bSaveAttempted);
	const UEdGraphPin* RestoredSource = OriginalSource.Get();
	if (!TestTrue(TEXT("Rollback restores the exact original direct pose links"),
		RestoredSource && RestoredSource->LinkedTo.Num() == OriginalConsumers.Num()
		&& !OriginalConsumers.ContainsByPredicate([RestoredSource](const FEdGraphPinReference& Ref)
		{
			UEdGraphPin* Consumer = Ref.Get();
			return !Consumer || !RestoredSource->LinkedTo.Contains(Consumer)
				|| Consumer->LinkedTo.Num() != 1 || Consumer->LinkedTo[0] != RestoredSource;
		})))
	{
		AddError(FString::Join(Issues, TEXT("\n")));
		return false;
	}
	TestFalse(TEXT("Successful rollback restores the original clean package state"), Copy->GetOutermost()->IsDirty());

	Issues.Reset();
	const auto KeepInMemory = [](UPackage&) { return true; };
	if (!TestTrue(TEXT("Preparation compiles and restores the UAF route in memory"),
		Prepare(*Copy, Scope, Issues, KeepInMemory)))
	{
		AddError(FString::Join(Issues, TEXT("\n")));
		return false;
	}
	Targets.Reset();
	Collect(*Copy, EScope::Rider, Targets, Issues);
	if (!TestTrue(TEXT("The prepared clip has a single, valid downstream UAF route"),
		Targets.Num() == 1 && Targets[0].Connection == EConnection::Connected))
	{
		return false;
	}
	UEdGraphNode* PreparedWrapper = Targets[0].Source->LinkedTo[0]->GetOwningNode();
	TestTrue(TEXT("A second preparation is valid"), Prepare(*Copy, Scope, Issues, KeepInMemory));
	Targets.Reset();
	Collect(*Copy, EScope::Rider, Targets, Issues);
	TestTrue(TEXT("Preparation is idempotent"), Targets.Num() == 1
		&& Targets[0].Source->LinkedTo[0]->GetOwningNode() == PreparedWrapper);
	return true;
}
#endif
}
