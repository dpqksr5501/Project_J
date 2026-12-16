#include "Mount/Project_JMountCharacter.h"
#include "Components/Project_JCommandBudgetComponent.h"
#include "Movement/Project_JMovementQueries.h"

#include "Animation/Project_JRiderAnimationProfile.h"
#include "AbilitySystemComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "Mount/Project_JMountComponent.h"
#include "Mount/Project_JMountAttributeSet.h"
#include "Project_JAbilitySystemComponent.h"
#include "Interaction/Project_JInteractionTargetComponent.h"
#include "Net/UnrealNetwork.h"
#include "EnhancedInputComponent.h"
#include "InputAction.h"
#include "UObject/StrongObjectPtr.h"
#include "Misc/ScopeExit.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJMountCharacter, Log, All);

AProject_JMountCharacter::AProject_JMountCharacter()
{
	bReplicates = true;
	SetReplicateMovement(true);
	GetCharacterMovement()->bOrientRotationToMovement = true;
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;
	MountCameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("MountCameraBoom"));
	MountCameraBoom->SetupAttachment(RootComponent);
	MountCameraBoom->TargetArmLength = 800.0f;
	MountCameraBoom->SetRelativeLocation(FVector(0.0f, 0.0f, 280.0f));
	MountCameraBoom->bUsePawnControlRotation = true;
	MountCameraBoom->bEnableCameraLag = true;
	MountCameraBoom->CameraLagSpeed = 10.0f;
	MountCameraBoom->bEnableCameraRotationLag = true;
	MountCameraBoom->CameraRotationLagSpeed = 10.0f;
	MountFollowCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("MountFollowCamera"));
	MountFollowCamera->SetupAttachment(MountCameraBoom, USpringArmComponent::SocketName);
	MountFollowCamera->bUsePawnControlRotation = false;
	MountAbilitySystemComponent = CreateDefaultSubobject<UProject_JAbilitySystemComponent>(TEXT("MountAbilitySystemComponent"));
	MountAbilitySystemComponent->SetIsReplicated(true);
	MountAbilitySystemComponent->SetReplicationMode(EGameplayEffectReplicationMode::Minimal);
	MountAttributeSet = CreateDefaultSubobject<UProject_JMountAttributeSet>(TEXT("MountAttributeSet"));
	InteractionTargetComponent = CreateDefaultSubobject<UProject_JInteractionTargetComponent>(TEXT("InteractionTargetComponent"));
	InteractionTargetComponent->PromptText = FText::FromString(TEXT("탈것 탑승"));
	InteractionTargetComponent->InteractionRange = MountInteractionDistance;
	InteractionTargetComponent->Priority = 70;
	InteractionTargetComponent->bExclusive = true;
}

UAbilitySystemComponent* AProject_JMountCharacter::GetAbilitySystemComponent() const { return MountAbilitySystemComponent; }
bool AProject_JMountCharacter::CanInteract_Implementation(APawn* Interactor) const { return GetMountEligibilityFailure(Interactor) == EProject_JMountEligibilityFailure::None; }
void AProject_JMountCharacter::Interact_Implementation(APawn* Interactor) { TryMountRider(Interactor); }

bool AProject_JMountCharacter::ShouldUseRiderHandIK() const
{
	return bEnableRiderHandIK && (!RiderAnimationProfile || RiderAnimationProfile->bUseHandIK);
}

bool AProject_JMountCharacter::GetRiderHandIKTargetsWorld(FVector& OutLeftTarget, FVector& OutRightTarget) const
{
	OutLeftTarget = FVector::ZeroVector;
	OutRightTarget = FVector::ZeroVector;

	const USkeletalMeshComponent* MountMesh = GetMesh();
	if (!ShouldUseRiderHandIK() || !MountMesh ||
		!MountMesh->DoesSocketExist(RiderLeftHandSocketName) ||
		!MountMesh->DoesSocketExist(RiderRightHandSocketName))
	{
		return false;
	}

	OutLeftTarget = MountMesh->GetSocketLocation(RiderLeftHandSocketName);
	OutRightTarget = MountMesh->GetSocketLocation(RiderRightHandSocketName);
	return true;
}

void AProject_JMountCharacter::BeginPlay()
{
	bEndingPlay = false;
	MountAbilitySystemComponent->InitAbilityActorInfo(this, this);
	if (HasAuthority())
	{
		MountAttributeSet->SetMaxHealth(MaxHealth);
		MountAttributeSet->SetHealth(Health);
	}
	Health = MountAttributeSet->GetHealth();
	MaxHealth = MountAttributeSet->GetMaxHealth();
	HealthChangedHandle = MountAbilitySystemComponent->GetGameplayAttributeValueChangeDelegate(UProject_JMountAttributeSet::GetHealthAttribute())
		.AddUObject(this, &AProject_JMountCharacter::OnHealthAttributeChanged);
	MaxHealthChangedHandle = MountAbilitySystemComponent->GetGameplayAttributeValueChangeDelegate(UProject_JMountAttributeSet::GetMaxHealthAttribute())
		.AddUObject(this, &AProject_JMountCharacter::OnMaxHealthAttributeChanged);
	// Blueprint BeginPlay observes initialized attributes and can safely apply effects.
	Super::BeginPlay();
}

void AProject_JMountCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	++RiderTransitionRevision;
	bEndingPlay = true;
	bRestoreRiderOnEndPlay = EndPlayReason == EEndPlayReason::Destroyed;
	ClearDismountInputBindings();
	if (HasAuthority() && Rider)
	{
		// Destroying a mount restores a live rider. World teardown only clears
		// the relationship; it must not start a new possession during travel.
		DismountRider(true);
	}
	if (MountAbilitySystemComponent)
	{
		MountAbilitySystemComponent->GetGameplayAttributeValueChangeDelegate(UProject_JMountAttributeSet::GetHealthAttribute()).Remove(HealthChangedHandle);
		MountAbilitySystemComponent->GetGameplayAttributeValueChangeDelegate(UProject_JMountAttributeSet::GetMaxHealthAttribute()).Remove(MaxHealthChangedHandle);
	}
	HealthChangedHandle.Reset();
	MaxHealthChangedHandle.Reset();
	Super::EndPlay(EndPlayReason);
}

void AProject_JMountCharacter::OnHealthAttributeChanged(const FOnAttributeChangeData& Data)
{
	Health = Data.NewValue;
	if (HasAuthority())
	{
		ForceNetUpdate();
		if (Data.OldValue > 0.0f && Data.NewValue <= 0.0f && !bHandlingHealthDepletion)
		{
			TGuardValue<bool> DeathGuard(bHandlingHealthDepletion, true);
			HandleHealthDepleted();
		}
	}
}

void AProject_JMountCharacter::OnMaxHealthAttributeChanged(const FOnAttributeChangeData& Data)
{
	MaxHealth = Data.NewValue;
	if (HasAuthority()) ForceNetUpdate();
}

void AProject_JMountCharacter::HandleHealthDepleted()
{
	DismountRider(true);
}

void AProject_JMountCharacter::PossessedBy(AController* NewController)
{
	Super::PossessedBy(NewController);
	MountAbilitySystemComponent->InitAbilityActorInfo(this, this);
}

void AProject_JMountCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	RestoreDismountInputBindings(PlayerInputComponent);
}

void AProject_JMountCharacter::PawnClientRestart()
{
	Super::PawnClientRestart();
	// Owning clients can retain InputComponent after Controller replication
	// clears native bindings. APawn skips Setup in that case on repossession.
	if (IsLocallyControlled() && InputComponent) { RestoreDismountInputBindings(InputComponent); }
}

void AProject_JMountCharacter::RestoreDismountInputBindings(UInputComponent* PlayerInputComponent)
{
	ClearDismountInputBindings();
	BoundDismountInputComponent = Cast<UEnhancedInputComponent>(PlayerInputComponent);
	if (!BoundDismountInputComponent.IsValid())
	{
		UE_LOG(LogProjectJMountCharacter, Display, TEXT("DismountInput Mount=%s Result=NotEnhancedInput Component=%s"), *GetNameSafe(this), *GetNameSafe(PlayerInputComponent));
	}
	RefreshDismountInputBindings();
}

void AProject_JMountCharacter::ClearDismountInputBindings()
{
	if (UEnhancedInputComponent* Input = BoundDismountInputComponent.Get())
	{
		for (const uint32 Handle : DismountInputBindingHandles) { Input->RemoveBindingByHandle(Handle); }
	}
	DismountInputBindingHandles.Reset();
	BoundDismountInputComponent.Reset();
}

void AProject_JMountCharacter::RefreshDismountInputBindings()
{
	UEnhancedInputComponent* Input = BoundDismountInputComponent.Get();
	if (!Input) { return; }
	for (const uint32 Handle : DismountInputBindingHandles) { Input->RemoveBindingByHandle(Handle); }
	DismountInputBindingHandles.Reset();
	const UProject_JMountComponent* RiderMount = Rider ? Rider->FindComponentByClass<UProject_JMountComponent>() : nullptr;
	const UInputAction* RiderAction = RiderMount ? RiderMount->GetRiderInteractAction() : nullptr;
	const UInputAction* Actions[] = { RiderAction, InteractAction.Get() };
	TSet<const UInputAction*> BoundActions;
	for (const UInputAction* Action : Actions)
	{
		if (Action && !BoundActions.Contains(Action))
		{
			BoundActions.Add(Action);
			DismountInputBindingHandles.Add(Input->BindAction(Action, ETriggerEvent::Started, this, &ThisClass::HandleDismount).GetHandle());
		}
	}
	UE_LOG(LogProjectJMountCharacter, Display,
		TEXT("DismountInput Mount=%s RiderAction=%s MountAction=%s Bindings=%d Local=%d"),
		*GetNameSafe(this), *GetPathNameSafe(RiderAction), *GetPathNameSafe(InteractAction.Get()), DismountInputBindingHandles.Num(), IsLocallyControlled());
}

void AProject_JMountCharacter::HandleDismount()
{
	// A queued second callback must not send an RPC after possession is restored.
	if (!Rider || !GetController() || !IsLocallyControlled()) { return; }
	UE_LOG(LogProjectJMountCharacter, Display, TEXT("DismountInputReceived Mount=%s Authority=%d"), *GetNameSafe(this), HasAuthority());
	if (HasAuthority()) { DismountRider(false); }
	else { ServerRequestDismount(); }
}

void AProject_JMountCharacter::UnPossessed()
{
	ClearDismountInputBindings();
	Super::UnPossessed();
}

void AProject_JMountCharacter::NotifyRiderRuntimeOwnerPrerequisitesChanged(APawn* AffectedRider)
{
	const TStrongObjectPtr<ThisClass> KeepSelf(this);
	const TStrongObjectPtr<APawn> KeepRider(AffectedRider);
	if (!IsValid(this) || IsActorBeingDestroyed() || bEndingPlay || !IsValid(AffectedRider)
		|| AffectedRider->IsActorBeingDestroyed() || AffectedRider->GetWorld() != GetWorld()) return;
	if (auto* Component = AffectedRider->FindComponentByClass<UProject_JMountComponent>())
		Component->NotifyRuntimeOwnerPrerequisitesChanged();
}

void AProject_JMountCharacter::OnRep_Controller()
{
	const TStrongObjectPtr<ThisClass> KeepSelf(this);
	Super::OnRep_Controller();
	if (!IsValid(this) || IsActorBeingDestroyed() || bEndingPlay) return;
	if (!IsLocallyControlled()) { ClearDismountInputBindings(); }
	else if (InputComponent) { RestoreDismountInputBindings(InputComponent); }
	NotifyRiderRuntimeOwnerPrerequisitesChanged(Rider);
}

void AProject_JMountCharacter::OnRep_PlayerState()
{
	const TStrongObjectPtr<ThisClass> KeepSelf(this);
	Super::OnRep_PlayerState();
	NotifyRiderRuntimeOwnerPrerequisitesChanged(Rider);
}

void AProject_JMountCharacter::OnReplicationStartedForIris(const FOnReplicationStartedParams& Params)
{
	const TStrongObjectPtr<ThisClass> KeepSelf(this);
	Super::OnReplicationStartedForIris(Params);
	NotifyRiderRuntimeOwnerPrerequisitesChanged(Rider);
}

void AProject_JMountCharacter::OnStopReplicationForIris(const FOnStopReplicationParams& Params)
{
	const TStrongObjectPtr<ThisClass> KeepSelf(this);
	Super::OnStopReplicationForIris(Params);
	// No driver identity is supplied. Only wake the existing owner; its safe
	// post-actor phase rechecks the primary registration before changing a group.
	NotifyRiderRuntimeOwnerPrerequisitesChanged(Rider);
}

void AProject_JMountCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AProject_JMountCharacter, Rider);
	DOREPLIFETIME(AProject_JMountCharacter, MountState);
}

bool AProject_JMountCharacter::ApplyMountDamage(float Damage)
{
	if (!HasAuthority() || !HealthChangedHandle.IsValid() || !MountAbilitySystemComponent || !FMath::IsFinite(Damage) || Damage <= 0.0f || Health <= 0.0f)
	{
		return false;
	}

	MountAbilitySystemComponent->ApplyModToAttribute(UProject_JMountAttributeSet::GetHealthAttribute(), EGameplayModOp::Additive, -Damage);
	return true;
}

EProject_JMountEligibilityFailure AProject_JMountCharacter::GetMountEligibilityFailure(const APawn* NewRider) const
{
	if (!IsValid(this) || IsActorBeingDestroyed() || bEndingPlay)
	{
		return EProject_JMountEligibilityFailure::MountUnavailable;
	}
	if (!IsValid(NewRider) || NewRider->IsActorBeingDestroyed() || !Project_J::Movement::FindCapsule(NewRider)
		|| !Project_J::Movement::ReadPhysicalFrame(NewRider).bValid)
	{
		return EProject_JMountEligibilityFailure::InvalidRider;
	}
	if (Rider)
	{
		return EProject_JMountEligibilityFailure::Occupied;
	}
	if (Health <= 0.0f || MountState != EProject_JMountState::Unmounted)
	{
		return EProject_JMountEligibilityFailure::MountUnavailable;
	}
	if (!NewRider->GetController())
	{
		return EProject_JMountEligibilityFailure::MissingController;
	}

	if (const UProject_JMountComponent* MountComponent = NewRider->FindComponentByClass<UProject_JMountComponent>())
	{
		if (MountComponent->IsMounted())
		{
			return EProject_JMountEligibilityFailure::AlreadyMounted;
		}
	}

	if (const IAbilitySystemInterface* AbilityOwner = Cast<IAbilitySystemInterface>(NewRider))
	{
		if (const UAbilitySystemComponent* AbilitySystemComponent = AbilityOwner->GetAbilitySystemComponent())
		{
			FGameplayTagContainer RiderTags;
			AbilitySystemComponent->GetOwnedGameplayTags(RiderTags);
			const EProject_JMountEligibilityFailure GameplayFailure =
				Project_J::Mount::EvaluateRiderGameplayTags(RiderTags);
			if (GameplayFailure != EProject_JMountEligibilityFailure::None)
			{
				return GameplayFailure;
			}
		}
	}

	return FVector::DistSquared(NewRider->GetActorLocation(), GetActorLocation()) <= FMath::Square(MountInteractionDistance)
		? EProject_JMountEligibilityFailure::None
		: EProject_JMountEligibilityFailure::TooFar;
}

bool AProject_JMountCharacter::TryMountRider(APawn* NewRider)
{
	if (!HasAuthority())
	{
		return false;
	}

	const EProject_JMountEligibilityFailure EligibilityFailure = GetMountEligibilityFailure(NewRider);
	if (EligibilityFailure != EProject_JMountEligibilityFailure::None)
	{
		UE_LOG(LogProjectJMountCharacter, Verbose, TEXT("Mount request rejected. Mount=%s Rider=%s Failure=%s"),
			*GetNameSafe(this),
			*GetNameSafe(NewRider),
			*UEnum::GetValueAsString(EligibilityFailure));
		return false;
	}

	AController* RiderController = NewRider->GetController();
	if (!IsValid(RiderController))
	{
		return false;
	}

	const TStrongObjectPtr<AProject_JMountCharacter> KeepSelf(this);
	const TStrongObjectPtr<APawn> KeepRider(NewRider);
	const TStrongObjectPtr<AController> KeepController(RiderController);
	const uint32 Revision = ++RiderTransitionRevision;
	const auto IsCurrentTransition = [this, NewRider, Revision]()
	{
		return IsValid(this) && !IsActorBeingDestroyed() && !bEndingPlay
			&& IsValid(NewRider) && !NewRider->IsActorBeingDestroyed()
			&& Project_J::Movement::FindCapsule(NewRider)
			&& RiderTransitionRevision == Revision && Rider == NewRider
			&& MountState == EProject_JMountState::Mounting;
	};
	const auto ReportRetired = [this, NewRider, Revision](const TCHAR* Stage)
	{
		UE_LOG(LogProjectJMountCharacter, Display, TEXT("MountTransitionRetired Stage=%s Revision=%u Current=%u State=%d Ending=%d MountDestroyed=%d RiderValid=%d RiderDestroyed=%d SameRider=%d"),
			Stage, Revision, RiderTransitionRevision, static_cast<int32>(MountState), bEndingPlay, IsActorBeingDestroyed(),
			IsValid(NewRider), NewRider->IsActorBeingDestroyed(), Rider == NewRider);
		return false;
	};
	MountState = EProject_JMountState::Mounting;
	SessionController = RiderController;
	Rider = NewRider;
	const auto IsCurrentRiderController = [NewRider, RiderController]()
	{
		return IsValid(RiderController) && !RiderController->IsActorBeingDestroyed()
			&& NewRider->GetController() == RiderController && RiderController->GetPawn() == NewRider;
	};
	if (!AttachRider(NewRider) || !IsCurrentTransition()) { return ReportRetired(TEXT("Attach")); }
	if (!IsCurrentRiderController()) { DismountRider(true, false); return false; }
	NotifyRiderMountChanged(NewRider, true);
	if (!IsCurrentTransition()) { return ReportRetired(TEXT("Notify")); }
	// A callback may have legitimately moved this controller to another pawn.
	// Retire only this mount attempt; never repossess either pawn on its behalf.
	if (!IsCurrentRiderController()) { DismountRider(true, false); return false; }
	RiderController->Possess(this);
	if (!IsCurrentTransition()) { return ReportRetired(TEXT("Possess")); }
	if (!IsValid(RiderController) || RiderController->GetPawn() != this)
	{
		DismountRider(true);
		return false;
	}
	MountState = EProject_JMountState::Mounted;
	ForceNetUpdate();
	K2_OnRiderMounted(NewRider);
	return true;
}

bool AProject_JMountCharacter::AdmitClientMountCommand()
{
	return !bEndingPlay && Rider && GetController() &&
		UProject_JCommandBudgetComponent::AdmitClientCommand(this, NextClientMountCommandTime, 0.2);
}

void AProject_JMountCharacter::ServerRequestDismount_Implementation()
{
	if (AdmitClientMountCommand()) DismountRider(false);
}

bool AProject_JMountCharacter::DismountRider(bool bForce, bool bRestorePossession)
{
	if (!HasAuthority() || !Rider)
	{
		return false;
	}

	if (!bForce && !bAllowAirDismount && GetCharacterMovement()->IsFlying())
	{
		UE_LOG(LogProjectJMountCharacter, Display, TEXT("DismountRejected Mount=%s Reason=AirDismountDisabled"), *GetNameSafe(this));
		return false;
	}

	APawn* PreviousRider = Rider;
	AController* RiderController = GetController();
	if (!RiderController && SessionController.IsValid() && !SessionController->GetPawn()) { RiderController = SessionController.Get(); }
	FVector DismountLocation;
	if (!FindDismountLocation(DismountLocation))
	{
		if (!bForce)
		{
			UE_LOG(LogProjectJMountCharacter, Display, TEXT("DismountRejected Mount=%s Reason=AllExitsBlocked"), *GetNameSafe(this));
			return false;
		}
		// Forced lifecycle cleanup cannot depend on finding a collision-free
		// optional exit. Preserve the rider position if every candidate is blocked.
		DismountLocation = PreviousRider->GetActorLocation();
	}

	const TStrongObjectPtr<AProject_JMountCharacter> KeepSelf(this);
	const TStrongObjectPtr<APawn> KeepRider(PreviousRider);
	const TStrongObjectPtr<AController> KeepController(RiderController);
	++RiderTransitionRevision;
	MountState = EProject_JMountState::Dismounting;
	// Commit only after the exit checks succeed. Rejected dismount requests
	// must not interrupt the rider's movement. Retire velocity/acceleration and
	// queued input before handing possession back, including no-controller physics.
	ConsumeMovementInputVector();
	GetCharacterMovement()->StopMovementImmediately();
	Rider = nullptr;
	DetachRider(PreviousRider, DismountLocation);
	NotifyRiderMountChanged(PreviousRider, false);
	const auto StillOwnsRiderRestore = [PreviousRider]()
	{
		if (!IsValid(PreviousRider) || PreviousRider->IsActorBeingDestroyed()) { return false; }
		const auto* Component = PreviousRider->FindComponentByClass<UProject_JMountComponent>();
		return !Component || !Component->IsMounted();
	};
	if (bRestorePossession && IsValid(RiderController) && IsValid(PreviousRider) && !PreviousRider->IsActorBeingDestroyed()
		&& (RiderController->GetPawn() == this || (!RiderController->GetPawn() && SessionController.Get() == RiderController))
		&& GetWorld() && !GetWorld()->bIsTearingDown && (!bEndingPlay || bRestoreRiderOnEndPlay) && StillOwnsRiderRestore())
	{
		RiderController->Possess(PreviousRider);
	}
	// Character::Restart during possession reinstates its default movement
	// mode. Commit the captured rider mode after that lifecycle hook completes.
	if (bHasRiderRestoreState && StillOwnsRiderRestore())
	{
		Project_J::Movement::SetMovementMode(PreviousRider, RiderMovementBeforeMount, RiderCustomMovementBeforeMount);
	}
	MountState = EProject_JMountState::Unmounted;
	SessionController.Reset();
	bHasRiderRestoreState = false;
	ForceNetUpdate();
	if (!bEndingPlay && GetWorld() && !GetWorld()->bIsTearingDown) { K2_OnRiderDismounted(PreviousRider); }
	UE_LOG(LogProjectJMountCharacter, Display, TEXT("DismountSucceeded Mount=%s Rider=%s Forced=%d"), *GetNameSafe(this), *GetNameSafe(PreviousRider), bForce);
	return true;
}

void AProject_JMountCharacter::OnRep_Rider(APawn* PreviousRider)
{
	const TStrongObjectPtr<AProject_JMountCharacter> KeepSelf(this);
	const TStrongObjectPtr<APawn> KeepPrevious(PreviousRider);
	const TStrongObjectPtr<APawn> KeepNew(Rider);
	const uint32 Revision = ++RiderTransitionRevision;
	ON_SCOPE_EXIT
	{
		if (!IsValid(this) || IsActorBeingDestroyed() || bEndingPlay || RiderTransitionRevision != Revision) return;
		// Pin both recipients before the first subscriber can destroy/GC/re-mount.
		const TStrongObjectPtr<APawn> KeepCurrent(Rider);
		NotifyRiderRuntimeOwnerPrerequisitesChanged(KeepPrevious.Get());
		if (!IsValid(this) || IsActorBeingDestroyed() || bEndingPlay || RiderTransitionRevision != Revision || Rider != KeepCurrent.Get()) return;
		if (KeepCurrent.Get() != KeepPrevious.Get()) NotifyRiderRuntimeOwnerPrerequisitesChanged(KeepCurrent.Get());
	};
	// Replication can coalesce A -> null -> B into A -> B. Retire A's
	// restore slot before capturing B, including synchronous movement callbacks.
	if (IsValid(PreviousRider) && PreviousRider != KeepNew.Get())
	{
		const ECollisionEnabled::Type Collision = bHasRiderRestoreState ? RiderCollisionBeforeMount : ECollisionEnabled::QueryAndPhysics;
		const EMovementMode Mode = bHasRiderRestoreState ? RiderMovementBeforeMount : MOVE_Walking;
		const uint8 CustomMode = bHasRiderRestoreState ? RiderCustomMovementBeforeMount : 0;
		bHasRiderRestoreState = false;
		PreviousRider->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
		if (RiderTransitionRevision != Revision || !IsValid(PreviousRider) || PreviousRider->IsActorBeingDestroyed()) { return; }
		if (UCapsuleComponent* Capsule = Project_J::Movement::FindCapsule(PreviousRider))
		{
			Capsule->SetCollisionEnabled(Collision);
		}
		if (RiderTransitionRevision != Revision || !IsValid(PreviousRider) || PreviousRider->IsActorBeingDestroyed()) { return; }
		if (Project_J::Movement::ReadPhysicalFrame(PreviousRider).bValid)
		{
			Project_J::Movement::SetMovementMode(PreviousRider, Mode, CustomMode);
		}
	}
	if (RiderTransitionRevision != Revision || !IsValid(this) || IsActorBeingDestroyed() || bEndingPlay) { return; }
	if (KeepNew.IsValid() && !AttachRider(KeepNew.Get())) { return; }
	// Input setup can precede Rider replication on the owning client.
	RefreshDismountInputBindings();
}

void AProject_JMountCharacter::OnRep_MountState(EProject_JMountState PreviousState)
{
	NotifyRiderRuntimeOwnerPrerequisitesChanged(Rider);
}

bool AProject_JMountCharacter::FindDismountLocation(FVector& OutLocation) const
{
	const FVector Right = GetActorRightVector();
	const UCapsuleComponent* RiderCapsule = Rider ? Project_J::Movement::FindCapsule(Rider) : nullptr;
	if (!RiderCapsule || !GetWorld())
	{
		return false;
	}

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(MountDismount), false, this);
	QueryParams.AddIgnoredActor(Rider);
	const FCollisionShape Shape = FCollisionShape::MakeCapsule(RiderCapsule->GetScaledCapsuleRadius(), RiderCapsule->GetScaledCapsuleHalfHeight());
	const FCollisionResponseParams Responses(RiderCapsule->GetCollisionResponseToChannels());
	const float RiderHalfHeight = RiderCapsule->GetScaledCapsuleHalfHeight();
	const float MountHalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const bool bGrounded = GetCharacterMovement()->IsMovingOnGround();
	const float Distance = GetCapsuleComponent()->GetScaledCapsuleRadius() + RiderCapsule->GetScaledCapsuleRadius() + 120.0f;
	const FVector Directions[] = { Right, -Right, -GetActorForwardVector(), GetActorForwardVector() };
	for (const FVector& Direction : Directions)
	{
		FVector Candidate = GetActorLocation() + Direction * Distance;
		if (bGrounded)
		{
			// Mount and rider capsule centers need not have the same height.
			// Search the nearby floor, then validate the full rider capsule.
			const float MountBottom = GetActorLocation().Z - MountHalfHeight;
			const float StepHeight = Project_J::Movement::ReadPhysicalFrame(Rider).MaxStepHeight;
			const FVector TraceStart(Candidate.X, Candidate.Y, MountBottom + FMath::Max(MountHalfHeight, RiderHalfHeight) * 2.0f + StepHeight);
			const FVector TraceEnd(Candidate.X, Candidate.Y, MountBottom - StepHeight - 2.0f);
			FHitResult Floor;
			if (GetWorld()->LineTraceSingleByChannel(Floor, TraceStart, TraceEnd, RiderCapsule->GetCollisionObjectType(), QueryParams, Responses))
			{
				if (!Project_J::Movement::IsWalkable(Rider, Floor)) { continue; }
				Candidate.Z = Floor.ImpactPoint.Z + RiderHalfHeight + 2.0f;
			}
			else
			{
				Candidate.Z = MountBottom + RiderHalfHeight + 2.0f;
			}
		}
		if (!GetWorld()->OverlapBlockingTestByChannel(Candidate, FQuat::Identity, RiderCapsule->GetCollisionObjectType(), Shape, QueryParams, Responses))
		{
			OutLocation = Candidate;
			return true;
		}
	}
	return false;
}

bool AProject_JMountCharacter::AttachRider(APawn* NewRider)
{
	const uint32 Revision = RiderTransitionRevision;
	const EProject_JMountState ExpectedState = MountState;
	const auto IsCurrentAttachment = [this, NewRider, Revision, ExpectedState]()
	{
		return IsValid(this) && !IsActorBeingDestroyed() && !bEndingPlay
			&& IsValid(NewRider) && !NewRider->IsActorBeingDestroyed()
			&& RiderTransitionRevision == Revision && Rider == NewRider && MountState == ExpectedState;
	};
	if (!IsCurrentAttachment())
	{
		return false;
	}
	const TStrongObjectPtr<AProject_JMountCharacter> KeepSelf(this);
	const TStrongObjectPtr<APawn> KeepRider(NewRider);
	if (!bHasRiderRestoreState)
	{
		const auto ObservedFrame = Project_J::Movement::ReadPhysicalFrame(NewRider);
		const UCapsuleComponent* RiderCapsule = Project_J::Movement::FindCapsule(NewRider);
		const ECollisionEnabled::Type ObservedCollision = RiderCapsule ? RiderCapsule->GetCollisionEnabled() : ECollisionEnabled::QueryAndPhysics;
		// Late-relevancy clients may first observe the rider already attached (NoCollision/MOVE_None).
		// Fall back to safe playable defaults so a subsequent dismount never leaves the rider frozen.
		RiderCollisionBeforeMount = ObservedCollision == ECollisionEnabled::NoCollision ? ECollisionEnabled::QueryAndPhysics : ObservedCollision;
		RiderMovementBeforeMount = ObservedFrame.Mode == MOVE_None ? MOVE_Walking : ObservedFrame.Mode;
		RiderCustomMovementBeforeMount = ObservedFrame.Mode == MOVE_None ? 0 : ObservedFrame.CustomMode;
		bHasRiderRestoreState = true;
	}

	USceneComponent* AttachTarget = GetMesh() ? static_cast<USceneComponent*>(GetMesh()) : GetRootComponent();
	const FName SocketName = GetMesh() && GetMesh()->DoesSocketExist(RiderSocketName) ? RiderSocketName : NAME_None;
	NewRider->AttachToComponent(AttachTarget, FAttachmentTransformRules::SnapToTargetNotIncludingScale, SocketName);
	if (!IsCurrentAttachment()) { return false; }
	if (UCapsuleComponent* RiderCapsule = Project_J::Movement::FindCapsule(NewRider))
	{
		RiderCapsule->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
	if (!IsCurrentAttachment()) { return false; }
	Project_J::Movement::SetMovementMode(NewRider, MOVE_None);
	return IsCurrentAttachment();
}

void AProject_JMountCharacter::DetachRider(APawn* PreviousRider, const FVector& DismountLocation) const
{
	if (!PreviousRider)
	{
		return;
	}

	PreviousRider->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
	if (auto* Capsule = Project_J::Movement::FindCapsule(PreviousRider))
		Capsule->SetCollisionEnabled(bHasRiderRestoreState ? RiderCollisionBeforeMount : ECollisionEnabled::QueryAndPhysics);
	PreviousRider->TeleportTo(DismountLocation, GetActorRotation(), false, true);
	Project_J::Movement::SetMovementMode(PreviousRider, bHasRiderRestoreState ? RiderMovementBeforeMount : MOVE_Walking, RiderCustomMovementBeforeMount);
}

void AProject_JMountCharacter::NotifyRiderMountChanged(APawn* ChangedRider, bool bMounted)
{
	if (!ChangedRider)
	{
		return;
	}

	if (UProject_JMountComponent* MountComponent = ChangedRider->FindComponentByClass<UProject_JMountComponent>())
	{
		MountComponent->SetMountedMount(bMounted ? this : nullptr);
	}
}
