#pragma once

#include "CoreMinimal.h"
#include "Project_JGameplayAbility.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Project_JGameplayAbility_Melee.generated.h"

class UAnimMontage;
class USkeletalMeshComponent;
class UProject_JComboDefinition;
struct FAnimNotifyEventReference;
struct FProject_JComboNode;

/**
 * A flexible, data-driven combo ability for MMORPG combat.
 * Listens for Gameplay Events triggered by AnimNotifies to branch combos based on input tags.
 */
UCLASS()
class PROJECT_JCHARACTER_API UProject_JGameplayAbility_Melee : public UProject_JGameplayAbility
{
	GENERATED_BODY()

public:
	UProject_JGameplayAbility_Melee();
	/** Notify leases survive overlap but are invalidated by node/activation boundaries. */
	uint64 BeginComboWindow();
	bool MatchesAttackMontageSource(const USkeletalMeshComponent* Mesh, const FAnimNotifyEventReference& EventReference) const;
	/** Validate queued montage events when GAS owns a player melee attack. Other producers keep their own admission rules. */
	static bool CanDispatchAttackNotify(const USkeletalMeshComponent& Mesh, const FAnimNotifyEventReference& EventReference);
	void ReleaseAttackForVisualRecovery(const USkeletalMeshComponent& Mesh, const UAnimMontage& Montage, int32 InstanceID);
	bool EndComboWindow(uint64 Token);
	void AdvanceBufferedInput(uint64 WindowToken);
	bool IsComboWindowCurrent(uint64 Token) const { return ComboWindows.Contains(Token); }
	const class UProject_JCombatStyleDefinition* GetExecutingCombatStyle() const { return ActiveGameplayStyle; }
	bool LocksFacingDuringSwing() const;
	bool AllowsLocomotionJump() const;
	bool AllowsDodgeCancel() const;
	bool AcceptsComboInput(FGameplayTag InputTag) const;
	bool HasComboTransition(FGameplayTag InputTag) const;
	/** Observed before and after a single local input. No prediction state is replicated. */
	struct FTimedInput
	{
		FGameplayTag Node;
		FGameplayTag Reservation;
		int16 Key = 0;

		bool AcceptedAfter(const FTimedInput& Before) const
		{
			return Key > 0 && Key == Before.Key && Node.IsValid() && Before.Node.IsValid() &&
				(Node != Before.Node || (Reservation.IsValid() && Reservation != Before.Reservation));
		}
	};
	FTimedInput GetTimedInput() const;
	bool OwnsInputSource(FGameplayTag Node, int16 ActivationKey) const;
	/** Returns the AttackDefinition targeted by InputTag from the current combo node, or null if none. */
	const UProject_JAttackDefinition* FindTransitionAttackDefinition(FGameplayTag InputTag) const;
	/**
	 * Evaluates per-node availability, cost, and cooldown for a specific combo-graph skill input tag.
	 * Safe to call on the ability CDO from UI quick-slot queries using ActorInfo.
	 * Returns true if InputTag maps to a concrete AttackDefinition with node-level constraints.
	 */
	bool EvaluateSkillInputState(FGameplayTag InputTag, const FGameplayAbilityActorInfo* ActorInfo,
		bool& bOutAvailable, float& OutCooldownRemaining, float& OutCooldownDuration, float AbilityLevel = 1.0f) const;
	void ReconcileCombatConfiguration();
	virtual bool CanActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayTagContainer* SourceTags = nullptr, const FGameplayTagContainer* TargetTags = nullptr,
		FGameplayTagContainer* OptionalRelevantTags = nullptr) const override;

	virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;

protected:
	/** Called when an input event is received during the combo window */
	UFUNCTION()
	void OnComboInputReceived(FGameplayEventData Payload);

	/** Called when the ComboWindow notify begins */
	UFUNCTION()
	void OnComboWindowOpened(FGameplayEventData Payload);

	/** Called when the Montage completely finishes or is interrupted */
	UFUNCTION()
	void OnMontageCompleted();
	
	UFUNCTION()
	void OnMontageInterrupted();

	/** Called when MeleeHit notify registers a hit */
	UFUNCTION()
	void OnMeleeHitReceived(FGameplayEventData Payload);

	/** Camera yaw accepted on this role at the start of a swing */
	FRotator GetAttackCameraRotation() const;
	void BeginPassage(const UProject_JAttackDefinition& Attack, const FQuat& Facing, float Distance);
	void EndPassage();
	TWeakObjectPtr<class UCapsuleComponent> PassageBody;
	TArray<TWeakObjectPtr<AActor>, TInlineAllocator<8>> PassageActors;
	void ApplyAttackMovementPolicy(const UProject_JAttackDefinition& AttackDefinition);
	void RestoreAttackMovementMode(bool bWasCancelled);
	void StartComboNode(const FProject_JComboNode& Node, bool bPredictedReservation = false);
	bool TryQueueOrConsumeComboInput(FGameplayTag InputTag, FGameplayTag ReservedTarget = {});
	const FProject_JComboNode* GetCurrentComboNode() const;
	FGameplayTagContainer GetOwnerGameplayTags() const;
	void BindComboInputEvents();

protected:
	UPROPERTY(EditDefaultsOnly, Category = "Combat|Tags")
	FGameplayTag MeleeHitEventTag;

private:
	friend class FProjectJAudit3MontageRateTest;
	friend class AProject_JAuditNetworkController;
	friend class FProjectJComboWindowOwnershipTest;
	friend class FProjectJComboInputSubscriptionTest;
	friend class FProjectJComboBlendOutTest;
	friend class FProjectJAuthoredSkillContinuationTest;
	void UnbindComboInputEvents();
	void CompleteAttack(bool bKeepVisualRecovery);
	FGameplayTagContainer ComboInputTags;
	TWeakObjectPtr<class UAbilitySystemComponent> ComboInputASC;
	FDelegateHandle ComboInputHandle;
	uint64 ComboInputBindingRevision = 0;
	void ResetComboWindows();
	void ReleaseNodeDefense();
	bool InterceptFrontalHit(const AActor* Source);
	void CommitNodeEffects(const UProject_JAttackDefinition& Attack);
	TWeakObjectPtr<class UProject_JAbilitySystemComponent> DefenseOwner;
	FActiveGameplayEffectHandle DefenseHandle;
	double GuardUntil = 0.;
	void ClearBufferedInput();
	void ConsumeBufferedInput();
	const struct FAnimMontageInstance* GetComboInstance() const;
	uint64 NextComboWindowToken = 0;
	TSet<uint64> ComboWindows;
	UPROPERTY(Transient)
	TObjectPtr<const class UProject_JCombatStyleDefinition> ActiveGameplayStyle;
	int32 ActivationConfigurationRevision = 0;
	bool bCancelOnGameplayStyleChange = false;
	bool RequiresEquippedWeapon(const FGameplayAbilityActorInfo* ActorInfo) const;
	static bool CanExecuteAttackNode(const UProject_JAttackDefinition& AttackDefinition,
		const FGameplayTagContainer& OwnerTags, UAbilitySystemComponent* ASC, float AbilityLevel, bool bPredictedReservation = false);
	bool HasActiveWeapon() const;
	void OnWeaponRevoked();
	TWeakObjectPtr<class UProject_JEquipmentRuntimeComponent> AttackEquipment;
	FDelegateHandle WeaponRevokedHandle;
	uint64 AttackWeaponRevision = 0;
	bool bAttackRequiresWeapon = true;
	bool bEndingAttack = false;
	bool bCommittingNode = false;
	FGameplayTag CurrentComboNodeTag;
	FGameplayTag QueuedInputTag;
	FGameplayTag QueuedTargetNode;
	UPROPERTY(Transient)
	TObjectPtr<UProject_JComboDefinition> ActiveComboDefinition = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAnimMontage> ActiveComboMontage = nullptr;
	int32 ActiveComboMontageInstanceID = INDEX_NONE;
	UPROPERTY(Transient)
	TObjectPtr<UProject_JAttackDefinition> ActiveAttackDefinition = nullptr;
	TWeakObjectPtr<AActor> RootMotionMovementOwner;
	EProject_JRootMotionEndMovementPolicy RootMotionEndMovementPolicy = EProject_JRootMotionEndMovementPolicy::Land;
	bool bRootMotionForcedFlying = false;
	bool bIsComboWindowOpen = false;
	bool bHasNextComboQueued = false;
	float QueuedOpenPosition = 0.f;
	float QueuedClosePosition = 0.f;
	double QueuedDeadline = 0.;
	
	UPROPERTY()
	class UAbilityTask_PlayMontageAndWait* MontageTask = nullptr;

	UPROPERTY()
	TArray<class UAbilityTask_WaitGameplayEvent*> ComboEventTasks;

	/** Set of actors already hit during the current combo swing to prevent multi-hits from the same attack section */
	UPROPERTY(Transient)
	TSet<TWeakObjectPtr<const AActor>> HitActorsThisSwing;
};
