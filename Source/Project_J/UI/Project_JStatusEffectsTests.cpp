#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UI/Project_JStatusEffects.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "AbilitySystemComponent.h"
#include "GameplayEffect.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJStatusValuesTest, "ProjectJ.UI.Extended.StatusValues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJStatusValuesTest::RunTest(const FString&)
{
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	auto* Owner = World->SpawnActor<AActor>();
	auto* Source = NewObject<UAbilitySystemComponent>(Owner);
	Source->RegisterComponent();
	Source->InitAbilityActorInfo(Owner, Owner);
	TStrongObjectPtr<UProject_JStatusEffectModel> Model(NewObject<UProject_JStatusEffectModel>());
	Model->Bind(Source);
	int32 Published = 0;
	Model->OnChanged.AddLambda([&Published] { ++Published; });
	ON_SCOPE_EXIT { Model->OnChanged.Clear(); Model->Unbind(); };
	TStrongObjectPtr<UGameplayEffect> Timed(NewObject<UGameplayEffect>());
	Timed->DurationPolicy = EGameplayEffectDurationType::HasDuration;
	Timed->DurationMagnitude = FScalableFloat(10.f);
	Timed->FindOrAddComponent<UProject_JStatusEffectUIData>().DisplayName = FText::FromString(TEXT("Timed"));
	const auto Clock = Source->ApplyGameplayEffectToSelf(Timed.Get(), 1, Source->MakeEffectContext());
	TStrongObjectPtr<UGameplayEffect> Infinite(NewObject<UGameplayEffect>());
	Infinite->DurationPolicy = EGameplayEffectDurationType::Infinite;
	auto& UI = Infinite->FindOrAddComponent<UProject_JStatusEffectUIData>();
	UI.DisplayName = FText::FromString(TEXT("Persistent"));
	UI.bDebuff = true;
	const auto Persistent = Source->ApplyGameplayEffectToSelf(Infinite.Get(), 1, Source->MakeEffectContext());
	if (!TestEqual(TEXT("Both row types visible"), Model->States.Num(), 2)) return false;
	const float Before = Model->States[1].Remaining;
	const int32 BeforeClock = Published;
	for (int32 Step = 0; Step < 3; ++Step)
	{
		++GFrameCounter;
		World->Tick(LEVELTICK_All, .3f);
	}
	if (!TestEqual(TEXT("Countdown preserves row count"), Model->States.Num(), 2)) return false;
	TestTrue(TEXT("Clock advances without a manual model refresh"), Published > BeforeClock && Model->States[1].Remaining < Before);
	TestTrue(TEXT("Timer preserves priority and infinite duration"), Model->States[0].Handle == Persistent &&
		Model->States[0].Remaining == -1.f && Model->States[1].Handle == Clock);
	const float BeforeEvent = Model->States[1].Remaining;
	Source->ModifyActiveEffectStartTime(Clock, -1.f);
	TestTrue(TEXT("Native event updates immediately"), Model->States.Num() == 2 && Model->States[1].Remaining < BeforeEvent);
	const int32 BeforeReference = Published;
	Model->Refresh();
	TestEqual(TEXT("Full rebuild agrees with incremental values"), Published, BeforeReference);
	Source->RemoveActiveGameplayEffect(Clock);
	const int32 BeforeIdle = Published;
	++GFrameCounter;
	World->Tick(LEVELTICK_All, .3f);
	TestEqual(TEXT("No post-removal publication"), Published, BeforeIdle);
	return !HasAnyErrors();
}
#endif
