#include "Project_JPlayerCharacter.h"
#include "Project_JGameplayTags.h"
#include "Project_JLocomotionAnimStateComponent.h"
#include "Animation/Project_JLocomotionProfile.h"
#include "AbilitySystemComponent.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JGameplayAbility_Melee.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "GameFramework/Controller.h"
#include "Movement/Project_JMoverInputs.h"
#include "Movement/Project_JMoverComponent.h"
#include "Movement/Project_JGroundMovement.h"
#include "MoverDataModelTypes.h"
#include "UObject/UnrealType.h"

namespace
{
bool LocksAttackLocomotion(const AProject_JPlayerCharacter& Player)
{
	const auto* Execution = Player.GetCombatHitValidationComponent();
	const auto* Attack = Execution ? Execution->GetActiveAttackDefinition() : nullptr;
	return Attack && Attack->bLockLocomotionDuringAction;
}
}

float AProject_JPlayerCharacter::GetEffectiveJumpLaunchSpeed() const
{
	// Preserve Spellblade's authored speed for both authority and prediction.
	return 612.37244f;
}

#if WITH_EDITOR
bool AProject_JPlayerCharacter::CanEditChange(const FProperty* InProperty) const
{
	return InProperty && InProperty->GetFName() != GET_MEMBER_NAME_CHECKED(AProject_JPlayerCharacter, JumpLaunchSpeed) &&
		Super::CanEditChange(InProperty);
}
#endif

const FProject_JStrafeDirectionPolicy& AProject_JPlayerCharacter::GetStrafeDirectionPolicy() const
{
 const auto* Profile=GetLocomotionProfile();
 return Profile?Profile->StrafeDirectionPolicy:Super::GetStrafeDirectionPolicy();
}

float AProject_JPlayerCharacter::GetMoverMaxSpeed(bool bAcceptedSprint) const
{
 const auto* ASC = GetAbilitySystemComponent();
 if (ASC && ASC->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Dead)) { return 0.f; }
 const auto* Profile=GetLocomotionProfile();
 const FProject_JGroundMovementSettings Defaults;
 const float Speed=IsMoveInputIgnored()?0.f:bAcceptedSprint?(Profile?Profile->SprintSpeed:Defaults.SprintSpeed):(Profile?Profile->WalkSpeed:Defaults.RunSpeed);
 if (!FMath::IsFinite(Speed) || Speed <= 0.f) { return 0.f; }
 static const FGameplayTag HasteTag = FGameplayTag::RequestGameplayTag(TEXT("State.Spellblade.Haste"));
 return ASC && ASC->HasMatchingGameplayTag(HasteTag) ? Speed * 1.15f : Speed;
}

FProject_JMoverPolicy AProject_JPlayerCharacter::ResolveMoverPolicy(const FProject_JMoverInputs& Requested,const FCharacterDefaultInputs* Input) const
{
 FProject_JMoverPolicy Policy;
 Policy.bRequireDirectionalIntent=true;
 const auto* ASC = GetAbilitySystemComponent();
 if (ASC && ASC->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Dead))
 {
  Policy.bStrafe = false;
  Policy.bSprint = false;
  Policy.bAllowJump = false;
  Policy.MaxSpeed = 0.f;
  return Policy;
 }
 Policy.bStrafe=IsCombatModeActive() && ShouldUseCombatRotationMode();
 Policy.bLockGroundLocomotion=LocksAttackLocomotion(*this);
 if (Policy.bLockGroundLocomotion) { return Policy; }
 const bool bSprintDirectionAllowed=!Policy.bStrafe || (Input &&
  UProject_JGroundMovementLibrary::SupportsStrafeSprint(Input->GetMoveInput_WorldSpace(),FRotator(0,Input->ControlRotation.Yaw,0).Vector()));
 Policy.bSprint=Requested.bSprint && IsSprintLocomotionAllowed() && bSprintDirectionAllowed;
 Policy.bAllowJump=IsJumpLocomotionAllowed();
 Policy.MaxSpeed=Requested.bWalk && !Policy.bSprint?FMath::Min(CastChecked<UProject_JMoverComponent>(GetMover())->GroundMovementSettings.WalkSpeed,GetMoverMaxSpeed(false)):GetMoverMaxSpeed(Policy.bSprint);
 return Policy;
}

void AProject_JPlayerCharacter::ProduceInput_Implementation(int32, FMoverInputCmdContext& InputCmd)
{
	ConsumeMovementInputVector();
	const auto* ASC = GetAbilitySystemComponent();
	if (ASC && ASC->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_Dead))
	{
		PopulateMoverInput(InputCmd, FVector::ZeroVector, false, false, 0.f, false, false, 0.f, false);
		return;
	}
	const auto* State = GetLocomotionAnimStateComponent();
	const FVector2D Held = State ? State->GetHeldLocalMoveInput() : FVector2D::ZeroVector;
	const bool bLockLocomotion = LocksAttackLocomotion(*this);
	const FVector WorldIntent = !Controller || IsMoveInputIgnored() || bLockLocomotion ? FVector::ZeroVector :
		FRotator(0, GetControlRotation().Yaw, 0).RotateVector(FVector(Held.Y, Held.X, 0)).GetSafeNormal();
	const bool bUseStrafe = IsCombatModeActive() && ShouldUseCombatRotationMode();
	const bool bUseSprint = IsSprintLocomotionAllowed() && (!bUseStrafe || UProject_JGroundMovementLibrary::SupportsStrafeSprint(WorldIntent,FRotator(0,GetControlRotation().Yaw,0).Vector()));
	const float Speed = bLockLocomotion ? 0.f : GetMoverMaxSpeed(bUseSprint);
	const auto* Melee = ASC ? Cast<UProject_JGameplayAbility_Melee>(ASC->GetAnimatingAbility()) : nullptr;
	const bool bLockFacing = Melee && Melee->LocksFacingDuringSwing();
	PopulateMoverInput(InputCmd, WorldIntent, bUseStrafe, bUseSprint, Speed, !bLockLocomotion && IsJumpLocomotionAllowed(),
		false, bLockLocomotion ? 0.f : Held.Size(), bLockFacing || bLockLocomotion);
}

FVector AProject_JPlayerCharacter::GetGameplayMoveDirection(FVector* OutControlForward) const
{
	if (OutControlForward) { *OutControlForward = FVector::ZeroVector; }
	if (!Controller || IsMoveInputIgnored()) { return FVector::ZeroVector; }
	if (IsLocallyControlled())
	{
		const auto* State = GetLocomotionAnimStateComponent();
		const FVector2D Held = State ? State->GetHeldLocalMoveInput() : FVector2D::ZeroVector;
		const FRotator ControlYaw(0, GetControlRotation().Yaw, 0);
		if (OutControlForward) { *OutControlForward = ControlYaw.Vector(); }
		return ControlYaw.RotateVector(FVector(Held.Y, Held.X, 0)).GetSafeNormal2D();
	}
	const auto* MoveComponent = GetMover();
	const auto* Input = MoveComponent ? MoveComponent->GetLastInputCmd().InputCollection.FindDataByType<FCharacterDefaultInputs>() : nullptr;
	if (Input && OutControlForward) { *OutControlForward = FRotator(0, Input->ControlRotation.Yaw, 0).Vector(); }
	return Input ? Input->GetMoveInput_WorldSpace().GetSafeNormal2D() : FVector::ZeroVector;
}
