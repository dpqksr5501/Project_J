#include "Animation/Project_JPlayerLocomotionLibrary.h"
#include "Animation/Project_JBodyAnimInstance.h"
#include "Animation/AnimBlueprint.h"
#include "AnimGraphNode_RigidBody.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "EdGraph/EdGraph.h"
#include "K2Node_VariableGet.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Editor.h"

bool UProject_JPlayerLocomotionLibrary::BindBodySecondaryMotion(UAnimBlueprint* Blueprint, UPhysicsAsset* GarmentPhysics)
{
 if ((GEditor && GEditor->PlayWorld) || !Blueprint || !Blueprint->ParentClass ||
     !Blueprint->ParentClass->IsChildOf(UProject_JBodyAnimInstance::StaticClass())) return false;
 TArray<UEdGraph*> Graphs; Blueprint->GetAllGraphs(Graphs); TArray<UAnimGraphNode_RigidBody*> Bodies;
 const FName Enable=GET_MEMBER_NAME_CHECKED(UProject_JBodyAnimInstance,bEnableSecondaryMotion);
 const FName Garment=GET_MEMBER_NAME_CHECKED(UProject_JBodyAnimInstance,bEnableGarmentMotion);
 int32 Matches=0;
 for (auto* Graph:Graphs) for (UEdGraphNode* Node:Graph->Nodes) if (auto* Body=Cast<UAnimGraphNode_RigidBody>(Node))
 {
  if (GarmentPhysics && Body->Node.OverridePhysicsAsset==GarmentPhysics) ++Matches;
  for (const TCHAR* Name:{TEXT("Alpha"),TEXT("bAlphaBoolEnabled"),TEXT("AlphaCurveName")})
  {
   auto* Pin=Body->FindPin(Name); if (!Pin || Body->HasBinding(Name)) return false;
   if (Pin->LinkedTo.IsEmpty()) continue;
   const auto* Get=Pin->LinkedTo.Num()==1 ? Cast<UK2Node_VariableGet>(Pin->LinkedTo[0]->GetOwningNode()) : nullptr;
   if (FName(Name)!=TEXT("bAlphaBoolEnabled") || !Get || !Get->VariableReference.IsSelfContext() ||
       (Get->VariableReference.GetMemberName()!=Enable && Get->VariableReference.GetMemberName()!=Garment)) return false;
  }
  Bodies.Add(Body);
 }
 if (Bodies.IsEmpty() || (GarmentPhysics && Matches!=1)) return false;
 Blueprint->Modify();
 for (auto* Body:Bodies)
 {
  Body->Modify();Body->Node.AlphaInputType=EAnimAlphaInputType::Bool;
  Body->ReconstructNode(); auto* Pin=Body->FindPin(TEXT("bAlphaBoolEnabled"));check(Pin);
  const FName Gate=GarmentPhysics && Body->Node.OverridePhysicsAsset==GarmentPhysics ? Garment : Enable;
  auto* Graph=Body->GetGraph();
  if (!Pin->LinkedTo.IsEmpty())
  {
   auto* Previous=CastChecked<UK2Node_VariableGet>(Pin->LinkedTo[0]->GetOwningNode());
   if (!GarmentPhysics || Previous->VariableReference.GetMemberName()==Gate) continue;
   Graph->Modify();
   Previous->Modify();
   Pin->BreakLinkTo(Pin->LinkedTo[0]);
   if (!Previous->Pins.ContainsByPredicate([](const UEdGraphPin* P){return P && !P->LinkedTo.IsEmpty();}))
    FBlueprintEditorUtils::RemoveNode(Blueprint,Previous,true);
  }
  Graph->Modify();
  FGraphNodeCreator<UK2Node_VariableGet> Creator(*Graph);auto* Get=Creator.CreateNode();
  Get->VariableReference.SetSelfMember(Gate);Creator.Finalize();
  Get->NodePosX=Body->NodePosX-220;Get->NodePosY=Body->NodePosY+200;
  if (!Graph->GetSchema()->TryCreateConnection(Get->GetValuePin(),Pin))
  { FBlueprintEditorUtils::RemoveNode(Blueprint,Get,true);return false; }
 }
 FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);FKismetEditorUtilities::CompileBlueprint(Blueprint);
 Blueprint->MarkPackageDirty();return Blueprint->Status!=BS_Error;
}
