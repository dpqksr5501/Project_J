#include "Components/Project_JPlayerInputBindingComponent.h"

#include "AbilitySystemComponent.h"
#include "Combat/Project_JCombatCommandSet.h"
#include "Combat/Project_JCombatInputTags.h"
#include "Combat/Project_JCombatStyleDefinition.h"
#include "EnhancedActionKeyMapping.h"
#include "EnhancedInputComponent.h"
#include "EnhancedPlayerInput.h"
#include "InputActionValue.h"
#include "Project_JGameplayTags.h"
#include "Project_JPlayerCharacter.h"
#include "Project_JLocomotionAnimStateComponent.h"
#include "Components/Project_JSkillInputRouterComponent.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Movement/Project_JMovementQueries.h"
#include "Mount/Project_JMountComponent.h"
#include "GameFramework/PlayerController.h"
#include "KeyState.h"
#include "UObject/StrongObjectPtr.h"
#include <functional>
#include <type_traits>

void UProject_JPlayerInputBindingComponent::BeginPlay()
{
	bEnding = false;
	Super::BeginPlay();
	if (GetNetMode() == NM_DedicatedServer)
	{
		SetComponentTickEnabled(false);
	}
}

UProject_JPlayerInputBindingComponent::UProject_JPlayerInputBindingComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

bool UProject_JPlayerInputBindingComponent::BindInput(UInputComponent* PlayerInputComponent, AProject_JPlayerCharacter* PlayerCharacter, const FProject_JPlayerInputActionSet& ActionSet)
{
	if (bEnding || IsBeingDestroyed()) { return false; }
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TStrongObjectPtr<AProject_JPlayerCharacter> PinnedPlayer(PlayerCharacter);
	TStrongObjectPtr<UInputComponent> PinnedInput(PlayerInputComponent);
	const uint64 ExpectedRevision = BindingRevision + 1;
	UnbindInput();
	if (bEnding || IsBeingDestroyed() || BindingRevision != ExpectedRevision) { return false; }
	UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerInputComponent);
	if (!IsValid(EnhancedInputComponent) || EnhancedInputComponent->IsBeingDestroyed() ||
		!IsValid(PlayerCharacter) || PlayerCharacter->IsActorBeingDestroyed()) { return false; }
	BoundPlayerCharacter = PlayerCharacter;
	ActiveSkillInputMappingData = ActionSet.SkillInputMappingData;
	ActiveDirectInputTags.Reset();

	BoundEnhancedInputComponent = EnhancedInputComponent;
	if (UProject_JMountComponent* Mount = BoundPlayerCharacter->GetMountComponent())
	{
		Mount->SetRiderInteractAction(ActionSet.InteractAction);
	}
	const uint64 SourceRevision = BindingRevision;
	const TWeakObjectPtr<ThisClass> SourceBinding(this);
	const TWeakObjectPtr<AProject_JPlayerCharacter> SourcePlayer(PlayerCharacter);
	const TWeakObjectPtr<UEnhancedInputComponent> SourceDevice(EnhancedInputComponent);
	const auto BindOwnedAction = [this, EnhancedInputComponent, SourceRevision, SourceBinding, SourcePlayer, SourceDevice]
		(auto Action, ETriggerEvent Event, auto* Object, auto Method, auto... Args)
	{
		const UInputAction* InputAction = Action;
		if (!InputAction) { return; }
		using FObjectType = std::remove_pointer_t<decltype(Object)>;
		const TWeakObjectPtr<FObjectType> SourceObject(Object);
		const TWeakObjectPtr<const UInputAction> SourceAction(InputAction);
		// EnhancedPlayerInput clones a frame's delegates before executing them.
		// Removing a binding cannot revoke that copy; its original receipt must match.
		auto Callback = [SourceRevision, SourceBinding, SourcePlayer, SourceDevice, SourceObject, SourceAction, Method, Args...]
			(const FInputActionValue& Value)
		{
			auto* Self = SourceBinding.Get(); auto* Player = SourcePlayer.Get(); auto* Device = SourceDevice.Get();
			auto* Receiver = SourceObject.Get();
			if (!Self || !Self->IsCurrentBinding(Player, SourceRevision) || !IsValid(Device) || Device->IsBeingDestroyed()
				|| Self->BoundEnhancedInputComponent.Get() != Device || !IsValid(Receiver) || !SourceAction.IsValid()) { return; }
			const TStrongObjectPtr<ThisClass> PinnedSelf(Self);
			const TStrongObjectPtr<AProject_JPlayerCharacter> PinnedPlayer(Player);
			const TStrongObjectPtr<UEnhancedInputComponent> PinnedDevice(Device);
			const TStrongObjectPtr<FObjectType> PinnedReceiver(Receiver);
			const TStrongObjectPtr<const UInputAction> PinnedAction(SourceAction.Get());
			if constexpr (std::is_invocable_v<decltype(Method), FObjectType*, const FInputActionValue&, decltype(Args)...>)
			{ std::invoke(Method, Receiver, Value, Args...); }
			else { std::invoke(Method, Receiver, Args...); }
		};
		OwnedBindingHandles.Add(EnhancedInputComponent->BindActionValueLambda(InputAction, Event, MoveTemp(Callback)).GetHandle());
	};

	BindOwnedAction(ActionSet.JumpAction, ETriggerEvent::Started, this, &UProject_JPlayerInputBindingComponent::HandleJumpStarted);
	BindOwnedAction(ActionSet.JumpAction, ETriggerEvent::Completed, this, &UProject_JPlayerInputBindingComponent::HandleJumpStopped);
	BindOwnedAction(ActionSet.JumpAction, ETriggerEvent::Canceled, this, &UProject_JPlayerInputBindingComponent::HandleJumpStopped);

	BindOwnedAction(ActionSet.MoveAction, ETriggerEvent::Triggered, this, &UProject_JPlayerInputBindingComponent::HandleMove);
	BindOwnedAction(ActionSet.MoveAction, ETriggerEvent::Completed, this, &UProject_JPlayerInputBindingComponent::HandleMoveStopped);
	BindOwnedAction(ActionSet.MoveAction, ETriggerEvent::Canceled, this, &UProject_JPlayerInputBindingComponent::HandleMoveStopped);

	BindOwnedAction(ActionSet.MouseLookAction, ETriggerEvent::Triggered, this, &UProject_JPlayerInputBindingComponent::HandleLook);
	BindOwnedAction(ActionSet.LookAction, ETriggerEvent::Triggered, this, &UProject_JPlayerInputBindingComponent::HandleLook);

	BindOwnedAction(ActionSet.SprintAction, ETriggerEvent::Started, BoundPlayerCharacter.Get(), &AProject_JPlayerCharacter::StartSprint);
	BindOwnedAction(ActionSet.SprintAction, ETriggerEvent::Completed, BoundPlayerCharacter.Get(), &AProject_JPlayerCharacter::StopSprint);
	BindOwnedAction(ActionSet.SprintAction, ETriggerEvent::Canceled, BoundPlayerCharacter.Get(), &AProject_JPlayerCharacter::StopSprint);
	BindOwnedAction(ActionSet.ToggleCombatAction, ETriggerEvent::Started, BoundPlayerCharacter.Get(), &AProject_JPlayerCharacter::ToggleCombatMode);
 BindOwnedAction(ActionSet.WalkAction,ETriggerEvent::Triggered,this,&ThisClass::HandleWalkToggle);
	if (ActionSet.AttackAction)
	{
		BindOwnedAction(ActionSet.AttackAction, ETriggerEvent::Started, this, &UProject_JPlayerInputBindingComponent::HandlePrimarySkillPressed);
		BindOwnedAction(ActionSet.AttackAction, ETriggerEvent::Completed, this, &UProject_JPlayerInputBindingComponent::HandlePrimarySkillReleased);
		BindOwnedAction(ActionSet.AttackAction, ETriggerEvent::Canceled, this, &UProject_JPlayerInputBindingComponent::HandlePrimarySkillReleased);
	}
	if (ActionSet.HeavyAttackAction)
	{
		BindOwnedAction(ActionSet.HeavyAttackAction, ETriggerEvent::Started, this, &UProject_JPlayerInputBindingComponent::HandleSecondarySkillPressed);
		BindOwnedAction(ActionSet.HeavyAttackAction, ETriggerEvent::Completed, this, &UProject_JPlayerInputBindingComponent::HandleSecondarySkillReleased);
		BindOwnedAction(ActionSet.HeavyAttackAction, ETriggerEvent::Canceled, this, &UProject_JPlayerInputBindingComponent::HandleSecondarySkillReleased);
	}
	if (ActionSet.SkillModifierAction)
	{
		BindOwnedAction(ActionSet.SkillModifierAction, ETriggerEvent::Started, this, &UProject_JPlayerInputBindingComponent::HandleSkillModifierPressed);
		BindOwnedAction(ActionSet.SkillModifierAction, ETriggerEvent::Completed, this, &UProject_JPlayerInputBindingComponent::HandleSkillModifierReleased);
		BindOwnedAction(ActionSet.SkillModifierAction, ETriggerEvent::Canceled, this, &UProject_JPlayerInputBindingComponent::HandleSkillModifierReleased);
	}

	if (const UProject_JSkillInputMappingData* SkillInputMappingData = ActiveSkillInputMappingData)
	{
		TSet<const UInputAction*> BoundModifiers;
		if (UProject_JSkillInputRouterComponent* SkillInputRouter = BoundPlayerCharacter->SkillInputRouterComponent)
		{
			for (const FProject_JSkillModifierBinding& ModifierBinding : SkillInputMappingData->ModifierBindings)
			{
				if (!ModifierBinding.InputAction || !ModifierBinding.ModifierTag.IsValid() || BoundModifiers.Contains(ModifierBinding.InputAction))
				{
					continue;
				}

				BoundModifiers.Add(ModifierBinding.InputAction);
				BindOwnedAction(ModifierBinding.InputAction, ETriggerEvent::Started, this, &ThisClass::HandleMappedSkillModifierPressed,
					ModifierBinding.ModifierTag, ModifierBinding.BlockedHeldKey, ModifierBinding.InputAction.Get());
				BindOwnedAction(ModifierBinding.InputAction, ETriggerEvent::Completed, SkillInputRouter, &UProject_JSkillInputRouterComponent::HandleModifierReleased, ModifierBinding.ModifierTag);
				BindOwnedAction(ModifierBinding.InputAction, ETriggerEvent::Canceled, SkillInputRouter, &UProject_JSkillInputRouterComponent::HandleModifierReleased, ModifierBinding.ModifierTag);
			}
		}

		// An action can be a skill press and also stay held for a subsequent chord.
		TSet<const UInputAction*> BoundSkillActions;
		for (const FProject_JDirectSkillInputBinding& SkillBinding : SkillInputMappingData->DirectSkillBindings)
		{
			// Interaction shares the same mapping resolver but owns its tap and world fallback.
			if (!SkillBinding.InputAction || SkillBinding.InputAction == ActionSet.InteractAction ||
				!SkillBinding.InputTag.IsValid() || BoundSkillActions.Contains(SkillBinding.InputAction))
			{
				continue;
			}

			BoundSkillActions.Add(SkillBinding.InputAction);
			BindOwnedAction(SkillBinding.InputAction, ETriggerEvent::Started, this, &UProject_JPlayerInputBindingComponent::HandleDirectSkillActionPressed, SkillBinding.InputAction.Get());
			BindOwnedAction(SkillBinding.InputAction, ETriggerEvent::Completed, this, &UProject_JPlayerInputBindingComponent::HandleDirectSkillActionReleased, SkillBinding.InputAction.Get());
			BindOwnedAction(SkillBinding.InputAction, ETriggerEvent::Canceled, this, &UProject_JPlayerInputBindingComponent::HandleDirectSkillActionReleased, SkillBinding.InputAction.Get());
		}
	}

	if (ActionSet.InteractAction)
	{
		BindOwnedAction(ActionSet.InteractAction, ETriggerEvent::Started, this, &UProject_JPlayerInputBindingComponent::HandleInteract, ActionSet.InteractAction.Get());
	}

	return true;
}

void UProject_JPlayerInputBindingComponent::UnbindInput()
{
	check(IsInGameThread());
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	const uint64 ReleaseRevision = ++BindingRevision;
	const auto PreviousInput = BoundEnhancedInputComponent;
	TStrongObjectPtr<AProject_JPlayerCharacter> PreviousPlayer(BoundPlayerCharacter.Get());
	const auto ReleasedHandles = MoveTemp(OwnedBindingHandles);
	const auto ReleasedInputs = MoveTemp(ActiveDirectInputTags);
	BoundEnhancedInputComponent.Reset();
	BoundPlayerCharacter = nullptr;
	ActiveSkillInputMappingData = nullptr;
	bPendingMoveStopReconciliation = false;
	SetComponentTickEnabled(false);
	if (UEnhancedInputComponent* Input = PreviousInput.Get())
	{
		for (uint32 Handle : ReleasedHandles) Input->RemoveBindingByHandle(Handle);
	}
	if (PreviousPlayer.IsValid())
	{
		for (const auto& Entry : ReleasedInputs) PreviousPlayer->HandleSkillInputTagReleasedFromSource(Entry.Value.InputTag, this, Entry.Value.Receipt);
		// A callback may acquire a new device for this pawn. Its logical state now
		// belongs to that binding; old teardown must not reset the new router/move.
		if (!MayRetirePlayerState(PreviousPlayer.Get(), ReleaseRevision)) { return; }
		if (PreviousPlayer->SkillInputRouterComponent) PreviousPlayer->SkillInputRouterComponent->ResetInputState();
		if (!MayRetirePlayerState(PreviousPlayer.Get(), ReleaseRevision)) { return; }
		PreviousPlayer->StopJumping();
		PreviousPlayer->StopSprint();
		if (!MayRetirePlayerState(PreviousPlayer.Get(), ReleaseRevision)) { return; }
		FinalizeMoveStoppedForCharacter(PreviousPlayer.Get());
	}
}

bool UProject_JPlayerInputBindingComponent::MayRetirePlayerState(AProject_JPlayerCharacter* PlayerCharacter, uint64 ReleaseRevision) const
{
	return BindingRevision == ReleaseRevision || BoundPlayerCharacter != PlayerCharacter;
}

bool UProject_JPlayerInputBindingComponent::IsCurrentBinding(AProject_JPlayerCharacter* PlayerCharacter, uint64 Revision) const
{
	return !bEnding && !IsBeingDestroyed() && BindingRevision == Revision && BoundPlayerCharacter == PlayerCharacter &&
		IsValid(PlayerCharacter) && !PlayerCharacter->IsActorBeingDestroyed();
}

void UProject_JPlayerInputBindingComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	bEnding = true;
	UnbindInput();
	Super::EndPlay(EndPlayReason);
}
void UProject_JPlayerInputBindingComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	bEnding = true;
	UnbindInput();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void UProject_JPlayerInputBindingComponent::TickComponent(
	float DeltaTime,
	ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (bPendingMoveStopReconciliation)
	{
		// This tick runs after Enhanced Input has dispatched all mappings for the
		// frame. A non-zero Triggered Move callback clears this candidate before
		// we get here, so only a final zero-valued action becomes a semantic Stop.
		bPendingMoveStopReconciliation = false;
		FinalizeMoveStopped();
	}

	if (!bPendingMoveStopReconciliation)
	{
		SetComponentTickEnabled(false);
	}
}

void UProject_JPlayerInputBindingComponent::HandleInteract(UInputAction* InputAction)
{
	AProject_JPlayerCharacter* Player = BoundPlayerCharacter.Get();
	if (!Player) { return; }

	const auto* Mount = Player->GetMountComponent();
	const auto* Style = Player->GetCurrentCombatStyle();
	const auto* ASC = Player->GetAbilitySystemComponent();
	if ((!Mount || !Mount->IsMounted()) && Player->IsCombatModeActive() && Style && Style->CommandSet && ASC)
	{
		static const FGameplayTag DefaultInteract = FGameplayTag::RequestGameplayTag(TEXT("InputTag.Interact"));
		const FGameplayTag Variant = ResolveDirectSkillInput(InputAction);
		const FGameplayTag InteractInput = Variant.IsValid() ? Variant : DefaultInteract;
		const auto OwnerTags = Project_J::Combat::ReadInputOwnerTags(ASC, Player);
		const TArray<FProject_JCombatCommandInputEntry> Input = {{InteractInput, 0.0}};
		if (Style->CommandSet->FindBestMatch(Input, OwnerTags))
		{
			const uint64 Revision = BindingRevision;
			const uint64 Receipt = ++NextDirectInputReceipt;
			Player->HandleSkillInputTagPressedFromSource(InteractInput, this, Receipt);
			if (IsCurrentBinding(Player, Revision))
			{
				Player->HandleSkillInputTagReleasedFromSource(InteractInput, this, Receipt);
			}
			return;
		}
	}
	Player->TryInteract();
}

void UProject_JPlayerInputBindingComponent::HandleMove(const FInputActionValue& Value)
{
	check(IsInGameThread());
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TStrongObjectPtr<AProject_JPlayerCharacter> PinnedPlayer(BoundPlayerCharacter.Get());
	AProject_JPlayerCharacter* PlayerCharacter = PinnedPlayer.Get();
	const uint64 Revision = BindingRevision;
	if (!IsCurrentBinding(PlayerCharacter, Revision))
	{
		return;
	}

	const FVector2D MoveInput = Value.Get<FVector2D>();
	if (MoveInput.ContainsNaN()) { return; }

	if (MoveInput.SizeSquared() > KINDA_SMALL_NUMBER)
	{
		CancelPendingMoveStopReconciliation();
	}

	if (PlayerCharacter->LocomotionAnimStateComponent)
	{
		// Pivot has to observe the reversal on this movement update, before
		// CharacterMovement decelerates below its authored minimum speed.
		PlayerCharacter->LocomotionAnimStateComponent->SetMoveInput(MoveInput);
	}
	if (!IsCurrentBinding(PlayerCharacter, Revision)) { return; }

	// Sprint ability state affects CharacterMovement, so preserve its immediate
	// gameplay update as well.
	PlayerCharacter->UpdateSprintInputFromMove(MoveInput);
	if (!IsCurrentBinding(PlayerCharacter, Revision)) { return; }
	PlayerCharacter->UpdateMoveStartReplicationState(MoveInput);
	if (!IsCurrentBinding(PlayerCharacter, Revision)) { return; }

	if (AController* Controller = PlayerCharacter->GetController())
	{
		// find out which way is forward
		TStrongObjectPtr<AController> PinnedController(Controller);
		const FRotator Rotation = Controller->GetControlRotation();
		if (Rotation.ContainsNaN() || !IsCurrentBinding(PlayerCharacter, Revision) || PlayerCharacter->GetController() != Controller) { return; }
		const FRotator YawRotation(0, Rotation.Yaw, 0);

		// get forward vector
		const FVector ForwardDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::X);

		// get right vector
		const FVector RightDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::Y);

		// add movement
		PlayerCharacter->AddMovementInput(ForwardDirection, MoveInput.Y);
		if (!IsCurrentBinding(PlayerCharacter, Revision) || PlayerCharacter->GetController() != Controller) { return; }
		PlayerCharacter->AddMovementInput(RightDirection, MoveInput.X);
	}
}

void UProject_JPlayerInputBindingComponent::HandleLook(const FInputActionValue& Value)
{
	if (!BoundPlayerCharacter)
	{
		return;
	}

	const FVector2D LookAxisVector = Value.Get<FVector2D>();

	if (BoundPlayerCharacter->GetController() != nullptr)
	{
		BoundPlayerCharacter->AddControllerYawInput(LookAxisVector.X);
		BoundPlayerCharacter->AddControllerPitchInput(LookAxisVector.Y);
#if !UE_BUILD_SHIPPING
		BoundPlayerCharacter->RecordMouseTurnLookInput(LookAxisVector);
#endif
	}
}

void UProject_JPlayerInputBindingComponent::HandleMoveStopped()
{
	if (!BoundPlayerCharacter)
	{
		return;
	}


	// Do not translate an individual mapping's Completed/Canceled callback into
	// a Stop yet.  The same IA_Move can receive another non-zero mapping during
	// this Enhanced Input update (for example, holding A while pressing D).
	bPendingMoveStopReconciliation = true;
	SetComponentTickEnabled(true);
}

void UProject_JPlayerInputBindingComponent::CancelPendingMoveStopReconciliation()
{
	bPendingMoveStopReconciliation = false;
}

void UProject_JPlayerInputBindingComponent::FinalizeMoveStopped()
{
	FinalizeMoveStoppedForCharacter(BoundPlayerCharacter.Get());
}

void UProject_JPlayerInputBindingComponent::FinalizeMoveStoppedForCharacter(AProject_JPlayerCharacter* PlayerCharacter)
{
	if (!PlayerCharacter)
	{
		return;
	}
	const uint64 ReleaseRevision = BindingRevision;

	const bool bHadMoveInput = PlayerCharacter->bHadMoveInputForReplication;
	const bool bWasSprintingAtStop =
		PlayerCharacter->IsSprintLocomotionAllowed() ||
		(PlayerCharacter->LocomotionAnimStateComponent &&
			(PlayerCharacter->LocomotionAnimStateComponent->bUseSprintLocomotion ||
			 PlayerCharacter->LocomotionAnimStateComponent->bWantsSprint));
	PlayerCharacter->ResetMoveStartReplicationState();

	if (PlayerCharacter->LocomotionAnimStateComponent)
	{
		PlayerCharacter->LocomotionAnimStateComponent->ClearMoveInput();
	}
	if (!MayRetirePlayerState(PlayerCharacter, ReleaseRevision)) { return; }


	PlayerCharacter->UpdateSprintInputFromMove(FVector2D::ZeroVector);
	if (!MayRetirePlayerState(PlayerCharacter, ReleaseRevision)) { return; }

	if (bHadMoveInput)
	{
		PlayerCharacter->DispatchMoveStopAnimationEvent(bWasSprintingAtStop);
	}
}

void UProject_JPlayerInputBindingComponent::HandleJumpStarted()
{
	if (!BoundPlayerCharacter) return;

	if (!BoundPlayerCharacter->IsJumpLocomotionAllowed())
	{
		return;
	}

	if (BoundPlayerCharacter->LocomotionAnimStateComponent)
	{
		if (!BoundPlayerCharacter->LocomotionAnimStateComponent->CanStartJumpForAnimation())
		{
			return;
		}

		BoundPlayerCharacter->LocomotionAnimStateComponent->HandleJumpStarted();
	}

	BoundPlayerCharacter->Jump();
}

void UProject_JPlayerInputBindingComponent::HandleWalkToggle()
{
	if (!BoundPlayerCharacter) return;
	if (const auto* Mount = BoundPlayerCharacter->GetMountComponent(); Mount && Mount->IsMounted()) return;
	if (const auto* PC = Cast<APlayerController>(BoundPlayerCharacter->GetController()); PC && PC->IsMoveInputIgnored()) return;
	BoundPlayerCharacter->ToggleWalk();
}

void UProject_JPlayerInputBindingComponent::HandleJumpStopped()
{
	if (!BoundPlayerCharacter) return;
	BoundPlayerCharacter->StopJumping();
}

void UProject_JPlayerInputBindingComponent::HandlePrimarySkillPressed()
{
	if (BoundPlayerCharacter)
		if (const auto* PC = Cast<APlayerController>(BoundPlayerCharacter->GetController()); PC && PC->bShowMouseCursor) return;
	if (BoundPlayerCharacter && BoundPlayerCharacter->SkillInputRouterComponent)
	{
		BoundPlayerCharacter->SkillInputRouterComponent->HandleButtonPressed(EProject_JSkillInputButton::LMB);
	}
}

void UProject_JPlayerInputBindingComponent::HandlePrimarySkillReleased()
{
	if (BoundPlayerCharacter && BoundPlayerCharacter->SkillInputRouterComponent)
	{
		BoundPlayerCharacter->SkillInputRouterComponent->HandleButtonReleased(EProject_JSkillInputButton::LMB);
	}
}

void UProject_JPlayerInputBindingComponent::HandleSecondarySkillPressed()
{
	if (BoundPlayerCharacter)
		if (const auto* PC = Cast<APlayerController>(BoundPlayerCharacter->GetController()); PC && PC->bShowMouseCursor) return;
	if (BoundPlayerCharacter && BoundPlayerCharacter->SkillInputRouterComponent)
	{
		BoundPlayerCharacter->SkillInputRouterComponent->HandleButtonPressed(EProject_JSkillInputButton::RMB);
	}
}

void UProject_JPlayerInputBindingComponent::HandleSecondarySkillReleased()
{
	if (BoundPlayerCharacter && BoundPlayerCharacter->SkillInputRouterComponent)
	{
		BoundPlayerCharacter->SkillInputRouterComponent->HandleButtonReleased(EProject_JSkillInputButton::RMB);
	}
}

void UProject_JPlayerInputBindingComponent::HandleSkillModifierPressed()
{
	if (BoundPlayerCharacter && BoundPlayerCharacter->SkillInputRouterComponent)
	{
		BoundPlayerCharacter->SkillInputRouterComponent->SetModifierHeld(true);
	}
}

void UProject_JPlayerInputBindingComponent::HandleSkillModifierReleased()
{
	if (BoundPlayerCharacter && BoundPlayerCharacter->SkillInputRouterComponent)
	{
		BoundPlayerCharacter->SkillInputRouterComponent->SetModifierHeld(false);
	}
}

bool UProject_JPlayerInputBindingComponent::WasSkillKeyHeldAtPress(const FKey& Key, const UInputAction* InputAction) const
{
	const auto* PC = BoundPlayerCharacter ? Cast<APlayerController>(BoundPlayerCharacter->GetController()) : nullptr;
	const auto* PlayerInput = PC ? Cast<UEnhancedPlayerInput>(PC->PlayerInput) : nullptr;
	const auto* Modifier = Key.IsValid() && PlayerInput ? PlayerInput->GetKeyState(Key) : nullptr;
	if (!Modifier) { return false; }
	if (Modifier->EventCounts[IE_Pressed].IsEmpty() && Modifier->EventCounts[IE_Released].IsEmpty())
	{
		return Modifier->bDown;
	}

	// Enhanced Input can dispatch a press after both keys have been released in the same frame.
	// Compare the physical key edges in that frame instead of using the final modifier state.
	uint32 ActionPress = MAX_uint32;
	for (const auto& Mapping : PlayerInput->GetEnhancedActionMappingsView())
	{
		if (Mapping.Action != InputAction) { continue; }
		const auto* ActionKey = PlayerInput->GetKeyState(Mapping.Key);
		if (ActionKey && !ActionKey->EventCounts[IE_Pressed].IsEmpty())
		{
			ActionPress = FMath::Min(ActionPress, ActionKey->EventCounts[IE_Pressed][0]);
		}
	}
	if (ActionPress == MAX_uint32) { return Modifier->bDown; }

	uint32 LastEdge = 0;
	bool bHeld = Modifier->bDownPrevious;
	for (const EInputEvent Event : {IE_Pressed, IE_Released})
	{
		for (const uint32 Edge : Modifier->EventCounts[Event])
		{
			if (Edge > LastEdge && Edge < ActionPress)
			{
				LastEdge = Edge;
				bHeld = Event == IE_Pressed;
			}
		}
	}
	return bHeld;
}

void UProject_JPlayerInputBindingComponent::HandleMappedSkillModifierPressed(
	FGameplayTag ModifierTag, FKey BlockedHeldKey, const UInputAction* InputAction)
{
	if (BoundPlayerCharacter && BoundPlayerCharacter->SkillInputRouterComponent && !WasSkillKeyHeldAtPress(BlockedHeldKey, InputAction))
	{
		BoundPlayerCharacter->SkillInputRouterComponent->HandleModifierPressed(ModifierTag);
	}
}

FGameplayTag UProject_JPlayerInputBindingComponent::ResolveDirectSkillInput(const UInputAction* InputAction) const
{
	if (!InputAction || !BoundPlayerCharacter || !BoundPlayerCharacter->SkillInputRouterComponent || !ActiveSkillInputMappingData)
	{
		return {};
	}

	const FProject_JDirectSkillInputBinding* BestBinding = nullptr;
	for (const FProject_JDirectSkillInputBinding& SkillBinding : ActiveSkillInputMappingData->DirectSkillBindings)
	{
		if (SkillBinding.InputAction != InputAction || !SkillBinding.InputTag.IsValid()
			|| (!SkillBinding.RequiredHeldKey.GetFName().IsNone() && !WasSkillKeyHeldAtPress(SkillBinding.RequiredHeldKey, InputAction))
			|| !BoundPlayerCharacter->SkillInputRouterComponent->AreModifierTagsMatched(SkillBinding.RequiredModifierTags, SkillBinding.BlockedModifierTags))
		{
			continue;
		}

		if (!BestBinding || SkillBinding.Priority > BestBinding->Priority)
		{
			BestBinding = &SkillBinding;
		}
	}

	return BestBinding ? BestBinding->InputTag : FGameplayTag();
}

void UProject_JPlayerInputBindingComponent::HandleDirectSkillActionPressed(UInputAction* InputAction)
{
	if (ActiveDirectInputTags.Contains(InputAction)) { return; }
	const FGameplayTag Input = ResolveDirectSkillInput(InputAction);
	if (Input.IsValid())
	{
		if (++NextDirectInputReceipt == 0) ++NextDirectInputReceipt;
		ActiveDirectInputTags.Add(InputAction, {Input, NextDirectInputReceipt});
		BoundPlayerCharacter->HandleSkillInputTagPressedFromSource(Input, this, NextDirectInputReceipt);
	}
}

void UProject_JPlayerInputBindingComponent::HandleDirectSkillActionReleased(UInputAction* InputAction)
{
	if (!InputAction || !BoundPlayerCharacter)
	{
		return;
	}

	FDirectInputPress Released;
	if (ActiveDirectInputTags.RemoveAndCopyValue(InputAction, Released))
	{
		BoundPlayerCharacter->HandleSkillInputTagReleasedFromSource(Released.InputTag, this, Released.Receipt);
	}
}
