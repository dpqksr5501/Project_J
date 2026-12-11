#include "Authoring/Project_JAssetMigrationLibrary.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimSequence.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_Slot.h"
#include "AnimGraphNode_TwoWayBlend.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "AnimGraphNode_Fabrik.h"
#include "AnimGraphNode_LocalToComponentSpace.h"
#include "AnimGraphNode_ComponentToLocalSpace.h"
#include "EdGraph/EdGraph.h"
#include "K2Node_VariableGet.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "ActorFactories/ActorFactory.h"
#include "Builders/CubeBuilder.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavigationSystem.h"
#include "Engine/World.h"

bool UProject_JAssetMigrationLibrary::BuildHuntNavigation(ANavMeshBoundsVolume* Bounds, FVector Size)
{
    if (!Bounds || Size.ContainsNaN() || Size.GetMin() <= 0 || Bounds->GetWorld()->WorldType != EWorldType::Editor) return false;
    auto* Builder = NewObject<UCubeBuilder>();
    Builder->X = Size.X;
    Builder->Y = Size.Y;
    Builder->Z = Size.Z;
    UActorFactory::CreateBrushForVolumeActor(Bounds, Builder);
    auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Bounds->GetWorld());
    if (!Nav) return false;
    Nav->OnNavigationBoundsUpdated(Bounds);
    return true;
}

bool UProject_JAssetMigrationLibrary::BuildHuntLocomotion(UAnimBlueprint* Blueprint, UAnimSequence* Idle, UAnimSequence* Walk,
    bool bMountainDragonIK, UAnimSequence* Run)
{
    if (!Blueprint || !Idle || !Walk || Idle->GetSkeleton() != Blueprint->TargetSkeleton ||
        Walk->GetSkeleton() != Blueprint->TargetSkeleton || (Run && Run->GetSkeleton() != Blueprint->TargetSkeleton)) return false;
    TArray<UEdGraph*> Graphs;
    Blueprint->GetAllGraphs(Graphs);
    for (UEdGraph* Graph : Graphs)
    {
        if (!Graph || Graph->GetFName() != TEXT("AnimGraph") || Graph->Nodes.Num() != 1) continue;
        auto* Root = Cast<UAnimGraphNode_Root>(Graph->Nodes[0]);
        if (!Root || Root->Pins.Num() != 1 || !Root->Pins[0]->LinkedTo.IsEmpty()) return false;
        Blueprint->Modify();
        Graph->Modify();
        auto Clip = [&](UAnimSequence* Sequence, int32 Y)
        {
            FGraphNodeCreator<UAnimGraphNode_SequencePlayer> Creator(*Graph);
            auto* Player = Creator.CreateNode();
            Player->SetAnimationAsset(Sequence);
            Player->Node.SetLoopAnimation(true);
            Player->NodePosX = -830;
            Player->NodePosY = Y;
            Creator.Finalize();
            return Player->FindPin(TEXT("Pose"), EGPD_Output);
        };
        FGraphNodeCreator<UAnimGraphNode_TwoWayBlend> BlendCreator(*Graph);
        auto* Blend = BlendCreator.CreateNode();
        Blend->NodePosX = -490;
        BlendCreator.Finalize();
        FGraphNodeCreator<UK2Node_VariableGet> SpeedCreator(*Graph);
        auto* Speed = SpeedCreator.CreateNode();
        Speed->VariableReference.SetSelfMember(TEXT("WalkWeight"));
        Speed->NodePosX = -830;
        Speed->NodePosY = 255;
        SpeedCreator.Finalize();
        FGraphNodeCreator<UAnimGraphNode_Slot> SlotCreator(*Graph);
        auto* Slot = SlotCreator.CreateNode();
        Slot->Node.SlotName = TEXT("DefaultSlot");
        Slot->Node.bAlwaysUpdateSourcePose = true;
        Slot->NodePosX = -235;
        SlotCreator.Finalize();
        auto Link = [Graph](UEdGraphPin* From, UEdGraphPin* To)
        {
            return From && To && Graph->GetSchema()->TryCreateConnection(From, To);
        };
        UEdGraphPin* Locomotion = Blend->FindPin(TEXT("Pose"));
        if (Run)
        {
            FGraphNodeCreator<UAnimGraphNode_TwoWayBlend> MakeRunBlend(*Graph);
            auto* RunBlend = MakeRunBlend.CreateNode();
            RunBlend->NodePosX = -210;
            MakeRunBlend.Finalize();
            FGraphNodeCreator<UK2Node_VariableGet> MakeRunWeight(*Graph);
            auto* RunWeight = MakeRunWeight.CreateNode();
            RunWeight->VariableReference.SetSelfMember(TEXT("RunWeight"));
            RunWeight->NodePosX = -520;
            RunWeight->NodePosY = 430;
            MakeRunWeight.Finalize();
            if (!Link(Locomotion, RunBlend->FindPin(TEXT("A"))) ||
                !Link(Clip(Run, 350), RunBlend->FindPin(TEXT("B"))) ||
                !Link(RunWeight->GetValuePin(), RunBlend->FindPin(TEXT("Alpha")))) return false;
            Locomotion = RunBlend->FindPin(TEXT("Pose"));
            Slot->NodePosX = 70;
            Root->NodePosX = 340;
        }
        if (bMountainDragonIK)
        {
            const auto Output = [](UEdGraphNode* Node) -> UEdGraphPin*
            {
                for (auto* Pin : Node->Pins) if (Pin->Direction == EGPD_Output) return Pin;
                return nullptr;
            };
            FGraphNodeCreator<UAnimGraphNode_LocalToComponentSpace> ToCS(*Graph);
            auto* CS = ToCS.CreateNode();
            CS->NodePosX = -240;
            ToCS.Finalize();
            if (!Link(Locomotion, CS->FindPin(TEXT("LocalPose")))) return false;
            Locomotion = Output(CS);
            const TCHAR* Variables[] = {TEXT("FrontLeft"), TEXT("FrontRight"), TEXT("RearLeft"), TEXT("RearRight")};
            for (int32 Index = 0; Index < 4; ++Index)
            {
                const FString Side = Index % 2 ? TEXT("MOUNTAIN_DRAGON_-R-") : TEXT("MOUNTAIN_DRAGON_-L-");
                FGraphNodeCreator<UAnimGraphNode_Fabrik> MakeIK(*Graph);
                auto* IK = MakeIK.CreateNode();
                IK->NodePosX = 40 + Index * 340;
                IK->Node.RootBone.BoneName = FName(Side + (Index < 2 ? TEXT("UpperArm") : TEXT("Thigh")));
                IK->Node.TipBone.BoneName = FName(Side + (Index < 2 ? TEXT("Hand") : TEXT("Foot")));
                IK->Node.EffectorTransformSpace = BCS_BoneSpace;
                IK->Node.EffectorTarget.BoneReference.BoneName = IK->Node.TipBone.BoneName;
                IK->Node.MaxIterations = 7;
                IK->Node.Precision = 1;
                IK->Node.LODThreshold = 1;
                MakeIK.Finalize();
                FGraphNodeCreator<UK2Node_VariableGet> MakeValue(*Graph);
                auto* Value = MakeValue.CreateNode();
                Value->VariableReference.SetSelfMember(Variables[Index]);
                Value->NodePosX = IK->NodePosX - 100;
                Value->NodePosY = 200;
                MakeValue.Finalize();
                if (!Link(Locomotion, IK->FindPin(TEXT("ComponentPose"))) || !Link(Value->GetValuePin(), IK->FindPin(TEXT("EffectorTransform")))) return false;
                Locomotion = Output(IK);
            }
            FGraphNodeCreator<UAnimGraphNode_ComponentToLocalSpace> ToLocal(*Graph);
            auto* Local = ToLocal.CreateNode();
            Local->NodePosX = 1430;
            ToLocal.Finalize();
            if (!Link(Locomotion, Local->FindPin(TEXT("ComponentPose")))) return false;
            Locomotion = Output(Local);
            Slot->NodePosX = 1680;
            Root->NodePosX = 1940;
        }
        if (!Link(Clip(Idle, 0), Blend->FindPin(TEXT("A"))) || !Link(Clip(Walk, 125), Blend->FindPin(TEXT("B"))) ||
            !Link(Speed->GetValuePin(), Blend->FindPin(TEXT("Alpha"))) ||
            !Link(Locomotion, Slot->FindPin(TEXT("Source"))) || !Link(Slot->FindPin(TEXT("Pose")), Root->Pins[0])) return false;
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
        FKismetEditorUtilities::CompileBlueprint(Blueprint);
        return Blueprint->Status != BS_Error;
    }
    return false;
}
