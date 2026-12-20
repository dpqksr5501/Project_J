#include "Components/Project_JSkillInputRouterComponent.h"
#include "AbilitySystemComponent.h"
#include "Combat/Project_JCombatCommandSet.h"
#include "Combat/Project_JCombatInputTags.h"
#include "Combat/Project_JCombatStyleDefinition.h"
#include "Combat/Project_JGameplayAbility_Melee.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

#include "Project_JGameplayTags.h"
#include "Project_JPlayerCharacter.h"
#include "TimerManager.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITOR
#include "Validation/Project_JDataValidation.h"
#endif

void UProject_JSkillInputRouterComponent::BeginPlay()
{
	bEnding = false;
	Super::BeginPlay();
}

#if WITH_EDITOR
EDataValidationResult UProject_JSkillInputMappingData::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	bool bHasError = Result == EDataValidationResult::Invalid;

	TSet<FGameplayTag> SeenInputTags;
	for (int32 ChordIndex = 0; ChordIndex < Chords.Num(); ++ChordIndex)
	{
		const FProject_JSkillInputChord& Chord = Chords[ChordIndex];
		if (!Chord.bRequiresLMB && !Chord.bRequiresRMB)
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::Format(
				NSLOCTEXT("ProjectJSkillInputMappingData", "ChordNoButton", "Chords[{0}] does not require LMB or RMB."),
				FText::AsNumber(ChordIndex)));
		}

		if (!Chord.InputTag.IsValid())
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::Format(
				NSLOCTEXT("ProjectJSkillInputMappingData", "ChordNoInputTag", "Chords[{0}] has no InputTag."),
				FText::AsNumber(ChordIndex)));
			continue;
		}

		if (SeenInputTags.Contains(Chord.InputTag))
		{
			Project_J::DataValidation::AddWarning(Context, FText::Format(
				NSLOCTEXT("ProjectJSkillInputMappingData", "DuplicateChordInputTag", "InputTag '{0}' appears in more than one chord. This is valid only if priorities and button requirements are intentional."),
				FText::FromString(Chord.InputTag.ToString())));
		}
		SeenInputTags.Add(Chord.InputTag);
	}

	TMap<const UInputAction*, TSet<int32>> DirectActionPriorities;
	for (int32 BindingIndex = 0; BindingIndex < DirectSkillBindings.Num(); ++BindingIndex)
	{
		const FProject_JDirectSkillInputBinding& Binding = DirectSkillBindings[BindingIndex];
		if (!Binding.InputAction || !Binding.InputTag.IsValid())
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::Format(
				NSLOCTEXT("ProjectJSkillInputMappingData", "InvalidDirectBinding", "DirectSkillBindings[{0}] requires both an InputAction and an InputTag."),
				FText::AsNumber(BindingIndex)));
			continue;
		}

		if (!Binding.RequiredHeldKey.GetFName().IsNone() && !Binding.RequiredHeldKey.IsValid())
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::Format(
				NSLOCTEXT("ProjectJSkillInputMappingData", "InvalidRequiredHeldKey", "DirectSkillBindings[{0}] requires an unregistered held key '{1}'."),
				FText::AsNumber(BindingIndex), FText::FromName(Binding.RequiredHeldKey.GetFName())));
		}

		if (Binding.Direction == EProject_JSkillDirection::Cancelled)
		{
			Project_J::DataValidation::AddError(Context, bHasError, NSLOCTEXT("ProjectJSkillInputMappingData", "CancelledDirection", "Opposing inputs cannot be assigned to a skill."));
		}
		TSet<int32>& PrioritiesForAction = DirectActionPriorities.FindOrAdd(Binding.InputAction);
		if (PrioritiesForAction.Contains(Binding.Priority))
		{
			Project_J::DataValidation::AddWarning(Context, FText::Format(
				NSLOCTEXT("ProjectJSkillInputMappingData", "AmbiguousDirectActionPriority", "DirectSkillBindings[{0}] reuses an InputAction with the same priority. If their modifier conditions overlap, the first entry wins."),
				FText::AsNumber(BindingIndex)));
		}
		PrioritiesForAction.Add(Binding.Priority);
	}

	TSet<const UInputAction*> SeenModifierActions;
	TSet<FGameplayTag> SeenModifierTags;
	for (int32 BindingIndex = 0; BindingIndex < ModifierBindings.Num(); ++BindingIndex)
	{
		const FProject_JSkillModifierBinding& Binding = ModifierBindings[BindingIndex];
		if (!Binding.InputAction || !Binding.ModifierTag.IsValid())
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::Format(
				NSLOCTEXT("ProjectJSkillInputMappingData", "InvalidModifierBinding", "ModifierBindings[{0}] requires both an InputAction and a ModifierTag."),
				FText::AsNumber(BindingIndex)));
			continue;
		}

		// The input binder supports pressing a direct action and holding it as a chord modifier.
		if (SeenModifierActions.Contains(Binding.InputAction) || SeenModifierTags.Contains(Binding.ModifierTag))
		{
			Project_J::DataValidation::AddError(Context, bHasError, FText::Format(
				NSLOCTEXT("ProjectJSkillInputMappingData", "DuplicateModifierBinding", "ModifierBindings[{0}] reuses an InputAction or ModifierTag already bound by this mapping asset."),
				FText::AsNumber(BindingIndex)));
		}
		SeenModifierActions.Add(Binding.InputAction);
		SeenModifierTags.Add(Binding.ModifierTag);
	}

	if (Chords.IsEmpty() && DirectSkillBindings.IsEmpty() && ModifierBindings.IsEmpty())
	{
		Project_J::DataValidation::AddWarning(Context, NSLOCTEXT("ProjectJSkillInputMappingData", "EmptyMapping", "No skill input chords are configured."));
	}

	return Project_J::DataValidation::MakeResult(Result, bHasError);
}
#endif

UProject_JSkillInputRouterComponent::UProject_JSkillInputRouterComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UProject_JSkillInputRouterComponent::Initialize(AProject_JPlayerCharacter* InPlayerCharacter)
{
	if (bEnding || IsBeingDestroyed()) { return; }
	const uint64 Revision = ++BindingRevision;
	ResetInputState();
	if (bEnding || Revision != BindingRevision) { return; }
	BoundPlayerCharacter = InPlayerCharacter;
	GetEffectiveChords();
}

void UProject_JSkillInputRouterComponent::ResetInputState()
{
	bModifierHeld = false;
	ActiveModifierTags.Reset();
	CancelMouseInput();
}

void UProject_JSkillInputRouterComponent::CancelMouseInput()
{
	check(IsInGameThread());
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TStrongObjectPtr<AProject_JPlayerCharacter> PreviousPlayer(BoundPlayerCharacter.Get());
	if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(PendingChordTimerHandle);
	// Mouse channels are independent sources even when modifier mappings return
	// the same raw tag. Capture each channel before any synchronous release.
	const TPair<FGameplayTag, uint64> Released[] = {
		{ActiveLMBInputTag, 1}, {ActiveRMBInputTag, 2}, {ActiveCombinedInputTag, 3}};
	bLMBHeld = bRMBHeld = bHasPendingChordButton = false;
	++LMBInputRevision;
	++RMBInputRevision;
	ActiveLMBInputTag = ActiveRMBInputTag = ActiveCombinedInputTag = PendingSingleInputTag = FGameplayTag();
	// Clear before dispatch so a release callback cannot observe stale held state.
	if (PreviousPlayer.IsValid())
	{
		for (const auto& Press : Released)
		{
			const FGameplayTag Tag = Press.Key;
			if (!Tag.IsValid()) continue;
			// Return this cancellation's inputs to their original receiver. A callback
			// can reinitialize the router and press the same tag on the same pawn.
			const FGameplayTag CurrentTag = Press.Value == 1 ? ActiveLMBInputTag : Press.Value == 2 ? ActiveRMBInputTag : ActiveCombinedInputTag;
			if (BoundPlayerCharacter == PreviousPlayer.Get() && Tag == CurrentTag) { continue; }
			PreviousPlayer->HandleSkillInputTagReleasedFromSource(Tag, this, Press.Value);
		}
	}
}

void UProject_JSkillInputRouterComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RetireInput();
	Super::EndPlay(EndPlayReason);
}
void UProject_JSkillInputRouterComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	RetireInput();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
void UProject_JSkillInputRouterComponent::RetireInput()
{
	bEnding = true;
	++BindingRevision;
	ResetInputState();
	BoundPlayerCharacter = nullptr;
}

void UProject_JSkillInputRouterComponent::SetModifierHeld(bool bHeld)
{
	if (bEnding || IsBeingDestroyed()) { return; }
	bModifierHeld = bHeld;
}

void UProject_JSkillInputRouterComponent::HandleModifierPressed(const FGameplayTag ModifierTag)
{
	if (bEnding || IsBeingDestroyed()) { return; }
	if (ModifierTag.IsValid())
	{
		ActiveModifierTags.AddTag(ModifierTag);
	}
}

void UProject_JSkillInputRouterComponent::HandleModifierReleased(const FGameplayTag ModifierTag)
{
	if (bEnding || IsBeingDestroyed()) { return; }
	if (ModifierTag.IsValid())
	{
		ActiveModifierTags.RemoveTag(ModifierTag);
	}
}

bool UProject_JSkillInputRouterComponent::AreModifierTagsMatched(const FGameplayTagContainer& RequiredModifierTags, const FGameplayTagContainer& BlockedModifierTags) const
{
	return ActiveModifierTags.HasAll(RequiredModifierTags) && !ActiveModifierTags.HasAny(BlockedModifierTags);
}

void UProject_JSkillInputRouterComponent::HandleButtonPressed(EProject_JSkillInputButton Button)
{
	if (bEnding || IsBeingDestroyed()) { return; }
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TStrongObjectPtr<AProject_JPlayerCharacter> PinnedPlayer(BoundPlayerCharacter.Get());
	const uint64 Revision = BindingRevision;
	++(Button == EProject_JSkillInputButton::LMB ? LMBInputRevision : RMBInputRevision);
	if (Button == EProject_JSkillInputButton::LMB)
	{
		bLMBHeld = true;
	}
	else
	{
		bRMBHeld = true;
	}

	if (!BoundPlayerCharacter)
	{
		return;
	}

	if (bHasPendingChordButton)
	{
		if (PendingChordButton != Button)
		{
			const FGameplayTag CombinedInputTag = ResolveCombinedInputTag();
			if (CombinedInputTag.IsValid())
			{
				if (UWorld* World = GetWorld())
				{
					World->GetTimerManager().ClearTimer(PendingChordTimerHandle);
				}
				bHasPendingChordButton = false;
				PendingSingleInputTag = {};
				ActiveCombinedInputTag = CombinedInputTag;
				BoundPlayerCharacter->HandleSkillInputTagPressedFromSource(CombinedInputTag, this, 3);
				return;
			}
		}

		// The two presses did not form a valid chord (for example because a
		// modifier changed). Preserve both normal button presses instead.
		FlushPendingChordButton();
		if (bEnding || IsBeingDestroyed() || Revision != BindingRevision || BoundPlayerCharacter != PinnedPlayer.Get()) { return; }
	}

	const bool bOtherButtonHeld = Button == EProject_JSkillInputButton::LMB ? bRMBHeld : bLMBHeld;
	if (!bOtherButtonHeld && HasCombinedChordForButton(Button))
	{
		StartChordGracePeriod(Button);
		return;
	}

	// A button that is held after its partner has already dispatched a normal
	// attack must remain an independent input, not retroactively become a chord.
	DispatchResolvedButtonInput(Button, false);
}

void UProject_JSkillInputRouterComponent::HandleButtonReleased(EProject_JSkillInputButton Button)
{
	if (bEnding || IsBeingDestroyed()) { return; }
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TStrongObjectPtr<AProject_JPlayerCharacter> PinnedPlayer(BoundPlayerCharacter.Get());
	const uint64 Revision = BindingRevision;
	// Resolve a pending press while its button is still held. Release state must
	// be published before dispatch, but must not invalidate that press's chord.
	const bool bFlushTap = bHasPendingChordButton && PendingChordButton == Button;
	const FGameplayTag TapTag = bFlushTap ? PendingSingleInputTag : FGameplayTag();
	const uint64 ReleasedRevision = Button == EProject_JSkillInputButton::LMB ? LMBInputRevision : RMBInputRevision;
	if (Button == EProject_JSkillInputButton::LMB)
	{
		bLMBHeld = false;
	}
	else
	{
		bRMBHeld = false;
	}

	if (ActiveCombinedInputTag.IsValid())
	{
		ReleaseActiveChordIfReady();
		return;
	}

	if (bFlushTap)
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(PendingChordTimerHandle);
		}
		bHasPendingChordButton = false;
		PendingSingleInputTag = {};
		// A quick tap should not pay the full grace-period delay.
		DispatchButtonInputTag(Button, TapTag);
		// Activation can synchronously cancel input or start another press. The
		// old completion must not release the new press, even if its tag is equal.
		if (!bEnding && !IsBeingDestroyed() && BindingRevision == Revision && BoundPlayerCharacter == PinnedPlayer.Get() &&
			ReleasedRevision == (Button == EProject_JSkillInputButton::LMB ? LMBInputRevision : RMBInputRevision))
		{
			ReleaseActiveTagForButton(Button);
		}
		return;
	}

	ReleaseActiveTagForButton(Button);
}

const TArray<FProject_JSkillInputChord>& UProject_JSkillInputRouterComponent::GetEffectiveChords()
{
	if (InputMappingData && !InputMappingData->Chords.IsEmpty())
	{
		return InputMappingData->Chords;
	}

	BuildDefaultChordsIfNeeded();
	return Chords;
}

float UProject_JSkillInputRouterComponent::GetEffectiveSimultaneousChordGraceSeconds() const
{
	const float Grace = InputMappingData ? InputMappingData->SimultaneousChordGraceSeconds : 0.08f;
	return FMath::IsFinite(Grace) ? FMath::Clamp(Grace, 0.0f, 0.25f) : 0.0f;
}

void UProject_JSkillInputRouterComponent::BuildDefaultChordsIfNeeded()
{
	if (!Chords.IsEmpty())
	{
		return;
	}

	const FProject_JGameplayTags& GameplayTags = FProject_JGameplayTags::Get();

	FProject_JSkillInputChord LMBChord;
	LMBChord.bRequiresLMB = true;
	LMBChord.bRequiresRMB = false;
	LMBChord.bRequiresModifier = false;
	LMBChord.Priority = 0;
	LMBChord.InputTag = GameplayTags.InputTag_Weapon_LMB;
	Chords.Add(LMBChord);

	FProject_JSkillInputChord RMBChord;
	RMBChord.bRequiresLMB = false;
	RMBChord.bRequiresRMB = true;
	RMBChord.bRequiresModifier = false;
	RMBChord.Priority = 0;
	RMBChord.InputTag = GameplayTags.InputTag_Weapon_RMB;
	Chords.Add(RMBChord);

	FProject_JSkillInputChord ModifiedPrimaryChord;
	ModifiedPrimaryChord.bRequiresLMB = true;
	ModifiedPrimaryChord.bRequiresRMB = false;
	ModifiedPrimaryChord.bRequiresModifier = true;
	ModifiedPrimaryChord.Priority = 10;
	ModifiedPrimaryChord.InputTag = GameplayTags.InputTag_Weapon_RMB;
	Chords.Add(ModifiedPrimaryChord);
}

FGameplayTag UProject_JSkillInputRouterComponent::ResolveInputTagForButton(const EProject_JSkillInputButton Button, const bool bIncludeCombinedChords)
{
	const TArray<FProject_JSkillInputChord>& EffectiveChords = GetEffectiveChords();

	const FProject_JSkillInputChord* BestChord = nullptr;
	for (const FProject_JSkillInputChord& Chord : EffectiveChords)
	{
		const bool bIsCombinedChord = Chord.bRequiresLMB && Chord.bRequiresRMB;
		if (!Chord.InputTag.IsValid() || (!bIncludeCombinedChords && bIsCombinedChord) || !DoesChordMatchButton(Chord, Button))
		{
			continue;
		}

		if (!BestChord || Chord.Priority > BestChord->Priority)
		{
			BestChord = &Chord;
		}
	}

	return BestChord ? BestChord->InputTag : FGameplayTag();
}

FGameplayTag UProject_JSkillInputRouterComponent::ResolveCombinedInputTag()
{
	const FProject_JSkillInputChord* BestChord = nullptr;
	for (const FProject_JSkillInputChord& Chord : GetEffectiveChords())
	{
		if (!Chord.InputTag.IsValid() || !Chord.bRequiresLMB || !Chord.bRequiresRMB ||
			!IsChordAvailableForStyle(Chord) ||
			!bLMBHeld || !bRMBHeld ||
			(Chord.bRequiresModifier && !(bModifierHeld || !ActiveModifierTags.IsEmpty())) ||
			!AreModifierTagsMatched(Chord.RequiredModifierTags, Chord.BlockedModifierTags))
		{
			continue;
		}

		if (!BestChord || Chord.Priority > BestChord->Priority)
		{
			BestChord = &Chord;
		}
	}

	return BestChord ? BestChord->InputTag : FGameplayTag();
}

bool UProject_JSkillInputRouterComponent::HasCombinedChordForButton(const EProject_JSkillInputButton Button)
{
	for (const FProject_JSkillInputChord& Chord : GetEffectiveChords())
	{
		if (!Chord.InputTag.IsValid() || !Chord.bRequiresLMB || !Chord.bRequiresRMB ||
			!IsChordAvailableForStyle(Chord) ||
			(Button == EProject_JSkillInputButton::LMB && !Chord.bRequiresLMB) ||
			(Button == EProject_JSkillInputButton::RMB && !Chord.bRequiresRMB) ||
			(Chord.bRequiresModifier && !(bModifierHeld || !ActiveModifierTags.IsEmpty())) ||
			!AreModifierTagsMatched(Chord.RequiredModifierTags, Chord.BlockedModifierTags))
		{
			continue;
		}

		return GetEffectiveSimultaneousChordGraceSeconds() > 0.0f;
	}

	return false;
}

void UProject_JSkillInputRouterComponent::StartChordGracePeriod(const EProject_JSkillInputButton Button)
{
	// Freeze the single-button candidate before a same-frame sprint release
	// or a different modifier can change it during the two-button grace period.
	PendingSingleInputTag = ResolveInputTagForButton(Button, false);
	bHasPendingChordButton = true;
	PendingChordButton = Button;
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(PendingChordTimerHandle, this, &UProject_JSkillInputRouterComponent::FlushPendingChordButton, GetEffectiveSimultaneousChordGraceSeconds(), false);
	}
	else
	{
		FlushPendingChordButton();
	}
}

void UProject_JSkillInputRouterComponent::FlushPendingChordButton()
{
	if (bEnding || IsBeingDestroyed()) { return; }
	if (!bHasPendingChordButton)
	{
		return;
	}

	const EProject_JSkillInputButton ButtonToDispatch = PendingChordButton;
	bHasPendingChordButton = false;
	const FGameplayTag Input = PendingSingleInputTag;
	PendingSingleInputTag = {};
	DispatchButtonInputTag(ButtonToDispatch, Input);
}

void UProject_JSkillInputRouterComponent::DispatchResolvedButtonInput(const EProject_JSkillInputButton Button, const bool bIncludeCombinedChords)
{
	DispatchButtonInputTag(Button, ResolveInputTagForButton(Button, bIncludeCombinedChords));
}

void UProject_JSkillInputRouterComponent::DispatchButtonInputTag(const EProject_JSkillInputButton Button, const FGameplayTag InputTag)
{
	if (!InputTag.IsValid() || !BoundPlayerCharacter)
	{
		return;
	}

	if (Button == EProject_JSkillInputButton::LMB)
	{
		ActiveLMBInputTag = InputTag;
	}
	else
	{
		ActiveRMBInputTag = InputTag;
	}

	BoundPlayerCharacter->HandleSkillInputTagPressedFromSource(InputTag, this, Button == EProject_JSkillInputButton::LMB ? 1 : 2);
}

void UProject_JSkillInputRouterComponent::ReleaseActiveChordIfReady()
{
	if (bLMBHeld || bRMBHeld || !BoundPlayerCharacter || !ActiveCombinedInputTag.IsValid())
	{
		return;
	}

	const FGameplayTag ReleasedTag = ActiveCombinedInputTag;
	ActiveCombinedInputTag = FGameplayTag();
	BoundPlayerCharacter->HandleSkillInputTagReleasedFromSource(ReleasedTag, this, 3);
}

bool UProject_JSkillInputRouterComponent::DoesChordMatchButton(const FProject_JSkillInputChord& Chord, EProject_JSkillInputButton Button) const
{
	if (!IsChordAvailableForStyle(Chord)) { return false; }
	if (Button == EProject_JSkillInputButton::LMB && !Chord.bRequiresLMB)
	{
		return false;
	}

	if (Button == EProject_JSkillInputButton::RMB && !Chord.bRequiresRMB)
	{
		return false;
	}

	const bool bHasAnyModifier = bModifierHeld || !ActiveModifierTags.IsEmpty();

	return
		(!Chord.bRequiresLMB || bLMBHeld) &&
		(!Chord.bRequiresRMB || bRMBHeld) &&
		(!Chord.bRequiresModifier || bHasAnyModifier) &&
		AreModifierTagsMatched(Chord.RequiredModifierTags, Chord.BlockedModifierTags);
}

bool UProject_JSkillInputRouterComponent::IsChordAvailableForStyle(const FProject_JSkillInputChord& Chord) const
{
	if (!Chord.RequiredHeldKey.GetFName().IsNone())
	{
		const auto* PC = BoundPlayerCharacter ? Cast<APlayerController>(BoundPlayerCharacter->GetController()) : nullptr;
		if (!PC || !Chord.RequiredHeldKey.IsValid() || !PC->IsInputKeyDown(Chord.RequiredHeldKey)) return false;
	}
	if (!Chord.RequiredStyleCommand.IsValid()) { return true; }
	const auto* Style = BoundPlayerCharacter ? BoundPlayerCharacter->GetCurrentCombatStyle() : nullptr;
	const auto* ASC = BoundPlayerCharacter ? BoundPlayerCharacter->GetAbilitySystemComponent() : nullptr;
	if (!Style || !Style->CommandSet || !ASC) { return false; }
	const auto OwnerTags = Project_J::Combat::ReadInputOwnerTags(ASC, BoundPlayerCharacter);
	return Style->CommandSet->Commands.ContainsByPredicate([&Chord, ASC, &OwnerTags](const auto& Command)
	{
		if (Command.CommandTag != Chord.RequiredStyleCommand || !Command.OrderedInputSequence.Contains(Chord.InputTag) ||
			!OwnerTags.HasAll(Command.RequiredOwnerTags) || OwnerTags.HasAny(Command.BlockedOwnerTags))
		{
			return false;
		}
		if (!Chord.bRequiresComboTransition) { return true; }
		const auto* Combo = Cast<UProject_JGameplayAbility_Melee>(ASC->GetAnimatingAbility());
		return Combo && Combo->HasComboTransition(Command.ResultInputTag);
	});
}

void UProject_JSkillInputRouterComponent::ReleaseActiveTagForButton(EProject_JSkillInputButton Button)
{
	if (!BoundPlayerCharacter)
	{
		return;
	}

	FGameplayTag& ActiveInputTag = Button == EProject_JSkillInputButton::LMB ? ActiveLMBInputTag : ActiveRMBInputTag;
	if (ActiveInputTag.IsValid())
	{
		const FGameplayTag ReleasedTag = ActiveInputTag;
		ActiveInputTag = FGameplayTag();
		BoundPlayerCharacter->HandleSkillInputTagReleasedFromSource(ReleasedTag, this, Button == EProject_JSkillInputButton::LMB ? 1 : 2);
	}
}
