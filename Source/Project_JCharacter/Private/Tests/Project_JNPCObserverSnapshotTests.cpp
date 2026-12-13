#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Optimization/Project_JNPCObserverSnapshot.h"
#include "HAL/PlatformTime.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJObserverDistanceTest, "ProjectJ.NPCDecision.ObserverPackets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJObserverDistanceTest::RunTest(const FString&)
{
	FProjectJNPCObserverSnapshot Packed;
	TArray<FVector> Reference;
	FRandomStream Random(61212);
	const FVector Offset(1.e11, -2.e11, 3.e11);
	TArray<FVector> Agents;
	for (int32 I = 0; I < 128; ++I) Agents.Add(Offset + Random.VRand() * (I * 25.));
	const auto Serial = [&](const FVector& Origin)
	{
		double Best = TNumericLimits<double>::Max();
		for (const FVector& Point : Reference) Best = FMath::Min(Best, FVector::DistSquared(Origin, Point));
		return Best;
	};
	for (int32 Lane = 0; Lane < 19; ++Lane)
	{
		Packed.Reset();
		for (int32 I = 0; I < 19; ++I)
			Packed.Add(Offset + FVector(I == Lane ? 300. : 400., 0., 0.));
		TestEqual(TEXT("A view exactly at the promotion boundary stays in the hysteresis band"),
			Packed.DistanceForLOD(Offset, 90000.), 90000.);
		TestTrue(TEXT("A close view in a vector block or scalar tail promotes the NPC"),
			Packed.DistanceForLOD(Offset, 90001.) < 90001.);
	}
	for (int32 Count : {1, 8, 15, 16, 17, 18, 19, 64, 255, 512, 3})
	{
		Packed.Reset(); Reference.Reset();
		for (int32 I = 0; I < Count; ++I)
		{
			Reference.Add(Offset + Random.VRand() * 3000.);
			Packed.Add(Reference.Last());
		}
		TestEqual(TEXT("Tail contains final observer"), Packed.NearestSquared(Reference.Last()), 0.);
		for (const FVector& Agent : Agents)
			if (!FMath::IsNearlyEqual(Serial(Agent), Packed.NearestSquared(Agent), 1.e-7))
				{ AddError(TEXT("Packet distance differs from scalar reference")); return false; }
		if (Count != 512 && Count != 64) continue;
		double Sum[2]{};
		TArray<double> Times[2];
		for (int32 Round = 0; Round < 33; ++Round)
		{
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				const int32 Mode = (Pass + Round) % 2;
				const double Started = FPlatformTime::Seconds();
				for (const auto& Agent : Agents)
					Sum[Mode] += Mode ? Packed.NearestSquared(Agent) : Serial(Agent);
				if (Round) Times[Mode].Add((FPlatformTime::Seconds() - Started) * 1.e6);
			}
		}
		Times[0].Sort(); Times[1].Sort();
		TestTrue(TEXT("Matching reductions"), FMath::IsNearlyEqual(Sum[0], Sum[1], .001));
		AddInfo(FString::Printf(TEXT("ObserverPackets agents=128 observers=%d samples=32 scalar_p50_us=%.3f packed_p50_us=%.3f scalar_p95_us=%.3f packed_p95_us=%.3f"),
			Count, Times[0][15], Times[1][15], Times[0][30], Times[1][30]));
	}
	return true;
}
#endif
