// Project J regression for the UE 5.8.3 independent presentation clock patch.
#if WITH_DEV_AUTOMATION_TESTS
#include "IndependentInterpolationClock.h"
#include "Misc/AutomationTest.h"

using namespace UE::Net::Private;
constexpr auto ClockFlags=EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIndependentClockReentry,"ProjectJ.NetworkPrediction.ClockLastProxyReentry",ClockFlags)
bool FIndependentClockReentry::RunTest(const FString&)
{
	struct FModel { int32 Count; bool HasInstances() const { return Count > 0; } };
	FModel First{0}, Second{1};
	const FModel* Models[] = {&First, &Second};
	float Time = 22223.f;
	int32 Latest = 22224;
	TestFalse(TEXT("An empty model cannot retire another model's stream"), RetireEmptyIndependentClock(Time, Latest, Models));
	TestEqual(TEXT("A live hold keeps its endpoint"), Time, 22223.f);
	TestEqual(TEXT("A live hold keeps the receive timestamp"), Latest, 22224);
	float LiveTime = Time;
	TestTrue(TEXT("A live 16s discontinuity remains a behind fault"),
		AdvanceIndependentInterpolationClock(LiveTime, 39149, 100, 250, 33.f) == EIndependentClockResult::Behind);
	Second.Count = 0;
	TestTrue(TEXT("Retire when the final proxy leaves relevance"), RetireEmptyIndependentClock(Time, Latest, Models));
	TestEqual(TEXT("A new proxy cannot consume old timestamps"), Latest, 0);
	TestFalse(TEXT("Empty intervals do not repeatedly retire"), RetireEmptyIndependentClock(Time, Latest, Models));
	TestTrue(TEXT("Re-entry after a gap starts at the current server epoch"),
		AdvanceIndependentInterpolationClock(Time, 39149, 100, 250, 33.f) == EIndependentClockResult::Initialized);
	TestEqual(TEXT("Existing target and step apply to the new epoch"), Time, 39082.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIndependentClockLateJoin,"ProjectJ.NetworkPrediction.ClockLateJoin",ClockFlags)
bool FIndependentClockLateJoin::RunTest(const FString&)
{
	float Time=0.f;
	TestTrue(TEXT("Wait for an actual buffered stream"),AdvanceIndependentInterpolationClock(Time,80,100,250,16)==EIndependentClockResult::Waiting);
	TestEqual(TEXT("No fabricated timestamp while waiting"),Time,0.f);
	TestTrue(TEXT("Late join is initialization, not a behind fault"),AdvanceIndependentInterpolationClock(Time,489,100,250,8)==EIndependentClockResult::Initialized);
	TestTrue(TEXT("Starts in the received epoch with the configured buffer"),FMath::IsNearlyEqual(Time,397.f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIndependentClockHitch,"ProjectJ.NetworkPrediction.ClockHitchRecovery",ClockFlags)
bool FIndependentClockHitch::RunTest(const FString&)
{
	float Time=900.f;
	AdvanceIndependentInterpolationClock(Time,1000,100,250,275.f);
	TestTrue(TEXT("275ms hitch cannot consume future state"),Time<1000.f);
	const float Held=Time;
	for(int32 I=0;I<20;++I) AdvanceIndependentInterpolationClock(Time,1000,100,250,16.f);
	TestEqual(TEXT("Missing packets hold a valid state without extrapolation or rewind"),Time,Held);
	for(int32 I=1;I<=180;++I)
	{
		const float Previous=Time;
		const int32 Latest=1000+I*16;
		AdvanceIndependentInterpolationClock(Time,Latest,100,250,16.f);
		if(!TestTrue(TEXT("Recovered presentation stays monotonic and inside reception"),Time>=Previous && Time<Latest)) return false;
	}
	TestTrue(TEXT("The original 100ms target recovers without increasing latency"),3880.f-Time>75.f && 3880.f-Time<101.f);
	float Invalid=2000.f;
	TestTrue(TEXT("Genuine invalid timestamps remain diagnosable"),AdvanceIndependentInterpolationClock(Invalid,1500,100,250,16)==EIndependentClockResult::InvalidTime);
	TestEqual(TEXT("Invalid state is not silently reset"),Invalid,2000.f);
	return true;
}
#endif
