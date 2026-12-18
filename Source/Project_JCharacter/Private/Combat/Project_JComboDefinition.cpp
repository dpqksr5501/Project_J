// Copyright Epic Games, Inc. All Rights Reserved.

#include "Combat/Project_JComboDefinition.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Animation/AnimMontage.h"
#include "Animation/Project_JAnimNotifyState_ComboWindow.h"

#if WITH_EDITOR
#include "Validation/Project_JDataValidation.h"
#endif

namespace
{
bool MatchesComboOwnerTags(const FGameplayTagContainer& OwnerTags, const FGameplayTagContainer& RequiredTags, const FGameplayTagContainer& BlockedTags)
{
	return OwnerTags.HasAll(RequiredTags) && !OwnerTags.HasAny(BlockedTags);
}
}

bool FProject_JComboNode::FindInterval(float Position, float Delay, FProject_JComboInterval& Out) const
{
	const UAnimMontage* Montage = AttackDefinition ? AttackDefinition->Montage.Get() : nullptr;
	if (!Montage || !FMath::IsFinite(Delay) || Delay < 0.f) { return false; }
	const FName Section = AttackDefinition->MontageSectionName;
	bool bFound = false;
	for (const auto& Event : Montage->Notifies)
	{
		if (!Event.NotifyStateClass || !Event.NotifyStateClass->IsA<UProject_JAnimNotifyState_ComboWindow>()
			|| !Event.bTriggerOnDedicatedServer) { continue; }
		const float Start = Event.GetTime();
		const float Close = Start + Event.GetDuration();
		if (Position >= Close || Start + Delay >= Close || (bFound && Start + Delay >= Out.Open)) { continue; }
		if (!Section.IsNone() && Montage->GetSectionName(Montage->GetSectionIndexFromPosition(Start)) != Section) { continue; }
		Out = {Start + Delay, Close};
		bFound = true;
	}
	return bFound;
}

void UProject_JComboDefinition::PostLoad()
{
	Super::PostLoad();
	CachedNodeCount = INDEX_NONE;
	NodeIndexByTag.Reset();
}

void UProject_JComboDefinition::RebuildNodeIndex() const
{
	NodeIndexByTag.Reset();
	NodeIndexByTag.Reserve(Nodes.Num());
	for (int32 Index = 0; Index < Nodes.Num(); ++Index)
	{
		const FGameplayTag Tag = Nodes[Index].NodeTag;
		if (Tag.IsValid() && !NodeIndexByTag.Contains(Tag))
		{
			NodeIndexByTag.Add(Tag, Index);
		}
	}
	CachedNodeCount = Nodes.Num();
}

const FProject_JComboNode* UProject_JComboDefinition::FindNode(const FGameplayTag NodeTag) const
{
	if (!NodeTag.IsValid())
	{
		return nullptr;
	}
	if (Nodes.Num() <= 8)
	{
		return Nodes.FindByPredicate([NodeTag](const FProject_JComboNode& Node)
		{
			return Node.NodeTag.MatchesTagExact(NodeTag);
		});
	}
	if (CachedNodeCount != Nodes.Num())
	{
		RebuildNodeIndex();
	}
	if (const int32* Index = NodeIndexByTag.Find(NodeTag))
	{
		if (Nodes.IsValidIndex(*Index) && Nodes[*Index].NodeTag.MatchesTagExact(NodeTag))
		{
			return &Nodes[*Index];
		}
		RebuildNodeIndex();
		if (const int32* Refreshed = NodeIndexByTag.Find(NodeTag))
		{
			return &Nodes[*Refreshed];
		}
	}
	return nullptr;
}

const FProject_JComboNode* UProject_JComboDefinition::FindStartNode(const FGameplayTag InputTag, const FGameplayTagContainer& OwnerTags) const
{
	return Nodes.FindByPredicate([InputTag, &OwnerTags](const FProject_JComboNode& Node)
	{
		return Node.StartInputTags.HasTagExact(InputTag)
			&& MatchesComboOwnerTags(OwnerTags, Node.RequiredOwnerTags, Node.BlockedOwnerTags);
	});
}

const FProject_JComboTransition* UProject_JComboDefinition::FindTransition(const FProject_JComboNode& FromNode, const FGameplayTag InputTag, const FGameplayTagContainer& OwnerTags) const
{
	return FromNode.Transitions.FindByPredicate([InputTag, &OwnerTags](const FProject_JComboTransition& Transition)
	{
		return Transition.InputTag.MatchesTagExact(InputTag)
			&& MatchesComboOwnerTags(OwnerTags, Transition.RequiredOwnerTags, Transition.BlockedOwnerTags);
	});
}

void UProject_JComboDefinition::GetReferencedInputTags(FGameplayTagContainer& OutInputTags) const
{
	for (const FProject_JComboNode& Node : Nodes)
	{
		OutInputTags.AppendTags(Node.StartInputTags);
		for (const FProject_JComboTransition& Transition : Node.Transitions)
		{
			OutInputTags.AddTag(Transition.InputTag);
		}
	}
}

#if WITH_EDITOR
void UProject_JComboDefinition::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	CachedNodeCount = INDEX_NONE;
	NodeIndexByTag.Reset();
	Super::PostEditChangeProperty(Event);
}

EDataValidationResult UProject_JComboDefinition::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	bool bHasError = Result == EDataValidationResult::Invalid;
	TSet<FGameplayTag> KnownNodeTags;
	TSet<FGameplayTag> ReachableNodeTags;
	TArray<const FProject_JComboNode*> PendingNodes;
	bool bHasStartNode = false;

	for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
	{
		const FProject_JComboNode& Node = Nodes[NodeIndex];
		if (!Node.NodeTag.IsValid())
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::Format(NSLOCTEXT("ProjectJComboDefinition", "MissingNodeTag", "Nodes[{0}] has no NodeTag."), FText::AsNumber(NodeIndex)));
			continue;
		}

		if (KnownNodeTags.Contains(Node.NodeTag))
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::Format(NSLOCTEXT("ProjectJComboDefinition", "DuplicateNodeTag", "NodeTag '{0}' is duplicated."), FText::FromString(Node.NodeTag.ToString())));
		}
		KnownNodeTags.Add(Node.NodeTag);
		bHasStartNode |= !Node.StartInputTags.IsEmpty();
		if (!Node.StartInputTags.IsEmpty())
		{
			ReachableNodeTags.Add(Node.NodeTag);
			PendingNodes.Add(&Node);
		}

		if (!Node.AttackDefinition)
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::Format(NSLOCTEXT("ProjectJComboDefinition", "MissingAttack", "Node '{0}' requires an AttackDefinition."), FText::FromString(Node.NodeTag.ToString())));
		}

		TSet<FGameplayTag> SeenTransitionInputs;
		const UAnimMontage* Montage = Node.AttackDefinition ? Node.AttackDefinition->Montage.Get() : nullptr;
		if (bUseTimedTransitions && (!FMath::IsFinite(Node.DodgeUnlock)
			|| (Node.DodgeUnlock < 0.f && Node.DodgeUnlock != -1.f)
			|| (Node.DodgeUnlock > 0.f && (!Montage || Node.DodgeUnlock >= Montage->GetPlayLength()))
			|| !FMath::IsFinite(Node.BufferSeconds) || Node.BufferSeconds < 0.f
			|| Node.BufferSeconds > 1.f || !FMath::IsFinite(Node.BufferStart) || Node.BufferStart < 0.f))
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::Format(
				NSLOCTEXT("ProjectJComboDefinition", "BadBuffer", "Invalid input timing for {0}."), FText::FromString(Node.NodeTag.ToString())));
		}
		for (const FProject_JComboTransition& Transition : Node.Transitions)
		{
			FProject_JComboInterval Interval;
			if (bUseTimedTransitions && (!Node.FindInterval(0.f, Transition.OpenDelay, Interval)
				|| (Node.bAllowInputBuffer && Node.BufferSeconds > 0.f && Node.BufferStart > Interval.Open)))
			{
				Project_J::DataValidation::AddError(Context, bHasError, FText::Format(
					NSLOCTEXT("ProjectJComboDefinition", "MissingWindow", "No usable server combo window for {0} via {1}."),
					FText::FromString(Node.NodeTag.ToString()), FText::FromString(Transition.InputTag.ToString())));
			}
			if (!Transition.InputTag.IsValid() || !Transition.TargetNodeTag.IsValid())
			{
				Project_J::DataValidation::AddError(Context, bHasError, FText::Format(NSLOCTEXT("ProjectJComboDefinition", "InvalidTransition", "Node '{0}' has a transition without an InputTag or TargetNodeTag."), FText::FromString(Node.NodeTag.ToString())));
			}
			if (SeenTransitionInputs.Contains(Transition.InputTag))
			{
				Project_J::DataValidation::AddError(Context, bHasError, FText::Format(NSLOCTEXT("ProjectJComboDefinition", "DuplicateTransitionInput", "Node '{0}' has multiple transitions for input '{1}'."), FText::FromString(Node.NodeTag.ToString()), FText::FromString(Transition.InputTag.ToString())));
			}
			SeenTransitionInputs.Add(Transition.InputTag);
		}
	}

	if (!bHasStartNode)
	{
		Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJComboDefinition", "NoStartNode", "The combo graph has no node with StartInputTags."));
	}

	for (const FProject_JComboNode& Node : Nodes)
	{
		for (const FProject_JComboTransition& Transition : Node.Transitions)
		{
			if (Transition.TargetNodeTag.IsValid() && !KnownNodeTags.Contains(Transition.TargetNodeTag))
			{
				Project_J::DataValidation::AddError(Context, bHasError, FText::Format(NSLOCTEXT("ProjectJComboDefinition", "UnknownTransitionTarget", "Node '{0}' transitions to unknown node '{1}'."), FText::FromString(Node.NodeTag.ToString()), FText::FromString(Transition.TargetNodeTag.ToString())));
			}
		}
	}

	// Reachability is structural. An owner-tag condition may narrow a route
	// further, but it cannot make an otherwise disconnected node reachable.
	for (int32 Index = 0; Index < PendingNodes.Num(); ++Index)
	{
		for (const auto& Transition : PendingNodes[Index]->Transitions)
		{
			if (ReachableNodeTags.Contains(Transition.TargetNodeTag)) { continue; }
			if (const auto* Target = FindNode(Transition.TargetNodeTag))
			{
				ReachableNodeTags.Add(Transition.TargetNodeTag);
				PendingNodes.Add(Target);
			}
		}
	}
	for (const FGameplayTag Tag : KnownNodeTags)
	{
		if (!ReachableNodeTags.Contains(Tag))
		{
			Project_J::DataValidation::AddWarning(Context,
				FText::Format(NSLOCTEXT("ProjectJComboDefinition", "UnreachableNode",
					"Combo node '{0}' is unreachable from every start input."), FText::FromString(Tag.ToString())));
		}
	}

	return Project_J::DataValidation::MakeResult(Result, bHasError);
}
#endif
