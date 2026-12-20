#include "Components/Project_JSkillInputExecutionComponent.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JCombatCommandSet.h"
#include "Combat/Project_JCombatInputTags.h"
#include "Combat/Project_JComboDefinition.h"
#include "Combat/Project_JCombatStyleDefinition.h"
#include "Combat/Project_JGameplayAbility_Melee.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Project_JAbilitySystemComponent.h"
#include "Project_JGameplayTags.h"
#include "Project_JPlayerCharacter.h"
#include "UObject/StrongObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJCombatInput, Log, All);

void UProject_JSkillInputExecutionComponent::BeginPlay()
{
	bEnding = false;
	Super::BeginPlay();
}

UProject_JSkillInputExecutionComponent::UProject_JSkillInputExecutionComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	// Intent transport is owned by ASC. This local executor has no replicated state.
}

void UProject_JSkillInputExecutionComponent::Initialize(AProject_JPlayerCharacter* InPlayerCharacter)
{
	if (bEnding || IsBeingDestroyed()) { return; }
	const uint64 Revision = ++BindingRevision;
	if (BoundPlayerCharacter != InPlayerCharacter)
	{
		ReleaseAllDispatchedInputs();
		ClearCommandInputHistory();
	}
	if (bEnding || BindingRevision != Revision) { return; }
	BoundPlayerCharacter = InPlayerCharacter;
	RefreshInputAbilitySystem();
}

void UProject_JSkillInputExecutionComponent::RefreshInputAbilitySystem()
{
	UProject_JAbilitySystemComponent* Current = IsValid(BoundPlayerCharacter) && !BoundPlayerCharacter->IsActorBeingDestroyed()
		? Cast<UProject_JAbilitySystemComponent>(BoundPlayerCharacter->GetAbilitySystemComponent()) : nullptr;
	if (Current && Current->GetAvatarActor() != BoundPlayerCharacter) { Current = nullptr; }
	if (InputAbilitySystem.Get() != Current)
	{
		ReleaseAllDispatchedInputs();
		InputAbilitySystem = Current;
	}
}

void UProject_JSkillInputExecutionComponent::ClearPendingInputCopy()
{
	if (!PendingInputCopy.IsValid()) return;
	if (UWorld* World = GetWorld()) World->OnPostTickDispatch().Remove(PendingInputCopy);
	PendingInputCopy.Reset();
}

void UProject_JSkillInputExecutionComponent::ReleaseAllDispatchedInputs()
{
	ClearPendingInputCopy();
	const TStrongObjectPtr<UProject_JAbilitySystemComponent> PreviousASC(InputAbilitySystem.Get());
	const TWeakObjectPtr<AProject_JPlayerCharacter> PreviousAvatar(BoundPlayerCharacter);
	const auto Released = MoveTemp(ActiveDispatchTags);
	FGameplayTagContainer Tags;
	for (const auto& Entry : Released) Tags.AppendTags(Entry.Value);
	if (PreviousASC.IsValid())
	{
		for (const FGameplayTag& Tag : Tags)
		{
			if (!PreviousAvatar.IsValid() || PreviousASC->GetAvatarActor() != PreviousAvatar.Get()) { break; }
			if (InputAbilitySystem.Get() == PreviousASC.Get() && IsDispatchTagHeld(Tag)) { continue; }
			PreviousASC->AbilityInputTagReleased(Tag);
		}
	}
}

void UProject_JSkillInputExecutionComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RetireInput();
	Super::EndPlay(EndPlayReason);
}
void UProject_JSkillInputExecutionComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	RetireInput();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
void UProject_JSkillInputExecutionComponent::RetireInput()
{
	bEnding = true;
	++BindingRevision;
	ReleaseAllDispatchedInputs();
	InputAbilitySystem.Reset();
	ClearCommandInputHistory();
	BoundPlayerCharacter = nullptr;
}

void UProject_JSkillInputExecutionComponent::HandleInputTagPressed(FGameplayTag InputTag)
{
	HandleInputTagPressedFromSource(InputTag, this, 0);
}

void UProject_JSkillInputExecutionComponent::HandleInputTagPressedFromSource(FGameplayTag InputTag, const UObject* Source, uint64 Receipt)
{
	if (bEnding || IsBeingDestroyed() || !InputTag.IsValid() || !BoundPlayerCharacter || !IsValid(Source))
	{
		return;
	}

	RefreshInputAbilitySystem();
	if (!InputAbilitySystem.IsValid()) { return; }
	const TWeakObjectPtr<AProject_JPlayerCharacter> InputAvatar = BoundPlayerCharacter;
	const TWeakObjectPtr<UProject_JAbilitySystemComponent> DispatchASC = InputAbilitySystem;
	// Only a transition inside an already predicted activation can have a
	// second transport opportunity. Starts and idle input use reliable GAS.
	using FTimedInput = UProject_JGameplayAbility_Melee::FTimedInput;
	const auto* Previous = !InputAvatar->HasAuthority()
		? Cast<UProject_JGameplayAbility_Melee>(DispatchASC->GetAnimatingAbility()) : nullptr;
	const FTimedInput Before = Previous ? Previous->GetTimedInput() : FTimedInput{};
	const double InputTimestamp = GetSynchronizedInputTimestamp();
	bool bConsumeRawInput = false;
	const FGameplayTag DispatchTag = ResolveDispatchInputTag(InputTag, InputTimestamp, bConsumeRawInput);
	UE_LOG(LogProjectJCombatInput, Verbose, TEXT("Local press %s -> %s source %s"),
		*InputTag.ToString(), *DispatchTag.ToString(), *Before.Node.ToString());
	if (DispatchTag.IsValid())
	{
		// Capture ground aim generically for any skill whose AttackDefinition uses LockedCameraCenter
		// (works for any class, button, chord, or ground/air state without hardcoding attack tags).
		auto TryCaptureLockedGroundAim = [this](FGameplayTag Tag)
		{
			if (!Tag.IsValid() || !BoundPlayerCharacter || !BoundPlayerCharacter->IsCombatModeActive()) { return; }
			auto* Hit = BoundPlayerCharacter->GetCombatHitValidationComponent();
			if (!Hit) { return; }
			const auto* ASC = BoundPlayerCharacter->GetAbilitySystemComponent();
			const auto* ActiveCombo = ASC ? Cast<UProject_JGameplayAbility_Melee>(ASC->GetAnimatingAbility()) : nullptr;
			const auto* Style = (ActiveCombo && ActiveCombo->IsActive())
				? ActiveCombo->GetExecutingCombatStyle() : BoundPlayerCharacter->GetCombatStyleDefinition();
			const auto* ComboDef = (Style && Style->bUsesCombo) ? Style->ComboDefinition.Get() : nullptr;
			if (!ComboDef) { return; }
			const FGameplayTagContainer OwnerTags = GetOwnerGameplayTags();
			const UProject_JAttackDefinition* TargetAttack = nullptr;
			if (ActiveCombo && ActiveCombo->IsActive())
			{
				TargetAttack = ActiveCombo->FindTransitionAttackDefinition(Tag);
			}
			else if (const FProject_JComboNode* StartNode = ComboDef->FindStartNode(Tag, OwnerTags))
			{
				TargetAttack = StartNode->AttackDefinition.Get();
			}
			if (TargetAttack && TargetAttack->GroundStrike.Placement == EProject_JCombatGroundPlacement::LockedCameraCenter)
			{
				Hit->CaptureGroundAim(*TargetAttack);
			}
		};
		TryCaptureLockedGroundAim(DispatchTag);
		if (!bConsumeRawInput && !DispatchTag.MatchesTagExact(InputTag))
		{
			TryCaptureLockedGroundAim(InputTag);
		}

		// Capture aliases before dispatch: activation may synchronously change equipment/style.
		FGameplayTagContainer& Tags = ActiveDispatchTags.FindOrAdd({InputTag, FObjectKey(Source), Receipt});
		Tags.AddTag(DispatchTag);
		if (!bConsumeRawInput) Tags.AddTag(InputTag);
		DispatchInputTag(DispatchTag);
		if (!InputAvatar.IsValid() || InputAvatar->IsActorBeingDestroyed() || BoundPlayerCharacter != InputAvatar.Get()
			|| !DispatchASC.IsValid() || InputAbilitySystem != DispatchASC || DispatchASC->GetAvatarActor() != InputAvatar.Get()) { return; }
		if (!bConsumeRawInput && !DispatchTag.MatchesTagExact(InputTag))
		{
			DispatchInputTag(InputTag);
		}
	}

	if (InputAvatar.IsValid() && BoundPlayerCharacter == InputAvatar.Get() && !InputAvatar->IsActorBeingDestroyed()
		&& InputAbilitySystem == DispatchASC && DispatchASC.IsValid() && DispatchASC->GetAvatarActor() == InputAvatar.Get()
		&& !InputAvatar->HasAuthority())
	{
		// Send raw input rather than the resolved result. The server replays the
		// same command table, so a client cannot claim an arbitrary command tag.
		if (auto* ASC = InputAbilitySystem.Get())
		{
			const uint32 Sequence = ++LocalInputSequence;
			ASC->ServerSendCombatInputEvent(BoundPlayerCharacter, InputTag, InputTimestamp, Sequence);
			if (Before.Key <= 0 || PendingInputCopy.IsValid() || !GetWorld()) return;
			const auto* Combo = Cast<UProject_JGameplayAbility_Melee>(ASC->GetAnimatingAbility());
			if (!Combo || Combo != Previous) return;
			const FTimedInput After = Combo->GetTimedInput();
			if (!After.AcceptedAfter(Before)) return;

			// A direct press inside an open window has no later consume callback.
			// Copy either type of accepted follow-up in the next network frame,
			// in a different packet from the original. One pending copy at most.
			const FGameplayTag Target = Before.Node == After.Node ? After.Reservation : After.Node;
			PendingInputCopy = GetWorld()->OnPostTickDispatch().AddUObject(this,
				&ThisClass::SendInputCopy, FInputCopy{InputTag, Before.Node, Target, InputTimestamp, Sequence, Before.Key});
		}
	}
}

void UProject_JSkillInputExecutionComponent::SendInputCopy(FInputCopy Copy)
{
	// Rebinding the avatar, replacing its ASC, or retiring input removes the hook.
	ClearPendingInputCopy();
	auto* ASC = InputAbilitySystem.Get();
	if (bEnding || !IsValid(BoundPlayerCharacter) || BoundPlayerCharacter->IsActorBeingDestroyed() ||
		!BoundPlayerCharacter->IsLocallyControlled() || BoundPlayerCharacter->HasAuthority() ||
		!ASC || ASC->GetAvatarActor() != BoundPlayerCharacter) return;
	const auto* Active = Cast<UProject_JGameplayAbility_Melee>(ASC->GetAnimatingAbility());
	if (!Active) return;
	const auto Live = Active->GetTimedInput();
	if (Live.Key != Copy.ActivationKey || (Live.Node != Copy.Target &&
		(Live.Node != Copy.SourceNode || Live.Reservation != Copy.Target))) return;
	ASC->ServerRepeatCombatTransition(BoundPlayerCharacter, Copy.Raw, Copy.Timestamp, Copy.Sequence, Copy.SourceNode, Copy.ActivationKey);
}

void UProject_JSkillInputExecutionComponent::ReceiveAuthorityCombatInput(const FGameplayTag InputTag, const double ClientTimestamp, const uint32 InputSequence,
	const FGameplayTag SourceNode, const int16 ActivationKey)
{
	// This RPC carries raw player intent only. Montage events and resolved Command
	// aliases must originate on the server, never from a client-supplied event tag.
	static const FGameplayTag InputRoot = FGameplayTag::RequestGameplayTag(FName(TEXT("InputTag")));
	const uint32 SequenceDelta = InputSequence - LastServerInputSequence;
	if (bEnding || IsBeingDestroyed() || !InputTag.MatchesTag(InputRoot) || InputTag.MatchesTagExact(InputRoot) ||
		!IsValid(BoundPlayerCharacter) || BoundPlayerCharacter->IsActorBeingDestroyed() || !BoundPlayerCharacter->HasAuthority() || SequenceDelta == 0 || SequenceDelta >= 0x80000000u)
	{
		return;
	}
	RefreshInputAbilitySystem();
	if (!InputAbilitySystem.IsValid()) { return; }
	const TWeakObjectPtr<AProject_JPlayerCharacter> InputAvatar = BoundPlayerCharacter;
	const TWeakObjectPtr<UProject_JAbilitySystemComponent> DispatchASC = InputAbilitySystem;

	const double ServerNow = GetSynchronizedInputTimestamp();
	if (SourceNode.IsValid())
	{
		// An unordered copy can only fill the very next gap in a live ability.
		// A reordered copy must not replace an earlier press or alter command history.
		const auto* Combo = Cast<UProject_JGameplayAbility_Melee>(DispatchASC->GetAnimatingAbility());
		if (SequenceDelta != 1 || !Combo || !Combo->OwnsInputSource(SourceNode, ActivationKey)
			|| !FMath::IsFinite(ClientTimestamp) || ClientTimestamp < ServerNow - MaxAcceptedInputAge || ClientTimestamp > ServerNow + .05)
		{
			return;
		}
	}
	if (ServerNow - ServerRateWindowStart >= 1.0)
	{
		ServerRateWindowStart = ServerNow;
		ServerInputsInRateWindow = 0;
	}
	if (++ServerInputsInRateWindow > MaxServerInputsPerSecond)
	{
		return;
	}
	LastServerInputSequence = InputSequence;
	if (SourceNode.IsValid())
	{
		UE_LOG(LogProjectJCombatInput, Verbose, TEXT("Combat input gap filled on %s at sequence %u"), *SourceNode.ToString(), InputSequence);
	}

	const double Timestamp = FMath::IsFinite(ClientTimestamp)
		? FMath::Clamp(ClientTimestamp, ServerNow - MaxAcceptedInputAge, ServerNow + 0.05)
		: ServerNow;
	bool bConsumeRawInput = false;
	const FGameplayTag DispatchTag = ResolveDispatchInputTag(InputTag, Timestamp, bConsumeRawInput);
	if (DispatchTag.IsValid())
	{
		DispatchInputTag(DispatchTag, false);
		if (!InputAvatar.IsValid() || InputAvatar->IsActorBeingDestroyed() || BoundPlayerCharacter != InputAvatar.Get()
			|| !DispatchASC.IsValid() || InputAbilitySystem != DispatchASC || DispatchASC->GetAvatarActor() != InputAvatar.Get()) { return; }
		if (!bConsumeRawInput && !DispatchTag.MatchesTagExact(InputTag))
		{
			DispatchInputTag(InputTag, false);
		}
	}
}

void UProject_JSkillInputExecutionComponent::ClearCommandInputHistory()
{
	CommandInputHistory.Reset();
	LastInputTimestampSeconds = -1.0;
}

FGameplayTag UProject_JSkillInputExecutionComponent::ResolveDispatchInputTag(
	const FGameplayTag RawInputTag,
	const double TimestampSeconds,
	bool& bOutConsumeRawInput)
{
	bOutConsumeRawInput = false;
	const auto* ASC = BoundPlayerCharacter ? BoundPlayerCharacter->GetAbilitySystemComponent() : nullptr;
	const auto* Combo = ASC ? Cast<UProject_JGameplayAbility_Melee>(ASC->GetAnimatingAbility()) : nullptr;
	const UProject_JCombatStyleDefinition* CombatStyle = Combo && Combo->IsActive()
		? Combo->GetExecutingCombatStyle() : (BoundPlayerCharacter ? BoundPlayerCharacter->GetCombatStyleDefinition() : nullptr);
	const UProject_JCombatCommandSet* CommandSet = CombatStyle ? CombatStyle->CommandSet.Get() : nullptr;
	if (LastCommandSet.Get() != CommandSet)
	{
		ClearCommandInputHistory();
		LastCommandSet = CommandSet;
	}
	if (!CommandSet || CommandSet->Commands.IsEmpty())
	{
		return RawInputTag;
	}

	RecordRawInput(RawInputTag, TimestampSeconds, CommandSet);
	const FProject_JCombatCommandDefinition* MatchingCommand = CommandSet->FindBestMatch(CommandInputHistory, GetOwnerGameplayTags());
	if (!MatchingCommand)
	{
		return RawInputTag;
	}

	bOutConsumeRawInput = MatchingCommand->bConsumeMatchedInput;
	if (MatchingCommand->bClearHistoryOnMatch)
	{
		ClearCommandInputHistory();
	}

	return MatchingCommand->ResultInputTag;
}

void UProject_JSkillInputExecutionComponent::DispatchInputTag(const FGameplayTag InputTag, const bool bAllowAbilityActivation)
{
	if (bEnding || IsBeingDestroyed() || !InputTag.IsValid() || !IsValid(BoundPlayerCharacter) || BoundPlayerCharacter->IsActorBeingDestroyed())
	{
		return;
	}

	const TWeakObjectPtr<AProject_JPlayerCharacter> InputAvatar = BoundPlayerCharacter;
	const TWeakObjectPtr<UAbilitySystemComponent> ASC = BoundPlayerCharacter->GetAbilitySystemComponent();
	if (!ASC.IsValid() || ASC->GetAvatarActor() != InputAvatar.Get()) { return; }
	if (bAllowAbilityActivation && !ShouldRouteInputToActiveComboOnly(InputTag))
	{
		if (UProject_JAbilitySystemComponent* ProjectJASC = Cast<UProject_JAbilitySystemComponent>(ASC.Get()))
		{
			ProjectJASC->AbilityInputTagPressed(InputTag);
		}
	}
	// Activation callbacks may destroy/rebind the receiver or replace the ASC avatar.
	if (!InputAvatar.IsValid() || InputAvatar->IsActorBeingDestroyed() || BoundPlayerCharacter != InputAvatar.Get()
		|| !ASC.IsValid() || ASC->GetAvatarActor() != InputAvatar.Get()) { return; }

	FGameplayEventData Payload;
	Payload.EventTag = InputTag;
	Payload.Instigator = InputAvatar.Get();
	Payload.Target = InputAvatar.Get();
	UAbilitySystemBlueprintLibrary::SendGameplayEventToActor(InputAvatar.Get(), InputTag, Payload);
}

bool UProject_JSkillInputExecutionComponent::ShouldRouteInputToActiveComboOnly(const FGameplayTag InputTag) const
{
	if (!BoundPlayerCharacter || !InputTag.IsValid())
	{
		return false;
	}

	const UAbilitySystemComponent* ASC = BoundPlayerCharacter->GetAbilitySystemComponent();
	if (!ASC || !ASC->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Attacking))
	{
		return false;
	}
	if (const auto* Combo = Cast<UProject_JGameplayAbility_Melee>(ASC->GetAnimatingAbility()))
	{
		return Combo->AcceptsComboInput(InputTag);
	}

	const UProject_JCombatStyleDefinition* CombatStyle = BoundPlayerCharacter->GetCombatStyleDefinition();
	const UProject_JComboDefinition* ComboDefinition = CombatStyle && CombatStyle->bUsesCombo ? CombatStyle->ComboDefinition.Get() : nullptr;
	if (!ComboDefinition)
	{
		return false;
	}

	FGameplayTagContainer ComboInputTags;
	ComboDefinition->GetReferencedInputTags(ComboInputTags);
	return ComboInputTags.HasTagExact(InputTag);
}

double UProject_JSkillInputExecutionComponent::GetSynchronizedInputTimestamp() const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return 0.0;
	}

	if (const AGameStateBase* GameState = World->GetGameState())
	{
		return GameState->GetServerWorldTimeSeconds();
	}

	return World->GetTimeSeconds();
}

void UProject_JSkillInputExecutionComponent::RecordRawInput(
	const FGameplayTag RawInputTag,
	double TimestampSeconds,
	const UProject_JCombatCommandSet* CommandSet)
{
	if (!FMath::IsFinite(TimestampSeconds))
	{
		TimestampSeconds = GetSynchronizedInputTimestamp();
	}

	// A new weapon/state or out-of-order packet must not complete an old command.
	if (LastInputTimestampSeconds >= 0.0 && TimestampSeconds + KINDA_SMALL_NUMBER < LastInputTimestampSeconds)
	{
		ClearCommandInputHistory();
	}
	LastInputTimestampSeconds = TimestampSeconds;

	FProject_JCombatCommandInputEntry& Entry = CommandInputHistory.AddDefaulted_GetRef();
	Entry.InputTag = RawInputTag;
	Entry.TimestampSeconds = TimestampSeconds;

	const int32 HistoryLimit = FMath::Clamp(FMath::Max(MaximumCommandHistoryEntries, CommandSet->GetMaximumInputCount()), 1, UProject_JCombatCommandSet::MaxSupportedInputCount);
	if (CommandInputHistory.Num() > HistoryLimit)
	{
		CommandInputHistory.RemoveAt(0, CommandInputHistory.Num() - HistoryLimit, EAllowShrinking::No);
	}
}

FGameplayTagContainer UProject_JSkillInputExecutionComponent::GetOwnerGameplayTags() const
{
	const auto* Player = BoundPlayerCharacter.Get();
	return Project_J::Combat::ReadInputOwnerTags(Player ? Player->GetAbilitySystemComponent() : nullptr, Player);
}

void UProject_JSkillInputExecutionComponent::HandleInputTagReleased(FGameplayTag InputTag)
{
	ReleaseInputTagSource(InputTag, this, 0, true);
}

void UProject_JSkillInputExecutionComponent::HandleInputTagReleasedFromSource(FGameplayTag InputTag, const UObject* Source, uint64 Receipt)
{
	ReleaseInputTagSource(InputTag, Source, Receipt, false);
}

bool UProject_JSkillInputExecutionComponent::IsDispatchTagHeld(FGameplayTag Tag) const
{
	for (const auto& Entry : ActiveDispatchTags) if (Entry.Value.HasTagExact(Tag)) return true;
	return false;
}

void UProject_JSkillInputExecutionComponent::ReleaseInputTagSource(FGameplayTag InputTag, const UObject* Source, uint64 Receipt, bool bLegacyFallback)
{
	if (bEnding || IsBeingDestroyed() || !InputTag.IsValid()) return;
	RefreshInputAbilitySystem();
	FGameplayTagContainer ReleasedTags;
	const bool bHadSource = ActiveDispatchTags.RemoveAndCopyValue({InputTag, FObjectKey(Source), Receipt}, ReleasedTags);
	if (!bHadSource && !bLegacyFallback) return;
	if (bLegacyFallback) ReleasedTags.AddTag(InputTag); // Direct GAS facade compatibility.
	const TStrongObjectPtr<UProject_JAbilitySystemComponent> ASC(InputAbilitySystem.Get());
	const TWeakObjectPtr<AProject_JPlayerCharacter> Avatar(BoundPlayerCharacter);
	if (ASC.IsValid())
	{
		for (const FGameplayTag& Tag : ReleasedTags)
		{
			if (!Avatar.IsValid() || ASC->GetAvatarActor() != Avatar.Get()) break;
			if (InputAbilitySystem.Get() != ASC.Get() || !IsDispatchTagHeld(Tag)) ASC->AbilityInputTagReleased(Tag);
		}
	}
}
