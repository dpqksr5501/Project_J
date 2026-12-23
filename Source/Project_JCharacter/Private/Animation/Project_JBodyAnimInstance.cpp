#include "Animation/Project_JBodyAnimInstance.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "Animation/Project_JBiomechanicalRecovery.h"
#include "GameFramework/Pawn.h"
#include "Movement/Project_JMovementQueries.h"
// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/Project_JCharacterAnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/Project_JCharacterAnimProfile.h"
#include "Animation/Project_JBodyAnimInstanceProxy.h"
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
TAutoConsoleVariable<int32> CVarRemoteMidHandIK(TEXT("ProjectJ.AnimationQuality.RemoteMidHandIK"), 0,
	TEXT("0 disables expensive GT weapon grip snapshot and worker HandIK on Mid/Far remote avatars (>=25m) while preserving Local, Near (<25m), and GameplayPose. 1 keeps legacy behavior."));
}

bool ProjectJ::Animation::CanSkipRemoteBodyPostProcess(UProject_JBudgetedSkeletalMeshComponent& Mesh)
{
	// A mesh budget does not authorize disabling an arbitrary post-process graph.
	const auto* Body = Cast<UProject_JBodyAnimInstance>(Mesh.GetPostProcessInstance());
	if (!Body || !Body->bAllowSecondaryMotionBudget || Body->bEnableSecondaryMotion ||
		CVarRemoteMidHandIK.GetValueOnGameThread() != 0 || KeepRemoteMidFootClearance()) return false;

	// A disabled graph cannot refresh its last bEnableSecondaryMotion snapshot.
	// Use the current observation and the same opt-out rules as the body update.
	const auto* Coordinator = Mesh.GetCachedAnimationUpdateCoordinator();
	FSecondaryMotionObservation Input;
	Input.bAssetOptIn = true;
	Input.bEnabled = SecondaryMotionBudget.GetValueOnGameThread() != 0;
	Input.MinDisableTier = SecondaryMotionMinDisableTier.GetValueOnGameThread();
	Input.DistanceTier = Mesh.GetObservedAnimationDistanceTier();
	Input.bOptOut = !Coordinator || !Coordinator->IsVisualBudgetEnabled();
	return !ResolveSecondaryMotionQuality(Input);
}

void UProject_JBodyAnimInstance::BeginDestroy()
{
	if (CachedPresentationComp.IsValid())
	{
		CachedPresentationComp->UnregisterBodyAnimInstance(this);
	}
	Super::BeginDestroy();
}

void UProject_JBodyAnimInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	SnapshotRightInputPoseContact = SnapshotLeftInputPoseContact = {};
	// A reinitialized/rebound visual instance must not remain registered with
	// its previous presentation owner, including dedicated-server early exits.
	if (CachedPresentationComp.IsValid()) CachedPresentationComp->UnregisterBodyAnimInstance(this);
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
	bEnableGarmentMotion = true;
	GarmentMotionIndices.Reset();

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
			bEnableSecondaryMotion = bEnableGarmentMotion = false;
			if (USkeletalMeshComponent* OwningComp = GetOwningComponent();
				OwningComp && OwningComp != Project_J::Movement::FindPoseSource(TryGetPawnOwner()))
			{
				OwningComp->SetComponentTickEnabled(false);
			}
			return;
		}
	}

	// Resolve the authored slots once per mesh binding. An incompatible outfit
	// must not suppress a different character's physics with a partial mapping.
	if (const auto* Mesh = GetOwningComponent())
	{
		for (const FName Name : GarmentMotionSlots)
		{
			const int32 Index = Mesh->GetMaterialIndex(Name);
			if (Index == INDEX_NONE)
			{
				GarmentMotionIndices.Reset();
				break;
			}
			GarmentMotionIndices.AddUnique(Index);
		}
	}

	if (USkeletalMeshComponent* OwningComp = GetOwningComponent();
		OwningComp && OwningComp != Project_J::Movement::FindPoseSource(TryGetPawnOwner()) &&
		!OwningComp->IsUsingExternalTickRateControl())
	{
		// This is a standalone default. A coordinator/allocator already owns the
		// active visibility contract and its saved authored value across reinit.
		// A source post-process preserves the gameplay mesh's policy.
		OwningComp->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	}

	if (APawn* OwnerPawn = TryGetPawnOwner())
	{
		CachedPresentationComp = OwnerPawn->FindComponentByClass<UProject_JWeaponPresentationComponent>();
		if (CachedPresentationComp.IsValid())
		{
			CachedPresentationComp->RegisterBodyAnimInstance(this);
		}
	}
}

void UProject_JBodyAnimInstance::UpdateWeaponTarget(USceneComponent* InWeaponComponent, FName InSocketName)
{
	CachedWeaponComponent = InWeaponComponent;
	if (!InSocketName.IsNone())
	{
		PrimaryGripSocketName = InSocketName;
	}
}

void UProject_JBodyAnimInstance::NativeUninitializeAnimation()
{
	// An uninitialized instance may stay alive until GC or be reused. End its
	// event subscription now, rather than waiting for BeginDestroy/reinitialize.
	if (CachedPresentationComp.IsValid()) CachedPresentationComp->UnregisterBodyAnimInstance(this);
	CachedPresentationComp.Reset();CachedWeaponComponent.Reset();
	SnapshotRightInputPoseContact = SnapshotLeftInputPoseContact = {};
	bHasValidRightSnapshot = bHasValidLeftSnapshot = bHasPrimaryHandSpaceGripSnapshot = false;
	bEnableSecondaryMotion = bEnableGarmentMotion = false;
	GarmentMotionIndices.Reset();
	bRightContactTargetValid = bLeftContactTargetValid = bUsePrimaryHandSpaceGrip = false;
	RightGripAlpha = LeftGripAlpha = GripIKAlpha = 0.f;
	SmoothedLeftContactAlpha = LeftCarryAlphaSnapshot = 0.f;
	bUseAuthoredCarryRotation = false;
	bHasActiveHandContact = false;
	GetProxyOnGameThread<FProject_JBodyAnimInstanceProxy>().HandContacts = {};
	GripTargetSnapshotFrame = GripPoseEvaluationFrame = MAX_uint64;
	Super::NativeUninitializeAnimation();
}

void UProject_JBodyAnimInstance::SetCombatMode(bool bInCombatMode)
{
	bIsCombatMode = bInCombatMode;
}

FProject_JHandGripCalibration UProject_JBodyAnimInstance::GetHandGripCalibration() const
{
	check(IsInGameThread());
	// Asset inspection runs on the class default object, which has no mesh outer.
	return Project_J::Animation::ResolveHandGripCalibration(
		HandGripProfile || IsTemplate() ? nullptr : TryGetPawnOwner(), HandGripProfile);
}

FAnimInstanceProxy* UProject_JBodyAnimInstance::CreateAnimInstanceProxy()
{ return new FProject_JBodyAnimInstanceProxy(this); }
void UProject_JBodyAnimInstance::DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy)
{ delete static_cast<FProject_JBodyAnimInstanceProxy*>(Proxy); }

const UProject_JHandGripProfile* UProject_JBodyAnimInstance::GetResolvedHandGripProfile() const
{
	check(IsInGameThread());
	if (HandGripProfile) return HandGripProfile;
	if (IsTemplate()) return nullptr;
	const auto* Player = Cast<AProject_JPlayerCharacter>(TryGetPawnOwner());
	const auto* Profile = Player ? Player->GetCharacterAnimProfile() : nullptr;
	return Profile ? Profile->HandGripProfile.Get() : nullptr;
}

Project_J::Animation::FResolvedHandContact UProject_JBodyAnimInstance::GetBodyHandContact(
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

void UProject_JBodyAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Body_Snapshot);
	Super::NativeUpdateAnimation(DeltaSeconds);
	GripTargetSnapshotFrame = MAX_uint64;
	SnapshotRightInputPoseContact = SnapshotLeftInputPoseContact = {};

	// Per-frame snapshot initialization to eliminate stale transforms
	bEnableSecondaryMotion = bEnableGarmentMotion = true;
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
			bEnableSecondaryMotion = bEnableGarmentMotion = false;
			return;
		}
	}

	APawn* OwnerPawn = TryGetPawnOwner();
	if (CachedPresentationComp.IsValid() && CachedPresentationComp->GetOwner() != OwnerPawn)
	{
		CachedPresentationComp->UnregisterBodyAnimInstance(this);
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
	bTierAllowsHandIK = Policy.bEnableHandIK;
	bTierAllowsFootIK = Policy.bEnableFootIK;

	const bool bDirectBody = GetOwningComponent() == LeaderMesh;
	const bool bIsLocalAvatar = ProjectJ::Animation::IsLocalPlayerAvatar(OwnerPawn);
	auto* BudgetedLeader = const_cast<UProject_JBudgetedSkeletalMeshComponent*>(Cast<UProject_JBudgetedSkeletalMeshComponent>(LeaderMesh));
	bEnableSecondaryMotion = CurrentQualityTier != EProject_JAnimBudgetTier::Hidden;
	if (bAllowSecondaryMotionBudget)
	{
		ProjectJ::Animation::FSecondaryMotionObservation Secondary;
		Secondary.MinDisableTier = SecondaryMotionMinDisableTier.GetValueOnGameThread();
		Secondary.bRouteAllows = bEnableSecondaryMotion;
		Secondary.bEnabled = SecondaryMotionBudget.GetValueOnGameThread() != 0;
		Secondary.bAssetOptIn = bAllowSecondaryMotionBudget;
		Secondary.bLocal = bIsLocalAvatar;
		const auto* BodyMesh = GetOwningComponent();
		Secondary.bOptOut = (LeaderMesh && LeaderMesh->ComponentTags.Contains(TEXT("NoVisualBudget"))) ||
			(BodyMesh && BodyMesh->ComponentTags.Contains(TEXT("NoVisualBudget")));
		if (Secondary.bEnabled && !Secondary.bLocal)
		{
			const auto* Coordinator = BudgetedLeader
				? BudgetedLeader->GetCachedAnimationUpdateCoordinator()
				: OwnerPawn->FindComponentByClass<UProject_JAnimationUpdateCoordinatorComponent>();
			Secondary.bOptOut |= !Coordinator || !Coordinator->IsVisualBudgetEnabled();
		}
		if (BudgetedLeader)
		{
			Secondary.bOptOut |= !BudgetedLeader->bAllowProjectBudget;
			Secondary.DistanceTier = BudgetedLeader->GetObservedAnimationDistanceTier();
		}
		bEnableSecondaryMotion = ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary);
	}
	// Appearance writes identical masks at every LOD. Hair and hand contact
	// remain independent when the last garment section leaves the outfit.
	bEnableGarmentMotion = bEnableSecondaryMotion;
	if (bEnableGarmentMotion && !GarmentMotionIndices.IsEmpty())
	{
		if (auto* Mesh = GetOwningComponent())
			bEnableGarmentMotion = GarmentMotionIndices.ContainsByPredicate(
				[Mesh](int32 Index) { return Mesh->IsMaterialSectionShown(Index, 0); });
	}
	if (!bTierAllowsHandIK || CurrentQualityTier == EProject_JAnimBudgetTier::Hidden)
	{
		return;
	}
	if (CVarRemoteMidHandIK.GetValueOnGameThread() == 0 && !bIsLocalAvatar)
	{
		const bool bGameplayPose = BudgetedLeader && BudgetedLeader->HasGameplayPoseDemand();
		const bool bMidOrFar = CurrentQualityTier >= EProject_JAnimBudgetTier::Mid
			|| (BudgetedLeader && BudgetedLeader->GetAnimationDistanceTier() >= 1.f);
		if (!bGameplayPose && bMidOrFar)
		{
			bTierAllowsHandIK = false;
			return;
		}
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

	auto& BodyProxy = GetProxyOnGameThread<FProject_JBodyAnimInstanceProxy>();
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
	const bool bScaleFromInputPose = bDirectBody && GetBodyProxyOnGameThread().HasHandContactGoals();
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
		if (CachedPresentationComp.IsValid()) CachedPresentationComp->RegisterBodyAnimInstance(this);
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

const FProject_JBodyAnimInstanceProxy& UProject_JBodyAnimInstance::GetBodyProxyOnGameThread() const
{
	return GetProxyOnGameThread<FProject_JBodyAnimInstanceProxy>();
}

void UProject_JBodyAnimInstance::NativeThreadSafeUpdateAnimation(float DeltaSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Body_ContactMath);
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
	auto& Contacts = GetProxyOnAnyThread<FProject_JBodyAnimInstanceProxy>().HandContacts;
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

void UProject_JBodyAnimInstance::NativePostEvaluateAnimation()
{
	Super::NativePostEvaluateAnimation();
	GripPoseEvaluationFrame = GFrameCounter;
#if !UE_BUILD_SHIPPING
	const auto& BodyProxy = GetBodyProxyOnGameThread();
	RemoteContactWork = (BodyProxy.Anchors.IsSet() ? 1 : 0) | (BodyProxy.bSharedWrist ? 2 : 0) | (BodyProxy.bPreparedFoot ? 4 : 0);
#endif
}
