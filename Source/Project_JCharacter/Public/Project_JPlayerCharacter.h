// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/NetSerialization.h"
#include "Components/Project_JPlayerInputBindingComponent.h"
#include "Animation/Project_JAnimationLocomotionMode.h"
#include "Animation/Project_JReplicatedAnimEventTypes.h"
#include "Project_JBaseCharacter.h"
#include "Combat/Project_JCombatConfiguration.h"
#include "GameplayTagContainer.h"
#include "Logging/LogMacros.h"
#include "Network/Project_JHandoverSerializable.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Project_JPlayerCharacter.generated.h"

class AProject_JPlayerState;
class UEngineReplicationBridge;
class USpringArmComponent;
class UCameraComponent;
class UProject_JCameraComponent;
class UInputAction;
class UAnimMontage;
class UAnimInstance;
class UProject_JCharacterAnimProfile;
struct FStreamableHandle;
class UProject_JLocomotionAnimStateComponent;
class UProject_JLocomotionProfile;
class UProject_JWeaponAnimProfile;
class UProject_JWeaponPresentationProfile;
class UProject_JEquipmentItemDefinition;
class UProject_JCombatAnimProfile;
class UProject_JCombatStyleDefinition;
class UProject_JDodgePresentationProfile;
class UProject_JCharacterViewModel;
class UProject_JCharacterUIBindingComponent;
class UProject_JReplicatedAnimEventComponent;
class UProject_JReplicatedJumpStateComponent;
class UProject_JAnimationUpdateCoordinatorComponent;
class UProject_JCombatStateComponent;
class UProject_JCombatIntroComponent;
class UProject_JCombatAnimationLayerComponent;
class UProject_JMountedAnimationLayerComponent;
class UProject_JCombatHitValidationComponent;
class UProject_JWeaponPresentationComponent;
class UProject_JCombatPresentationComponent;
class UProject_JInventoryComponent;
class UProject_JSkillInputExecutionComponent;
class UProject_JSkillInputRouterComponent;
class UProject_JMountComponent;
class UAbilitySystemComponent;
struct FGameplayTag;

DECLARE_LOG_CATEGORY_EXTERN(LogProjectJPlayer, Log, All);

/** Latest accepted cosmetic start. Retained across snapshots shorter than the dodge montage. */
USTRUCT()
struct FProject_JDodgePresentationStart
{
	GENERATED_BODY()

	UPROPERTY() FVector Origin = FVector::ZeroVector;
	UPROPERTY() FVector_NetQuantizeNormal Direction = FVector::ForwardVector;
	UPROPERTY() TObjectPtr<UProject_JDodgePresentationProfile> Profile;
	UPROPERTY() double ServerTime = 0.;
	UPROPERTY() float TravelSeconds = 0.f;
	UPROPERTY() float TravelDistance = 0.f;
	UPROPERTY() uint16 Sequence = 0;
};

USTRUCT(BlueprintType)
struct FProject_JPlayerHandoverSnapshot
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Handover")
	uint8 Version = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Handover")
	int32 Level = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Handover")
	FVector_NetQuantize10 Location = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Handover")
	FRotator Rotation = FRotator::ZeroRotator;
};

/**
 *  A player-controllable third person character
 *  Implements a controllable orbiting camera and motion matching landing logic.
 */
UCLASS(abstract)
class PROJECT_JCHARACTER_API AProject_JPlayerCharacter : public AProject_JBaseCharacter, public IProject_JHandoverSerializable
{
	GENERATED_BODY()

public:
	virtual void ReceiveAuthorityCombatInput(const FGameplayTag& InputTag, double ClientTimestamp, uint32 InputSequence,
		FGameplayTag SourceNode = {}, int16 ActivationKey = 0) override;
	virtual ELifetimeCondition AllowActorComponentToReplicate(const UActorComponent* ComponentToReplicate) const override;
	virtual void ProduceInput_Implementation(int32 SimTimeMs, FMoverInputCmdContext& InputCmd) override;
	/** Returns move intent and, when requested, the forward axis of the same input sample. */
	FVector GetGameplayMoveDirection(FVector* OutControlForward = nullptr) const;
	virtual FProject_JMoverPolicy ResolveMoverPolicy(const FProject_JMoverInputs& Requested,const FCharacterDefaultInputs* Input=nullptr) const override;
	virtual float GetMoverMaxSpeed(bool bAcceptedSprint) const override;
	void GrantServerMovementIntegrityAllowance(double DurationSeconds);
	void PresentGameplayDodge(FVector Direction, const UAnimMontage& Montage, float TravelEndPosition, float PlayRate);
	virtual float GetEffectiveJumpLaunchSpeed() const final override;
#if WITH_EDITOR
	virtual bool CanEditChange(const FProperty* InProperty) const override;
#endif
	virtual const FProject_JStrafeDirectionPolicy& GetStrafeDirectionPolicy() const override;

private:

	friend class UProject_JPlayerInputBindingComponent;
	friend class FProjectJActiveMoveReentryTest;
	// The session state wakes this Pawn when its Iris root registers after ours.
	friend class AProject_JPlayerState;
	void RefreshPlayerStateCreationDependency(bool bRegistrationStarted = false);
	void RetirePlayerStateCreationDependency();
	TWeakObjectPtr<APlayerState> CreationDependencyState;
	TWeakObjectPtr<UEngineReplicationBridge> CreationDependencyBridge;
	UE::Net::FNetRefHandle CreationDependencyParent, CreationDependencyPawn;
	bool bCreationDependencyEnding = false;
	void ObservePlayerStateAbilitySystem();
	void StopObservingPlayerStateAbilitySystem();
	void OnPlayerStateActorInfoSettled(UProject_JAbilitySystemComponent* Source);
	bool CanConsumePlayerStateAbilitySystem(const APlayerState* State) const;
	TWeakObjectPtr<UProject_JAbilitySystemComponent> ObservedPlayerStateASC;
	FDelegateHandle PlayerStateActorInfoSettledHandle;
	FDelegateHandle MountRuntimeOwnerPrerequisitesChangedHandle;
	void OnMountRuntimeOwnerPrerequisitesChanged();
	void RefreshRemotePresentationParts();

	/** Camera boom positioning the camera behind the character */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<USpringArmComponent> CameraBoom = nullptr;

	/** Follow camera */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UCameraComponent> FollowCamera = nullptr;

	/** Camera Component handling boom, zoom, and multi-player optimization */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JCameraComponent> CameraComponent = nullptr;

	/** Owns locomotion animation state consumed by AnimInstance and Chooser Tables. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JLocomotionAnimStateComponent> LocomotionAnimStateComponent = nullptr;

	/** ViewModel for UI bindings */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="UI", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JCharacterUIBindingComponent> CharacterUIBindingComponent = nullptr;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Input", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JPlayerInputBindingComponent> PlayerInputBindingComponent = nullptr;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Input", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JSkillInputRouterComponent> SkillInputRouterComponent = nullptr;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Input", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JSkillInputExecutionComponent> SkillInputExecutionComponent = nullptr;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Animation|Replication", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JReplicatedAnimEventComponent> ReplicatedAnimEventComponent = nullptr;

	/** Owns short URO bypass windows shared by all replicated animation boundaries. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Animation|Optimization", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JAnimationUpdateCoordinatorComponent> AnimationUpdateCoordinator = nullptr;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Animation|Replication", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JReplicatedJumpStateComponent> ReplicatedJumpStateComponent = nullptr;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JCombatStateComponent> CombatStateComponent = nullptr;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat|Animation", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JCombatIntroComponent> CombatIntroComponent = nullptr;

	/** Generic runtime linker for job/weapon Anim Layers; independent of concrete avatar BPs. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat|Animation", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JCombatAnimationLayerComponent> CombatAnimationLayerComponent = nullptr;

	/** Shared runtime weapon actor management. Job data selects actor and socket. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JWeaponPresentationComponent> WeaponPresentationComponent = nullptr;

	/** Client-only owner for attack trails and other short weapon/character VFX. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat|Presentation", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JCombatPresentationComponent> CombatPresentationComponent = nullptr;

	/** Shared server-side rewind validation for all player jobs. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JCombatHitValidationComponent> CombatHitValidationComponent = nullptr;

	/** Replicated player-side state for possession-based mounts. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Mount", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JMountComponent> MountComponent = nullptr;

	/** Owns async streaming and runtime linking for the single MountedLocomotion layer slot. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Mount|Animation", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JMountedAnimationLayerComponent> MountedAnimationLayerComponent = nullptr;

	/** The one world mount currently summoned from this player's mount item. */
	UPROPERTY(ReplicatedUsing = OnRep_SummonedMount, Transient, VisibleAnywhere, BlueprintReadOnly, Category="Mount", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<class AProject_JMountCharacter> SummonedMount = nullptr;
	TSharedPtr<FStreamableHandle> PendingMountClassLoadHandle;
	FGuid PendingMountItemId;

	/** Compatibility default for legacy/test mount presentation. New mounts use RiderAnimationProfile. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Animation|Layers", meta = (AllowPrivateAccess = "true", DisplayName = "Fallback Mounted Animation Layer Class"))
	TSoftClassPtr<UAnimInstance> MountedAnimationLayerClass;

protected:
	/**
	 * Jobs without starting armor or spares retain their prototype weapon-only bootstrap.
	 * A new owned set includes this weapon. Restored characters keep their saved slots.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Equipment|Prototype", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UProject_JEquipmentItemDefinition> PrototypeStartingWeapon = nullptr;

	/** Opt in to a one-time, inventory-backed starter set, including PrototypeStartingWeapon. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Equipment|Prototype")
	TArray<TObjectPtr<UProject_JEquipmentItemDefinition>> PrototypeStartingArmor;

	/** Optional alternatives in the same one-time grant. They start unlocked in the bag, never in a slot. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Equipment|Prototype")
	TArray<TObjectPtr<UProject_JEquipmentItemDefinition>> PrototypeStartingSpareEquipment;

	/** Jump Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	TObjectPtr<UInputAction> JumpAction = nullptr;

	/** Move Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	TObjectPtr<UInputAction> MoveAction = nullptr;

	/** Optional, device-independent movement-intent actions used by Combat Strafe Pivot presentation. */
	UPROPERTY(EditAnywhere, Category="Input|Move Intent")
	TObjectPtr<UInputAction> MoveIntentForwardAction = nullptr;

	UPROPERTY(EditAnywhere, Category="Input|Move Intent")
	TObjectPtr<UInputAction> MoveIntentBackwardAction = nullptr;

	UPROPERTY(EditAnywhere, Category="Input|Move Intent")
	TObjectPtr<UInputAction> MoveIntentLeftAction = nullptr;

	UPROPERTY(EditAnywhere, Category="Input|Move Intent")
	TObjectPtr<UInputAction> MoveIntentRightAction = nullptr;

	/** Look Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	TObjectPtr<UInputAction> LookAction = nullptr;

	/** Mouse Look Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	TObjectPtr<UInputAction> MouseLookAction = nullptr;

	/** Sprint Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	TObjectPtr<UInputAction> SprintAction = nullptr;

 UPROPERTY(EditAnywhere,BlueprintReadOnly,Category="Input") TObjectPtr<UInputAction> WalkAction = nullptr;

	/** Toggle Combat Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	TObjectPtr<UInputAction> ToggleCombatAction = nullptr;

	/** Attack Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	TObjectPtr<UInputAction> AttackAction = nullptr;

	/** Heavy Attack Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	TObjectPtr<UInputAction> HeavyAttackAction = nullptr;

	/** Skill modifier Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	TObjectPtr<UInputAction> SkillModifierAction = nullptr;

	UPROPERTY(EditAnywhere, Category="Input")
	TObjectPtr<UInputAction> InteractAction = nullptr;

public:

	/** Constructor */
	AProject_JPlayerCharacter(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

#if !UE_BUILD_SHIPPING
	friend struct FProjectJStartingInventoryFixture;
#endif

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void PossessedBy(AController* NewController) override;
	virtual void PawnClientRestart() override;
	virtual void UnPossessed() override;
	virtual void OnRep_PlayerState() override;
	virtual void OnRep_Controller() override;
	virtual void OnPlayerStateChanged(APlayerState* NewPlayerState, APlayerState* OldPlayerState) override;
	virtual void OnReplicationStartedForIris(const FOnReplicationStartedParams& Params) override;
	virtual void OnStopReplicationForIris(const FOnStopReplicationParams& Params) override;
	virtual AActor* GetAbilitySystemOwnerActor() const override;

	/** Initialize input action bindings */
	virtual void SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent) override;

	virtual void Tick(float DeltaTime) override;
	virtual void OnJumped_Implementation() override;

#if !UE_BUILD_SHIPPING
	/** Read-only, opt-in look callback observation after controller input is queued. */
	void RecordMouseTurnLookInput(const FVector2D& EnhancedLookAxis);
#endif

protected:

	void StopMoveInput();
	void ApplyPrototypeStartingEquipment();

	// 기본 착지 이벤트 오버라이드(모션매칭)
	virtual void Landed(const FHitResult& Hit) override;
	virtual void HandleSimulatedPhysicalJump(uint32 Sequence, const FVector& LaunchVelocity) override;
	virtual void HandleSimulatedPhysicalLanding(uint32 Sequence, const FVector& ImpactVelocity, bool bWasJumpLanding) override;

	void PlayCombatIntroMontage();
	void PlayCombatOutroMontage();
	void PlayCosmeticCombatIntroMontage();
	void ApplyCombatPresentationState(bool bCombatModeActive, bool bPlayRemoteTransitionMontage);

	void CancelCombatIntroMontage();
	void CancelCombatOutroMontage();
	void SetCombatTransitionState(bool bTransitionActive);
	void RefreshAbilitySystemDependentComponents();

	UFUNCTION()
	void OnMountChangedForAnimation(AProject_JMountCharacter* PreviousMount, AProject_JMountCharacter* NewMount);

	UFUNCTION()
	void OnRep_SummonedMount();
	UFUNCTION()
	void OnSummonedMountDestroyed(AActor* DestroyedActor);

	UFUNCTION()
	void OnCombatIntroMontageEnded(UAnimMontage* Montage, bool bInterrupted);
	UFUNCTION()
	void OnCombatOutroMontageEnded(UAnimMontage* Montage, bool bInterrupted);

	void RegisterCombatStateTagEvents();
	void UnregisterCombatStateTagEvents();
	virtual void ApplyCombatRotationMode(bool bEnableCombatRotation);
	bool HasCombatStateTag(const FGameplayTag& StateTag) const;
	bool TryActivateAbilityByTag(const FGameplayTag& AbilityTag);
	void CancelAbilitiesByTag(const FGameplayTag& AbilityTag);
	bool IsCombatActionBlockingSprint() const;
	bool ShouldRequestSprintAbility() const;
	void RefreshSprintAbilityFromInput();

public:
	UFUNCTION()
	void OnCombatStateTagChanged(const FGameplayTag CallbackTag, int32 NewCount);

	/** Receives the server-authoritative combat presentation state on simulated proxies. */
	UFUNCTION()
	void OnRep_ReplicatedCombatModePresentation();
	UFUNCTION()
	void OnRep_DodgePresentationStart();

	/** Receives the cosmetic draw transition before the authoritative combat tag is applied. */
	UFUNCTION()
	void OnRep_ReplicatedCombatIntroPresentation();

	UFUNCTION()
	void OnRep_CurrentCombatStyle();

	UFUNCTION()
	void OnRep_CurrentWeaponPresentationProfile();
protected:

	void ApplyLocomotionProfile();
	void LogAnimationProfileConfiguration() const;
	void UpdateMaxWalkSpeed();
	void ApplySprintAnimationState();
	UAnimMontage* GetEffectiveCombatIntroMontage() const;
	float GetEffectiveCombatIntroMontagePlayRate() const;
	UAnimMontage* GetEffectiveCombatOutroMontage() const;
	float GetEffectiveCombatOutroMontagePlayRate() const;
	bool ShouldUseCombatRotationMode() const;
	bool ShouldInterruptCombatIntroOnHit() const;
	float GetMoveInputDeadZoneForAnimation() const;
	void UpdateMoveStartReplicationState(const FVector2D& MoveInput);
	void ResetMoveStartReplicationState();
	void DispatchMoveStartAnimationEvent(bool bWasSprintingForStart);
	void DispatchMoveStopAnimationEvent(bool bWasSprintingAtStop);
	void DispatchFallOffStartAnimationEvent();
	void DispatchLandingCancelAnimationEvent();

	// C++에서 '진짜 착지'로 판정되었을 때 블루프린트(ABP)로 신호를 보내기 위한 이벤트	
	UFUNCTION(BlueprintImplementableEvent, Category = "Movement|Animation")
	void K2_OnRealLanded();

public:

	void NotifyFallOffStartedForAnimation();

	void NotifyLandingCancelledForAnimation();

	/** Toggles the combat mode on or off */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	virtual void ToggleCombatMode();

	/**
	 * Shared gameplay guard for combat-mode transitions. This is intentionally
	 * usable by the Gameplay Ability as well as local input, so prediction and
	 * server confirmation reject the same unsafe movement/presentation states.
	 */
	bool CanToggleCombatMode() const;

	/** Starts combat mode after the combat intro montage finishes. */
	UFUNCTION(BlueprintCallable, Category = "Combat|Animation")
	void BeginCombatModeWithIntro();

	/** Stops the combat intro montage when a higher-priority reaction, such as hit react, needs to take over. */
	UFUNCTION(BlueprintCallable, Category = "Combat|Animation")
	void InterruptCombatIntroForHit();

	UFUNCTION(BlueprintCallable, Category = "Combat|Input")
	void HandleSkillInputTagPressed(FGameplayTag InputTag);

	UFUNCTION(BlueprintCallable, Category = "Combat|Input")
	void HandleSkillInputTagReleased(FGameplayTag InputTag);
	void HandleSkillInputTagPressedFromSource(FGameplayTag InputTag, const UObject* Source, uint64 Receipt);
	void HandleSkillInputTagReleasedFromSource(FGameplayTag InputTag, const UObject* Source, uint64 Receipt);

	UFUNCTION(BlueprintCallable, Category = "Movement")
	void StartSprint();

	UFUNCTION(BlueprintCallable, Category = "Movement")
	void StopSprint();

	/** Updates the held-sprint request from raw local movement input. */
	void UpdateSprintInputFromMove(const FVector2D& MoveInput);

	/** Owner-only inventory UI calls this with its replicated item instance id. */
	UFUNCTION(BlueprintCallable, Category = "Mount")
	void RequestUseMountItem(FGuid ItemInstanceId);

	UFUNCTION(BlueprintCallable, Category="Interaction")
	void TryInteract();

public:

	/** Returns CameraBoom subobject **/
	FORCEINLINE class USpringArmComponent* GetCameraBoom() const { return CameraBoom; }

	/** Returns FollowCamera subobject **/
	FORCEINLINE class UCameraComponent* GetFollowCamera() const { return FollowCamera; }
	FORCEINLINE UProject_JCameraComponent* GetCameraComponent() const { return CameraComponent; }

	FORCEINLINE UProject_JWeaponPresentationComponent* GetWeaponPresentationComponent() const { return WeaponPresentationComponent; }
	FORCEINLINE const UProject_JCharacterAnimProfile* GetCharacterAnimProfile() const { return CharacterAnimProfile; }
	FORCEINLINE UProject_JCombatPresentationComponent* GetCombatPresentationComponent() const { return CombatPresentationComponent; }
	FORCEINLINE UProject_JCombatHitValidationComponent* GetCombatHitValidationComponent() const { return CombatHitValidationComponent; }

	/** Returns LocomotionAnimStateComponent subobject **/
	FORCEINLINE class UProject_JLocomotionAnimStateComponent* GetLocomotionAnimStateComponent() const { return LocomotionAnimStateComponent; }

	FORCEINLINE class UProject_JMountComponent* GetMountComponent() const { return MountComponent; }
	FORCEINLINE UProject_JMountedAnimationLayerComponent* GetMountedAnimationLayerComponent() const { return MountedAnimationLayerComponent; }
	const TSoftClassPtr<UAnimInstance>& GetFallbackMountedAnimationLayerClass() const { return MountedAnimationLayerClass; }

	/**
	 * Selects the persistent full-body context. Override only for a genuinely
	 * different body provider such as swimming, a vehicle seat, or transformation;
	 * temporary actions belong to montages or linked overlay layers.
	 */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Animation|Locomotion")
	EProject_JAnimationLocomotionMode GetAnimationLocomotionMode() const;

	class AProject_JMountCharacter* GetSummonedMount() const;

	class UProject_JInventoryComponent* GetInventoryComponent() const;

private:
	/** Post-retirement style reactions shared by replicated changes and the already-retired local equipment pair. */
	void ApplyCurrentCombatStyleReaction();

	/** Cosmetic-only signal for remote clients; it never grants combat gameplay state. */
	UFUNCTION(Server, Reliable)
	void ServerSetCombatIntroPresentation(bool bShouldShowIntro);

	UFUNCTION(Server, Reliable)
	void ServerRequestUseMountItem(FGuid ItemInstanceId);

	/** Trusted server/async continuation; the external RPC alone pays command admission. */
	void UseMountItemAuthority(FGuid ItemInstanceId);

	UFUNCTION(Server, Reliable)
	void ServerTryInteract();

	// Domain cooldown only; the shared command quota remains owned by PlayerState.
	double NextClientInteractionRequestTime = 0.0;
	double NextClientMountItemRequestTime = 0.0;


public:

	UFUNCTION(BlueprintPure, Category = "UI")
	UProject_JCharacterViewModel* GetCharacterViewModel() const;

	const UProject_JLocomotionProfile* GetLocomotionProfile() const;
	const UProject_JWeaponAnimProfile* GetWeaponAnimProfile() const;
	const UProject_JCombatAnimProfile* GetCombatAnimProfile() const;
	bool ShouldPlayCombatIntroMontage() const;
	const UProject_JCombatStyleDefinition* GetCombatStyleDefinition() const;
	const FProject_JCombatConfiguration& GetCombatConfiguration() const;
	virtual void OnProgressionChanged() override;

	UFUNCTION(BlueprintCallable, Category = "Combat|Style")
	void SetCurrentCombatStyle(UProject_JCombatStyleDefinition* InCombatStyle);

	UFUNCTION(BlueprintCallable, Category = "Combat|Weapon")
	void SetCurrentWeaponPresentationProfile(UProject_JWeaponPresentationProfile* InPresentationProfile);

	/** Commit both equipment-derived values before notifying presentation consumers. */
	void SetCurrentEquipmentConfiguration(UProject_JCombatStyleDefinition* InCombatStyle, UProject_JWeaponPresentationProfile* InPresentationProfile);

	UFUNCTION(BlueprintPure, Category = "Combat|Style")
	UProject_JCombatStyleDefinition* GetCurrentCombatStyle() const { return CurrentCombatStyle.Get(); }

	UFUNCTION(BlueprintPure, Category = "Combat|Weapon")
	UProject_JWeaponPresentationProfile* GetCurrentWeaponPresentationProfile() const { return CurrentWeaponPresentationProfile.Get(); }

	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsCombatModeActive() const;

	/** True while an entering-combat montage is preparing the combat animation layer. */
	UFUNCTION(BlueprintPure, Category = "Combat|Animation")
	bool IsCombatIntroPlaying() const;
	bool IsCombatOutroBlendingIn() const;
	float GetCombatWeaponLayerWeight() const;

	/** True while the combat-exit sheathe montage owns the FullBody presentation. */
	UFUNCTION(BlueprintPure, Category = "Combat|Animation")
	bool IsCombatOutroPlaying() const;

	/** Called by the weapon's sheathe montage notify at the hand-to-back frame. */
	UFUNCTION(BlueprintCallable, Category = "Combat|Weapon")
	void MoveWeaponToSheathedSocket();

	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsAttacking() const;

	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsDodging() const;

	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsHitReacting() const;

	UFUNCTION(BlueprintPure, Category = "Movement|Sprint")
	bool IsSprintLocomotionAllowed() const;

	/** True when the current local input may request a Sprint ability. */
	bool IsSprintInputDirectionAllowed() const;

	UFUNCTION(BlueprintPure, Category = "Movement|Jump")
	bool IsJumpLocomotionAllowed() const;

	UFUNCTION(BlueprintPure, Category = "Combat|Animation")
	bool IsCombatLocomotionOverlayAllowed() const;

	UFUNCTION(BlueprintPure, Category = "Combat|Animation")
	float GetEffectiveCombatAimAlpha() const;

	UFUNCTION(BlueprintCallable, Category = "Movement|Landing")
	void FinishLanding(bool bForceFinish = false);

public:
	// IProject_JHandoverSerializable Interface
	virtual void SerializeForHandover(TArray<uint8>& OutData) override;
	virtual void DeserializeFromHandover(const TArray<uint8>& InData) override;
	virtual bool TryApplyHandoverSnapshot(const TArray<uint8>& InData) override;

	virtual void SetCharacterLevel(int32 NewLevel) override;
	virtual bool TrySetCharacterLevel(int32 NewLevel) override;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Profile", meta = (ToolTip = "Preferred top-level animation profile. New characters should assign this and leave the migration fallback fields empty."))
	TObjectPtr<UProject_JCharacterAnimProfile> CharacterAnimProfile = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation|Profile|Migration Fallbacks", AdvancedDisplay, meta = (ToolTip = "Fallback locomotion profile used only when CharacterAnimProfile does not provide one."))
	TObjectPtr<UProject_JLocomotionProfile> LocomotionProfile = nullptr;


	/** Derived locally from immutable equipped item data. */
	UPROPERTY(Transient) FProject_JCombatConfiguration CombatConfiguration;
	TWeakObjectPtr<const UProject_JCharacterClassDefinition> ConfigurationClass;
	TWeakObjectPtr<const UProject_JCharacterAdvancementDefinition> ConfigurationAdvancement;
	TArray<TWeakObjectPtr<const UProject_JCharacterAdvancementDefinition>> ConfigurationActiveAdvancements;
	TWeakObjectPtr<const UProject_JCombatStyleDefinition> ConfigurationEquipment;
	bool bCombatConfigurationBuilt = false;

	UPROPERTY(ReplicatedUsing = OnRep_CurrentCombatStyle, Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Combat|Style")
	TObjectPtr<UProject_JCombatStyleDefinition> CurrentCombatStyle = nullptr;

	/** Derived locally from immutable equipped item data. */
	UPROPERTY(ReplicatedUsing = OnRep_CurrentWeaponPresentationProfile, Transient, VisibleAnywhere, BlueprintReadOnly, Category = "Combat|Weapon")
	TObjectPtr<UProject_JWeaponPresentationProfile> CurrentWeaponPresentationProfile = nullptr;

	/** Cosmetic replication for remote AnimBPs and weapon presentation; gameplay remains ASC-authoritative. */
	UPROPERTY(ReplicatedUsing = OnRep_ReplicatedCombatModePresentation, Transient)
	bool bReplicatedCombatModePresentation = false;

	UPROPERTY(ReplicatedUsing = OnRep_DodgePresentationStart, Transient)
	FProject_JDodgePresentationStart DodgePresentationStart;
	uint16 DodgePresentationSequence = 0;

	/** Replicates draw presentation immediately, without waiting for the post-montage combat Gameplay Effect. */
	UPROPERTY(ReplicatedUsing = OnRep_ReplicatedCombatIntroPresentation, Transient)
	bool bReplicatedCombatIntroPresentation = false;

	/** Tracks the early draw replay so the later authoritative combat state does not restart the montage. */
	bool bHasReceivedRemoteCombatIntroPresentation = false;

	// --- Combat States ---

	/** True if the character is currently attacking */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Combat")
	bool bIsAttacking = false;

	/** True if the character is currently dodging */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Combat")
	bool bIsDodging = false;

	/** True if the character is currently reacting to a hit */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Combat")
	bool bIsHitReacting = false;

	/** Upper-body montage played when entering combat mode. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combat|Animation")
	UAnimMontage* CombatIntroMontage = nullptr;

	/** Playback rate for CombatIntroMontage. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combat|Animation", meta = (ClampMin = "0.1", UIMin = "0.1"))
	float CombatIntroMontagePlayRate = 1.0f;

	/** Compatibility view of CombatIntroComponent; gameplay reads the component. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Combat|Animation")
	bool bIsPlayingCombatIntro = false;

	/** Compatibility view of CombatIntroComponent's pending gameplay transition. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Combat|Animation")
	bool bPendingCombatModeFromIntro = false;

	/** If true, hit reactions can stop the combat intro montage. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combat|Animation")
	bool bInterruptCombatIntroOnHit = true;

protected:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Abilities|Tags")
	FGameplayTag SprintAbilityTag;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Abilities|Tags")
	FGameplayTag CombatToggleAbilityTag;

private:
	void RefreshCombatTransitionViews();
#if !UE_BUILD_SHIPPING
	void RecordMouseTurnFrame(float DeltaTime);
	void RecordMouseTurnPostCamera(UWorld* World, ELevelTick TickType, float DeltaTime);
	void UnregisterMouseTurnCameraTrace();
	FDelegateHandle MouseTurnCameraTraceHandle;
	// Per-local-pawn diagnostic values only: no UObject/array, tick or replication owner.
	struct FMouseTurnTraceState
	{
		uint64 InputFrame = MAX_uint64;
		int32 LookCalls = 0;
		FVector2D EnhancedLook = FVector2D::ZeroVector;
		FRotator QueuedRotation = FRotator::ZeroRotator;
		int32 Mode = 0;
		bool bHasPrevious = false;
		double LastWallSeconds = 0.0;
		double LastEmitSeconds = -1.0;
		float ControlYaw = 0.0f;
		float ActorYaw = 0.0f;
		float CameraYaw = 0.0f;
		float CameraTime = 0.0f;
		uint64 LastEmittedFrame = MAX_uint64;
		bool bHasPostCamera = false;
		float PostCameraYaw = 0.0f;
		int32 WindowFrames = 0;
		uint64 PeakWallFrame = 0;
		float PeakWallMs = 0.0f;
		float PeakWorldDtMs = 0.0f;
		float PeakControlStep = 0.0f;
		float PeakActorStep = 0.0f;
		float PeakCameraStep = 0.0f;
	};
	FMouseTurnTraceState MouseTurnTrace;
#endif
	bool bHadMoveInputForReplication = false;
	bool bSprintInputHeld = false;
	FVector2D SprintMoveInput = FVector2D::ZeroVector;
	bool bWasSprintLocomotionAllowed = false;

	FVector LastServerIntegrityLocation = FVector::ZeroVector;
	double LastServerIntegritySampleTime = -1.0;
	bool bHasServerIntegrityLocation = false;
	void SampleServerMovementIntegrity();
	void ResetCombatSpatialHistory() override;
	void RetireServerIntegrityIdentity();
	FGuid ServerIntegrityCharacterId;


	// Server-side acceptance state for client-sampled cosmetic TIP yaw.  These
	// bounds prevent the RPC from being used as an unrestricted actor-rotation
	// path while still tolerating ordinary packet jitter and frame hitches.
};
