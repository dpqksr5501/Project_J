#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimMontage.h"
#include "Animation/Project_JAnimNotifyState_MeleeHit.h"
#include "Animation/Project_JAnimNotify_EffectContact.h"
#include "Animation/Project_JAnimNotify_GroundStrike.h"
#include "Animation/Project_JAnimNotify_StrikePulse.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JComboDefinition.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJComboTimingTest, "ProjectJ.Combat.ComboTiming",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJComboTimingTest::RunTest(const FString&)
{
	const auto* Graph = LoadObject<UProject_JComboDefinition>(nullptr,
		TEXT("/Game/DataAssetSets/Combo/Spellblade/DA_Combo_Spellblade_Longblade.DA_Combo_Spellblade_Longblade"));
	if (!TestTrue(TEXT("Timed graph loaded"), Graph && Graph->bUseTimedTransitions)) { return false; }
	int32 Count = 0;
	int32 Terminal = 0;
	for (const auto& Node : Graph->Nodes)
	{
		const FString Name = Node.NodeTag.ToString();
		const auto* Montage = Node.AttackDefinition ? Node.AttackDefinition->Montage.Get() : nullptr;
		if (!TestNotNull(*Name, Montage)) { continue; }
		if (Node.Transitions.IsEmpty())
		{
			++Terminal;
			TestFalse(*Name, Node.bAllowInputBuffer);
			continue;
		}
		float LastContact = 0.f;
		for (const auto& Event : Montage->Notifies)
		{
			if (Cast<UProject_JAnimNotifyState_MeleeHit>(Event.NotifyStateClass.Get()) ||
				Cast<UProject_JAnimNotify_EffectContact>(Event.Notify.Get()) ||
				Cast<UProject_JAnimNotify_GroundStrike>(Event.Notify.Get()) ||
				Cast<UProject_JAnimNotify_StrikePulse>(Event.Notify.Get()))
			{
				LastContact = FMath::Max(LastContact, Event.GetTime() + Event.GetDuration());
			}
		}
		TMap<FGameplayTag, float> ByTarget;
		for (const auto& Edge : Node.Transitions)
		{
			++Count;
			const FString Label = Name + TEXT(" via ") + Edge.InputTag.ToString();
			FProject_JComboInterval Gate;
			if (!Node.FindInterval(0.f, Edge.OpenDelay, Gate) || !Node.bAllowInputBuffer ||
				LastContact <= 0.f || Gate.Open <= LastContact || Gate.Close > Montage->GetPlayLength() + .001f)
			{
				AddError(Label + TEXT(" missing window or interrupted contact"));
				continue;
			}
			if (const float* Prior = ByTarget.Find(Edge.TargetNodeTag))
				TestEqual(*(Label + TEXT(" alias opening")), Gate.Open, *Prior);
			ByTarget.Add(Edge.TargetNodeTag, Gate.Open);
			for (float Speed : {.65f, 1.f, 1.5f})
			{
				const float Rate = Node.AttackDefinition->PlayRate * Montage->RateScale * Speed;
				const float First = FMath::Max(Node.BufferStart, Gate.Open - Node.BufferSeconds * Rate);
				const auto CanQueue = [&](float Position)
				{
					return Gate.CanReserve(Position, Rate, Node.BufferStart, Node.BufferSeconds);
				};
				if (CanQueue(0.f) || CanQueue(First - .001f) || !CanQueue(First + .001f) || CanQueue(Gate.Close) ||
					Gate.CanReserve(Gate.Open, 0.f, Node.BufferStart, Node.BufferSeconds))
					AddError(Label + TEXT(" input limits"));
				// Sampling test only. PIE separately plays real montages and inputs.
				for (float Hz : {30.f, 60.f, 120.f})
				{
					const float Step = Rate / Hz;
					const float Sample = FMath::CeilToFloat(Gate.Open / Step) * Step;
					if (Sample >= Gate.Close || Sample < LastContact || First + Step >= Gate.Open)
						AddError(Label + TEXT(" insufficient timing margin"));
				}
			}
		}
	}
	TestEqual(TEXT("Authored links"), Count, 404);
	TestEqual(TEXT("Deliberate finishers and independent actions"), Terminal, 14);
	return !HasAnyErrors();
}
#endif
