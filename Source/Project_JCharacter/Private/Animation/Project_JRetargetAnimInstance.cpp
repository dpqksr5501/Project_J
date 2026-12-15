#include "Animation/Project_JRetargetAnimInstance.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "Animation/Project_JBiomechanicalRecovery.h"
#include "GameFramework/Pawn.h"
#include "Movement/Project_JMovementQueries.h"
// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/Project_JCharacterAnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/Project_JCharacterAnimProfile.h"
#include "Animation/Project_JRetargetBodyProfile.h"
#include "Animation/Project_JRetargetAnimInstanceProxy.h"
#include "Animation/Project_JHandContact.h"
#include "Animation/Project_JAnimationQualityPolicy.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "HAL/IConsoleManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/Project_JWeaponPresentationComponent.h"
#include "Components/Project_JAnimationUpdateCoordinatorComponent.h"
#include "Combat/Project_JCombatStyleDefinition.h"
#include "GameFramework/Character.h"
#include "Project_JPlayerCharacter.h"
#include "AbilitySystemGlobals.h"
#include "AbilitySystemComponent.h"
#include "Project_JGameplayTags.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
TAutoConsoleVariable<int32> SecondaryMotionBudget(TEXT("ProjectJ.AnimationQuality.SecondaryMotionBudget.Enabled"), 1,
	TEXT("Accessory-only BoolAlpha policy for explicitly opted-in body graphs. 0 restores their previous policy; source gameplay pose/contact/cadence is unchanged."));
TAutoConsoleVariable<int32> SecondaryMotionMinDisableTier(TEXT("ProjectJ.AnimationQuality.SecondaryMotionBudget.MinDisableTier"), 1,
	TEXT("Observed distance tier at or above which opted-in remote accessory RigidBody simulation yields (1=Mid >=25m, 2=Far >=60m). Local and Near (<25m) stay full."));
}

void UProject_JRetargetAnimInstance::BeginDestroy()
{
	if (CachedPresentationComp.IsValid())
	{
		CachedPresentationComp->UnregisterRetargetAnimInstance(this);
	}
	Super::BeginDestroy();
}

void UProject_JRetargetAnimInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	SnapshotRightInputPoseContact = SnapshotLeftInputPoseContact = {};
	// A reinitialized/rebound visual instance must not remain registered with
	// its previous presentation owner, including dedicated-server early exits.
	if (CachedPresentationComp.IsValid()) CachedPresentationComp->UnregisterRetargetAnimInstance(this);
	CachedPresentationComp.Reset(); CachedWeaponComponent.Reset();
	RightWristTarget = LeftWristTarget = FTransform::Identity;
	bRightContactTargetValid = bLeftContactTargetValid = false;
	bHasValidRightSnapshot = bHasValidLeftSnapshot = bHasPrimaryHandSpaceGripSnapshot = false;
	bUsePrimaryHandSpaceGrip = false;
	RightGripAlpha = LeftGripAlpha = GripIKAlpha = 0.f;
	SmoothedLeftContactAlpha = LeftCarryAlphaSnapshot = 0.f;
	bUseAuthoredCarryRotation = false;
	bHasActiveHandContact = false;
	bEnableSecondaryMotion = true;

#if WITH_EDITOR
	if (USkeletalMeshComponent* Mesh = GetOwningComponent(); Mesh && !Mesh->GetOwner()
		&& Mesh->GetPostProcessInstance() == this && Mesh->GetWorld()
		&& Mesh->GetWorld()->WorldType == EWorldType::EditorPreview)
	{
		// Persona's asset tooltip sets the mesh on an actorless component.
		// The engine IK Rig node queries goal components through an owning actor.
		Mesh->SetDisablePostProcessBlueprint(true);
	}
#endif

	// Dedicated server: completely disable tick on follower visual mesh to avoid any wasted evaluation
	if (const UWorld* World = GetWorld())
	{
		if (World->GetNetMode() == NM_DedicatedServer)
		{
			bEnableFollowerRetarget = false;
			bEnableSecondaryMotion = false;
			if (USkeletalMeshComponent* OwningComp = GetOwningComponent();
				OwningComp && OwningComp != Project_J::Movement::FindPoseSource(TryGetPawnOwner()))
			{
				OwningComp->SetComponentTickEnabled(false);
			}
			return;
		}
	}

	if (USkeletalMeshComponent* OwningComp = GetOwningComponent();
		OwningComp && OwningComp != Project_J::Movement::FindPoseSource(TryGetPawnOwner()) &&
		!OwningComp->IsUsingExternalTickRateControl())
	{
		// This is a standalone default. A coordinator/allocator already owns the
		// active visibility contract and its saved authored value across reinit.
		// A source post-process preserves the gameplay mesh's policy even when
		// modular avatars hide that mesh and render only its pose followers.
		OwningComp->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	}

	if (APawn* OwnerPawn = TryGetPawnOwner())
	{
		CachedPresentationComp = OwnerPawn->FindComponentByClass<UProject_JWeaponPresentationComponent>();
		if (CachedPresentationComp.IsValid())
		{
			CachedPresentationComp->RegisterRetargetAnimInstance(this);
		}
	}
}

void UProject_JRetargetAnimInstance::UpdateWeaponTarget(USceneComponent* InWeaponComponent, FName InSocketName)
{
	CachedWeaponComponent = InWeaponComponent;
	if (!InSocketName.IsNone())
	{
		PrimaryGripSocketName = InSocketName;
	}
}

void UProject_JRetargetAnimInstance::NativeUninitializeAnimation()
{
	// An uninitialized instance may stay alive until GC or be reused. End its
	// event subscription now, rather than waiting for BeginDestroy/reinitialize.
	if (CachedPresentationComp.IsValid()) CachedPresentationComp->UnregisterRetargetAnimInstance(this);
	CachedPresentationComp.Reset();CachedWeaponComponent.Reset();
	SnapshotRightInputPoseContact = SnapshotLeftInputPoseContact = {};
	bHasValidRightSnapshot = bHasValidLeftSnapshot = bHasPrimaryHandSpaceGripSnapshot = false;
	bEnableSecondaryMotion = false;
	bRightContactTargetValid = bLeftContactTargetValid = bUsePrimaryHandSpaceGrip = false;
	RightGripAlpha = LeftGripAlpha = GripIKAlpha = 0.f;
	SmoothedLeftContactAlpha = LeftCarryAlphaSnapshot = 0.f;
	bUseAuthoredCarryRotation = false;
	bHasActiveHandContact = false;
	GetProxyOnGameThread<FProject_JRetargetAnimInstanceProxy>().HandContacts = {};
	GripTargetSnapshotFrame = GripPoseEvaluationFrame = MAX_uint64;
	Super::NativeUninitializeAnimation();
}

void UProject_JRetargetAnimInstance::SetCombatMode(bool bInCombatMode)
{
	bIsCombatMode = bInCombatMode;
}

FProject_JHandGripCalibration UProject_JRetargetAnimInstance::GetHandGripCalibration() const
{
	check(IsInGameThread());
	if (const auto* Profile = GetResolvedHandGripProfile()) return Profile->Calibration;
	return Project_J::Animation::ResolveHandGripCalibration(Cast<APawn>(TryGetPawnOwner()), HandGripProfile);
}

FAnimInstanceProxy* UProject_JRetargetAnimInstance::CreateAnimInstanceProxy()
{ return new FProject_JRetargetAnimInstanceProxy(this); }
void UProject_JRetargetAnimInstance::DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy)
{ delete static_cast<FProject_JRetargetAnimInstanceProxy*>(Proxy); }

const UProject_JRetargetBodyProfile* UProject_JRetargetAnimInstance::GetRetargetBodyProfile() const
{
	check(IsInGameThread());
	const auto* Body = RetargetBodyProfile.Get();
	if (!Body)
	{
		// An explicit visual-body selection already owns precedence. Resolve the
		// pawn/archetype only for the fallback, without adding cached lifetime state.
		const auto* Player = Cast<AProject_JPlayerCharacter>(TryGetPawnOwner());
		const auto* CharacterProfile = Player ? Player->GetCharacterAnimProfile() : nullptr;
		Body = CharacterProfile ? CharacterProfile->RetargetBodyProfile.Get() : nullptr;
	}
	const auto* Mesh = GetSkelMeshComponent();
	return Body && Body->Family && Mesh && Mesh->GetSkeletalMeshAsset() &&
		Body->Family->TargetSkeleton == Mesh->GetSkeletalMeshAsset()->GetSkeleton() ? Body : nullptr;
}

const UProject_JHandGripProfile* UProject_JRetargetAnimInstance::GetResolvedHandGripProfile() const
{
	check(IsInGameThread());
	// Existing explicit graph overrides retain priority during gradual migration.
	if (HandGripProfile) return HandGripProfile;
	if (const auto* Body = GetRetargetBodyProfile()) if (Body->HandGrip) return Body->HandGrip;
	const auto* Player = Cast<AProject_JPlayerCharacter>(TryGetPawnOwner());
	const auto* Profile = Player ? Player->GetCharacterAnimProfile() : nullptr;
	return Profile ? Profile->HandGripProfile.Get() : nullptr;
}

Project_J::Animation::FResolvedHandContact UProject_JRetargetAnimInstance::GetBodyHandContact(
	bool bPrimary, const FProject_JHandGripCalibration& Calibration) const
{
	check(IsInGameThread());
	const auto* Mesh = GetSkelMeshComponent();
	if (!Mesh) return {};
	return Project_J::Animation::ResolveHandContact(*Mesh,
		bPrimary ? Calibration.PrimaryPalmSocketName : Calibration.SecondaryPalmSocketName,
		bPrimary ? Calibration.PrimaryArm.Hand : Calibration.SecondaryArm.Hand,
		Calibration.MissingPalmPolicy == EProject_JMissingPalmPolicy::LegacyWristOrigin);
}

void UProject_JRetargetAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_RetargetBody_Snapshot);
	Super::NativeUpdateAnimation(DeltaSeconds);
	GripTargetSnapshotFrame = MAX_uint64;
	SnapshotRightInputPoseContact = SnapshotLeftInputPoseContact = {};

	// Per-frame snapshot initialization to eliminate stale transforms
	bEnableSecondaryMotion = true;
	bHasValidRightSnapshot = false;
	bPrimaryIKSuppressedSnapshot = false;
	bContactRecoverySnapshot = false;
	bHasValidLeftSnapshot = false;
	TargetRightAlphaSnapshot = 0.0f;
	TargetLeftAlphaSnapshot = 0.0f;
	LeftCarryAlphaSnapshot = 0.0f;
	SnapshotRightElbowTarget = FVector::ZeroVector;
	SnapshotLeftElbowTarget = FVector::ZeroVector;
	SnapshotLeftGripInPrimaryHandSpace = FTransform::Identity;
	SnapshotPrimaryHandBoneName = NAME_None;
	bHasPrimaryHandSpaceGripSnapshot = false;
	bAuthoredCarryRotationSnapshot = false;
	bCarryOverlapsActionSnapshot = false;
	bPassiveLeftActionBlendSnapshot = false;
	bScalePassiveGripFromInputPoseSnapshot = false;

	// Dedicated server early-out: visual IK and retargeting evaluation are client-only concerns.
	if (const UWorld* World = GetWorld())
	{
		if (World->GetNetMode() == NM_DedicatedServer)
		{
			bEnableFollowerRetarget = false;
			bEnableSecondaryMotion = false;
			return;
		}
	}

	APawn* OwnerPawn = TryGetPawnOwner();
	if (CachedPresentationComp.IsValid() && CachedPresentationComp->GetOwner() != OwnerPawn)
	{
		CachedPresentationComp->UnregisterRetargetAnimInstance(this);
		CachedPresentationComp.Reset();
		CachedWeaponComponent.Reset();
	}
	if (!OwnerPawn)
	{
		return;
	}

	// Capture one complete policy each update. A missing/replaced source returns
	// to the standalone contract instead of retaining another source's Hidden tier.
	FProject_JAnimOptimizationPolicy Policy;
	const USkeletalMeshComponent* LeaderMesh = Project_J::Movement::FindPoseSource(OwnerPawn);
	const UAnimInstance* LeaderAnim = LeaderMesh ? LeaderMesh->GetAnimInstance() : nullptr;
	if (const auto* CharacterAnim = Cast<UProject_JCharacterAnimInstance>(LeaderAnim))
	{
		Policy = CharacterAnim->GetCurrentOptimizationPolicy();
	}
	CurrentQualityTier = Policy.Tier;
	bEnableFollowerRetarget = Policy.bEnableFollowerRetarget;
	bTierAllowsHandIK = Policy.bEnableHandIK;
	bTierAllowsFootIK = Policy.bEnableFootIK;
	bTierAllowsRetargetIK = Policy.bEnableRetargetIK;
	RetargetIKLODThreshold = Policy.RetargetIKLODThreshold;
	RetargetLODThreshold = Policy.RetargetLODThreshold;

	// Early out if tier forbids Follower Retarget / Hand IK or if character is off-screen/hidden
	const bool bDirectBody = GetOwningComponent() == LeaderMesh;
	bEnableSecondaryMotion = CurrentQualityTier != EProject_JAnimBudgetTier::Hidden && (bDirectBody || bEnableFollowerRetarget);
	if (bAllowSecondaryMotionBudget)
	{
	ProjectJ::Animation::FSecondaryMotionObservation Secondary;
	Secondary.bRouteAllows = bEnableSecondaryMotion;
	Secondary.bEnabled = SecondaryMotionBudget.GetValueOnGameThread() != 0;
	Secondary.bAssetOptIn = bAllowSecondaryMotionBudget;
	Secondary.bLocal = ProjectJ::Animation::IsLocalPlayerAvatar(OwnerPawn);
	const auto* BodyMesh = GetOwningComponent();
	Secondary.bOptOut = (LeaderMesh && LeaderMesh->ComponentTags.Contains(TEXT("NoVisualBudget"))) ||
		(BodyMesh && BodyMesh->ComponentTags.Contains(TEXT("NoVisualBudget")));
	if (Secondary.bEnabled && !Secondary.bLocal)
	{
		const auto* Coordinator = OwnerPawn->FindComponentByClass<UProject_JAnimationUpdateCoordinatorComponent>();
		Secondary.bOptOut |= !Coordinator || !Coordinator->IsVisualBudgetEnabled();
	}
	if (const auto* Budgeted = Cast<UProject_JBudgetedSkeletalMeshComponent>(LeaderMesh))
	{
		Secondary.bOptOut |= !Budgeted->bAllowProjectBudget;
		Secondary.DistanceTier = Budgeted->GetObservedAnimationDistanceTier();
	}
	bEnableSecondaryMotion = ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary);
	if (bEnableSecondaryMotion && Secondary.bEnabled && !Secondary.bLocal && !Secondary.bOptOut && Secondary.DistanceTier.IsSet())
	{
		const float MinDisableTier = static_cast<float>(FMath::Clamp(SecondaryMotionMinDisableTier.GetValueOnGameThread(), 1, 3));
		const float Tier = Secondary.DistanceTier.GetValue();
		if (FMath::IsFinite(Tier) && Tier >= MinDisableTier)
		{
			bEnableSecondaryMotion = false;
		}
	}
	}
	if ((!bDirectBody && !bEnableFollowerRetarget) || !bTierAllowsHandIK || CurrentQualityTier == EProject_JAnimBudgetTier::Hidden)
	{
		return;
	}

	// 2. Synchronize combat state deterministically from local gameplay authority / ASC
	const auto* PlayerChar = Cast<AProject_JPlayerCharacter>(OwnerPawn);
	if (PlayerChar)
	{
		bIsCombatMode = PlayerChar->IsCombatModeActive();
	}
	else if (const UAbilitySystemComponent* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(OwnerPawn))
	{
		bIsCombatMode = ASC->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_CombatMode);
	}

	USkeletalMeshComponent* OwningComp = GetOwningComponent();
	if (!OwningComp)
	{
		return;
	}
	SnapshotOwningCompWorldTransform = OwningComp->GetComponentTransform();
	GripTargetSnapshotFrame = GFrameCounter;

	auto& BodyProxy = GetProxyOnGameThread<FProject_JRetargetAnimInstanceProxy>();
	const auto* Shared = BodyProxy.Anchors.IsSet() ? &BodyProxy.Anchors.GetValue() : nullptr;
	TOptional<FProject_JHandGripCalibration> LocalCalibration;
	if (!Shared) LocalCalibration.Emplace(GetHandGripCalibration());
	const auto& Calibration = Shared ? Shared->Calibration : LocalCalibration.GetValue();
	SnapshotOffHandReachability = Calibration.OffHandReachability.IsValid()
		? Calibration.OffHandReachability : FProject_JOffHandReachabilitySettings{};
	SnapshotSecondaryReachMode = EProject_JOffHandReachMode::UseProfileDefault;

	// Check whether leader AttackRecovery (pure runtime biomechanical recovery) currently owns post-attack upper-body motion.
	// Suppress passive off-hand carry during early/mid recovery so the off-hand stays in clean pure FK
	// and never chases the weapon behind the head/back before it re-enters the front combat guard (85%..99% catch)!
	const bool bScaleFromInputPose = bDirectBody && GetRetargetProxyOnGameThread().HasHandContactGoals();
	bool bRecoveryOwnsGrip = false;
	float RecoveryPassiveGripScale = 1.0f;
	if (const auto* PlayerLeader = Cast<UProject_JPlayerAnimInstance>(LeaderAnim))
	{
		float RecoveryPhase = 0.0f;
		bRecoveryOwnsGrip = PlayerLeader->GetAttackRecoveryOwnership(RecoveryPhase);
		if (bRecoveryOwnsGrip && !bScaleFromInputPose)
		{
			RecoveryPassiveGripScale = Project_J::Animation::BioRecovery::EvaluatePassiveGripScale(
				SnapshotOffHandReachability.RecoveryPassiveGripSuppressEndPhase, RecoveryPhase);
		}
	}

	// 3. Check Leader AnimInstance curves (supports authored high-precision Float Curves on attack montages)
	float LeaderLeftCurveValue = -1.0f;
	float LeaderRightCurveValue = -1.0f;
	float LeftCarryAlpha = 0.0f;
	float ActionWeight = 0.f;
	bool bActionPlaying = false;
	bool bAuthoredCarryRotation = false;
	if (LeaderAnim)
	{
		if (!LeftHandIKCurveName.IsNone())
		{
			float Val = 0.0f;
			if (LeaderAnim->GetCurveValue(LeftHandIKCurveName, Val))
			{
				LeaderLeftCurveValue = FMath::Clamp(Val, 0.0f, 1.0f);
			}
		}
		if (!RightHandIKCurveName.IsNone())
		{
			float Val = 0.0f;
			if (LeaderAnim->GetCurveValue(RightHandIKCurveName, Val))
			{
				LeaderRightCurveValue = FMath::Clamp(Val, 0.0f, 1.0f);
			}
		}
		if (bDirectBody)
		{
			const auto* ContactStyle = PlayerChar ? PlayerChar->GetCombatConfiguration().PassiveLeftGripStyle.Get() : nullptr;
			const auto& ReleaseSlots = (ContactStyle ? ContactStyle : GetDefault<UProject_JCombatStyleDefinition>())
				->PassiveLeftGripReleaseSlots;
			const auto* Montage = ReleaseSlots.IsEmpty() ? nullptr : LeaderAnim->GetCurrentActiveMontage();
			for (const FName Slot : ReleaseSlots)
			{
				bActionPlaying |= Montage && Montage->IsValidSlot(Slot);
				ActionWeight = FMath::Max(ActionWeight, LeaderAnim->GetSlotMontageGlobalWeight(Slot));
			}
			ActionWeight = FMath::Clamp(ActionWeight, 0.f, 1.f);
			bCarryOverlapsActionSnapshot = bActionPlaying || ActionWeight > UE_SMALL_NUMBER;
			float Carry = 0.f;
			if (bIsCombatMode && !bActionPlaying && LeaderAnim->GetCurveValue(Project_J::Animation::LeftHandCarryIKCurve, Carry))
				LeftCarryAlpha = FMath::Min(FMath::Clamp(Carry, 0.f, 1.f), 1.f - ActionWeight) * RecoveryPassiveGripScale;
			float AuthoredRotation = 0.f;
			bAuthoredCarryRotation = LeaderAnim->GetCurveValue(Project_J::Animation::LeftHandCarryAuthoredRotationCurve, AuthoredRotation)
				&& AuthoredRotation > UE_SMALL_NUMBER;
		}
	}

	// The presentation component owns grip availability, including disabled contact.
	if (!CachedPresentationComp.IsValid())
	{
		CachedPresentationComp = OwnerPawn->FindComponentByClass<UProject_JWeaponPresentationComponent>();
		if (CachedPresentationComp.IsValid()) CachedPresentationComp->RegisterRetargetAnimInstance(this);
	}

	if (auto* Presentation = CachedPresentationComp.Get())
	{
		const FProject_JWeaponGripTargets GripTargets = Presentation->GetWeaponGripTargetsForAnimation(DeltaSeconds);
		bContactRecoverySnapshot = GripTargets.bContactRecovery;
		if (bDirectBody && !GripTargets.SourcePoseBone.IsNone())
		{
			if (GripTargets.bHasPrimaryGrip) SnapshotRightInputPoseContact = {GripTargets.SourcePoseBone, GripTargets.PrimaryGripInSourcePose};
			if (GripTargets.bHasSecondaryGrip && !GripTargets.bHasPrimaryHandSpaceGrip)
				SnapshotLeftInputPoseContact = {GripTargets.SourcePoseBone, GripTargets.SecondaryGripInSourcePose};
		}
		if (GripTargets.bHasPrimaryGrip)
		{
			SnapshotRightGripWorldTransform = GripTargets.PrimaryGripWorldTransform;
			bHasValidRightSnapshot = true;
			bPrimaryIKSuppressedSnapshot = GripTargets.bPrimaryIKSuppressedByAttachment;
			// The visible hand already drives an attached weapon. An authored curve
			// cannot reintroduce a self-following primary-hand IK loop in this mode.
			const float PrimaryBaseAlpha = GripTargets.bPrimaryIKSuppressedByAttachment
				? 0.0f : ((!GripTargets.bContactRecovery && LeaderRightCurveValue >= 0.0f) ? LeaderRightCurveValue : GripTargets.PrimaryIKAlpha);
			TargetRightAlphaSnapshot = bIsCombatMode
				? (bEnableCombatGripIK ? PrimaryBaseAlpha : 0.0f)
				: PrimaryBaseAlpha;
		}
		if (GripTargets.bHasSecondaryGrip)
		{
			SnapshotLeftGripWorldTransform = GripTargets.SecondaryGripWorldTransform;
			bHasValidLeftSnapshot = true;
			float SecondaryBaseAlpha = (!GripTargets.bContactRecovery && LeaderLeftCurveValue >= 0.0f)
				? LeaderLeftCurveValue : GripTargets.SecondaryIKAlpha;
			const bool bPassiveHandCarry = LeaderLeftCurveValue < 0.f &&
				GripTargets.DriveMode == EProject_JWeaponGripDriveMode::PrimaryHand &&
				GripTargets.bHasPrimaryHandSpaceGrip && !Presentation->IsTwoHandGripActive();
			if (bPassiveHandCarry && bEnableCombatGripIK)
			{
				LeftCarryAlphaSnapshot = LeftCarryAlpha;
				bAuthoredCarryRotationSnapshot = bAuthoredCarryRotation;
				// An action or post-attack recovery owns the hand until the weapon re-enters the front guard.
				bScalePassiveGripFromInputPoseSnapshot = bScaleFromInputPose;
				bPassiveLeftActionBlendSnapshot = bCarryOverlapsActionSnapshot || bRecoveryOwnsGrip;
				SecondaryBaseAlpha *= (bActionPlaying ? 0.f : 1.f - ActionWeight) * RecoveryPassiveGripScale;
			}
			SnapshotSecondaryReachMode = GripTargets.SecondaryReachMode;
			TargetLeftAlphaSnapshot = bIsCombatMode
				? (bEnableCombatGripIK ? SecondaryBaseAlpha : 0.0f)
				: SecondaryBaseAlpha;
			if (GripTargets.bHasPrimaryHandSpaceGrip)
			{
				SnapshotLeftGripInPrimaryHandSpace = GripTargets.SecondaryGripInPrimaryHandSpace;
				SnapshotPrimaryHandBoneName = GripTargets.PrimaryHandBoneName;
				bHasPrimaryHandSpaceGripSnapshot = true;
			}
		}
	}

	else
	{
		// Auto-detect fallback only when enabled explicitly
		if (bAutoDetectWeaponIfNull && !CachedWeaponComponent.IsValid())
		{
			TArray<USceneComponent*> Components;
			OwnerPawn->GetComponents(Components);
			for (USceneComponent* Comp : Components)
			{
				if (Comp && Comp->DoesSocketExist(PrimaryGripSocketName))
				{
					CachedWeaponComponent = Comp;
					break;
				}
			}

			if (!CachedWeaponComponent.IsValid())
			{
				TArray<AActor*> AttachedActors;
				OwnerPawn->GetAttachedActors(AttachedActors);
				for (AActor* Attached : AttachedActors)
				{
					if (Attached)
					{
						TArray<USceneComponent*> AttachedComponents;
						Attached->GetComponents(AttachedComponents);
						for (USceneComponent* AttachedComp : AttachedComponents)
						{
							if (AttachedComp && AttachedComp->DoesSocketExist(PrimaryGripSocketName))
							{
								CachedWeaponComponent = AttachedComp;
								break;
							}
						}
						if (CachedWeaponComponent.IsValid())
						{
							break;
						}
					}
				}
			}
		}

		USceneComponent* WeaponComp = CachedWeaponComponent.Get();
		if (WeaponComp && WeaponComp->DoesSocketExist(PrimaryGripSocketName))
		{
			SnapshotRightGripWorldTransform = WeaponComp->GetSocketTransform(PrimaryGripSocketName, RTS_World);
			bHasValidRightSnapshot = true;
			// In sheathed state (weapon on back): Right hand alpha is 0.0 unless combat mode is active
			// In combat state (weapon drawn): Right hand aligns to grip if enabled (or driven by curve)
			const float PrimaryFallbackAlpha = (LeaderRightCurveValue >= 0.0f) ? LeaderRightCurveValue : 1.0f;
			TargetRightAlphaSnapshot = bIsCombatMode ? (bEnableCombatGripIK ? PrimaryFallbackAlpha : 0.0f) : 0.0f;
		}
		else
		{
			bHasValidRightSnapshot = false;
			TargetRightAlphaSnapshot = 0.0f;
		}

		if (WeaponComp && WeaponComp->DoesSocketExist(SecondaryGripSocketName))
		{
			SnapshotLeftGripWorldTransform = WeaponComp->GetSocketTransform(SecondaryGripSocketName, RTS_World);
			bHasValidLeftSnapshot = true;
			// Secondary hand only follows if driven by curve; otherwise 0.0 in idle/run
			const float SecondaryFallbackAlpha = (LeaderLeftCurveValue >= 0.0f) ? LeaderLeftCurveValue : 0.0f;
			TargetLeftAlphaSnapshot = bIsCombatMode ? (bEnableCombatGripIK ? SecondaryFallbackAlpha : 0.0f) : 0.0f;
		}
		else
		{
			bHasValidLeftSnapshot = false;
			TargetLeftAlphaSnapshot = 0.0f;
		}
	}

	// A weapon can expose a left grip while the current pose releases the hand.
	// Only prepare a target for an active contact or a release still being interpolated.
	const bool bLeftReleaseInProgress = !bContactRecoverySnapshot && !bPassiveLeftActionBlendSnapshot &&
		SmoothedLeftContactAlpha > UE_SMALL_NUMBER;
	if (TargetLeftAlphaSnapshot <= UE_SMALL_NUMBER && LeftCarryAlphaSnapshot <= UE_SMALL_NUMBER && !bLeftReleaseInProgress)
	{
		bHasValidLeftSnapshot = false;
		SnapshotLeftInputPoseContact = {};
	}

	// Resolve authored body anchors once per animation update, on the game thread.
	// The shared value conversion has exactly one owner. Solver inputs are WRIST
	// targets; neither a graph node nor a downstream rig should convert them again.
	{
		auto ResolveWristTarget = [this, OwningComp, &Calibration, &BodyProxy, Shared, PrimaryHand = SnapshotPrimaryHandBoneName](bool bPrimary,
			const FTransform& BodyOffset, FTransform& InOutGripWorld, FTransform* InOutHandSpace)
		{
			const Project_J::Animation::FResolvedHandContact Contact =
				Shared ? Shared->Hands[bPrimary ? 0 : 1] : GetBodyHandContact(bPrimary, Calibration);
#if !UE_BUILD_SHIPPING
			if (Shared)
			{
				BodyProxy.bSharedWrist = true;
				if (BodyProxy.ContactMode & 4)
				{
					const auto Reference = GetBodyHandContact(bPrimary, GetHandGripCalibration());
					ensureAlwaysMsgf(Contact.Hand == Reference.Hand && Contact.Status == Reference.Status &&
						Contact.PalmInHand.Equals(Reference.PalmInHand), TEXT("Remote hand anchor mismatch"));
				}
			}
#endif
			if (!Contact.IsValid()) { return false; }
			const FVector WristScale = Contact.Hand.IsNone() ? OwningComp->GetComponentScale()
				: OwningComp->GetBoneTransform(Contact.Hand, RTS_World).GetScale3D();
			FTransform Wrist;
			if (!Project_J::Animation::MakeWristContactTarget(InOutGripWorld, Contact.PalmInHand, BodyOffset, Wrist, WristScale)) { return false; }
			InOutGripWorld = Wrist;
			auto& PoseContact = bPrimary ? SnapshotRightInputPoseContact : SnapshotLeftInputPoseContact;
			if (PoseContact.IsValid())
			{
				const FVector AnchorScale = OwningComp->GetBoneTransform(PoseContact.Bone, RTS_World).GetScale3D();
				if (!Project_J::Animation::IsPositiveUniformContactScale(AnchorScale) ||
					!Project_J::Animation::MakeWristContactTarget(PoseContact.Wrist, Contact.PalmInHand, BodyOffset, Wrist, WristScale / AnchorScale))
				{ PoseContact = {}; return false; }
				PoseContact.Wrist = Wrist;
			}
			if (InOutHandSpace)
			{
				const FVector PrimaryScale = PrimaryHand.IsNone() ? OwningComp->GetComponentScale()
					: OwningComp->GetBoneTransform(PrimaryHand, RTS_World).GetScale3D();
				if (PrimaryScale.ContainsNaN() || PrimaryScale.GetAbs().GetMin() <= UE_KINDA_SMALL_NUMBER ||
					!Project_J::Animation::MakeWristContactTarget(*InOutHandSpace, Contact.PalmInHand, BodyOffset, Wrist, WristScale / PrimaryScale)) { return false; }
				*InOutHandSpace = Wrist;
			}
			return true;
		};
		if (bHasValidRightSnapshot)
		{
			bHasValidRightSnapshot = ResolveWristTarget(true,
				Calibration.PrimaryHandOffset, SnapshotRightGripWorldTransform, nullptr);
		}
		if (bHasValidLeftSnapshot)
		{
			bHasValidLeftSnapshot = ResolveWristTarget(false,
				Calibration.SecondaryHandOffset, SnapshotLeftGripWorldTransform,
				bHasPrimaryHandSpaceGripSnapshot ? &SnapshotLeftGripInPrimaryHandSpace : nullptr);
		}
		SnapshotRightElbowTarget = Calibration.PrimaryElbowTarget;
		SnapshotLeftElbowTarget = Calibration.SecondaryElbowTarget;
		if (!bHasValidRightSnapshot) SnapshotRightInputPoseContact = {};
		if (!bHasValidLeftSnapshot) SnapshotLeftInputPoseContact = {};
	}
}

const FProject_JRetargetAnimInstanceProxy& UProject_JRetargetAnimInstance::GetRetargetProxyOnGameThread() const
{
	return GetProxyOnGameThread<FProject_JRetargetAnimInstanceProxy>();
}

void UProject_JRetargetAnimInstance::NativeThreadSafeUpdateAnimation(float DeltaSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_RetargetBody_ContactMath);
	Super::NativeThreadSafeUpdateAnimation(DeltaSeconds);

	// Worker-thread evaluation: purely math on captured snapshots
	if (bHasValidRightSnapshot)
	{
		const FTransform LocalGrip = SnapshotRightGripWorldTransform.GetRelativeTransform(SnapshotOwningCompWorldTransform);
		RightGripLocation = LocalGrip.GetLocation();
		RightGripRotation = LocalGrip.Rotator();
	}
	else
	{
		RightGripLocation = FVector::ZeroVector;
		RightGripRotation = FRotator::ZeroRotator;
	}
	RightWristTarget = FTransform(RightGripRotation, RightGripLocation);
	bRightContactTargetValid = bHasValidRightSnapshot;

	if (bHasValidLeftSnapshot)
	{
		const FTransform LocalGrip = SnapshotLeftGripWorldTransform.GetRelativeTransform(SnapshotOwningCompWorldTransform);
		LeftGripLocation = LocalGrip.GetLocation();
		LeftGripRotation = LocalGrip.Rotator();
	}
	else
	{
		LeftGripLocation = FVector::ZeroVector;
		LeftGripRotation = FRotator::ZeroRotator;
	}
	LeftWristTarget = FTransform(LeftGripRotation, LeftGripLocation);
	bLeftContactTargetValid = bHasValidLeftSnapshot;
	bUsePrimaryHandSpaceGrip = bHasValidLeftSnapshot && bHasPrimaryHandSpaceGripSnapshot;
	LeftGripInPrimaryHandSpace = bUsePrimaryHandSpaceGrip ? SnapshotLeftGripInPrimaryHandSpace : FTransform::Identity;
	PrimaryHandBoneName = bUsePrimaryHandSpaceGrip ? SnapshotPrimaryHandBoneName : NAME_None;
	RightElbowTarget = SnapshotRightElbowTarget;
	LeftElbowTarget = SnapshotLeftElbowTarget;

	// Smoothly interpolate IK alphas to eliminate snapping between states
	RightGripAlpha = bHasValidRightSnapshot && !bPrimaryIKSuppressedSnapshot
		? (bContactRecoverySnapshot ? TargetRightAlphaSnapshot
			: FMath::FInterpTo(RightGripAlpha, TargetRightAlphaSnapshot, DeltaSeconds, GripInterpSpeed)) : 0.0f;
	SmoothedLeftContactAlpha = bHasValidLeftSnapshot
		? ((bContactRecoverySnapshot || bPassiveLeftActionBlendSnapshot) ? TargetLeftAlphaSnapshot
			: FMath::FInterpTo(SmoothedLeftContactAlpha, TargetLeftAlphaSnapshot, DeltaSeconds, GripInterpSpeed)) : 0.0f;
	// Carry already follows the pose blend. Filtering it a second time lets
	// locomotion pull on the arm after an action has taken full pose ownership.
	LeftGripAlpha = bHasValidLeftSnapshot ? FMath::Max(SmoothedLeftContactAlpha, LeftCarryAlphaSnapshot) : 0.0f;
	bUseAuthoredCarryRotation = bHasValidLeftSnapshot && bAuthoredCarryRotationSnapshot && LeftCarryAlphaSnapshot > UE_SMALL_NUMBER
		&& LeftCarryAlphaSnapshot >= SmoothedLeftContactAlpha;
	GripIKAlpha = RightGripAlpha;
	bHasActiveHandContact = RightGripAlpha > UE_SMALL_NUMBER || LeftGripAlpha > UE_SMALL_NUMBER;

	// Native thread-safe update precedes the graph update for the same proxy.
	// Publish the final interpolated values, retaining the current frame's input-pose references.
	auto& Contacts = GetProxyOnAnyThread<FProject_JRetargetAnimInstanceProxy>().HandContacts;
	Contacts.PoseContacts[0] = SnapshotRightInputPoseContact;
	Contacts.PoseContacts[1] = SnapshotLeftInputPoseContact;
	Contacts.WristTargets[0] = RightWristTarget;
	Contacts.WristTargets[1] = LeftWristTarget;
	Contacts.Alphas[0] = bRightContactTargetValid ? RightGripAlpha : 0.f;
	Contacts.Alphas[1] = bLeftContactTargetValid ? LeftGripAlpha : 0.f;
	Contacts.PrimaryHandBone = PrimaryHandBoneName;
	Contacts.LeftWristInPrimaryHand = LeftGripInPrimaryHandSpace;
	Contacts.bUsePrimaryHandSpace = bUsePrimaryHandSpaceGrip;
	Contacts.bUseAuthoredCarryRotation = UsesAuthoredCarryRotation();
	Contacts.bLimitCarryReach = ShouldLimitCarryReach();
	Contacts.bScalePassiveGripFromInputPose = bScalePassiveGripFromInputPoseSnapshot;
	Contacts.OffHandReachability = SnapshotOffHandReachability;
	Contacts.SecondaryReachMode = SnapshotSecondaryReachMode;
}

void UProject_JRetargetAnimInstance::NativePostEvaluateAnimation()
{
	Super::NativePostEvaluateAnimation();
	GripPoseEvaluationFrame = GFrameCounter;
#if !UE_BUILD_SHIPPING
	const auto& BodyProxy = GetRetargetProxyOnGameThread();
	RemoteContactWork = (BodyProxy.Anchors.IsSet() ? 1 : 0) | (BodyProxy.bSharedWrist ? 2 : 0) | (BodyProxy.bPreparedFoot ? 4 : 0);
#endif
}
