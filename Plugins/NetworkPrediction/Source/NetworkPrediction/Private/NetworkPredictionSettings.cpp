// Copyright Epic Games, Inc. All Rights Reserved.

#include "NetworkPredictionSettings.h"
#include "Engine/Engine.h"
#include "NetworkPredictionWorldManager.h"
#include "UObject/UObjectIterator.h"

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
#include "Engine/Canvas.h"
#include "Engine/LevelScriptActor.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/HUD.h"
#include "GameFramework/InputSettings.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "NetworkPredictionDebug.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(NetworkPredictionSettings)

#if WITH_EDITOR
void UNetworkPredictionSettingsObject::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	for (TObjectIterator<UNetworkPredictionWorldManager> It; It; ++It)
	{
		if (!It->HasAnyFlags(RF_ClassDefaultObject))
		{
			It->SyncNetworkPredictionSettings(this);
		}
	}
};
#endif

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
namespace UE_NETWORK_PREDICTION
{
	struct FDevMenuState
	{
		bool bIsActive = false;
		int32 ActiveHUD = INDEX_NONE;
		TWeakObjectPtr<APlayerController> KeyOwner;
		uint16 ConsumedNumberKeys = 0;

		float LastMaxX = 0.f;
		float LastMaxY = 0.f;

		TArray<FNetworkPredictionDevHUD> DevHUDs;
	};

	namespace
	{
		TMap<TWeakObjectPtr<UWorld>, FDevMenuState> DevMenuStates;


		void OnDevMenuWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
		{
			DevMenuStates.Remove(World);
		}
	}

	FORCENOINLINE void DrawText(FDevMenuState& State, UCanvas* Canvas, const TCHAR* Str, float& X, float& Y, bool bEnabled=true)
	{
		float XL = 0.f;
		float YL = 0.f;

		if (bEnabled)
		{
			Canvas->SetDrawColor(FColor::White);
		}
		else
		{
			Canvas->SetDrawColor(FColor(150, 150, 150));
		}
		
		Canvas->StrLen(GEngine->GetMediumFont(), Str, XL, YL);		
		Y += Canvas->DrawText(GEngine->GetMediumFont(), Str, X, Y);
		
		State.LastMaxY = Y;
		State.LastMaxX = FMath::Max<float>(State.LastMaxX, X + XL);
	}

	FORCENOINLINE void DrawDevHUD(TMap<TWeakObjectPtr<UWorld>, FDevMenuState>& WorldHandlesMap, AHUD* HUD, UCanvas* Canvas)
	{
		FDevMenuState* const WorldState = WorldHandlesMap.Find(HUD->GetWorld());
		if (!WorldState || !WorldState->bIsActive)
		{
			return;
		}
		FDevMenuState& State = *WorldState;

		float YPos = Canvas->SizeY * 0.45f; //455.f; //16;
		float XPos = 24.f;
		float Pad = 4.f;

		FCanvasTileItem TileItem(FVector2D(XPos-Pad, YPos-Pad), FVector2D(State.LastMaxX - XPos + (Pad*2.f), State.LastMaxY - YPos + (Pad*2.f)), FLinearColor(0.05f, 0.05f, 0.05f, 0.25f));
		Canvas->DrawItem(TileItem);

		State.LastMaxX = 0.f;
		State.LastMaxY = 0.f;

		//DrawText(State, Canvas, TEXT("Dev HUD "), XPos, YPos);
		//DrawText(State, Canvas, TEXT(" "), XPos, YPos);

		if (State.ActiveHUD == INDEX_NONE)
		{
			for (int32 idx=0; idx < State.DevHUDs.Num(); ++idx)
			{
				const FNetworkPredictionDevHUD& DevHUD = State.DevHUDs[idx];
				const bool bEnabled = (!DevHUD.bRequireNotPIE || !GIsEditor) && (!DevHUD.bRequirePIE || GIsEditor);

				DrawText(State, Canvas, *FString::Printf(TEXT("[%d] %s"), idx+1, *DevHUD.HUDName), XPos, YPos, bEnabled);
			}

			DrawText(State, Canvas, TEXT(" "), XPos, YPos);
			DrawText(State, Canvas, TEXT("[0] HIDE Dev HUD"), XPos, YPos);
		}
		else if (State.DevHUDs.IsValidIndex(State.ActiveHUD))
		{
			const FNetworkPredictionDevHUD& DevHUD = State.DevHUDs[State.ActiveHUD];
			for (int32 idx=0; idx < DevHUD.Items.Num(); ++idx)
			{
				const FNetworkPredictionDevHUDItem& HUDItem = DevHUD.Items[idx];
				const bool bEnabled = (!HUDItem.bRequireNotPIE || !GIsEditor) && (!HUDItem.bRequirePIE || GIsEditor);
				DrawText(State, Canvas, *FString::Printf(TEXT("[%d] %s"), idx+1, *HUDItem.DisplayName), XPos, YPos, bEnabled);
			}

			DrawText(State, Canvas, TEXT(" "), XPos, YPos);
			DrawText(State, Canvas, TEXT("[0] Back"), XPos, YPos);
		}
		else
		{
			DrawText(State, Canvas, TEXT("???"), XPos, YPos);
		}		
	}

	FORCENOINLINE void DevMenu(const TArray< FString >& Args, UWorld* InWorld)
	{
		if (!InWorld)
		{
			UE_LOGF(LogNetworkPrediction, Warning, "np2.DevMenu needs a world.");
			return;
		}

		static FDelegateHandle WorldCleanupHandle;
		if (!WorldCleanupHandle.IsValid())
		{
			WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddStatic(&OnDevMenuWorldCleanup);
		}

		FDevMenuState& State = DevMenuStates.FindOrAdd(InWorld);

		int32 Choice = INDEX_NONE;
		if (Args.Num() > 0)
		{
			LexFromString(Choice, *Args[0]);
		}

		if (Choice == 0 && State.bIsActive)
		{
			if (State.ActiveHUD == INDEX_NONE)
			{
				State.bIsActive = false;
			}
			else
			{
				State.ActiveHUD = INDEX_NONE;
			}
			return;
		}

		if (State.DevHUDs.Num() <= 0)
		{
			const UNetworkPredictionSettingsObject* Settings = GetDefault<UNetworkPredictionSettingsObject>();
			check(Settings);
			State.DevHUDs = Settings->DevHUDs;

			ALevelScriptActor* LevelScript = InWorld->GetLevelScriptActor();
			FNetworkPredictionDevHUD& LevelScriptDevHUD = State.DevHUDs.InsertDefaulted_GetRef(0);
			LevelScriptDevHUD.HUDName = TEXT("Level Script");
			if (LevelScript)
			{
				for (TFieldIterator<UFunction> FunctionIt(LevelScript->GetClass(), EFieldIteratorFlags::ExcludeSuper); FunctionIt; ++FunctionIt)
				{
					UFunction* Func = *FunctionIt;
					if (Func->HasAnyFunctionFlags(EFunctionFlags::FUNC_UbergraphFunction | EFunctionFlags::FUNC_Event))
					{
						continue;
					}
					if (!Func->HasAllFunctionFlags(EFunctionFlags::FUNC_BlueprintCallable))
					{
						continue;
					}
					
					FString CommandStr = FString::Printf(TEXT("ServerExec \"ce \\\"%s\\\""), *Func->GetName());
					for (TFieldIterator<FProperty> It(Func); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
					{
						CommandStr += TEXT(" 0");
					}
					CommandStr += TEXT("\"");

					FNetworkPredictionDevHUDItem& Item = LevelScriptDevHUD.Items.AddDefaulted_GetRef();
					//Item.DisplayName = FString::Printf(TEXT("%s 0x%X"), *FunctionIt->GetName(), (uint32)Func->FunctionFlags);
					Item.DisplayName = FunctionIt->GetName();
					Item.ExecCommand = CommandStr;
					Item.bAutoBack = false;

					if (LevelScriptDevHUD.Items.Num() == 9)
					{
						break;
					}
				}
			}
		}

		if (!State.bIsActive)
		{
			State.bIsActive = true;
		}
		else if (State.ActiveHUD == INDEX_NONE)
		{
			if (State.DevHUDs.IsValidIndex(Choice-1))
			{
				if ((!State.DevHUDs[Choice-1].bRequirePIE || GIsEditor) && (!State.DevHUDs[Choice-1].bRequireNotPIE || !GIsEditor))
				{
					State.ActiveHUD = Choice-1;
				}
			}
		}
		else
		{
			if (State.DevHUDs.IsValidIndex(State.ActiveHUD))
			{
				const FNetworkPredictionDevHUD& DevHUD = State.DevHUDs[State.ActiveHUD];
				if (DevHUD.Items.IsValidIndex(Choice-1))
				{
					const FNetworkPredictionDevHUDItem& Item = DevHUD.Items[Choice-1];
					if ((!Item.bRequirePIE || GIsEditor) && (!Item.bRequireNotPIE || !GIsEditor))
					{
						if (ULocalPlayer* LocalPlayer = InWorld->GetFirstLocalPlayerFromController())
						{
							// The command can clean up this world or add another world's menu state, either of which invalidates State and Item.
							const FString ExecCommand = Item.ExecCommand;
							const bool bAutoBack = Item.bAutoBack;
							LocalPlayer->Exec(InWorld, *ExecCommand, *GLog);
							FDevMenuState* const StateAfterExec = DevMenuStates.Find(InWorld);
							if (bAutoBack && StateAfterExec)
							{
								StateAfterExec->ActiveHUD = INDEX_NONE;
							}
						}
					}
				}
			}
		}

		static FDelegateHandle Handle;
		if (Handle.IsValid())
		{
			return;
		}

		Handle = AHUD::OnHUDPostRender.AddLambda([](AHUD* HUD, UCanvas* Canvas)
		{
			DrawDevHUD(DevMenuStates, HUD, Canvas);
		});
	}

	void PrintDevMenu(UWorld* InWorld)
	{
		const FDevMenuState* const State = DevMenuStates.Find(InWorld);
		if (!State)
		{
			UE_LOGF(LogNetworkPrediction, Display, "np2.DevMenu has not been built for world %ls yet. Run np2.DevMenu in this world first.", *GetNameSafe(InWorld));
			return;
		}

		const FString ActiveHUDStr = State->DevHUDs.IsValidIndex(State->ActiveHUD)
			? FString::Printf(TEXT("[%d] %s"), State->ActiveHUD + 1, *State->DevHUDs[State->ActiveHUD].HUDName)
			: FString(TEXT("none"));

		UE_LOGF(LogNetworkPrediction, Display, "np2.DevMenu for world %ls: Shown: %ls, Active HUD: %ls",
			*GetNameSafe(InWorld), State->bIsActive ? TEXT("true") : TEXT("false"), *ActiveHUDStr);

		if (State->DevHUDs.Num() <= 0)
		{
			UE_LOGF(LogNetworkPrediction, Display, "  No HUDs listed for this world.");
		}

		for (int32 HUDIdx = 0; HUDIdx < State->DevHUDs.Num(); ++HUDIdx)
		{
			const FNetworkPredictionDevHUD& DevHUD = State->DevHUDs[HUDIdx];
			UE_LOGF(LogNetworkPrediction, Display, "  [%d] %ls", HUDIdx + 1, *DevHUD.HUDName);

			for (int32 ItemIdx = 0; ItemIdx < DevHUD.Items.Num(); ++ItemIdx)
			{
				const FNetworkPredictionDevHUDItem& Item = DevHUD.Items[ItemIdx];
				UE_LOGF(LogNetworkPrediction, Display, "    [%d] %ls: %ls", ItemIdx + 1, *Item.DisplayName, *Item.ExecCommand);
			}
		}
	}

}

bool NetworkPredictionDebug::HandleDevMenuKey(APlayerController& Controller, const FInputKeyEventArgs& Params, bool bHasKeyboardModifiers)
{
	using namespace UE_NETWORK_PREDICTION;
	static const bool bAllowDebugKeys = !FParse::Param(FCommandLine::Get(), TEXT("NoDebugExecBindings"));
	UWorld* const World = Controller.GetWorld();
	if (!bAllowDebugKeys || !World || World->bIsTearingDown || Params.bIsTouchEvent)
	{
		return false;
	}
	FDevMenuState* const State = DevMenuStates.Find(World);
	if (!State || (!State->bIsActive && State->ConsumedNumberKeys == 0))
	{
		return false;
	}
	static const FKey NumberKeys[] = { EKeys::Zero, EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four,
		EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine };
	const int32 Choice = MakeArrayView(NumberKeys).Find(Params.Key);
	if (Choice == INDEX_NONE || (GetDefault<UInputSettings>()->bFilterInputByPlatformUser &&
		IPlatformInputDeviceMapper::Get().GetUserForInputDevice(Params.InputDevice) != Controller.GetPlatformUserId()))
	{
		return false;
	}
	const uint16 KeyMask = static_cast<uint16>(1u << Choice);
	const bool bOwnsKey = State->KeyOwner.Get() == &Controller && (State->ConsumedNumberKeys & KeyMask) != 0;
	if (Params.Event == IE_Released)
	{
		if (bOwnsKey)
		{
			State->ConsumedNumberKeys &= ~KeyMask;
		}
		return bOwnsKey;
	}
	if (Params.Event != IE_Pressed)
	{
		return Params.Event == IE_Repeat && bOwnsKey;
	}
	if (bOwnsKey)
	{
		// Focus loss can omit a release before the next fresh press.
		State->ConsumedNumberKeys &= ~KeyMask;
	}
	const ULocalPlayer* const LocalPlayer = World->GetFirstLocalPlayerFromController();
	const UPlayerInput* const Input = Controller.PlayerInput.Get();
	if (!State->bIsActive || !LocalPlayer || LocalPlayer->PlayerController != &Controller || !Input ||
		bHasKeyboardModifiers || Input->IsAltPressed() || Input->IsCtrlPressed() || Input->IsShiftPressed() || Input->IsCmdPressed())
	{
		return false;
	}
	if (State->KeyOwner.Get() != &Controller)
	{
		State->KeyOwner = &Controller;
		State->ConsumedNumberKeys = 0;
	}
	State->ConsumedNumberKeys |= KeyMask;
	DevMenu({ FString::FromInt(Choice) }, World);
	return true;
}

FAutoConsoleCommandWithWorldAndArgs DevMenuToggleCmd(TEXT("np2.DevMenu"), TEXT("Network Prediction dev HUD menu. While hidden, any call shows it. At the top level, N opens HUD N (1 is Level Script, then the project settings DevHUDs); inside a HUD, N runs item N. 0 goes back or hides the menu at the top level. Use number keys in a supporting first local controller or enter np2.DevMenu N in the console."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray< FString >& Args, UWorld* InWorld)
{
	UE_NETWORK_PREDICTION::DevMenu(Args, InWorld);

}));

FAutoConsoleCommandWithWorld DevMenuPrintCmd(TEXT("np2.DevMenu.Print"), TEXT("Logs the np2.DevMenu state for this world: whether it is shown, the active HUD, and every HUD and item with the number that selects it and the item's exec command."),
	FConsoleCommandWithWorldDelegate::CreateStatic(&UE_NETWORK_PREDICTION::PrintDevMenu));
#endif
