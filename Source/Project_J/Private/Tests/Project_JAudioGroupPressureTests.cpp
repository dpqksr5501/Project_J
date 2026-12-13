#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Audio/Project_JAudioBudgetSubsystem.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJAudioGroupPressureTest, "ProjectJ.Audio.GroupPressure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJAudioGroupPressureTest::RunTest(const FString&)
{
	using EGroup = EProject_JAudioGroup;
	TStrongObjectPtr<UGameInstance> GI(NewObject<UGameInstance>(GEngine));
	TStrongObjectPtr<UProject_JAudioBudgetSubsystem> Budget(NewObject<UProject_JAudioBudgetSubsystem>(GI.Get()));
	TArray<TStrongObjectPtr<UAudioComponent>> Components;
	ON_SCOPE_EXIT
	{
		for (auto& Audio : Components) Audio->SetActiveFlag(false);
		Budget->ResetAllVoices();
	};

	// Exercise the engine IsPlaying() flag and the production tracking code
	// without a sound device. This is not a mixer or audibility measurement.
	for (const auto Group : { EGroup::UIAndBossWarning, EGroup::LocalPlayer, EGroup::PartySFX,
		EGroup::AmbienceAndMusic, EGroup::BossSFX, EGroup::OtherPlayerSFX })
	{
		for (int32 I = 0; I < Budget->GetGroupVoiceCap(Group); ++I)
		{
			auto* Audio = NewObject<UAudioComponent>();
			Components.Emplace(Audio);
			Audio->SetActiveFlag(true);
			if (!TestTrue(TEXT("Track active component"), Budget->TrackSpawnedPlayback(nullptr, Group, Audio))) return false;
		}
		TestFalse(TEXT("Full group denies another voice"), Budget->GetAdmission(Group, 0.).bAdmitted);
	}
	const auto Remote = EGroup::OtherPlayerSFX;
	TestEqual(TEXT("Existing concurrency policy"), Budget->GetActiveTotalVoices(), 48);
	TestEqual(TEXT("First runtime admission sweeps all groups"), Budget->PruneForAdmission(Remote), 48);
	int32 Checks = 0;
	for (int32 I = 0; I < 200; ++I) Checks += Budget->PruneForAdmission(Remote);
	TestEqual(TEXT("Remote pressure only revisits the six relevant components"), Checks, 200 * 6);
	TestEqual(TEXT("A group cap never removes a playing component"), Budget->GetActiveTotalVoices(), 48);

	// Simulate missing native completion delegates for two independent groups.
	auto* Warning = Components[0].Get();
	auto* Expired = Components.Last().Get();
	Warning->SetActiveFlag(false);
	Expired->SetActiveFlag(false);
	TestEqual(TEXT("Check saturated remote group again in the same frame"), Budget->PruneForAdmission(Remote), 6);
	TestTrue(TEXT("Remote slot reclaimed without a frame delay"), Budget->GetAdmission(Remote, 100.).bAdmitted);
	TestFalse(TEXT("Remote range gate remains intact"), Budget->GetAdmission(Remote, 2501.).bAdmitted);
	TestEqual(TEXT("Warning is recovered on its own request"), Budget->PruneForAdmission(EGroup::UIAndBossWarning), 8);
	TestTrue(TEXT("Warning can play immediately"), Budget->GetAdmission(EGroup::UIAndBossWarning, 4000.).bAdmitted);
	TestEqual(TEXT("No unrelated playback retired"), Budget->GetActiveTotalVoices(), 46);
	auto* Remaining = Components[Components.Num() - 2].Get();
	Remaining->SetActiveFlag(false);
	Remaining->OnAudioFinishedNative.Broadcast(Remaining);
	Budget->OnPlaybackFinished(Remaining);
	TestEqual(TEXT("Finish plus repeated release unlinks once"), Budget->GetActiveGroupVoices(Remote), 4);
	TestEqual(TEXT("No unnecessary probes on available capacity"), Budget->PruneForAdmission(Remote), 0);
	for (auto& Audio : Components) Audio->SetActiveFlag(false);
	Budget->ResetAllVoices();
	TestEqual(TEXT("All groups released"), Budget->GetActiveTotalVoices(), 0);
	TestTrue(TEXT("No stale group members"), Budget->PlaybackByGroup.IsEmpty());
	return !HasAnyErrors();
}
#endif
