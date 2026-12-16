// Movement policy stays on the game thread; frame-varying facing/input is not cached.

#include "Project_JPlayerCharacter.h"
#include "Animation/Project_JCharacterAnimInstance.h"
#include "Animation/Project_JCombatAnimProfile.h"
#include "Animation/Project_JLocomotionProfile.h"
#include "Animation/AnimSequence.h"
#include "AbilitySystemComponent.h"
#include "Combat/Project_JCombatMovementPolicy.h"
#include "Combat/Project_JGameplayAbility_Melee.h"
#include "Combat/Project_JGameplayAbility_Dash.h"
#include "Components/Project_JCombatStateComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "Movement/Project_JGroundMovement.h"
#include "Engine/World.h"
#include "Project_JLocomotionAnimStateComponent.h"

namespace
{
FProject_JCombatMovementPolicy BuildCombatMovementPolicy(const AProject_JPlayerCharacter& PlayerCharacter)
{
	FProject_JCombatMovementPolicy Policy;
	Policy.bCombatMode = PlayerCharacter.IsCombatModeActive();
	Policy.bAttacking = PlayerCharacter.IsAttacking();
	Policy.bDodging = PlayerCharacter.IsDodging();
	Policy.bHitReacting = PlayerCharacter.IsHitReacting();
	if (const UProject_JCombatAnimProfile* CombatAnimProfile = PlayerCharacter.GetCombatAnimProfile())
	{
		Policy.bAllowSprintInCombat = CombatAnimProfile->bAllowSprintInCombat;
		Policy.bInterruptIntroOnHit = CombatAnimProfile->bInterruptCombatIntroOnHit;
	}
	return Policy;
}
}

void AProject_JPlayerCharacter::ApplyCombatRotationMode(bool bEnableCombatRotation)
{
	// Physical facing is part of the predicted Mover command. GASP handles pose/root offset.
	// Reconcile the actual flags: possession and Blueprint input can change
	// them even when the combat tag and the active profile are unchanged.
	if (bUseControllerRotationYaw) bUseControllerRotationYaw = false;
	const bool bStrafeRequested = bEnableCombatRotation && ShouldUseCombatRotationMode();
	if (WantsStrafe() != bStrafeRequested) SetStrafe(bStrafeRequested);
}



bool AProject_JPlayerCharacter::IsCombatActionBlockingSprint() const
{
	auto Policy = BuildCombatMovementPolicy(*this);
	const auto* ASC = Policy.bDodging ? GetAbilitySystemComponent() : nullptr;
	const auto* Dash = ASC ? Cast<UProject_JGameplayAbility_Dash>(ASC->GetAnimatingAbility()) : nullptr;
	if (Dash && Dash->PreservesSprintDuringDash())
	{
		// Dash owns displacement. Keep the underlying sprint gait available at its handoff.
		Policy.bDodging = false;
	}
	return Policy.IsSprintBlocked();
}

void AProject_JPlayerCharacter::UpdateMaxWalkSpeed()
{
	SetSprint(IsSprintLocomotionAllowed());
}



bool AProject_JPlayerCharacter::ShouldUseCombatRotationMode() const
{
	const UProject_JCombatAnimProfile* Profile = GetCombatAnimProfile();
	return !Profile || Profile->bUseCombatRotationMode;
}

bool AProject_JPlayerCharacter::ShouldInterruptCombatIntroOnHit() const
{
	FProject_JCombatMovementPolicy Policy = BuildCombatMovementPolicy(*this);
	if (!GetCombatAnimProfile())
	{
		Policy.bInterruptIntroOnHit = bInterruptCombatIntroOnHit;
	}
	return Policy.ShouldInterruptIntroOnHit();
}

bool AProject_JPlayerCharacter::IsSprintLocomotionAllowed() const
{
	return CombatStateComponent && CombatStateComponent->IsSprintTagActive() && !IsCombatActionBlockingSprint();
}

bool AProject_JPlayerCharacter::IsSprintInputDirectionAllowed() const
{
	// Simulated proxies have no raw input. Their replicated Sprint tag remains authoritative.
	if (!IsLocallyControlled() || !IsCombatModeActive())
	{
		return true;
	}

	const UProject_JCombatAnimProfile* CombatAnimProfile = GetCombatAnimProfile();
	if (!CombatAnimProfile || !CombatAnimProfile->bAllowSprintInCombat)
	{
		return false;
	}

 return UProject_JGroundMovementLibrary::SupportsStrafeSprint(
  FVector(SprintMoveInput.Y,SprintMoveInput.X,0.),FVector::ForwardVector);
}

bool AProject_JPlayerCharacter::IsJumpLocomotionAllowed() const
{
	auto Policy = BuildCombatMovementPolicy(*this);
	if (Policy.bAttacking)
	{
		const auto* ASC = GetAbilitySystemComponent();
		const auto* Action = ASC ? Cast<UProject_JGameplayAbility_Melee>(ASC->GetAnimatingAbility()) : nullptr;
		if (Action && Action->AllowsLocomotionJump()) Policy.bAttacking = false;
	}
	return Policy.IsJumpAllowed();
}





bool AProject_JPlayerCharacter::IsCombatLocomotionOverlayAllowed() const
{
	return BuildCombatMovementPolicy(*this).IsCombatLocomotionOverlayAllowed();
}

void AProject_JPlayerCharacter::StartSprint()
{
	bSprintInputHeld = true;
	RefreshSprintAbilityFromInput();
}

void AProject_JPlayerCharacter::StopSprint()
{
	bSprintInputHeld = false;
	CancelAbilitiesByTag(SprintAbilityTag);
}

void AProject_JPlayerCharacter::UpdateSprintInputFromMove(const FVector2D& MoveInput)
{
	SprintMoveInput = MoveInput.GetClampedToMaxSize(1.0f);
	RefreshSprintAbilityFromInput();
}

bool AProject_JPlayerCharacter::ShouldRequestSprintAbility() const
{
	return bSprintInputHeld && IsSprintInputDirectionAllowed();
}

void AProject_JPlayerCharacter::RefreshSprintAbilityFromInput()
{
	if (!IsLocallyControlled())
	{
		return;
	}

	const bool bSprintAbilityActive = CombatStateComponent && CombatStateComponent->IsSprintTagActive();
	if (ShouldRequestSprintAbility())
	{
		if (!bSprintAbilityActive)
		{
			TryActivateAbilityByTag(SprintAbilityTag);
		}
	}
	else if (bSprintAbilityActive)
	{
		CancelAbilitiesByTag(SprintAbilityTag);
	}
}
