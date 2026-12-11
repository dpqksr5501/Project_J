#if WITH_DEV_AUTOMATION_TESTS

#include "Components/BoxComponent.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Game/Project_JPlayerState.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Project_JAttributeSet.h"
#include "Project_JResidentNPC.h"
#include "Project_JSpellbladeCharacter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJResidentGreetingTest, "ProjectJ.NPC.ResidentGreeting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJResidentGreetingTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		if (World->GetBegunPlay()) World->EndPlay(EEndPlayReason::LevelTransition);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* Resident = World->SpawnActor<AProject_JResidentNPC>(FVector(0, 0, 100), FRotator::ZeroRotator, Params);
	auto* First = World->SpawnActor<AProject_JSpellbladeCharacter>(FVector(270, 100, 100), FRotator::ZeroRotator, Params);
	auto* Second = World->SpawnActor<AProject_JSpellbladeCharacter>(FVector(420, -130, 100), FRotator::ZeroRotator, Params);
	auto* FirstController = World->SpawnActor<APlayerController>();
	auto* SecondController = World->SpawnActor<APlayerController>();
	if (!Resident || !First || !Second || !FirstController || !SecondController) return false;
	World->InitializeActorsForPlay(FURL());
	World->GetWorldSettings()->NotifyBeginPlay();
	World->GetWorldSettings()->NotifyMatchStarted();
	FirstController->PlayerState = World->SpawnActor<AProject_JPlayerState>();
	SecondController->PlayerState = World->SpawnActor<AProject_JPlayerState>();
	FirstController->Possess(First);
	SecondController->Possess(Second);
	AProject_JBaseCharacter* Characters[] = {First, Second, Resident};
	for (AProject_JBaseCharacter* Character : Characters)
	{
		auto* Attributes = Character->GetAttributeSet();
		if (!TestNotNull(TEXT("Expected a real GAS attribute owner"), Attributes)) return false;
		Attributes->InitMaxHealth(100.0f);
		Attributes->InitHealth(100.0f);
	}

	Resident->RefreshLookTarget();
	TestEqual(TEXT("Nearest player in the cone is acquired"), Resident->GetLookTarget(), static_cast<APawn*>(First));
	Second->SetActorLocation(FVector(160, -90, 100));
	Resident->RefreshLookTarget();
	TestEqual(TEXT("An eligible incumbent survives a closer arrival"), Resident->GetLookTarget(), static_cast<APawn*>(First));

	auto* Wall = World->SpawnActor<AActor>();
	auto* Blocker = NewObject<UBoxComponent>(Wall);
	Wall->SetRootComponent(Blocker);
	Blocker->SetBoxExtent(FVector(10, 40, 90));
	Blocker->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Blocker->SetCollisionResponseToAllChannels(ECR_Ignore);
	Blocker->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	Blocker->RegisterComponent();
	Wall->SetActorLocation(FVector(135, 50, 150));
	Resident->RefreshLookTarget();
	TestEqual(TEXT("A wall releases the incumbent and selects the visible player"), Resident->GetLookTarget(), static_cast<APawn*>(Second));

	SecondController->UnPossess();
	Resident->RefreshLookTarget();
	TestNull(TEXT("Unpossessed players release the greeting"), Resident->GetLookTarget());
	TestFalse(TEXT("Civilian is excluded from normal GAS combat contacts"),
		Project_J::Combat::CanAffectCombatTarget(First, Resident, Resident->GetAbilitySystemComponent()));

	Wall->Destroy();
	First->GetAttributeSet()->InitHealth(0.0f);
	Resident->RefreshLookTarget();
	TestNull(TEXT("Dead players cannot acquire a greeting"), Resident->GetLookTarget());
	return true;
}

#endif
