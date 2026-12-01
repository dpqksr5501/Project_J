#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING && !UE_BUILD_TEST

#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Game/Project_JPlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "HAL/IConsoleManager.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringOutputDevice.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJNetworkPredictionDevMenuInputTest,
	"ProjectJ.NetworkPrediction.DevMenuNumericInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJNetworkPredictionDevMenuInputTest::RunTest(const FString&)
{
	UClass* const ControllerClass = LoadClass<AProject_JPlayerController>(nullptr,
		TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonPlayerController.BP_ThirdPersonPlayerController_C"));
	if (!TestNotNull(TEXT("Saved project player controller class"), ControllerClass))
	{
		return false;
	}
	UWorld* const World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Input fixture world"), World))
	{
		return false;
	}
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	World->InitializeActorsForPlay(FURL());

	auto SpawnLocalController = [&]() -> AProject_JPlayerController*
	{
		AProject_JPlayerController* const Controller = World->SpawnActor<AProject_JPlayerController>(ControllerClass);
		if (Controller)
		{
			ULocalPlayer* const LocalPlayer = NewObject<ULocalPlayer>(GEngine);
			Controller->Player = LocalPlayer;
			LocalPlayer->PlayerController = Controller;
			Controller->PlayerInput = NewObject<UPlayerInput>(Controller);
		}
		return Controller;
	};
	AProject_JPlayerController* const Primary = SpawnLocalController();
	AProject_JPlayerController* const Secondary = SpawnLocalController();
	if (!TestNotNull(TEXT("Primary local controller"), Primary) || !TestNotNull(TEXT("Secondary local controller"), Secondary) ||
		!TestTrue(TEXT("Fixture controller order"), World->GetFirstLocalPlayerFromController() == Primary->Player.Get()))
	{
		return false;
	}
	UPlayerInput* const Input = Primary->PlayerInput.Get();
	FKeyBind ExistingBind;
	ExistingBind.Key = EKeys::Nine;
	ExistingBind.Command = TEXT("np2.DevMenu.Print");
	Input->DebugExecBindings = { ExistingBind };

	auto Key = [](AProject_JPlayerController& Controller, FKey InputKey, EInputEvent Event)
	{
		return Controller.InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
			InputKey, Event, FPlatformTime::Cycles64()));
	};
	Key(*Primary, EKeys::Two, IE_Pressed);
	if (!TestNotNull(TEXT("A digit reaches gameplay while the menu is hidden"), Input->GetKeyState(EKeys::Two)))
	{
		return false;
	}

	FStringOutputDevice ConsoleOutput;
	if (!TestTrue(TEXT("Open with the registered console command"),
		IConsoleManager::Get().ProcessUserConsoleInput(TEXT("np2.DevMenu 0"), ConsoleOutput, World)))
	{
		return false;
	}
	Key(*Primary, EKeys::Two, IE_Released);
	TestEqual(TEXT("A gameplay press can still release after opening"), Input->GetKeyState(EKeys::Two)->RawValueAccumulator.X, 0.0);
	Key(*Secondary, EKeys::One, IE_Pressed);
	TestNotNull(TEXT("The menu does not intercept a second local controller"), Secondary->PlayerInput->GetKeyState(EKeys::One));

	Key(*Primary, EKeys::LeftControl, IE_Pressed);
	if (FKeyState* const Ctrl = Input->GetKeyState(EKeys::LeftControl))
	{
		Ctrl->bDown = true;
		Key(*Primary, EKeys::Three, IE_Pressed);
		TestNotNull(TEXT("A modified digit reaches normal input"), Input->GetKeyState(EKeys::Three));
		Input->GetKeyState(EKeys::LeftControl)->bDown = false;
	}
	else
	{
		AddError(TEXT("Control input did not reach the fixture"));
	}
	TestTrue(TEXT("One selects the first HUD"), Key(*Primary, EKeys::One, IE_Pressed));
	TestTrue(TEXT("Repeat of a selected digit stays with the menu"), Key(*Primary, EKeys::One, IE_Repeat));
	TestTrue(TEXT("Release of a selected digit stays with the menu"), Key(*Primary, EKeys::One, IE_Released));
	TestNull(TEXT("A selected digit never reached gameplay"), Input->GetKeyState(EKeys::One));
	TestTrue(TEXT("First zero returns to the top-level menu"), Key(*Primary, EKeys::Zero, IE_Pressed));
	Key(*Primary, EKeys::Zero, IE_Released);
	TestTrue(TEXT("Second zero hides the menu"), Key(*Primary, EKeys::Zero, IE_Pressed));
	TestTrue(TEXT("Hiding does not leak this press's repeat"), Key(*Primary, EKeys::Zero, IE_Repeat));
	TestTrue(TEXT("Hiding does not leak this press's release"), Key(*Primary, EKeys::Zero, IE_Released));
	TestNull(TEXT("Hiding did not forward zero to gameplay"), Input->GetKeyState(EKeys::Zero));
	Key(*Primary, EKeys::Zero, IE_Pressed);
	TestNotNull(TEXT("The next zero is a gameplay press"), Input->GetKeyState(EKeys::Zero));
	if (TestEqual(TEXT("The menu leaves existing debug bindings in place"), Input->DebugExecBindings.Num(), 1))
	{
		TestTrue(TEXT("The original digit and command survive"),
			Input->DebugExecBindings[0].Key == ExistingBind.Key && Input->DebugExecBindings[0].Command == ExistingBind.Command);
	}
	return true;
}

#endif
