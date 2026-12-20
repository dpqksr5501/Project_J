#include "Combat/Project_JGameplayAbility_Melee.h"
#include "Movement/Project_JMoverPawn.h"
#include "Abilities/Tasks/AbilityTask_PlayMontageAndWait.h"
#include "Abilities/Tasks/AbilityTask_WaitGameplayEvent.h"
#include "AbilitySystemComponent.h"
#include "Project_JAbilitySystemComponent.h"
#include "Animation/ActiveMontageInstanceScope.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Combat/Project_JComboDefinition.h"
#include "Combat/Project_JCombatInputTags.h"
#include "Combat/Project_JCombatStyleDefinition.h"
#include "Combat/Project_JAttackDefinition.h"
#include "GameFramework/Character.h"
#include "Movement/Project_JMovementQueries.h"
#include "Movement/Project_JMoverComponent.h"
#include "MoverDataModelTypes.h"
#include "GameFramework/PlayerController.h"
#include "Project_JGameplayTags.h"
#include "Project_JPlayerCharacter.h"
#include "Combat/Project_JServerSideRewindComponent.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Components/Project_JCombatPresentationComponent.h"
#include "Components/Project_JEquipmentRuntimeComponent.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJCombatCombo, Log, All);

namespace
{
TAutoConsoleVariable<int32> CVarProjectJCombatComboDebug(
	TEXT("Project_J.Combat.ComboDebug"),
	0,
	TEXT("Logs combo input, selected nodes, and montage playback. 0: off, 1: on."),
	ECVF_Default);

bool IsComboDebugEnabled()
{
	return CVarProjectJCombatComboDebug.GetValueOnGameThread() != 0;
}
}

UProject_JGameplayAbility_Melee::UProject_JGameplayAbility_Melee()
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;

	FGameplayTagContainer AssetTags;
	AssetTags.AddTag(FProject_JGameplayTags::Get().State_Attacking);
	SetAssetTags(AssetTags);

	ActivationOwnedTags.AddTag(FProject_JGameplayTags::Get().State_Attacking);

	// Weapon combo inputs may be bound at all times, but a weapon attack is only
	// valid after the persistent combat-mode effect has armed the character.
	// This keeps input routing generic across jobs without allowing an equipped
	// weapon's GA to fire while the character is sheathed/non-combat.
	ActivationRequiredTags.AddTag(FProject_JGameplayTags::Get().State_CombatMode);
	ActivationBlockedTags.AddTag(FProject_JGameplayTags::Get().State_Dead);
}

bool UProject_JGameplayAbility_Melee::RequiresEquippedWeapon(const FGameplayAbilityActorInfo* ActorInfo) const
{
	const auto* Player = ActorInfo ? Cast<AProject_JPlayerCharacter>(ActorInfo->AvatarActor.Get()) : nullptr;
	const auto* Style = Player ? Player->GetCombatStyleDefinition() : nullptr;
	// Preserve legacy armed-weapon requirement unless the active style explicitly opts out (e.g. unarmed/caster).
	return !Style || Style->bRequiresWeaponAnimation;
}

bool UProject_JGameplayAbility_Melee::CanExecuteAttackNode(
	const UProject_JAttackDefinition& AttackDefinition, const FGameplayTagContainer& OwnerTags,
	UAbilitySystemComponent* ASC, float AbilityLevel, bool bPredictedReservation)
{
	// An owner can receive the cost or shared lockout of its own reserved
	// strike before the local montage ticks through the opening. Price the
	// reservation once locally. Authority always checks again before commit.
	const bool bCheckSpend = !bPredictedReservation || !ASC || ASC->IsOwnerActorAuthoritative();
	if (!OwnerTags.HasAll(AttackDefinition.RequiredOwnerTags)
		|| OwnerTags.HasAny(AttackDefinition.BlockedOwnerTags)
		|| (bCheckSpend && OwnerTags.HasAny(AttackDefinition.CooldownBlockedTags)))
	{
		return false;
	}
	if (!AttackDefinition.UseOrigin.IsNone() || AttackDefinition.HasAuthoredTravel())
	{
		auto* Avatar = ASC ? ASC->GetAvatarActor() : nullptr;
		const auto* Hit = Avatar ? Avatar->FindComponentByClass<UProject_JCombatHitValidationComponent>() : nullptr;
		if (!Hit || (!AttackDefinition.UseOrigin.IsNone() && !Hit->CanUseComboOrigin(AttackDefinition)) ||
			(AttackDefinition.HasAuthoredTravel() && !Hit->CanStartTravel(AttackDefinition))) return false;
	}
	if (bCheckSpend && AttackDefinition.NodeCostEffect)
	{
		const UGameplayEffect* CostGE = AttackDefinition.NodeCostEffect->GetDefaultObject<UGameplayEffect>();
		if (!ASC || !CostGE || !ASC->CanApplyAttributeModifiers(CostGE, FMath::Max(1.0f, AbilityLevel), ASC->MakeEffectContext()))
		{
			return false;
		}
	}
	return true;
}

bool UProject_JGameplayAbility_Melee::CanActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayTagContainer* SourceTags, const FGameplayTagContainer* TargetTags, FGameplayTagContainer* OptionalRelevantTags) const
{
	// Class and equipment grants may coexist. A single combo owns the shared montage,
	// hit window and presentation; subsequent inputs go to that active combo's event tasks.
	// Enforce this natively so existing Blueprint tag overrides cannot bypass the contract.
	if (RequiresEquippedWeapon(ActorInfo))
	{
		const auto* Avatar = ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr;
		const auto* Equipment = Avatar ? Avatar->FindComponentByClass<UProject_JEquipmentRuntimeComponent>() : nullptr;
		if (!Equipment || Equipment->GetWeaponRevision() == 0) { return false; }
	}
	if (bEndingAttack || (ActorInfo && ActorInfo->AbilitySystemComponent.IsValid()
		&& (ActorInfo->AbilitySystemComponent->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Dead) ||
			ActorInfo->AbilitySystemComponent->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Attacking) ||
			ActorInfo->AbilitySystemComponent->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Dodging))))
	{
		return false;
	}
	return Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags, OptionalRelevantTags);
}

bool UProject_JGameplayAbility_Melee::AllowsDodgeCancel() const
{
	if (!IsActive() || bEndingAttack || !ActiveComboDefinition || !ActiveComboDefinition->bUseTimedTransitions) { return true; }
	const auto* Node = GetCurrentComboNode();
	if (!Node || Node->DodgeUnlock == 0.f) { return true; }
	const auto* Instance = GetComboInstance();
	return Node->DodgeUnlock > 0.f && Instance && Instance->GetPosition() >= Node->DodgeUnlock;
}

bool UProject_JGameplayAbility_Melee::AllowsLocomotionJump() const
{
	return IsActive() && !bEndingAttack && ActiveAttackDefinition && ActiveAttackDefinition->bAllowJumpDuringAction &&
		ActiveAttackDefinition->MovementPolicy == EProject_JAttackMovementPolicy::InPlace;
}

bool UProject_JGameplayAbility_Melee::LocksFacingDuringSwing() const
{
	return IsActive() && ActiveAttackDefinition && !ActiveAttackDefinition->bUseLocomotionFacing
		&& ActiveGameplayStyle && ActiveGameplayStyle->bLockFacingDuringSwing;
}

void UProject_JGameplayAbility_Melee::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	AActor* Avatar = GetAvatarActorFromActorInfo();
	bAttackRequiresWeapon = RequiresEquippedWeapon(ActorInfo);
	AttackEquipment = Avatar ? Avatar->FindComponentByClass<UProject_JEquipmentRuntimeComponent>() : nullptr;
	AttackWeaponRevision = AttackEquipment.IsValid() ? AttackEquipment->GetWeaponRevision() : 0;
	if (!HasActiveWeapon())
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}
	if (bAttackRequiresWeapon && AttackEquipment.IsValid())
	{
		WeaponRevokedHandle = AttackEquipment->OnWeaponRevoked().AddUObject(this, &ThisClass::OnWeaponRevoked);
	}

	ActiveComboDefinition = nullptr;
	ActiveAttackDefinition = nullptr;
	ActiveGameplayStyle = nullptr;
	ActivationConfigurationRevision = 0;
	bCancelOnGameplayStyleChange = false;
	if (AProject_JPlayerCharacter* PlayerCharacter = Cast<AProject_JPlayerCharacter>(GetAvatarActorFromActorInfo()))
	{
		PlayerCharacter->FinishLanding(true);
		const auto& Configuration = PlayerCharacter->GetCombatConfiguration();
		ActiveGameplayStyle = Configuration.GameplayStyle;
		ActivationConfigurationRevision = Configuration.Revision;
		bCancelOnGameplayStyleChange = ActiveGameplayStyle &&
			ActiveGameplayStyle->ExecutionChangePolicy == EProject_JCombatExecutionChangePolicy::CancelOnGameplayStyleChange;
		if (ActiveGameplayStyle && ActiveGameplayStyle->bUsesCombo)
		{
			ActiveComboDefinition = ActiveGameplayStyle->ComboDefinition;
		}
	}

	if (!ActiveComboDefinition || ActiveComboDefinition->Nodes.IsEmpty())
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}
	if (IsComboDebugEnabled())
	{
		UE_LOG(LogProjectJCombatCombo, Log, TEXT("Activate Owner=%s Combo=%s Trigger=%s"),
			*GetNameSafe(GetAvatarActorFromActorInfo()),
			*GetNameSafe(ActiveComboDefinition),
			TriggerEventData ? *TriggerEventData->EventTag.ToString() : TEXT("None"));
	}

	CurrentComboNodeTag = FGameplayTag();
	ResetComboWindows();
	HitActorsThisSwing.Reset();
	UnbindComboInputEvents();
	ComboEventTasks.Reset();

	BindComboInputEvents();
	if (MeleeHitEventTag.IsValid())
	{
		UAbilityTask_WaitGameplayEvent* HitTask = UAbilityTask_WaitGameplayEvent::WaitGameplayEvent(this, MeleeHitEventTag);
		if (HitTask)
		{
			HitTask->EventReceived.AddDynamic(this, &UProject_JGameplayAbility_Melee::OnMeleeHitReceived);
			HitTask->ReadyForActivation();
			ComboEventTasks.Add(HitTask);
		}
	}
	if (TriggerEventData && TriggerEventData->EventTag.IsValid())
	{
		OnComboInputReceived(*TriggerEventData);
	}
}

void UProject_JGameplayAbility_Melee::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	// Montage cancellation and Blueprint end hooks may re-enter this override. The
	// base class guard runs too late to protect our shared hit/presentation cleanup.
	if (!IsActive() || bEndingAttack) { return; }
	TGuardValue<bool> EndingGuard(bEndingAttack, true);
	UnbindComboInputEvents();
	ResetComboWindows();
	if (AttackEquipment.IsValid()) { AttackEquipment->OnWeaponRevoked().Remove(WeaponRevokedHandle); }
	WeaponRevokedHandle.Reset();
	AttackEquipment.Reset();
	AttackWeaponRevision = 0;
	if (IsComboDebugEnabled())
	{
		UE_LOG(LogProjectJCombatCombo, Log, TEXT("End Owner=%s Ability=%s Cancelled=%d"),
			*GetNameSafe(GetAvatarActorFromActorInfo()), *GetName(), bWasCancelled);
	}
	EndPassage();
	ReleaseNodeDefense();
	RestoreAttackMovementMode(bWasCancelled);
	if (AActor* AvatarActor = GetAvatarActorFromActorInfo())
	{
		if (UProject_JCombatPresentationComponent* Presentation = AvatarActor->FindComponentByClass<UProject_JCombatPresentationComponent>())
		{
			Presentation->EndAttackPresentation();
		}
		if (UProject_JCombatHitValidationComponent* HitValidation = AvatarActor->FindComponentByClass<UProject_JCombatHitValidationComponent>())
		{
			HitValidation->EndAttack();
		}
	}
	if (auto* ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr;
		bWasCancelled && ASC && ASC->GetAnimatingAbility() == this && ASC->GetCurrentMontage() == ActiveComboMontage)
	{
		// Revoked attacks must not retain root motion during a montage blend-out.
		ASC->CurrentMontageStop(0.0f);
	}
	ComboEventTasks.Reset();
	ActiveComboDefinition = nullptr;
	ActiveAttackDefinition = nullptr;
	ActiveComboMontage = nullptr;
	ActiveComboMontageInstanceID = INDEX_NONE;
	ActiveGameplayStyle = nullptr;
	ActivationConfigurationRevision = 0;
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
	MontageTask = nullptr;
}

bool UProject_JGameplayAbility_Melee::HasActiveWeapon() const
{
	return !bAttackRequiresWeapon || (AttackWeaponRevision != 0 && AttackEquipment.IsValid()
		&& AttackEquipment->GetWeaponRevision() == AttackWeaponRevision);
}

void UProject_JGameplayAbility_Melee::OnWeaponRevoked()
{
	// End directly: equipment validity is a hard lifetime boundary, including
	// class-granted abilities and locally predicted instances on replication removal.
	EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, true);
}

void UProject_JGameplayAbility_Melee::EndPassage()
{
	if (UCapsuleComponent* Body = PassageBody.Get())
		for (const auto& Pawn : PassageActors)
			if (Pawn.IsValid()) Body->IgnoreActorWhenMoving(Pawn.Get(), false);
	PassageBody.Reset();
	PassageActors.Reset();
}

void UProject_JGameplayAbility_Melee::BeginPassage(const UProject_JAttackDefinition& Attack, const FQuat& Facing, float Distance)
{
	if (Attack.PassageEndCm.IsNearlyZero()) return;
	AActor* Owner = GetAvatarActorFromActorInfo();
	auto* Body = Owner ? Cast<UCapsuleComponent>(Owner->GetRootComponent()) : nullptr;
	if (!Body || !Owner->GetWorld()) return;

	// Only the moving capsule ignores crossed bodies. Melee queries, terrain,
	// mounts with large hulls and actors at the intended landing stay solid.
	const FVector Start = Body->GetComponentLocation();
	const auto WorldPoint = [Facing,Start](const FVector2D& XY)
	{
		return Start + Facing.RotateVector(FVector(XY.X, XY.Y, 0.));
	};
	const FVector End = WorldPoint(Attack.HasAuthoredTravel() ? Attack.PassageEndCm.GetSafeNormal() * Distance : Attack.PassageEndCm);
	const FVector Corner = WorldPoint(Attack.PassageCornerCm);
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(CombatPassage), false, Owner);
	const auto Sweep = [&](const FVector& From, const FVector& To)
	{
		TArray<FHitResult> Hits;
		Owner->GetWorld()->SweepMultiByObjectType(Hits, From, To, FQuat::Identity,
			FCollisionObjectQueryParams(ECC_Pawn), Body->GetCollisionShape(12.f), Params);
		for (const auto& Hit : Hits)
		{
			if (PassageActors.Num() >= 32) break;
			APawn* Pawn = Cast<APawn>(Hit.GetActor());
			const auto* Hull = Pawn ? Cast<UCapsuleComponent>(Pawn->GetRootComponent()) : nullptr;
			if (!Hull || Hull != Hit.GetComponent() || Hull->GetScaledCapsuleRadius() > 85.f ||
				Body->GetMoveIgnoreActors().Contains(Pawn) ||
				FVector::DistSquared2D(End, Hull->GetComponentLocation()) <
					FMath::Square(Body->GetScaledCapsuleRadius() + Hull->GetScaledCapsuleRadius() + 10.f)) continue;
			Body->IgnoreActorWhenMoving(Pawn, true);
			PassageActors.Add(Pawn);
		}
	};
	PassageBody = Body;
	if (!Attack.PassageCornerCm.IsNearlyZero()) Sweep(Start, Corner);
	Sweep(Corner, End);
}

void UProject_JGameplayAbility_Melee::ApplyAttackMovementPolicy(const UProject_JAttackDefinition& AttackDefinition)
{
 AActor* Avatar=GetAvatarActorFromActorInfo();
 if (!AttackDefinition.bUseFlyingMovementModeForRootMotion || AttackDefinition.MovementPolicy==EProject_JAttackMovementPolicy::InPlace) return;
 RootMotionEndMovementPolicy=AttackDefinition.RootMotionEndMovementPolicy;
 if (bRootMotionForcedFlying || !Avatar) return;
 const auto Physical=Project_J::Movement::ReadPhysicalFrame(Avatar);
 if (!Physical.bValid || Physical.Mode==MOVE_Flying) return;
 if (Project_J::Movement::SetMovementMode(Avatar,MOVE_Flying))
 {
  RootMotionMovementOwner=Avatar;
  bRootMotionForcedFlying=true;
 }
}

void UProject_JGameplayAbility_Melee::RestoreAttackMovementMode(const bool bWasCancelled)
{
 if (!bRootMotionForcedFlying) return;
 if (AActor* Avatar=RootMotionMovementOwner.Get())
 {
  if (bWasCancelled || RootMotionEndMovementPolicy==EProject_JRootMotionEndMovementPolicy::Fall)
   Project_J::Movement::SetMovementMode(Avatar,MOVE_Falling);
  else if (RootMotionEndMovementPolicy==EProject_JRootMotionEndMovementPolicy::Land)
   Project_J::Movement::SetMovementMode(Avatar,MOVE_Walking);
 }
 RootMotionMovementOwner.Reset();
 RootMotionEndMovementPolicy=EProject_JRootMotionEndMovementPolicy::Land;
 bRootMotionForcedFlying=false;
}

void UProject_JGameplayAbility_Melee::OnComboInputReceived(FGameplayEventData Payload)
{
	ReconcileCombatConfiguration();
	if (!IsActive() || bEndingAttack || bCommittingNode || !ActiveComboDefinition) { return; }
	if (IsComboDebugEnabled())
	{
		UE_LOG(LogProjectJCombatCombo, Log, TEXT("Input Received CurrentNode=%s Input=%s WindowOpen=%d"),
			*CurrentComboNodeTag.ToString(),
			*Payload.EventTag.ToString(),
			bIsComboWindowOpen ? 1 : 0);
	}

	if (!CurrentComboNodeTag.IsValid())
	{
		if (const FProject_JComboNode* StartNode = ActiveComboDefinition->FindStartNode(Payload.EventTag, GetOwnerGameplayTags()))
		{
			if (IsComboDebugEnabled())
			{
				UE_LOG(LogProjectJCombatCombo, Log, TEXT("Start Node Selected Node=%s"), *StartNode->NodeTag.ToString());
			}
			StartComboNode(*StartNode);
		}
		else
		{
			if (IsComboDebugEnabled())
			{
				UE_LOG(LogProjectJCombatCombo, Warning, TEXT("No Start Node for Input=%s"), *Payload.EventTag.ToString());
			}
			// Initial activation waits for its first input event. A rejected event
			// has no montage completion to retire the activation or attacking tag.
			EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, true);
		}
		return;
	}

	TryQueueOrConsumeComboInput(Payload.EventTag);
}

void UProject_JGameplayAbility_Melee::OnComboWindowOpened(FGameplayEventData Payload)
{
	// Native notifies identify the exact ability whose lease they own. Preserve
	// the legacy event path for explicitly authored external gameplay events.
	if (Payload.OptionalObject)
	{
		if (Payload.OptionalObject != this) { return; }
		bIsComboWindowOpen = !ComboWindows.IsEmpty();
		if (!bIsComboWindowOpen) { return; }
	}
	else
	{
	if (Payload.EventMagnitude <= 0.0f)
	{
		bIsComboWindowOpen = false;
		return;
	}

	bIsComboWindowOpen = true;
	}
	if (IsComboDebugEnabled())
	{
		UE_LOG(LogProjectJCombatCombo, Log, TEXT("Combo Window Opened Node=%s Queued=%s"), *CurrentComboNodeTag.ToString(), *QueuedInputTag.ToString());
	}
	ConsumeBufferedInput();
}

const FAnimMontageInstance* UProject_JGameplayAbility_Melee::GetComboInstance() const
{
	const auto* Info = GetCurrentActorInfo();
	auto* Anim = Info ? Info->GetAnimInstance() : nullptr;
	const auto* Instance = Anim && ActiveComboMontageInstanceID != INDEX_NONE
		? Anim->GetMontageInstanceForID(ActiveComboMontageInstanceID) : nullptr;
	return Instance && Instance->Montage == ActiveComboMontage ? Instance : nullptr;
}

UProject_JGameplayAbility_Melee::FTimedInput UProject_JGameplayAbility_Melee::GetTimedInput() const
{
	const int16 Key = CurrentActivationInfo.GetActivationPredictionKey().Current;
	if (!OwnsInputSource(CurrentComboNodeTag, Key)) return {};
	return {CurrentComboNodeTag, QueuedTargetNode, Key};
}

bool UProject_JGameplayAbility_Melee::OwnsInputSource(FGameplayTag Node, int16 ActivationKey) const
{
	return ActivationKey > 0 && Node.IsValid() && IsActive() && !bEndingAttack && !bCommittingNode
		&& ActiveComboDefinition && ActiveComboDefinition->bUseTimedTransitions && CurrentComboNodeTag == Node
		&& CurrentActivationInfo.GetActivationPredictionKey().Current == ActivationKey;
}

void UProject_JGameplayAbility_Melee::ClearBufferedInput()
{
	QueuedInputTag = FGameplayTag();
	QueuedTargetNode = FGameplayTag();
	bHasNextComboQueued = false;
	QueuedOpenPosition = QueuedClosePosition = 0.f;
	QueuedDeadline = 0.;
}

void UProject_JGameplayAbility_Melee::AdvanceBufferedInput(uint64 WindowToken)
{
	if (bHasNextComboQueued && IsComboWindowCurrent(WindowToken)) { ConsumeBufferedInput(); }
}

void UProject_JGameplayAbility_Melee::ConsumeBufferedInput()
{
	if (!bHasNextComboQueued || !bIsComboWindowOpen || !IsActive() || bEndingAttack || !ActiveComboDefinition) { return; }
	if (ActiveComboDefinition->bUseTimedTransitions)
	{
		const auto* Instance = GetComboInstance();
		if (!Instance || Instance->GetPosition() >= QueuedClosePosition || GetWorld()->GetTimeSeconds() > QueuedDeadline)
		{
			ClearBufferedInput();
			return;
		}
		if (Instance->GetPosition() < QueuedOpenPosition) { return; }
	}
	// Clear before calling GAS. A commit may synchronously cancel or start another node.
	const FGameplayTag BufferedInput = QueuedInputTag;
	const FGameplayTag Target = QueuedTargetNode;
	ClearBufferedInput();
	if (Target.IsValid()) TryQueueOrConsumeComboInput(BufferedInput, Target);
}

void UProject_JGameplayAbility_Melee::BindComboInputEvents()
{
	if (!ActiveComboDefinition)
	{
		return;
	}

	UAbilityTask_WaitGameplayEvent* ComboWindowTask = UAbilityTask_WaitGameplayEvent::WaitGameplayEvent(this, FProject_JGameplayTags::Get().Event_Combat_ComboWindow);
	if (ComboWindowTask)
	{
		ComboWindowTask->EventReceived.AddDynamic(this, &UProject_JGameplayAbility_Melee::OnComboWindowOpened);
		ComboWindowTask->ReadyForActivation();
		ComboEventTasks.Add(ComboWindowTask);
	}

	ActiveComboDefinition->GetReferencedInputTags(ComboInputTags);
	UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo();
	if (ASC && !ComboInputTags.IsEmpty())
	{
		ComboInputASC = ASC;
		const uint64 BindingRevision = ComboInputBindingRevision;
		// One subscription for the authored input set, rather than one UObject
		// AbilityTask per input. Keep the previous exact-tag and payload contract.
		ComboInputHandle = ASC->AddGameplayEventTagContainerDelegate(ComboInputTags,
			FGameplayEventTagMulticastDelegate::FDelegate::CreateWeakLambda(this,
			[this, BindingRevision](FGameplayTag EventTag, const FGameplayEventData* Payload)
			{
				// ASC broadcasts a copy. End/re-activation during an earlier callback
				// must not deliver an old subscription to the new activation.
				if (BindingRevision != ComboInputBindingRevision || !IsActive() || bEndingAttack
					|| !ComboInputTags.HasTagExact(EventTag)) { return; }
				FGameplayEventData Event = Payload ? *Payload : FGameplayEventData{};
				Event.EventTag = EventTag;
				OnComboInputReceived(Event);
			}));
	}
}

void UProject_JGameplayAbility_Melee::UnbindComboInputEvents()
{
	++ComboInputBindingRevision;
	if (UAbilitySystemComponent* ASC = ComboInputASC.Get(); ASC && ComboInputHandle.IsValid())
	{ ASC->RemoveGameplayEventTagContainerDelegate(ComboInputTags, ComboInputHandle); }
	ComboInputHandle.Reset();
	ComboInputASC.Reset();
	ComboInputTags.Reset();
}

const FProject_JComboNode* UProject_JGameplayAbility_Melee::GetCurrentComboNode() const
{
	return ActiveComboDefinition ? ActiveComboDefinition->FindNode(CurrentComboNodeTag) : nullptr;
}

FGameplayTagContainer UProject_JGameplayAbility_Melee::GetOwnerGameplayTags() const
{
	return Project_J::Combat::ReadInputOwnerTags(GetAbilitySystemComponentFromActorInfo(),
		Cast<AProject_JPlayerCharacter>(GetAvatarActorFromActorInfo()));
}

bool UProject_JGameplayAbility_Melee::TryQueueOrConsumeComboInput(const FGameplayTag InputTag, FGameplayTag ReservedTarget)
{
	const bool bFromQueue = ReservedTarget.IsValid();
	if (!IsActive() || bEndingAttack || bCommittingNode) { return false; }
	const FProject_JComboNode* CurrentNode = GetCurrentComboNode();
	if (!CurrentNode || !ActiveComboDefinition)
	{
		if (IsComboDebugEnabled())
		{
			UE_LOG(LogProjectJCombatCombo, Warning, TEXT("Cannot Consume Input=%s: no active combo node."), *InputTag.ToString());
		}
		return false;
	}

	const FGameplayTagContainer OwnerTags = GetOwnerGameplayTags();
	const FProject_JComboTransition* Transition = ActiveComboDefinition->FindTransition(*CurrentNode, InputTag, OwnerTags);
	if (!Transition)
	{
		if (IsComboDebugEnabled())
		{
			UE_LOG(LogProjectJCombatCombo, Log, TEXT("No Transition From=%s Input=%s"), *CurrentNode->NodeTag.ToString(), *InputTag.ToString());
		}
		return false;
	}

	const FProject_JComboNode* NextNode = ActiveComboDefinition->FindNode(Transition->TargetNodeTag);
	if (!NextNode || (bFromQueue && ReservedTarget != NextNode->NodeTag) || !NextNode->AttackDefinition || !OwnerTags.HasAll(NextNode->RequiredOwnerTags)
		|| OwnerTags.HasAny(NextNode->BlockedOwnerTags))
	{
		if (IsComboDebugEnabled())
		{
			UE_LOG(LogProjectJCombatCombo, Log, TEXT("Transition Target Unavailable From=%s Target=%s"), *CurrentNode->NodeTag.ToString(), *Transition->TargetNodeTag.ToString());
		}
		return false;
	}
	// Reject transitions blocked by per-node cooldown, resource cost, or owner tags BEFORE buffering,
	// so pressing an unusable skill does not overwrite a valid buffered combo input.
	const bool bPredictedReservation = bFromQueue && CurrentActorInfo && !CurrentActorInfo->IsNetAuthority() && CurrentActorInfo->IsLocallyControlled();
	if (bPredictedReservation && IsComboDebugEnabled() && OwnerTags.HasAny(NextNode->AttackDefinition->CooldownBlockedTags))
	{
		UE_LOG(LogProjectJCombatCombo, Log, TEXT("Owner reservation received lockout before local consume Target=%s"), *NextNode->NodeTag.ToString());
	}
	if (!CanExecuteAttackNode(*NextNode->AttackDefinition, OwnerTags, GetAbilitySystemComponentFromActorInfo(), GetAbilityLevel(), bPredictedReservation))
	{
		if (IsComboDebugEnabled())
		{
			UE_LOG(LogProjectJCombatCombo, Log, TEXT("Transition Blocked (Cooldown/Cost/Tags) From=%s Target=%s"), *CurrentNode->NodeTag.ToString(), *NextNode->NodeTag.ToString());
		}
		return false;
	}

	bool bCanTransition = bIsComboWindowOpen;
	FProject_JComboInterval Interval;
	if (ActiveComboDefinition->bUseTimedTransitions)
	{
		const auto* Instance = GetComboInstance();
		if (!Instance || !Instance->IsPlaying() || !CurrentNode->FindInterval(Instance->GetPosition(), Transition->OpenDelay, Interval)) { return false; }
		const float Position = Instance->GetPosition();
		const float Rate = Instance->GetPlayRate() * ActiveComboMontage->RateScale;
		if (!(Rate > 0.f)) { return false; }
		bCanTransition = bCanTransition && !ComboWindows.IsEmpty() && Position >= Interval.Open;
		if (!bCanTransition && !Interval.CanReserve(Position, Rate, CurrentNode->BufferStart, CurrentNode->BufferSeconds))
		{
			return false;
		}
	}
	if (!bCanTransition)
	{
		if (!bFromQueue && CurrentNode->bAllowInputBuffer)
		{
			// Only the newest legal command survives. Repeated taps do not
			// extend the reservation indefinitely during a stall.
			if (ActiveComboDefinition->bUseTimedTransitions)
			{
				const double Now = GetWorld()->GetTimeSeconds();
				if (QueuedInputTag == InputTag && QueuedOpenPosition == Interval.Open && Now <= QueuedDeadline) { return true; }
				QueuedOpenPosition = Interval.Open;
				QueuedClosePosition = Interval.Close;
				// Leave one 20 Hz notify dispatch step for a sample crossing the opening.
				QueuedDeadline = Now + CurrentNode->BufferSeconds + .05;
			}
			QueuedInputTag = InputTag;
			QueuedTargetNode = NextNode->NodeTag;
			bHasNextComboQueued = true;
			if (IsComboDebugEnabled())
			{
				UE_LOG(LogProjectJCombatCombo, Log, TEXT("Input Buffered From=%s Input=%s Target=%s"), *CurrentNode->NodeTag.ToString(), *InputTag.ToString(), *Transition->TargetNodeTag.ToString());
			}
			return true;
		}
		return false;
	}

	if (IsComboDebugEnabled())
	{
		UE_LOG(LogProjectJCombatCombo, Log, TEXT("Transition Consumed From=%s Input=%s Target=%s"), *CurrentNode->NodeTag.ToString(), *InputTag.ToString(), *NextNode->NodeTag.ToString());
	}
	StartComboNode(*NextNode, bPredictedReservation);
	return true;
}

void UProject_JGameplayAbility_Melee::StartComboNode(const FProject_JComboNode& Node, bool bPredictedReservation)
{
	if (bCommittingNode) { return; }
	if (!IsActive() || bEndingAttack || !HasActiveWeapon()) { OnWeaponRevoked(); return; }
	UProject_JAttackDefinition* AttackDefinition = Node.AttackDefinition;
	if (AttackDefinition)
	{
		const FGameplayTagContainer OwnerTags = GetOwnerGameplayTags();
		if (!CanExecuteAttackNode(*AttackDefinition, OwnerTags, GetAbilitySystemComponentFromActorInfo(), GetAbilityLevel(), bPredictedReservation))
		{
			// Only cancel the ability when no combo node is playing yet; if a transition
			// becomes unusable mid-combo (e.g. mana drained after buffering), let the current swing finish.
			if (!CurrentComboNodeTag.IsValid())
			{
				EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, true);
			}
			return;
		}
	}
	if (!Node.NodeTag.IsValid() || !AttackDefinition || !AttackDefinition->GetWarningContractFailure().IsEmpty())
	{
		EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, true);
		return;
	}
	if (AttackDefinition->UsesWeaponSweep() && AttackDefinition->MeleeTrajectory.bEnabled)
	{
		const auto* SourceMesh=Project_J::Movement::FindPoseSource(GetAvatarActorFromActorInfo());
		if (!AttackDefinition->GetMeleeTrajectoryFailure(SourceMesh?SourceMesh->GetSkeletalMeshAsset():nullptr).IsEmpty())
		{ EndAbility(CurrentSpecHandle,CurrentActorInfo,CurrentActivationInfo,true,true); return; }
	}
	UAnimMontage* NodeMontage = AttackDefinition->Montage.Get();
	const FName NodeSection = AttackDefinition->GetPlaybackEntrySection();
	const float NodePlayRate = AttackDefinition->PlayRate;
	if (!NodeMontage)
	{
		EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, true);
		return;
	}
	if (!CurrentComboNodeTag.IsValid())
	{
		const auto* ActorInfo = GetCurrentActorInfo();
		if (!ActorInfo) { return; }
		// Opening input can arrive through the authority input event after GAS
		// activation. That event has no matching client effect prediction window.
		if (ActorInfo->IsNetAuthority())
		{
			TGuardValue<bool> CommitGuard(bCommittingNode, true);
			const uint64 Binding = ComboInputBindingRevision;
			const bool bCommitted = CommitAbility(CurrentSpecHandle, ActorInfo, CurrentActivationInfo);
			// Effect application can cancel, change equipment or rebind the same ASC.
			if (!IsActive() || Binding != ComboInputBindingRevision || !HasActiveWeapon()) { return; }
			if (!bCommitted)
			{
				EndAbility(CurrentSpecHandle, ActorInfo, CurrentActivationInfo, true, true);
				return;
			}
			ReconcileCombatConfiguration();
			if (!IsActive()) { return; }
		}
	}
	if (const auto* NodeActorInfo = GetCurrentActorInfo(); NodeActorInfo && NodeActorInfo->IsNetAuthority()
		&& (AttackDefinition->NodeCostEffect || AttackDefinition->NodeCooldownEffect))
	{
		TGuardValue<bool> CommitGuard(bCommittingNode, true);
		const uint64 Binding = ComboInputBindingRevision;
		if (AttackDefinition->NodeCostEffect)
		{
			auto* ASC = NodeActorInfo->AbilitySystemComponent.Get();
			const auto Cost = CanExecuteAttackNode(*AttackDefinition, GetOwnerGameplayTags(), ASC, GetAbilityLevel())
				? ApplyGameplayEffectToOwner(CurrentSpecHandle, NodeActorInfo, CurrentActivationInfo,
					AttackDefinition->NodeCostEffect->GetDefaultObject<UGameplayEffect>(), GetAbilityLevel(), 1)
				: FActiveGameplayEffectHandle();
			if (!IsActive() || Binding != ComboInputBindingRevision || !HasActiveWeapon()) { return; }
			if (!Cost.WasSuccessfullyApplied())
			{
				if (!CurrentComboNodeTag.IsValid())
				{
					EndAbility(CurrentSpecHandle, NodeActorInfo, CurrentActivationInfo, true, true);
				}
				return;
			}
		}
		if (AttackDefinition->NodeCooldownEffect)
		{
			ApplyGameplayEffectToOwner(CurrentSpecHandle, NodeActorInfo, CurrentActivationInfo,
				AttackDefinition->NodeCooldownEffect->GetDefaultObject<UGameplayEffect>(), GetAbilityLevel(), 1);
			if (!IsActive() || Binding != ComboInputBindingRevision || !HasActiveWeapon()) { return; }
		}
		ReconcileCombatConfiguration();
		if (!IsActive()) { return; }
	}

	{
		TGuardValue<bool> CommitGuard(bCommittingNode, true);
		ReleaseNodeDefense();
		if (!IsActive()) return;
		CommitNodeEffects(*AttackDefinition);
		if (!IsActive()) return;
	}
	if (bRootMotionForcedFlying && !AttackDefinition->bUseFlyingMovementModeForRootMotion)
		RestoreAttackMovementMode(false);
	EndPassage();
	ApplyAttackMovementPolicy(*AttackDefinition);
	if (IsComboDebugEnabled())
	{
		UE_LOG(LogProjectJCombatCombo, Log, TEXT("Play Node=%s Attack=%s Montage=%s Section=%s SameMontage=%d"),
			*Node.NodeTag.ToString(),
			*AttackDefinition->AttackTag.ToString(),
			*GetNameSafe(NodeMontage),
			*NodeSection.ToString(),
			ActiveComboMontage == NodeMontage ? 1 : 0);
	}

	auto* Player = Cast<AProject_JPlayerCharacter>(GetAvatarActorFromActorInfo());
	const auto* TravelHistory = Player ? Player->FindComponentByClass<UProject_JCombatHitValidationComponent>() : nullptr;
	auto* TravelMover = Player && TravelHistory && AttackDefinition->HasAuthoredTravel()
		? Cast<UProject_JMoverComponent>(Player->GetMover()) : nullptr;
	FVector Facing = GetAvatarActorFromActorInfo()->GetActorForwardVector();
	FVector TravelAxis = FVector::ZeroVector;
	float TravelLength = 0.f;
	if (TravelMover)
	{
		Facing = TravelHistory->ResolveTravelFacing(*AttackDefinition, GetAttackCameraRotation().Vector());
		TravelLength = TravelHistory->ResolveTravelLength(*AttackDefinition);
		TravelAxis = Facing.ToOrientationQuat().RotateVector(FVector(AttackDefinition->TravelCm, 0.)).GetSafeNormal2D();
		Player->FaceGameplayDirection(Facing.Rotation());
	}
	else if (Player && AttackDefinition->ReturnDistanceCm > 0.f && TravelHistory)
	{
		Facing = TravelHistory->GetComboReturnDirection();
		Player->FaceGameplayDirection(Facing.Rotation());
	}
	else if (!AttackDefinition->bUseLocomotionFacing && !(AttackDefinition->bPreserveEntryHeading && CurrentComboNodeTag.IsValid()))
	{
		const FVector MoveDirection = AttackDefinition->bFaceMoveInput && Player ? Player->GetGameplayMoveDirection() : FVector::ZeroVector;
		Facing = MoveDirection.IsNearlyZero() ? GetAttackCameraRotation().Vector() : MoveDirection;
		if (Player) Player->FaceGameplayDirection(Facing.Rotation());
	}
	BeginPassage(*AttackDefinition, Facing.ToOrientationQuat(), TravelLength);
	if (TravelMover && TravelLength > 0.f)
	{
		// One conservative horizontal probe above step height. Normal walking
		// still resolves the floor, slopes and anything entering during travel.
		const auto* Body = Cast<UCapsuleComponent>(Player->GetRootComponent());
		if (Body)
		{
			const FVector From = Body->GetComponentLocation() + FVector::UpVector * 21.;
			const float Radius = Body->GetScaledCapsuleRadius();
			const float Height = FMath::Max(Radius, Body->GetScaledCapsuleHalfHeight() - 21.f);
			FCollisionQueryParams Params(SCENE_QUERY_STAT(CombatTravelLimit),false,Player);
			for (const auto& Ignored : Body->GetMoveIgnoreActors()) if (Ignored) Params.AddIgnoredActor(Ignored);
			FHitResult Hit;
			if (Player->GetWorld()->SweepSingleByChannel(Hit, From, From + TravelAxis * TravelLength, FQuat::Identity,
				Body->GetCollisionObjectType(), FCollisionShape::MakeCapsule(Radius, Height), Params,
				FCollisionResponseParams(Body->GetCollisionResponseToChannels())) && !Project_J::Movement::IsWalkable(Player,Hit))
			{
				TravelLength = FMath::Max(0.f, Hit.Distance - 1.f);
			}
		}
	}
	ResetComboWindows();
	HitActorsThisSwing.Reset();
	CurrentComboNodeTag = Node.NodeTag;
	ActiveAttackDefinition = AttackDefinition;
	if (AActor* AvatarActor = GetAvatarActorFromActorInfo())
	{
		if (AProject_JPlayerCharacter* PlayerCharacter = Cast<AProject_JPlayerCharacter>(AvatarActor))
		{
			PlayerCharacter->FinishLanding(true);
		}
		if (UProject_JCombatHitValidationComponent* HitValidation = AvatarActor->FindComponentByClass<UProject_JCombatHitValidationComponent>())
		{
			HitValidation->BeginAttackNode(CurrentComboNodeTag, AttackDefinition, CurrentActivationInfo.GetActivationPredictionKey().Current, Facing, TravelMover ? TravelLength : -1.f);
		}
		if (UProject_JCombatPresentationComponent* Presentation = AvatarActor->FindComponentByClass<UProject_JCombatPresentationComponent>())
		{
			Presentation->BeginAttackPresentation(AttackDefinition->AttackTag);
		}
	}
	if (MontageTask && ActiveComboMontage == NodeMontage)
	{
		if (UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo(); ASC && ASC->GetAnimatingAbility() == this)
		{
			// Update GAS's replicated montage state as well as the local player;
			// section reuse must retain the next node's authored timing.
			ASC->CurrentMontageSetPlayRate(NodePlayRate);
		}
		if (!NodeSection.IsNone())
		{
			if (IsComboDebugEnabled())
			{
				UE_LOG(LogProjectJCombatCombo, Log, TEXT("Jump Existing Montage Section=%s"), *NodeSection.ToString());
			}
			MontageJumpToSection(NodeSection);
		}
		return;
	}

	if (MontageTask)
	{
		MontageTask->EndTask();
		MontageTask = nullptr;
	}

	ActiveComboMontage = NodeMontage;
	ActiveComboMontageInstanceID = INDEX_NONE;
	// Authored combo windows can begin during the montage's normal blend-out.
	// Keep GAS montage ownership until completion so those notifies can still
	// acquire their ability lease and a late transition/cancellation is observed.
	MontageTask = UAbilityTask_PlayMontageAndWait::CreatePlayMontageAndWaitProxy(
		this, NAME_None, NodeMontage, NodePlayRate, NodeSection, true, 1.0f, 0.0f, true);
	if (MontageTask)
	{
		MontageTask->OnCompleted.AddDynamic(this, &UProject_JGameplayAbility_Melee::OnMontageCompleted);
		MontageTask->OnInterrupted.AddDynamic(this, &UProject_JGameplayAbility_Melee::OnMontageInterrupted);
		MontageTask->OnCancelled.AddDynamic(this, &UProject_JGameplayAbility_Melee::OnMontageInterrupted);
		const auto* StartingTask = MontageTask;
		if (TravelMover)
		{
			TravelMover->StartGameplayDashMontage(NodeMontage, TravelAxis, AttackDefinition->TravelEndPosition,
				[this] { MontageTask->ReadyForActivation(); }, TravelLength, float(Facing.Rotation().Yaw));
		}
		else MontageTask->ReadyForActivation();
		if (IsActive() && MontageTask == StartingTask)
		{
			const auto* ActorInfo = GetCurrentActorInfo();
			const auto* Anim = ActorInfo ? ActorInfo->GetAnimInstance() : nullptr;
			if (const auto* Instance = Anim ? Anim->GetActiveInstanceForMontage(NodeMontage) : nullptr)
			{
				ActiveComboMontageInstanceID = Instance->GetInstanceID();
			}
		}
	}
}

void UProject_JGameplayAbility_Melee::ReleaseAttackForVisualRecovery(const USkeletalMeshComponent& Mesh,
	const UAnimMontage& Montage, int32 InstanceID)
{
	const auto* ActorInfo = GetCurrentActorInfo();
	const auto* Anim = ActorInfo ? ActorInfo->GetAnimInstance() : nullptr;
	if (IsActive() && !bEndingAttack && ActiveAttackDefinition && ActiveComboMontage == &Montage && Anim
		&& Mesh.GetAnimInstance() == Anim && InstanceID != INDEX_NONE && InstanceID == ActiveComboMontageInstanceID)
	{
		CompleteAttack(true);
	}
}

bool UProject_JGameplayAbility_Melee::CanDispatchAttackNotify(const USkeletalMeshComponent& Mesh,
	const FAnimNotifyEventReference& EventReference)
{
	if (!EventReference.GetContextData<UE::Anim::FAnimNotifyMontageInstanceContext>()) { return true; }
	const auto* Player = Cast<AProject_JPlayerCharacter>(Mesh.GetOwner());
	const auto* ASC = Player ? Player->GetAbilitySystemComponent() : nullptr;
	const auto* Ability = ASC ? Cast<UProject_JGameplayAbility_Melee>(ASC->GetAnimatingAbility()) : nullptr;
	return !Ability || Ability->MatchesAttackMontageSource(&Mesh, EventReference);
}

bool UProject_JGameplayAbility_Melee::MatchesAttackMontageSource(const USkeletalMeshComponent* Mesh,
	const FAnimNotifyEventReference& EventReference) const
{
	const auto* ActorInfo = GetCurrentActorInfo();
	auto* Anim = ActorInfo ? ActorInfo->GetAnimInstance() : nullptr;
	const auto* Context = EventReference.GetContextData<UE::Anim::FAnimNotifyMontageInstanceContext>();
	if (!IsActive() || bEndingAttack || !ActiveAttackDefinition || !ActiveComboMontage || !Mesh || !Anim ||
		Mesh->GetAnimInstance() != Anim || !Context || ActiveComboMontageInstanceID == INDEX_NONE ||
		Context->MontageInstanceID != ActiveComboMontageInstanceID)
	{
		return false;
	}
	// Natural blend-out can still deliver an authored window. Check identity
	// without requiring the instance to remain in the active montage map.
	const auto* Instance = Anim->GetMontageInstanceForID(ActiveComboMontageInstanceID);
	if (!Instance || Instance->Montage != ActiveComboMontage) { return false; }

	const FName Section = ActiveAttackDefinition->MontageSectionName;
	if (Section.IsNone()) { return true; }
	const auto* Event = EventReference.GetNotify();
	return Event && Event->GetLinkedMontage() == ActiveComboMontage &&
		ActiveComboMontage->GetSectionName(ActiveComboMontage->GetSectionIndexFromPosition(Event->GetTime())) == Section;
}

uint64 UProject_JGameplayAbility_Melee::BeginComboWindow()
{
	if (!IsActive() || bEndingAttack || !ActiveAttackDefinition || !HasActiveWeapon()) { return 0; }
	const uint64 Token = ++NextComboWindowToken;
	ComboWindows.Add(Token);
	return Token;
}

bool UProject_JGameplayAbility_Melee::EndComboWindow(uint64 Token)
{
	const bool bRemoved = Token && ComboWindows.Remove(Token) != 0;
	if (bRemoved) { bIsComboWindowOpen = !ComboWindows.IsEmpty(); }
	return bRemoved;
}

void UProject_JGameplayAbility_Melee::ResetComboWindows()
{
	ClearBufferedInput();
	ComboWindows.Reset();
	bIsComboWindowOpen = false;
}

bool UProject_JGameplayAbility_Melee::AcceptsComboInput(FGameplayTag InputTag) const
{
	if (!ActiveComboDefinition || !IsActive() || bEndingAttack) { return false; }
	return ComboInputTags.HasTagExact(InputTag);
}

bool UProject_JGameplayAbility_Melee::HasComboTransition(FGameplayTag InputTag) const
{
	return FindTransitionAttackDefinition(InputTag) != nullptr;
}

const UProject_JAttackDefinition* UProject_JGameplayAbility_Melee::FindTransitionAttackDefinition(FGameplayTag InputTag) const
{
	const auto* Node = AcceptsComboInput(InputTag) ? GetCurrentComboNode() : nullptr;
	if (!Node || !ActiveComboDefinition) { return nullptr; }
	const FGameplayTagContainer OwnerTags = GetOwnerGameplayTags();
	const auto* Transition = ActiveComboDefinition->FindTransition(*Node, InputTag, OwnerTags);
	const auto* TargetNode = Transition ? ActiveComboDefinition->FindNode(Transition->TargetNodeTag) : nullptr;
	if (!TargetNode || !TargetNode->AttackDefinition || !OwnerTags.HasAll(TargetNode->RequiredOwnerTags)
		|| OwnerTags.HasAny(TargetNode->BlockedOwnerTags)) { return nullptr; }
	return CanExecuteAttackNode(*TargetNode->AttackDefinition, OwnerTags, GetAbilitySystemComponentFromActorInfo(), GetAbilityLevel())
		? TargetNode->AttackDefinition.Get() : nullptr;
}

bool UProject_JGameplayAbility_Melee::EvaluateSkillInputState(FGameplayTag InputTag, const FGameplayAbilityActorInfo* ActorInfo,
	bool& bOutAvailable, float& OutCooldownRemaining, float& OutCooldownDuration, float AbilityLevel) const
{
	bOutAvailable = true;
	OutCooldownRemaining = 0.0f;
	OutCooldownDuration = 0.0f;
	if (!InputTag.IsValid() || !ActorInfo) { return false; }

	UAbilitySystemComponent* ASC = ActorInfo->AbilitySystemComponent.Get();
	const AProject_JPlayerCharacter* Player = Cast<AProject_JPlayerCharacter>(ActorInfo->AvatarActor.Get());
	if (!IsValid(ASC) || !IsValid(Player)) { return false; }

	const auto* ActiveMelee = Cast<UProject_JGameplayAbility_Melee>(ASC->GetAnimatingAbility());
	const UProject_JCombatStyleDefinition* Style = (ActiveMelee && ActiveMelee->IsActive())
		? ActiveMelee->GetExecutingCombatStyle() : Player->GetCombatStyleDefinition();
	const UProject_JComboDefinition* ComboDef = (Style && Style->bUsesCombo) ? Style->ComboDefinition.Get() : nullptr;
	if (!ComboDef) { return false; }

	const FGameplayTagContainer OwnerTags = Project_J::Combat::ReadInputOwnerTags(ASC, Player);
	const UProject_JAttackDefinition* Attack = nullptr;
	if (ActiveMelee && ActiveMelee->IsActive())
	{
		if (const FProject_JComboNode* Current = ActiveMelee->GetCurrentComboNode())
		{
			if (const FProject_JComboTransition* Transition = ComboDef->FindTransition(*Current, InputTag, OwnerTags))
			{
				if (const FProject_JComboNode* Next = ComboDef->FindNode(Transition->TargetNodeTag))
				{
					Attack = Next->AttackDefinition.Get();
				}
			}
		}
	}
	if (!Attack)
	{
		if (const FProject_JComboNode* Start = ComboDef->FindStartNode(InputTag, OwnerTags))
		{
			Attack = Start->AttackDefinition.Get();
		}
	}
	if (!Attack) { return false; }

	if (!Attack->CooldownBlockedTags.IsEmpty())
	{
		const FGameplayEffectQuery Query = FGameplayEffectQuery::MakeQuery_MatchAnyOwningTags(Attack->CooldownBlockedTags);
		const TArray<TPair<float, float>> Times = ASC->GetActiveEffectsTimeRemainingAndDuration(Query);
		for (const auto& Pair : Times)
		{
			if (Pair.Key > OutCooldownRemaining)
			{
				OutCooldownRemaining = Pair.Key;
				OutCooldownDuration = FMath::Max(Pair.Value, Pair.Key);
			}
		}
	}

	bOutAvailable = OutCooldownRemaining <= 0.0f && CanExecuteAttackNode(*Attack, OwnerTags, ASC, AbilityLevel);
	return true;
}

void UProject_JGameplayAbility_Melee::ReconcileCombatConfiguration()
{
	const auto* Player = Cast<AProject_JPlayerCharacter>(GetAvatarActorFromActorInfo());
	if (!IsActive() || bEndingAttack || !Player || !ActiveGameplayStyle) { return; }
	const auto& Current = Player->GetCombatConfiguration();
	if (Current.Revision != ActivationConfigurationRevision && bCancelOnGameplayStyleChange
		&& FProject_JCombatConfiguration::ShouldCancelExecution(EProject_JCombatExecutionChangePolicy::CancelOnGameplayStyleChange,
			ActiveGameplayStyle, Current.GameplayStyle))
	{
		EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, true);
	}
}

void UProject_JGameplayAbility_Melee::OnMontageCompleted()
{
	CompleteAttack(false);
}

void UProject_JGameplayAbility_Melee::CompleteAttack(bool bKeepVisualRecovery)
{
	const auto* Completed = ActiveAttackDefinition.Get();
	const auto* Avatar = GetAvatarActorFromActorInfo();
	const bool bHasCompletionEffect = Completed && Completed->SelfEffectOnCompletion;
	if (IsActive() && !bEndingAttack && bHasCompletionEffect && Avatar && Avatar->HasAuthority() && HasActiveWeapon())
	{
		const auto* ASC = GetAbilitySystemComponentFromActorInfo();
		const auto& Tags = FProject_JGameplayTags::Get();
		if (ASC && ASC->GetAvatarActor() == Avatar && ASC->HasMatchingGameplayTag(Tags.State_CombatMode) &&
			!ASC->HasMatchingGameplayTag(Tags.State_Dead) && !ASC->HasMatchingGameplayTag(Tags.State_HitReacting) &&
			!ASC->HasMatchingGameplayTag(Tags.State_Mounted))
		{
			const auto* CompletedTask = MontageTask;
			const auto Effect = ApplyGameplayEffectToOwner(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo,
				Completed->SelfEffectOnCompletion->GetDefaultObject<UGameplayEffect>(), GetAbilityLevel(), 1);
			if (IsComboDebugEnabled())
			{
				UE_LOG(LogProjectJCombatCombo, Log, TEXT("Completion effect %s Applied=%d"),
					*GetNameSafe(Completed->SelfEffectOnCompletion.Get()), Effect.IsValid());
			}
			if (!IsActive() || MontageTask != CompletedTask) { return; }
		}
	}
	if (bKeepVisualRecovery)
	{
		if (auto* ASC = GetAbilitySystemComponentFromActorInfo())
		{
			// The slot keeps playing. The montage task retains its normal stop behavior on every other exit.
			ASC->ClearAnimatingAbility(this);
		}
	}
	// The server reaches the release marker on its own timeline, including any completion effect.
	const bool bReplicateEnd = (!bHasCompletionEffect && !bKeepVisualRecovery) || (Avatar && Avatar->HasAuthority());
	EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, bReplicateEnd, false);
}

void UProject_JGameplayAbility_Melee::OnMontageInterrupted()
{
	EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, true);
}

void UProject_JGameplayAbility_Melee::OnMeleeHitReceived(FGameplayEventData Payload)
{
	if (!IsActive() || bEndingAttack || !HasActiveWeapon()) { return; }
	AActor* HitActor = const_cast<AActor*>(Payload.Target.Get());
	if (HitActor)
	{
		bool bAlreadyHit = false;
		HitActorsThisSwing.Add(HitActor, &bAlreadyHit);
		if (bAlreadyHit) { return; }

		AActor* AvatarActor = GetAvatarActorFromActorInfo();
		if (AvatarActor && AvatarActor->HasAuthority())
		{
			if (UProject_JCombatHitValidationComponent* CombatComp = AvatarActor->FindComponentByClass<UProject_JCombatHitValidationComponent>())
			{
				const auto* Data = Payload.TargetData.Get(0);
				CombatComp->ProcessAuthorityHit(HitActor, MAX_int32, Data ? Data->GetHitResult() : nullptr);
			}
		}
		else if (AvatarActor && AvatarActor->GetLocalRole() == ROLE_AutonomousProxy)
		{
			// Local predicting client: request SSR from the server
			if (Payload.TargetData.Num() > 0)
			{
				if (const FHitResult* HitResult = Payload.TargetData.Get(0)->GetHitResult())
				{
					const UWorld* World = GetWorld();
					const AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
					const double ClientTimestamp = GameState ? GameState->GetServerWorldTimeSeconds() : (World ? World->GetTimeSeconds() : 0.0f);
					if (UProject_JCombatHitValidationComponent* CombatComp = AvatarActor->FindComponentByClass<UProject_JCombatHitValidationComponent>())
					{
						CombatComp->SubmitPredictedHit(HitActor, ClientTimestamp, HitResult->TraceStart, HitResult->TraceEnd);
					}
				}
			}
		}
	}
}

FRotator UProject_JGameplayAbility_Melee::GetAttackCameraRotation() const
{
	if (AProject_JMoverPawn* Character = Cast<AProject_JMoverPawn>(GetAvatarActorFromActorInfo()))
	{
		if (APlayerController* PC = Cast<APlayerController>(Character->GetController()))
		{
			FRotator ControlRot = PC->GetControlRotation();
			if (ActiveGameplayStyle && ActiveGameplayStyle->bLockFacingDuringSwing && !Character->IsLocallyControlled())
			{
				// The authority consumes the remote player's camera in the accepted Mover input.
				const auto* Input = Character->GetMover()->GetLastInputCmd().InputCollection.FindDataByType<FCharacterDefaultInputs>();
				if (Input && !Input->ControlRotation.ContainsNaN()) { ControlRot = Input->ControlRotation; }
			}
			ControlRot.Pitch = 0.0f;
			ControlRot.Roll = 0.0f;
			return ControlRot;
		}
	}
	const AActor* Avatar = GetAvatarActorFromActorInfo();
	return Avatar ? Avatar->GetActorRotation() : FRotator::ZeroRotator;
}
