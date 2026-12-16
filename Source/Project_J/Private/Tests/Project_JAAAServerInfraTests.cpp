#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Backend/Project_JHttpHandoverTransport.h"
#include "Backend/Project_JOnlineWorldSubsystem.h"
#include "Backend/Project_JServerDrainSubsystem.h"
#include "Backend/Project_JServerMetricsSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "IPAddress.h"
#include "Misc/ScopeExit.h"
#include "Network/Project_JCrowdDensityNetObjectFilter.h"
#include "Network/Project_JIpNetDriver.h"
#include "Testing/Project_JPublicMotionProbe.h"
#include <limits>
#include "Project_JAbilitySystemComponent.h"
#include "Optimization/Project_JServerLoadGovernorSubsystem.h"
#include "Security/Project_JServerIntegritySubsystem.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace
{
constexpr auto AAAServerTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

FString FetchLocalHttpResponse(int32 Port, const FString& Path, UProject_JServerMetricsSubsystem* Metrics)
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Sockets) return FString();
	FSocket* Client = Sockets->CreateSocket(NAME_Stream, TEXT("MetricsTestClient"), false);
	if (!Client) return FString();
	ON_SCOPE_EXIT
	{
		Client->Close();
		Sockets->DestroySocket(Client);
	};

	TSharedRef<FInternetAddr> Addr = Sockets->CreateInternetAddr();
	bool bValid = false;
	Addr->SetIp(TEXT("127.0.0.1"), bValid);
	Addr->SetPort(Port);
	if (!bValid || !Client->Connect(*Addr)) return FString();

	const FString Req = FString::Printf(TEXT("GET %s HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n"), *Path);
	const FTCHARToUTF8 ReqUtf8(*Req);
	int32 Sent = 0;
	const auto* Wire = reinterpret_cast<const uint8*>(ReqUtf8.Get());
	const int32 Partial = 7;
	if (!Client->Send(Wire, Partial, Sent) || Sent != Partial) return FString();
	if (Metrics) Metrics->PollMetricsEndpoint();
	if (!Client->Send(Wire + Partial, ReqUtf8.Length() - Partial, Sent) || Sent != ReqUtf8.Length() - Partial) return FString();

	// Pump the server socket on GT so the non-blocking listener accepts and replies immediately.
	if (Metrics)
	{
		Metrics->PollMetricsEndpoint();
	}

	TArray<uint8> Bytes;
	uint8 Chunk[2048];
	const double Deadline = FPlatformTime::Seconds() + 2.0;
	while (FPlatformTime::Seconds() < Deadline)
	{
		if (Metrics) Metrics->PollMetricsEndpoint();
		Client->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(20));
		int32 Read = 0;
		if (Client->Recv(Chunk, sizeof(Chunk), Read) && Read > 0)
		{
			Bytes.Append(Chunk, Read);
		}
		else if (!Bytes.IsEmpty())
		{
			break;
		}
	}
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	return FString(Text.Length(), Text.Get());
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJGovernorAndCrowdDensity500Test, "ProjectJ.Server.GovernorAndCrowdDensity500", AAAServerTestFlags)
bool FProjectJGovernorAndCrowdDensity500Test::RunTest(const FString&)
{
	UGameInstance* GI = NewObject<UGameInstance>(GEngine);
	GI->AddToRoot();
	GI->Init();
	ON_SCOPE_EXIT
	{
		GI->Shutdown();
		GI->RemoveFromRoot();
	};

	auto* Gov = GI->GetSubsystem<UProject_JServerLoadGovernorSubsystem>();
	if (!TestNotNull(TEXT("ServerLoadGovernor subsystem exists"), Gov)) return false;
	AddExpectedMessage(TEXT("ServerLoadGovernor escalated"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);

	// 1) Verify single-tick spike does not falsely escalate.
	double T = 100.0;
	for (int32 i = 0; i < 20; ++i)
	{
		Gov->RecordTickSample(8.0, 200, T);
		T += 0.033;
	}
	Gov->RecordTickSample(35.0, 200, T);
	TestEqual(TEXT("Single-tick spike stays Green"), Gov->GetCurrentTier(), EProject_JServerLoadTier::Green);
	for (int32 Index = 0; Index < Gov->MaxOptionalCueBroadcastsPerTick; ++Index)
	{
		TestTrue(TEXT("Green admits ordinary optional effects"), Gov->TryAdmitOptionalCueBroadcast());
	}
	TestFalse(TEXT("Green still bounds simultaneous visual broadcasts"), Gov->TryAdmitOptionalCueBroadcast());
	Gov->RecordTickSample(-1.0, 200, T);
	TestFalse(TEXT("A rejected sample cannot replenish the same tick's quota"), Gov->TryAdmitOptionalCueBroadcast());
	T += 0.033;
	Gov->RecordTickSample(8.0, 200, T);
	TestTrue(TEXT("The next tick allows fresh cues without a backlog"), Gov->TryAdmitOptionalCueBroadcast());
	T += 0.033;
	TestEqual(TEXT("Over-budget counter incremented"), Gov->GetSnapshot().OverBudgetTicksTotal, static_cast<int64>(1));

	// 2) Sustained 22ms load escalates Green -> Yellow after EscalateHoldSeconds.
	for (int32 i = 0; i < 160; ++i)
	{
		Gov->RecordTickSample(22.0, 200, T);
		T += 0.033;
	}
	TestEqual(TEXT("Sustained 22ms escalates to Yellow"), Gov->GetCurrentTier(), EProject_JServerLoadTier::Yellow);
	TestEqual(TEXT("Yellow scales crowd cap 60 -> 42"), Gov->GetEffectiveCrowdCap(60), 42);
	TestEqual(TEXT("Yellow allows sixteen nearby hit observers"), Gov->GetCombatFeedbackMaxNearbyRecipients(), 16);
	TestFalse(TEXT("Yellow throttles non-critical cosmetics"), Gov->TryAdmitOptionalCueBroadcast());

	// 3) Sustained 29ms load escalates Yellow -> Red.
	for (int32 i = 0; i < 160; ++i)
	{
		Gov->RecordTickSample(29.0, 200, T);
		T += 0.033;
	}
	TestEqual(TEXT("Sustained 29ms escalates to Red"), Gov->GetCurrentTier(), EProject_JServerLoadTier::Red);
	TestEqual(TEXT("Red scales crowd cap 60 -> 27"), Gov->GetEffectiveCrowdCap(60), 27);
	TestEqual(TEXT("Red allows eight nearby hit observers"), Gov->GetCombatFeedbackMaxNearbyRecipients(), 8);
	TestEqual(TEXT("Pressure does not raise a deliberately smaller base cap"), Gov->GetEffectiveCrowdCap(4), 4);
	TestEqual(TEXT("Red scales NPC decision cadence 2.5x"), Gov->GetNpcDecisionCadenceScale(), 2.5f);

	// 4) Sustained 10ms load recovers back to Green after RecoverHoldSeconds.
	for (int32 i = 0; i < 400; ++i)
	{
		Gov->RecordTickSample(10.0, 200, T);
		T += 0.05;
	}
	TestEqual(TEXT("Sustained 10ms recovers back to Green"), Gov->GetCurrentTier(), EProject_JServerLoadTier::Green);
	TestEqual(TEXT("Green restores full crowd cap 60"), Gov->GetEffectiveCrowdCap(60), 60);
	TestEqual(TEXT("Green allows thirty-two nearby hit observers"), Gov->GetCombatFeedbackMaxNearbyRecipients(), 32);

	// 5) 500-player boss crowd culling stress test with exemptions & hysteresis.
	TArray<FProject_JCrowdDensityCandidate> Crowd;
	Crowd.Reserve(505);
	// Object 1 = Giant Boss at 95m (must never be culled).
	Crowd.Add({1u, FVector(9500.0, 0.0, 0.0), 12000.0 * 12000.0, 4.0f, true});
	// Objects 2..5 = Party members at 150m (beyond normal cull distance, exempt -> never culled).
	for (uint32 Id = 2; Id <= 5; ++Id)
	{
		Crowd.Add({Id, FVector(15000.0, Id * 100.0, 0.0), 12000.0 * 12000.0, 1.0f, true});
	}
	// Objects 100..599 = 500 non-exempt remote players clustered at 5m..100m.
	for (uint32 i = 0; i < 500; ++i)
	{
		const bool bCombatActive = (i % 10 == 0);
		Crowd.Add({100u + i, FVector(500.0 + i * 18.0, 0.0, 0.0), 12000.0 * 12000.0, bCombatActive ? 4.0f : 1.0f, false});
	}

	TSet<uint32> PrevAllowed;
	TSet<uint32> AllowedGreen;
	int32 CulledGreen = 0;
	FProject_JCrowdDensitySelectionCounts GreenCounts;
	FProject_JCrowdDensityBudgetSolver::EvaluateForViewer(
		FVector::ZeroVector, Crowd, PrevAllowed, 60, 1.35f, AllowedGreen, CulledGreen, &GreenCounts);
	TestEqual(TEXT("Five exempt pairs bypass both limits"), GreenCounts.Exempt, 5);
	TestEqual(TEXT("All 440 losses are due to K"), GreenCounts.OverCap, 440);
	TestEqual(TEXT("No non-exempt candidates outside distance"), GreenCounts.OutsideDistance, 0);

	TestTrue(TEXT("Boss always allowed"), AllowedGreen.Contains(1u));
	for (uint32 Id = 2; Id <= 5; ++Id)
	{
		TestTrue(TEXT("Party member always allowed"), AllowedGreen.Contains(Id));
	}
	TestEqual(TEXT("Total allowed = 5 exempt + 60 capped non-exempt"), AllowedGreen.Num(), 65);
	TestEqual(TEXT("Exact 440 remote players culled in Green"), CulledGreen, 440);

	// Red tier tightens cap to 27 while keeping all 5 exempt actors.
	TSet<uint32> AllowedRed;
	int32 CulledRed = 0;
	FProject_JCrowdDensityBudgetSolver::EvaluateForViewer(
		FVector::ZeroVector, Crowd, AllowedGreen, 27, 1.35f, AllowedRed, CulledRed);
	TestEqual(TEXT("Red tier allows 5 exempt + 27 capped non-exempt"), AllowedRed.Num(), 32);
	TestEqual(TEXT("Red tier culls 473 remote players"), CulledRed, 473);
	TestTrue(TEXT("Boss still allowed in Red"), AllowedRed.Contains(1u));

	// Hysteresis stability check: an existing boundary member nudged slightly further retains its slot over a newcomer.
	TArray<FProject_JCrowdDensityCandidate> Boundary;
	Boundary.Add({10u, FVector(1050.0, 0.0, 0.0), 12000.0 * 12000.0, 1.0f, false}); // previously allowed, slightly further
	Boundary.Add({11u, FVector(1000.0, 0.0, 0.0), 12000.0 * 12000.0, 1.0f, false}); // newcomer, slightly closer
	TSet<uint32> BoundaryPrev = {10u};
	TSet<uint32> BoundaryOut;
	int32 BoundaryCulled = 0;
	FProject_JCrowdDensityBudgetSolver::EvaluateForViewer(
		FVector::ZeroVector, Boundary, BoundaryPrev, 1, 1.35f, BoundaryOut, BoundaryCulled);
	TestTrue(TEXT("Hysteresis retention prevents boundary flicker"), BoundaryOut.Contains(10u) && !BoundaryOut.Contains(11u));

	// A distant attacker inside AOI wins the final contested slot even when
	// retention favors a bystander. Neither rank nor history extends AOI.
	Boundary.Add({12u, FVector(9000,0,0), 10000.0 * 10000.0, 1.f, false, true});
	Boundary.Add({13u, FVector(901,0,0), 900.0 * 900.0, 4.f, false, true});
	FProject_JCrowdDensitySelectionCounts ThreatCounts;
	FProject_JCrowdDensityBudgetSolver::EvaluateForViewer(
		FVector::ZeroVector, Boundary, BoundaryPrev, 1, 1.35f, BoundaryOut, BoundaryCulled, &ThreatCounts);
	TestTrue(TEXT("Direct attacker takes one capped slot"), BoundaryOut.Num() == 1 && BoundaryOut.Contains(12u));
	TestTrue(TEXT("Distance and cap both enforced"), ThreatCounts.OutsideDistance == 1 && ThreatCounts.OverCap == 2);
	Boundary[2].bDirectThreat = false;
	FProject_JCrowdDensityBudgetSolver::EvaluateForViewer(
		FVector::ZeroVector, Boundary, BoundaryOut, 1, 1.35f, BoundaryPrev, BoundaryCulled);
	TestTrue(TEXT("Expired threat loses priority immediately"), BoundaryPrev.Num() == 1 && BoundaryPrev.Contains(11u));

	// Compare the actual spatial gather with an exhaustive gather. CDOs are
	// read-only identity tokens, not replicated actors or synthetic connections.
	auto* Filter = NewObject<UProject_JCrowdDensityNetObjectFilter>();
	auto* Viewer = GetMutableDefault<APawn>();
	const FName Party(TEXT("Party")), Guild(TEXT("Guild"));
	for (uint32 Id = 1; Id <= 500; ++Id)
	{
		auto& Entry = Filter->FrameActors.AddDefaulted_GetRef();
		Entry.Actor = Id == 1 ? static_cast<AActor*>(Viewer) : GetMutableDefault<AActor>();
		Entry.ObjectIndex = Id;
		Entry.Location = FVector((int32(Id % 37) - 18) * 7000.0, (int32(Id % 13) - 6) * 4000.0, 0.0);
		Entry.bIsBoss = Id == 2;
		if (Id == 3 || Id == 4) Entry.PartyId = Party;
		if (Id == 4 || Id == 5) Entry.GuildId = Guild;
		Entry.CombatWeight = Id % 3 == 0 ? 4.0f : 1.0f;
	}
	Filter->FrameActors[5].Location = FVector(-12000, 0, 0);
	Filter->FrameActors[6].Location = FVector(12000, 0, 0);
	Filter->FrameActors[7].Location = FVector(0, 0, 12001);
	for (const double X : {0.0, -24000.01, 24000.0, 200000.0})
	{
		const FVector View(X, 0, 0);
		Filter->BuildCandidateIndex(0);
		Filter->GatherCandidates(View, Viewer, nullptr, Party, Guild);
		const auto Reference = Filter->ScratchCandidates;
		Filter->BuildCandidateIndex(12000);
		Filter->GatherCandidates(View, Viewer, nullptr, Party, Guild);
		TestTrue(TEXT("Sparse gather skips distant cells"), Filter->ScratchCandidates.Num() < Reference.Num());
		const auto Sparse = Filter->ScratchCandidates;
		for (const int32 Cap : {0, 3, 27})
		{
			TSet<uint32> Indexed, Linear;
			FProject_JCrowdDensitySelectionCounts A, B;
			int32 CulledA = 0, CulledB = 0;
			FProject_JCrowdDensityBudgetSolver::EvaluateForViewer(View, Reference, AllowedGreen, Cap, 1.35f, Linear, CulledA, &A);
			FProject_JCrowdDensityBudgetSolver::EvaluateForViewer(View, Sparse, AllowedGreen, Cap, 1.35f, Indexed, CulledB, &B);
			bool bIdentical = Indexed.Num() == Linear.Num();
			for (uint32 Id : Linear) bIdentical &= Indexed.Contains(Id);
			TestTrue(TEXT("Selected identities match exhaustive gather"), bIdentical);
			TestTrue(TEXT("Overlapping exemptions counted once"), A.Exempt == 5 && B.Exempt == A.Exempt);
			TestEqual(TEXT("Top-K losses identical"), B.OverCap, A.OverCap);
			TestEqual(TEXT("Culling includes unvisited cells"), CulledB + Reference.Num() - Sparse.Num(), CulledA);
			Filter->ActiveEffectiveCap = Cap;
			FProject_JCrowdDensitySelectionCounts Live;
			const int32 Visited = Filter->SelectCandidates(View, Viewer, nullptr, Party, Guild, AllowedGreen, 1.35f, Live, false);
			TestTrue(TEXT("Live sparse selection does not materialize candidates"),
				Visited == Sparse.Num() && Filter->ScratchCandidates.IsEmpty() && Live.Exempt == B.Exempt &&
				Live.OverCap == B.OverCap && Live.OutsideDistance == B.OutsideDistance);
			bool bLiveMatches = Filter->ScratchAllowed.Num() == Indexed.Num();
			for (uint32 Id : Indexed) bLiveMatches &= Filter->ScratchAllowed.Contains(Id);
			TestTrue(TEXT("Streaming and reference audiences match"), bLiveMatches);
		}
	}
	for (auto& Entry : Filter->FrameActors) Entry.Location = FVector::ZeroVector;
	Filter->BuildCandidateIndex(12000);
	Filter->GatherCandidates(FVector::ZeroVector, Viewer, nullptr, Party, Guild);
	TestEqual(TEXT("Packed-cell direct scan has no omissions or duplicates"), Filter->ScratchCandidates.Num(), 500);

	// Inverse audience for a single emitter. Connection 1 is out of AOI, 2 is
	// retired, 3 is protected, 6 is distant. Equal distances break by ID.
	Filter->PreviousAllowedByConnection.SetNum(7);
	for (uint32 Id = 6; Id > 0; --Id)
	{
		Filter->Viewers.Add({{}, FVector(Id == 6 ? 13000.0 : 100.0, 0, 0), Id});
		if (Id != 1) Filter->PreviousAllowedByConnection[Id].Add(101);
	}
	UProject_JCrowdDensityNetObjectFilter::FImpactRanking Ranked;
	Filter->RankImpactViewers(101, FVector::ZeroVector, 12000.0, Ranked);
	TestEqual(TEXT("AOI and radius jointly bound the optional audience"), Ranked.Num(), 4);
	FProjectJImpactRecipients Recipients = {3, 6};
	using EDecision = UProject_JCrowdDensityNetObjectFilter::EImpactDecision;
	Filter->AppendImpactViewers(Ranked, 1, Recipients, [](const auto& Item) { return Item.Id != 2 ? EDecision::Admit : EDecision::Stale; });
	TestTrue(TEXT("Protected owners survive outside radius and do not consume a slot. Retired connection skipped."),
		Recipients.Num() == 3 && Recipients[0] == 3 && Recipients[1] == 6 && Recipients[2] == 4);
	Filter->FeedbackFrame = 42;
	Filter->RemoveConnection(4);
	TestTrue(TEXT("Disconnect invalidates cached audience"), Filter->FeedbackFrame == MAX_uint64 &&
		!Filter->PreviousAllowedByConnection[4].Contains(101));
	const auto* ImpactRPC = UProject_JAbilitySystemComponent::StaticClass()->FindFunctionByName(
		TEXT("NetMulticast_InvokeGameplayCueExecuted_WithParams"));
	TestTrue(TEXT("GAS wire contract still supports scoped impact selection"), ImpactRPC &&
		ImpactRPC->GetOuterUClass() == UAbilitySystemComponent::StaticClass() &&
		ImpactRPC->HasAnyFunctionFlags(FUNC_NetMulticast) &&
		!ImpactRPC->HasAnyFunctionFlags(FUNC_NetReliable | FUNC_HasOutParms));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJGovernorTierHoldTest, "ProjectJ.Server.GovernorTierHold", AAAServerTestFlags)
bool FProjectJGovernorTierHoldTest::RunTest(const FString&)
{
	UGameInstance* GI = NewObject<UGameInstance>(GEngine);
	GI->AddToRoot();
	GI->Init();
	ON_SCOPE_EXIT
	{
		GI->Shutdown();
		GI->RemoveFromRoot();
	};
	auto* Gov = GI->GetSubsystem<UProject_JServerLoadGovernorSubsystem>();
	if (!TestNotNull(TEXT("Server load governor"), Gov)) return false;
	using ETier = EProject_JServerLoadTier;
	AddExpectedMessage(TEXT("ServerLoadGovernor escalated"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 3);
	int32 Tick = 0;
	const auto Feed = [&](double CostMs, int32 Count)
	{
		for (int32 I = 0; I < Count; ++I)
			Gov->RecordTickSample(CostMs, 200, 100.0 + Tick++ / 30.0);
	};

	// At sample 61 the two-second hold expires, but p95 has only just
	// crossed Red. The entire window supports Yellow, not a direct jump.
	Feed(22., 57);
	Feed(29., 4);
	TestEqual(TEXT("Late Red cannot borrow Yellow's hold"), Gov->GetCurrentTier(), ETier::Yellow);
	Feed(29., 62);
	TestEqual(TEXT("Sustained Red still applies"), Gov->GetCurrentTier(), ETier::Red);

	// With 128 samples, p95 changes after 122 lower samples. Time the
	// second crossing to coincide with the eight-second recovery deadline.
	Feed(19., 240);
	Feed(10., 122);
	TestEqual(TEXT("Late Green cannot skip the recovery hold"), Gov->GetCurrentTier(), ETier::Yellow);
	Feed(10., 242);
	TestEqual(TEXT("Sustained Green still applies"), Gov->GetCurrentTier(), ETier::Green);
	Feed(29., 70);
	TestEqual(TEXT("Continuous severe load can jump directly to Red"), Gov->GetCurrentTier(), ETier::Red);
	Feed(10., 365);
	TestEqual(TEXT("Continuous recovery can jump directly to Green"), Gov->GetCurrentTier(), ETier::Green);
	TestEqual(TEXT("Exactly six transitions"), Gov->GetSnapshot().TierTransitionsTotal, int64(6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJGovernorBurstTest, "ProjectJ.Server.GovernorBurstRecovery", AAAServerTestFlags)
bool FProjectJGovernorBurstTest::RunTest(const FString&)
{
	UGameInstance* GI = NewObject<UGameInstance>(GEngine);
	GI->AddToRoot();
	GI->Init();
	ON_SCOPE_EXIT { GI->Shutdown(); GI->RemoveFromRoot(); };
	auto* Gov = GI->GetSubsystem<UProject_JServerLoadGovernorSubsystem>();
	if (!TestNotNull(TEXT("Server load governor"), Gov)) return false;
	using ETier = EProject_JServerLoadTier;
	int32 Tick = 0;
	const auto Feed = [&](double CostMs, int32 Count)
	{
		for (int32 I = 0; I < Count; ++I)
			Gov->RecordTickSample(CostMs, 200, 100.0 + Tick++ / 30.0);
	};
	Feed(8., 128);
	Feed(36., 10);
	Feed(8., 70);
	const auto Snapshot = Gov->GetSnapshot();
	TestTrue(TEXT("Previous burst remains visible in p95"), Snapshot.TickP95Ms >= Gov->RedEnterMs);
	TestEqual(TEXT("All over-budget samples are still reported"), Snapshot.OverBudgetTicksTotal, int64(10));
	TestEqual(TEXT("No late escalation after the burst ended"), Snapshot.Tier, ETier::Green);
	Feed(22., 1);
	TestEqual(TEXT("New pressure cannot inherit the old hold"), Gov->GetCurrentTier(), ETier::Green);
	AddExpectedMessage(TEXT("ServerLoadGovernor escalated"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
	Feed(22., 62);
	TestEqual(TEXT("Continued yellow pressure is protected"), Gov->GetCurrentTier(), ETier::Yellow);
	Feed(29., 10);
	Feed(16., 70);
	TestEqual(TEXT("An ended red burst cannot escalate yellow"), Gov->GetCurrentTier(), ETier::Yellow);
	Feed(29., 62);
	TestEqual(TEXT("Sustained red pressure is protected"), Gov->GetCurrentTier(), ETier::Red);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJCrowdAudienceTransitionTest, "ProjectJ.Server.CrowdAudienceGovernorTransitions200", AAAServerTestFlags)
bool FProjectJCrowdAudienceTransitionTest::RunTest(const FString&)
{
	// Synthetic identities exercise production policy, not network throughput or rendered visibility.
	UGameInstance* GI = NewObject<UGameInstance>(GEngine);
	GI->AddToRoot();
	GI->Init();
	ON_SCOPE_EXIT { GI->Shutdown(); GI->RemoveFromRoot(); };
	auto* Governor = GI->GetSubsystem<UProject_JServerLoadGovernorSubsystem>();
	if (!TestNotNull(TEXT("Governor"), Governor)) return false;
	AddExpectedMessage(TEXT("ServerLoadGovernor escalated"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);

	using FFilter = UProject_JCrowdDensityNetObjectFilter;
	auto* Filter = NewObject<FFilter>();
	auto* Owner = GetMutableDefault<APawn>();
	const FName Party(TEXT("TransitionParty")), Guild(TEXT("TransitionGuild"));
	Filter->PreviousAllowedByConnection.SetNum(201);
	for (uint32 Id = 200; Id > 0; --Id)
	{
		auto& Item = Filter->FrameActors.AddDefaulted_GetRef();
		Item.ObjectIndex = Id;
		Item.Actor = Id == 1 ? static_cast<AActor*>(Owner) : GetMutableDefault<AActor>();
		Item.Location = FVector(1000.0, 0.0, 0.0);
		Item.bIsBoss = Id == 2;
		if (Id == 3 || Id == 5) Item.PartyId = Party;
		if (Id == 4 || Id == 5) Item.GuildId = Guild;
		if (Id == 200) Item.CombatWeight = 4.0f;
		Filter->Viewers.Add({{}, FVector(100.0, 0.0, 0.0), Id});
		Filter->PreviousAllowedByConnection[Id].Add(200);
	}
	Filter->BuildCandidateIndex(12000);
	Filter->GatherCandidates(FVector::ZeroVector, Owner, nullptr, Party, Guild);
	TestTrue(TEXT("Packed encounter does not allocate bucket entries"), Filter->Cells.IsEmpty());
	TestEqual(TEXT("One owner and 199 remote candidates"), Filter->ScratchCandidates.Num(), 200);
	FFilter::FImpactRanking Ranking;
	Filter->RankImpactViewers(200, FVector::ZeroVector, 12000.0, Ranking);
	TestEqual(TEXT("All 200 synthetic observers initially eligible"), Ranking.Num(), 200);
	double Now = 100.0;
	TSet<uint32> Previous;
	using ETier = EProject_JServerLoadTier;
	const auto CheckStage = [&](double TickMs, int32 Samples, ETier Tier, int32 Cap, int32 Optional)
	{
		for (int32 I = 0; I < Samples; ++I)
		{
			Governor->RecordTickSample(TickMs, 200, Now);
			Now += 1.0 / 30.0;
		}
		TestEqual(TEXT("Observed tier after sustained samples"), Governor->GetCurrentTier(), Tier);
		const int32 Effective = Governor->GetEffectiveCrowdCap(60);
		const int32 Limit = Governor->GetCombatFeedbackMaxNearbyRecipients();
		TestEqual(TEXT("Live cap"), Effective, Cap);
		TestEqual(TEXT("Live optional audience"), Limit, Optional);
		TestEqual(TEXT("A cap of four is below the scaling floor in every tier"), Governor->GetEffectiveCrowdCap(4), 4);
		TestFalse(TEXT("Eight connections never exercise directed sends"), FProjectJImpactDispatch::NeedsSelection(8, 0, Limit));
		TestTrue(TEXT("Large population exercises directed sends"), FProjectJImpactDispatch::NeedsSelection(200, 5, Limit));
		TSet<uint32> Allowed;
		int32 Culled = 0;
		FProject_JCrowdDensitySelectionCounts Counts;
		FProject_JCrowdDensityBudgetSolver::EvaluateForViewer(FVector::ZeroVector, Filter->ScratchCandidates, Previous,
			Effective, 1.35f, Allowed, Culled, &Counts);
		TestEqual(TEXT("Overlapping party and guild cost one exemption"), Counts.Exempt, 5);
		TestEqual(TEXT("Exemptions do not consume the cap"), Allowed.Num(), Cap + 5);
		TestEqual(TEXT("No unclassified losses"), Counts.OverCap, 195 - Cap);
		bool bExpected = Allowed.Contains(200);
		for (uint32 Id = 1; Id < 200; ++Id) bExpected &= Allowed.Contains(Id) == (Id < uint32(Cap + 5));
		TestTrue(TEXT("All protected IDs, active combatant, then stable distance ties"), bExpected);
		Filter->ActiveEffectiveCap = Effective;
		FProject_JCrowdDensitySelectionCounts Live;
		const int32 Visited = Filter->SelectCandidates(FVector::ZeroVector, Owner, nullptr, Party, Guild,
			Previous, 1.35f, Live, true);
		bool bMatch = Filter->ScratchAllowed.Num() == Allowed.Num();
		for (uint32 Id : Allowed) bMatch &= Filter->ScratchAllowed.Contains(Id);
		TestTrue(TEXT("Live packed selection preserves identities, tracing and counts"), bMatch &&
			Visited == 200 && Filter->ScratchCandidates.Num() == Visited &&
			Live.OverCap == Counts.OverCap && Live.Exempt == Counts.Exempt);
		Previous = MoveTemp(Allowed);

		FProjectJImpactRecipients Recipients = {1, 2, 3, 4, 5};
		using EDecision = UProject_JCrowdDensityNetObjectFilter::EImpactDecision;
		Filter->AppendImpactViewers(Ranking, Limit, Recipients, [](const auto& Viewer) { return Viewer.Id != 6 ? EDecision::Admit : EDecision::Stale; });
		TestEqual(TEXT("Expired observer backfilled without charging parties"), Recipients.Num(), 5 + Optional);
		bool bOrdered = true;
		for (int32 I = 0; I < Recipients.Num(); ++I) bOrdered &= Recipients[I] == uint32(I < 5 ? I + 1 : I + 2);
		TestTrue(TEXT("Identity order matches a full distance sort"), bOrdered);
	};
	CheckStage(8, 32, ETier::Green, 60, 32);
	CheckStage(22, 160, ETier::Yellow, 42, 16);
	CheckStage(29, 160, ETier::Red, 27, 8);
	CheckStage(19, 420, ETier::Yellow, 42, 16);
	CheckStage(10, 420, ETier::Green, 60, 32);
	TestEqual(TEXT("One shared order, no full sort or repeated extraction"), Ranking.Prefix.Num(), 38);
	TestEqual(TEXT("200-viewer population still has 162 untouched heap entries"), Ranking.Pending.Num(), 162);

	using EDecision = UProject_JCrowdDensityNetObjectFilter::EImpactDecision;
	Filter->AddConnection(256);
	auto& Budget = Filter->ImpactBudgets[256];
	TestFalse(TEXT("Saturated connection skips only optional hits"), Budget.TryReserve(42, 4, false, 0, 100000));
	TestFalse(TEXT("Configured speed bounds optional work"), Budget.TryReserve(42, 4, true, 15000, 20000));
	TestFalse(TEXT("Faster test connection respects the byte threshold"), Budget.TryReserve(42, 4, true, 75000, 500000));
	for (int32 I = 0; I < 4; ++I)
		TestTrue(TEXT("Shared frame allocation available"), Budget.TryReserve(42, 4, true, 74999, 100000));
	TestFalse(TEXT("Fifth emitter cannot spend the same allocation"), Budget.TryReserve(42, 4, true, 0, 100000));
	TestTrue(TEXT("A new frame restores capacity"), Budget.TryReserve(43, 1, true, 0, 100000));
	TestTrue(TEXT("Disabled budget preserves old behavior"), Budget.TryReserve(43, 0, false, 100000, 100000));
	Filter->RemoveConnection(256);
	Filter->AddConnection(256);
	TestTrue(TEXT("A reused ID has a fresh budget"), Filter->ImpactBudgets[256].TryReserve(43, 1, true, 0, 100000));
	FProjectJImpactRecipients ProtectedOnly = { 1, 2 };
	int32 Considered = 0;
	Filter->AppendImpactViewers(Ranking, 8, ProtectedOnly, [&](const auto& Viewer)
	{
		++Considered;
		return Viewer.Id <= 2 ? EDecision::Admit : EDecision::Skip;
	});
	TestTrue(TEXT("Back pressure does not spill to distant viewers or spend protected seats"),
		Considered == 8 && ProtectedOnly.Num() == 2 && Filter->LatestStats.ImpactOptionalSkipped == 8);

	Filter->GatherCandidates(FVector(200000.0, 0.0, 0.0), Owner, nullptr, Party, Guild);
	TestEqual(TEXT("Detached camera keeps owner, party, guild and boss"), Filter->ScratchCandidates.Num(), 5);
	Filter->GatherCandidates(FVector(200000.0, 0.0, 0.0), Owner, nullptr, NAME_None, NAME_None);
	TestEqual(TEXT("Party and guild leave cannot reuse a previous exception"), Filter->ScratchCandidates.Num(), 2);
	Filter->RankImpactViewers(200, FVector(200000.0, 0.0, 0.0), 12000.0, Ranking);
	TestEqual(TEXT("Teleport clears both cached prefix and remaining queue"), Ranking.Num(), 0);

	const FProjectJImpactRecipients Targets = {2, 4, 8};
	TArray<uint32> Calls;
	const auto Partial = FProjectJImpactDispatch::Send(Targets, [&](uint32 Id) { Calls.Add(Id); return Id != 4; });
	TestTrue(TEXT("Mid-send failure preserves later recipients and forbids replay"),
		Partial.Handled == 2 && Partial.Rejected == 1 && Calls.Num() == 3 && Calls.Last() == 8);
	const auto First = FProjectJImpactDispatch::Send(Targets, [](uint32) { return false; });
	TestTrue(TEXT("Only first failure allows a safe multicast fallback"), First.Handled == 0 && First.Rejected == 1);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJPublicMotionRowTest, "ProjectJ.Server.PublicMotionRow", AAAServerTestFlags)
bool FProjectJPublicMotionRowTest::RunTest(const FString&)
{
	FProjectJPublicMotionRow Row;
	TestFalse(TEXT("Unpublished slot"), Row.Matches(0, 0));
	TestTrue(TEXT("Signed limits and a public action"), Row.Encode(256, 65535, FVector(-32768., 32767., -1.75), -90., 3, 513, 128, 9));
	TestTrue(TEXT("Cell quantization"), Row.PositionCm() == FVector(-32768., 32767., -2.));
	TestTrue(TEXT("Byte yaw wraps"), FMath::IsNearlyEqual(Row.YawDegrees(), 270.));
	TestTrue(TEXT("Independent fields"), Row.MotionFlags() == 3 && Row.ActionId() == 513 && Row.ActionProgress() == 128 && Row.PublicStatus() == 9);
	TestTrue(TEXT("Reject reused slot"), Row.Matches(256, 65535) && !Row.Matches(256, 1) && !Row.Matches(255, 65535));
	for (const double Invalid : { -32768.1, 32767.1, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity() })
		TestFalse(TEXT("Require explicit rebase"), Row.Encode(1, 1, FVector(1., Invalid, 0.), 0., 0, 0, 0, 0));
	FProjectJPublicMotionRow Expanded;
	TestTrue(TEXT("Preserve the whole nonzero slot field"), Expanded.Encode(500, 1, FVector::ZeroVector, 0., 0, 0, 0, 0) && Expanded.Matches(500, 1));
	TestFalse(TEXT("Large slot must not alias"), Expanded.Matches(65536u + 500u, 1));
	TestFalse(TEXT("No overflow slot"), Row.Encode(65537, 1, FVector::ZeroVector, 0., 0, 0, 0, 0));
	TestFalse(TEXT("No empty generation"), Row.Encode(1, 0, FVector::ZeroVector, 0., 0, 0, 0, 0));
	TestFalse(TEXT("No invalid yaw"), Row.Encode(1, 1, FVector::ZeroVector, std::numeric_limits<double>::quiet_NaN(), 0, 0, 0, 0));
	TestFalse(TEXT("No progress without action"), Row.Encode(1, 1, FVector::ZeroVector, 0., 0, 0, 1, 0));
	TestTrue(TEXT("Failure preserves previous row"), Row.Matches(256, 65535) && Row.ActionId() == 513);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJIrisConnectionLimitsTest, "ProjectJ.Server.IrisConnectionLimits", AAAServerTestFlags)
bool FProjectJIrisConnectionLimitsTest::RunTest(const FString&)
{
	for (const int32 Seats : { 1, 126, 127, 128, 129, 199, 200, 201, 224, 255, 256, 257 })
	{
		const auto Stock = FProjectJConnectionLimits::ForIris(128, Seats);
		TestEqual(TEXT("Reserved ID never admitted"), Stock.Players, FMath::Min(127, Seats));
		TestTrue(TEXT("Stock sockets fit the actual ID range"), Stock.Sockets <= 127 && Stock.Sockets >= Stock.Players);
		const auto Expanded = FProjectJConnectionLimits::ForIris(288, FMath::Min(256, Seats));
		TestEqual(TEXT("Expansion never overrides player policy"), Expanded.Players, FMath::Min(256, Seats));
		TestEqual(TEXT("Transient sockets do not become player seats"), Expanded.Sockets, Expanded.Players + 31);
	}
	TestEqual(TEXT("256 slots support 255 seats"), FProjectJConnectionLimits::ForIris(256, 256).Players, 255);
	for (int32 Seats : { 127, 199, 200, 257, 500, 512 })
	{
		const auto Exact = FProjectJConnectionLimits::ForIris(Seats + 1, Seats);
		TestEqual(TEXT("Only the invalid ID is excluded"), Exact.Players, Seats);
		TestEqual(TEXT("No spare IDs for transitions"), Exact.Sockets, Seats);
		const auto Partial = FProjectJConnectionLimits::ForIris(Seats + 8, Seats);
		TestEqual(TEXT("Configured seats remain authoritative"), Partial.Players, Seats);
		TestEqual(TEXT("Only real spare sockets are admitted"), Partial.Sockets, Seats + 7);
	}
	TestEqual(TEXT("Stock Iris stays capped"), FProjectJConnectionLimits::ForIris(128, 500).Players, 127);
	TestEqual(TEXT("Socket sum cannot overflow"), FProjectJConnectionLimits::ForIris(MAX_uint32, MAX_int32).Sockets, MAX_int32);
	TestEqual(TEXT("No IDs fail closed"), FProjectJConnectionLimits::ForIris(0, 256).Sockets, 0);
	TestEqual(TEXT("Only reserved ID fails closed"), FProjectJConnectionLimits::ForIris(1, 256).Players, 0);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJPrometheusMetricsAndDrainTest, "ProjectJ.Server.PrometheusMetricsAndGracefulDrain", AAAServerTestFlags)
bool FProjectJPrometheusMetricsAndDrainTest::RunTest(const FString&)
{
	UGameInstance* GI = NewObject<UGameInstance>(GEngine);
	GI->AddToRoot();
	GI->Init();
	ON_SCOPE_EXIT
	{
		GI->Shutdown();
		GI->RemoveFromRoot();
	};

	auto* Metrics = GI->GetSubsystem<UProject_JServerMetricsSubsystem>();
	auto* Drain = GI->GetSubsystem<UProject_JServerDrainSubsystem>();
	auto* Gov = GI->GetSubsystem<UProject_JServerLoadGovernorSubsystem>();
	if (!TestNotNull(TEXT("Metrics subsystem"), Metrics)
		|| !TestNotNull(TEXT("Drain subsystem"), Drain)
		|| !TestNotNull(TEXT("Governor subsystem"), Gov))
	{
		return false;
	}

	Gov->RecordTickSample(6.5, 42, FPlatformTime::Seconds());
	Gov->RecordTickSample(6.5, 42, FPlatformTime::Seconds(), 0.034);
	Gov->RecordTickSample(6.5, 42, FPlatformTime::Seconds(), 1.200);
	if (!TestTrue(TEXT("Metrics loopback HTTP listener starts on ephemeral port"), Metrics->StartMetricsEndpoint(0)))
	{
		return false;
	}
	const int32 Port = Metrics->GetBoundPort();
	auto* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	auto Address = Sockets->CreateInternetAddr();
	bool bValidAddress = false;
	Address->SetIp(TEXT("127.0.0.1"), bValidAddress);
	Address->SetPort(Port);
	TArray<FSocket*> QuietClients;
	ON_SCOPE_EXIT
	{
		for (auto* Socket : QuietClients) Sockets->DestroySocket(Socket);
	};
	for (int32 Index = 0; Index < 8 && bValidAddress; ++Index)
	{
		auto* Socket = Sockets->CreateSocket(NAME_Stream, TEXT("MetricsSlowReadTest"), false);
		if (!Socket) break;
		QuietClients.Add(Socket);
		if (!Socket->Connect(*Address)) break;
	}
	TestEqual(TEXT("Eight quiet peers connected on loopback"), QuietClients.Num(), 8);
	const double PollStarted = FPlatformTime::Seconds();
	Metrics->PollMetricsEndpoint();
	TestTrue(TEXT("Quiet peers do not impose eight socket waits on the game thread"), FPlatformTime::Seconds() - PollStarted < 0.12);

	TestTrue(TEXT("Bound ephemeral port > 0"), Port > 0);

	// 1) /healthz returns 200 OK while InService.
	const FString HealthOk = FetchLocalHttpResponse(Port, TEXT("/healthz"), Metrics);
	TestTrue(TEXT("/healthz reports HTTP 200 OK when InService"), HealthOk.Contains(TEXT("200 OK")) && HealthOk.Contains(TEXT("\"status\":\"OK\"")));

	// 2) /metrics returns valid Prometheus 0.0.4 exposition text.
	const FString PromText = FetchLocalHttpResponse(Port, TEXT("/metrics"), Metrics);
	TestTrue(TEXT("/metrics returns HTTP 200 OK"), PromText.Contains(TEXT("200 OK")));
	TestTrue(TEXT("/metrics contains tick gauge"), PromText.Contains(TEXT("projectj_server_tick_ms{quantile=\"0.95\"}")));
	TestTrue(TEXT("Fleet histogram uses a fixed cadence bucket and cumulative counts"),
		PromText.Contains(TEXT("# TYPE projectj_server_tick_interval_seconds histogram\n"))
		&& PromText.Contains(TEXT("projectj_server_tick_interval_seconds_bucket{le=\"0.030000\"} 0\n"))
		&& PromText.Contains(TEXT("projectj_server_tick_interval_seconds_bucket{le=\"0.035000\"} 1\n"))
		&& PromText.Contains(TEXT("projectj_server_tick_interval_seconds_bucket{le=\"+Inf\"} 2\n"))
		&& PromText.Contains(TEXT("projectj_server_tick_interval_seconds_sum 1.234000000\n"))
		&& PromText.Contains(TEXT("projectj_server_tick_interval_seconds_count 2\n")));
	TestTrue(TEXT("/metrics contains CCU=42"), PromText.Contains(TEXT("projectj_server_active_ccu 42")));
	TestTrue(TEXT("/metrics separates candidate work and optional selections from actual connection bytes"),
		PromText.Contains(TEXT("projectj_iris_crowd_visited_pairs ")) &&
		PromText.Contains(TEXT("projectj_iris_impact_selected_recipients_total ")) &&
		PromText.Contains(TEXT("projectj_connection_out_bytes_per_second{quantile=\"0.95\"} ")));
	TestTrue(TEXT("/metrics contains outbox dead letters"), PromText.Contains(TEXT("projectj_outbox_dead_letters")));
	TestTrue(TEXT("/metrics exports empty age and capacity-rejection series"),
		PromText.Contains(TEXT("projectj_outbox_oldest_active_age_seconds 0.000\n"))
		&& PromText.Contains(TEXT("projectj_outbox_rejected_capacity_total 0\n")));
	TestTrue(TEXT("/metrics contains integrity counter"), PromText.Contains(TEXT("projectj_integrity_movement_violations_total")));

	// 3) BeginGracefulDrain flips /healthz to 503 and transitions to ReadyToExit when 0 players remain.
	AddExpectedMessage(TEXT("Graceful Server Drain started"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	TestTrue(TEXT("BeginGracefulDrain starts cleanly"), Drain->BeginGracefulDrain(TEXT("PatchTest"), 0.0f, TEXT("127.0.0.1:7778"), false));
	TestEqual(TEXT("Drain reaches ReadyToExit with 0 players and settled outbox"),
		Drain->GetDrainState(), EProject_JServerDrainState::ReadyToExit);
	TestFalse(TEXT("Duplicate BeginGracefulDrain call is idempotent/ignored"),
		Drain->BeginGracefulDrain(TEXT("SecondCall"), 0.0f));

	const FString HealthDraining = FetchLocalHttpResponse(Port, TEXT("/healthz"), Metrics);
	TestTrue(TEXT("/healthz returns HTTP 503 Service Unavailable while Draining"),
		HealthDraining.Contains(TEXT("503 Service Unavailable")) && HealthDraining.Contains(TEXT("\"draining\":true")));

	Metrics->StopMetricsEndpoint();
	return !HasAnyErrors();
}

namespace
{
class FDrainLoopback final : public IAutomationLatentCommand
{
public:
	FDrainLoopback(FAutomationTestBase* InTest, UGameInstance* Owner, UProject_JServerDrainSubsystem* InDrain, FSocket* InListener)
		: Test(InTest), GI(Owner), Drain(InDrain), Listener(InListener) {}
	~FDrainLoopback() override
	{
		Close(Client);
		Close(Listener);
	}
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		Drain->TickDrain(Now);
		if (Drain->GetDrainState() == EProject_JServerDrainState::ReadyToExit || Now >= Deadline)
		{
			Test->TestEqual(TEXT("One retry follows HTTP 503"), Replies, 2);
			Test->TestTrue(TEXT("Acknowledged drain becomes ready"), Drain->GetDrainState() == EProject_JServerDrainState::ReadyToExit);
			return true;
		}
		if (!Client)
		{
			bool Pending = false;
			if (!Listener->HasPendingConnection(Pending) || !Pending) return false;
			Client = Listener->Accept(TEXT("Drain test peer"));
			if (!Client) return false;
			Client->SetNonBlocking(true);
		}
		uint8 Buffer[1024];
		int32 Count = 0;
		if (!Client->Recv(Buffer, sizeof(Buffer), Count) || Count <= 0) return false;
		const FUTF8ToTCHAR Chunk(reinterpret_cast<const ANSICHAR*>(Buffer), Count);
		Message.AppendChars(Chunk.Get(), Chunk.Length());
		if (!Message.Contains(TEXT("\r\n\r\n{}"))) return false;
		Test->TestTrue(TEXT("Only shutdown is sent while notifying"), Message.StartsWith(TEXT("POST /shutdown ")));
		const FTCHARToUTF8 Reply(Replies++ == 0 ?
			TEXT("HTTP/1.1 503 Unavailable\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{}") :
			TEXT("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{}"));
		int32 Sent = 0;
		Test->TestTrue(TEXT("Loopback reply sent"), Client->Send(reinterpret_cast<const uint8*>(Reply.Get()), Reply.Length(), Sent) && Sent == Reply.Length());
		Close(Client);
		Message.Reset();
		return false;
	}
private:
	static void Close(FSocket*& Socket)
	{
		if (!Socket) return;
		Socket->Close();
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
		Socket = nullptr;
	}
	FAutomationTestBase* Test;
	TStrongObjectPtr<UGameInstance> GI;
	TStrongObjectPtr<UProject_JServerDrainSubsystem> Drain;
	FSocket* Listener;
	FSocket* Client = nullptr;
	FString Message;
	int32 Replies = 0;
	double Deadline = FPlatformTime::Seconds() + 6.;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJDrainNotificationTest, "ProjectJ.Server.DrainNotification", AAAServerTestFlags)
bool FProjectJDrainNotificationTest::RunTest(const FString&)
{
	auto* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	auto* Listener = Sockets->CreateSocket(NAME_Stream, TEXT("Drain test"), false);
	if (!Listener) { AddError(TEXT("Cannot create drain listener")); return false; }
	auto Address = Sockets->CreateInternetAddr();
	bool Valid = false;
	Address->SetIp(TEXT("127.0.0.1"), Valid);
	Address->SetPort(0);
	if (!Valid || !Listener->Bind(*Address) || !Listener->Listen(2) || !Listener->SetNonBlocking(true))
	{
		Sockets->DestroySocket(Listener);
		AddError(TEXT("Cannot bind drain listener"));
		return false;
	}
	Listener->GetAddress(*Address);
	auto* GI = NewObject<UGameInstance>(GEngine);
	auto* TimedOut = NewObject<UProject_JServerDrainSubsystem>(GI);
	TimedOut->State = EProject_JServerDrainState::Notifying;
	TimedOut->ShutdownDeadlineAt = 45.;
	TimedOut->NextAgonesReportAt = 45.;
	TimedOut->TickDrain(44.);
	TestEqual(TEXT("Wait for shutdown acknowledgement"), TimedOut->GetDrainState(), EProject_JServerDrainState::Notifying);
	AddExpectedMessage(TEXT("Agones shutdown acknowledgement timed out"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	TimedOut->TickDrain(45.);
	TestEqual(TEXT("Unreachable sidecar cannot block exit"), TimedOut->GetDrainState(), EProject_JServerDrainState::ReadyToExit);

	auto* Drain = NewObject<UProject_JServerDrainSubsystem>(GI);
	Drain->AgonesSdkPort = Address->GetPort();
	AddExpectedMessage(TEXT("Graceful Server Drain started"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	TestTrue(TEXT("Start drain"), Drain->BeginGracefulDrain(TEXT("Loopback"), 0.f));
	TestTrue(TEXT("Request dispatch is not completion"), Drain->GetDrainState() == EProject_JServerDrainState::Notifying);
	ADD_LATENT_AUTOMATION_COMMAND(FDrainLoopback(this, GI, Drain, Listener));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJHttpHandoverHmacAndIntegrityTest, "ProjectJ.Server.HttpHandoverHmacAndIntegrityAudit", AAAServerTestFlags)
bool FProjectJHttpHandoverHmacAndIntegrityTest::RunTest(const FString&)
{
	// 1) RFC 4231 Test Case 2 verification + HTTP Handover HMAC-SHA256 signing & replay/tamper rejection.
	{
		const FTCHARToUTF8 RfcMsg(TEXT("what do ya want for nothing?"));
		TArray<uint8> RfcBytes;
		RfcBytes.Append(reinterpret_cast<const uint8*>(RfcMsg.Get()), RfcMsg.Length());
		TestEqual(TEXT("HMAC-SHA256 matches RFC 4231 Test Case 2 vector"),
			FProject_JHttpHandoverTransport::ComputeHmacSha256Hex(TEXT("Jefe"), RfcBytes),
			FString(TEXT("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843")));
	}
	struct FHmacVector { int32 MessageBytes; int32 KeyBytes; const TCHAR* Digest; };
	const FHmacVector Vectors[] = {
		{0, 4, TEXT("78e5aa9c02020842cef2c6e26ee3d3b49d0d5625b23c2231303f3e00df21a4b5")},
		{55, 4, TEXT("099b57440d8e984208862edf336eb188660044f59a10f62164945b3973227d28")},
		{56, 4, TEXT("e8a37db455da4dd65b1168236031328ab9f39f030eb851b1e6f10945ba73f283")},
		{64, 4, TEXT("7a4f94b1078f586ba13a439bddec0354cc15cc063281e79ac27ff17abc724305")},
		{129, 131, TEXT("3b4d3934cb8136fa309cb64418faafbbcfea1d0190a7cd56acc1e664c1d5b4ce")},
		{1048576, 131, TEXT("0a2785a1b4a074712876a30e568469b75873be0c3939b0630ce370d2e57869d2")},
	};
	for (const auto& Vector : Vectors)
	{
		TArray<uint8> Data;
		Data.Init('a', Vector.MessageBytes);
		TestEqual(TEXT("HMAC block boundaries and long key match independent digest"),
			FProject_JHttpHandoverTransport::ComputeHmacSha256Hex(FString::ChrN(Vector.KeyBytes, 'x'), Data), FString(Vector.Digest));
	}
	const FString Secret = TEXT("project-j-zone-handover-secret-key-2026");
	auto Transport = MakeShared<FProject_JHttpHandoverTransport>(Secret);
	TestTrue(TEXT("Loopback endpoint allowed"), Transport->RegisterNodeEndpoint(TEXT("ZoneB"), TEXT("http://127.0.0.1:18080/handover")));
	TestTrue(TEXT("HTTPS endpoint allowed"), Transport->RegisterNodeEndpoint(TEXT("ZoneC"), TEXT("https://zone-c.internal/handover")));
	TestFalse(TEXT("Plain remote HTTP endpoint rejected"), Transport->RegisterNodeEndpoint(TEXT("Bad"), TEXT("http://example.invalid/handover")));
	TestFalse(TEXT("Empty TLS authority rejected"), Transport->RegisterNodeEndpoint(TEXT("Bad"), TEXT("https://")));
	TestFalse(TEXT("URL user information rejected"), Transport->RegisterNodeEndpoint(TEXT("Bad"), TEXT("https://user@example.invalid/handover")));
	TestFalse(TEXT("Malformed bind port rejected"), Transport->RegisterNodeEndpoint(TEXT("Bad"), TEXT("http://127.0.0.1:65536/handover")));

	FProject_JHandoverEnvelope Env;
	Env.Version = 1;
	Env.TransferId = FGuid::NewGuid();
	Env.ActorClassPath = TEXT("/Script/Project_JCharacter.Project_JSpellbladeCharacter");
	Env.Payload = {0x50, 0x4A, 0x01, 0x02, 0xFF};
	Env.Timestamp = FDateTime(FDateTime::UtcNow().GetTicks() | 1);
	Env.SourceNodeId = TEXT("ZoneA");
	Env.TargetNodeId = TEXT("ZoneB");
	Env.PayloadChecksum = 123456;

	TArray<uint8> JsonBytes;
	TestTrue(TEXT("Envelope serializes to UTF-8 JSON"), FProject_JHttpHandoverTransport::SerializeEnvelopeJson(Env, JsonBytes));

	const int64 NowUnix = FDateTime::UtcNow().ToUnixTimestamp();
	const FString Prefix = FString::Printf(TEXT("%lld."), NowUnix);
	const FTCHARToUTF8 PrefixUtf8(*Prefix);
	TArray<uint8> SignedMsg;
	SignedMsg.Append(reinterpret_cast<const uint8*>(PrefixUtf8.Get()), PrefixUtf8.Length());
	SignedMsg.Append(JsonBytes);
	const FString ValidSig = FProject_JHttpHandoverTransport::ComputeHmacSha256Hex(Secret, SignedMsg);
	TestEqual(TEXT("HMAC-SHA256 hex length == 64"), ValidSig.Len(), 64);

	FProject_JHandoverEnvelope Parsed;
	FString Failure;
	TestTrue(TEXT("Valid signed handover envelope verifies and parses"),
		FProject_JHttpHandoverTransport::VerifyAndParseSignedEnvelope(Secret, ValidSig, NowUnix, JsonBytes, NowUnix + 2, Parsed, Failure));
	TestEqual(TEXT("TransferId round-trips"), Parsed.TransferId, Env.TransferId);
	TestEqual(TEXT("Timestamp lower ticks round-trip without JSON rounding"), Parsed.Timestamp.GetTicks(), Env.Timestamp.GetTicks());
	TestTrue(TEXT("Binary payload round-trips bit-for-bit"), Parsed.Payload == Env.Payload);

	// Tamper 1 byte -> must fail HMAC verification.
	TArray<uint8> Tampered = JsonBytes;
	Tampered[Tampered.Num() - 1] ^= 0x01;
	TestFalse(TEXT("Tampered payload rejected"),
		FProject_JHttpHandoverTransport::VerifyAndParseSignedEnvelope(Secret, ValidSig, NowUnix, Tampered, NowUnix + 2, Parsed, Failure));

	// Stale timestamp (> 30s skew) -> must fail replay window.
	TestFalse(TEXT("Expired timestamp rejected"),
		FProject_JHttpHandoverTransport::VerifyAndParseSignedEnvelope(Secret, ValidSig, NowUnix - 120, JsonBytes, NowUnix, Parsed, Failure));

	// 2) Live Integrity Subsystem escalation, whitelist, audit trail, and logout cleanup.
	UGameInstance* GI = NewObject<UGameInstance>(GEngine);
	GI->AddToRoot();
	GI->Init();
	ON_SCOPE_EXIT
	{
		GI->Shutdown();
		GI->RemoveFromRoot();
	};
	auto* Integrity = GI->GetSubsystem<UProject_JServerIntegritySubsystem>();
	if (!TestNotNull(TEXT("Integrity subsystem"), Integrity)) return false;

	const FGuid CharId = FGuid::NewGuid();
	const double T0 = 500.0;
	Integrity->GrantMovementWhitelist(CharId, 1.0, T0);
	TestEqual(TEXT("Whitelisted dash/teleport is accepted"),
		Integrity->ValidateMovementStep(CharId, FVector::ZeroVector, FVector(3000.0, 0.0, 0.0), 600.0f, 0.25, T0 + 0.5),
		EProject_JIntegrityAction::Accept);

	// After whitelist expires, 5 speedhack steps escalate SnapBack -> FlagAudit -> DisconnectRecommended.
	EProject_JIntegrityAction LastAction = EProject_JIntegrityAction::Accept;
	for (int32 i = 0; i < 5; ++i)
	{
		LastAction = Integrity->ValidateMovementStep(CharId, FVector::ZeroVector, FVector(5000.0, 0.0, 0.0), 600.0f, 0.25, T0 + 2.0 + i * 0.25);
	}
	TestEqual(TEXT("5 violations escalate to DisconnectRecommended"), LastAction, EProject_JIntegrityAction::DisconnectRecommended);
	TestEqual(TEXT("5 audit events recorded"), Integrity->GetRecentAuditEvents().Num(), 5);
	TestEqual(TEXT("MovementViolations counter == 5"), Integrity->GetTelemetrySnapshot().MovementViolations, static_cast<int64>(5));

	Integrity->ClearCharacterState(CharId);
	TestEqual(TEXT("After logout ClearCharacterState, first violation resets to SnapBack"),
		Integrity->ValidateMovementStep(CharId, FVector::ZeroVector, FVector(5000.0, 0.0, 0.0), 600.0f, 0.25, T0 + 5.0),
		EProject_JIntegrityAction::SnapBack);

	return !HasAnyErrors();
}
#endif
