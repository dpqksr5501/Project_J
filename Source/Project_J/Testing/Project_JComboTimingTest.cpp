#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimMontage.h"
#include "Animation/Project_JAnimNotifyState_MeleeHit.h"
#include "Animation/Project_JAnimNotify_EffectContact.h"
#include "Animation/Project_JAnimNotify_GroundStrike.h"
#include "Animation/Project_JAnimNotify_StrikePulse.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JComboDefinition.h"
#include "Combat/Project_JCombatTravel.h"
#include "Combat/Project_JGameplayAbility_Melee.h"
#include "Components/Project_JSkillInputRouterComponent.h"
#include "Misc/AutomationTest.h"
#include "Movement/Project_JMontageDashMove.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"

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
	TestEqual(TEXT("Authored links"), Count, 877);
	TestEqual(TEXT("No direction-only duplicate node"), Graph->Nodes.Num(), 137);
	TestEqual(TEXT("Deliberate finishers and independent actions"), Terminal, 14);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJCardinalTravelTest, "ProjectJ.Combat.CardinalTravel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJCardinalTravelTest::RunTest(const FString&)
{
	using D = EProject_JSkillDirection;
	using Keys = FProject_JSkillDirections;
	TestTrue(TEXT("Neutral"),Keys::Resolve(-1,-1,-1,-1)==D::Neutral);
	TestTrue(TEXT("Reject opposite keys"),Keys::Resolve(1,3,-1,-1)==D::Cancelled);
	TestTrue(TEXT("Other axis survives"),Keys::Resolve(1,3,2,-1)==D::Left);
	TestTrue(TEXT("Last press wins"),Keys::Resolve(1,-1,-1,3)==D::Right);
	TestTrue(TEXT("Same frame tie"),Keys::Resolve(-1,3,-1,3)==D::Backward);
	using FInput = UProject_JGameplayAbility_Melee::FTimedInput;
	const auto Start = FGameplayTag::RequestGameplayTag(TEXT("Combo.Spellblade.Dawn"));
	const auto Turn = FGameplayTag::RequestGameplayTag(TEXT("Combo.Spellblade.RailL"));
	const FInput First{Start, {}, 7}, Buffered{Start, Turn, 7}, Direct{Turn, {}, 7};
	TestTrue(TEXT("Timed reservation"), Buffered.AcceptedAfter(First));
	TestTrue(TEXT("Open-window transition"), Direct.AcceptedAfter(First));
	TestFalse(TEXT("No backup for activation"), First.AcceptedAfter({}));
	TestFalse(TEXT("No backup for held input"), Buffered.AcceptedAfter(Buffered));
	TestFalse(TEXT("No backup for rejection"), First.AcceptedAfter(First));
	TestFalse(TEXT("No backup for cancellation"), First.AcceptedAfter(Buffered));
	TestFalse(TEXT("Different activation"), (FInput{Turn, {}, 9}).AcceptedAfter(First));

	FProject_JCombatTravel Run;
	const FName Group(TEXT("Chain"));
	const FVector Forward=FVector::ForwardVector;
	FVector Location=FVector::ZeroVector;
	for (const FVector2D Step : {FVector2D(2400,0), FVector2D(0,2200), FVector2D(-1700,0), FVector2D(0,-2200)})
	{
		TestTrue(TEXT("Up to four fresh inputs"),Run.Allows(Group,4));
		Run.Begin(Location,Forward,Step,Group);
		TestFalse(TEXT("Stationary facing change is insufficient"),Run.HasRightAngle(Location));
		Location += Run.Axis * Run.Length;
		TestEqual(TEXT("Quarter turn"),Run.HasRightAngle(Location),Run.Consecutive>1);
	}
	TestTrue(TEXT("Trace a rectangle"),Location.Equals(FVector(700,0,0)));
	TestFalse(TEXT("Fifth chain step rejected"),Run.Allows(Group,4));
	Run.Begin(Location,Forward,FVector2D(0,400),NAME_None);
	TestFalse(TEXT("Reversal is not a quarter turn"),Run.HasRightAngle(Location+FVector(0,400,0)));
	TestTrue(TEXT("Close step frees chain"),Run.Allows(Group,4));
	const FTransform Pivot(FVector(1400,0,0));
	TestEqual(TEXT("Short return"),Run.ReturnLength(Pivot,FVector(1600,0,0),1200),200.);
	TestEqual(TEXT("Stopped before first leg"),Run.ReturnLength(Pivot,FVector(800,0,0),1200),0.);
	TestEqual(TEXT("Correction rejected"),Run.ReturnLength(Pivot,FVector(2200,200,0),1200),0.);

	// Reproduce a delayed first leg: the owner entered the lateral motion
	// at x=1594. The missing 306 cm then arrived in a Mover correction.
	FProject_JCombatTravel Owner, Server, Blocked;
	Owner.Begin(FVector::ZeroVector,Forward,FVector2D(1900,0),NAME_None);
	Server = Owner;
	Blocked.Begin(FVector::ZeroVector,Forward,FVector2D(1900,0),NAME_None,0.);
	TestFalse(TEXT("A blocked move cannot gain travel from reconciliation"), Blocked.HasMoved({65,0,0}));
	Blocked.Begin(FVector::ZeroVector,Forward,FVector2D(1900,0),NAME_None,1650.);
	Owner.Begin({1594,0,0},Forward,FVector2D(0,2000),NAME_None,2000.,true);
	Server.Begin({1594,0,0},Forward,FVector2D(0,2000),NAME_None,2000.);
	Blocked.Begin({1594,0,0},Forward,FVector2D(0,2000),NAME_None,2000.,true);
	TestTrue(TEXT("Local orthogonal follow-up survives the previous tail"),Owner.HasRightAngle({1900,2000,0}));
	TestFalse(TEXT("Server never spends prediction tolerance"),Server.HasRightAngle({1900,2000,0}));
	TestFalse(TEXT("Cannot recover distance beyond a blocker"),Blocked.HasRightAngle({1900,2000,0}));
	TestFalse(TEXT("Prior tail cannot create current travel"),Owner.HasMoved({1900,0,0}));
	TestFalse(TEXT("Prior tail cannot hide wrong-way displacement"),Owner.HasMoved({1100,2000,0}));
	TestFalse(TEXT("Prior tail cannot hide a teleport"),Owner.HasMoved({2320,2000,0}));
	TestFalse(TEXT("Prior tail cannot add forward reach"),Owner.HasMoved({1900,2190,0}));

	// Use the actual montage to exercise the accepted, collision-clipped
	// displacement. Only the axial component up to this step's proposal
	// can be removed from the server's ordinary movement sample.
	FProject_JMontageDashMove Dash;
	TestFalse(TEXT("An ordinary dodge is not a strike"), Dash.IsCommittedStrike());
	Dash.StrikeLimitCm = 0.f;
	TestTrue(TEXT("A zero-length strike retains attack ownership"), Dash.IsCommittedStrike());
	auto* Strike = LoadObject<UAnimMontage>(nullptr,
		TEXT("/Game/Anim_Assets/Spellblade/Animations/Sword/Montage/Longblade/Arts/AM_SB_Dawn.AM_SB_Dawn"));
	if (!TestNotNull(TEXT("Dawn travel montage"), Strike)) return false;
	Dash.MontageState.Montage = Strike;
	Dash.MontageState.PlayRate = 1.f;
	Dash.MontageState.StartingMontagePosition = 0.f;
	Dash.StartSimTimeMs = 0.;
	Dash.DurationMs = 650.f;
	Dash.StrikeLimitCm = 2400.f;
	FMoverTickStartData State;
	State.SyncState.MovementMode = DefaultModeNames::Walking;
	FMoverTimeStep Time;
	Time.BaseSimTimeMs = 370.;
	Time.StepMs = 50.f;
	FProposedMove Step;
	if (!TestTrue(TEXT("Mid-stroke proposal"), Dash.GenerateMove(State,Time,nullptr,nullptr,Step))) return false;
	const FVector Limit = Step.LinearVelocity * .05;
	TestTrue(TEXT("Nontrivial proposed distance"), Limit.X > 30.);
	TestTrue(TEXT("Only simulated displacement"), Dash.AcceptedStrike(FVector(20.,96.,43.),Time).Equals(FVector(20.,0.,0.)));
	TestTrue(TEXT("No overshoot credit"), Dash.AcceptedStrike(Limit*2.,Time).Equals(Limit,.01));
	TestTrue(TEXT("Wrong direction"), Dash.AcceptedStrike(-Limit,Time).IsNearlyZero());
	Time.bIsResimulating = true;
	TestTrue(TEXT("No replay credit"), Dash.AcceptedStrike(Limit,Time).IsNearlyZero());
	Time.bIsResimulating = false;
	Time.BaseSimTimeMs += Time.StepMs;
	TestTrue(TEXT("Proposal expires in its own step"), Dash.AcceptedStrike(Limit,Time).IsNearlyZero());
	return !HasAnyErrors();
}
#endif
