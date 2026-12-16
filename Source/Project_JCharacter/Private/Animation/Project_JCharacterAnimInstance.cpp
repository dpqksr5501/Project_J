#include "Animation/Project_JCharacterAnimInstance.h"
#include "Animation/AnimClassInterface.h"
#include "Animation/AnimMontage.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JCharacterAnimInstanceProxy.h"
#include "Animation/Project_JLocomotionProfile.h"
#include "Animation/Project_JCombatAnimProfile.h"
#include "Animation/Project_JWeaponAnimProfile.h"
#include "Animation/Project_JRiderAnimationProfile.h"
#include "Project_JPlayerCharacter.h"
#include "Mount/Project_JMountComponent.h"
#include "Mount/Project_JMountCharacter.h"
#include "Mount/Project_JFlyingMountCharacter.h"
#include "Mount/Project_JMountMoverComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "MoverDataModelTypes.h"

namespace
{
TAutoConsoleVariable<int32> CVarRemoteMidNPCControlRig(
	TEXT("ProjectJ.AnimationQuality.RemoteMidNPCControlRig"), 0,
	TEXT("0 disables generic FAnimNode_ControlRig (e.g. NPC foot placement) on DedicatedServer, Hidden, and non-gameplay Mid/Far remote NPCs (>=25m) while preserving Near (<25m) and GameplayPose. 1 keeps legacy always-on behavior."));
}

UProject_JCharacterAnimInstance::UProject_JCharacterAnimInstance() { bUseMultiThreadedAnimationUpdate=true; }
void UProject_JCharacterAnimInstance::NativeInitializeAnimation()
{
 VisualUpdate = {};
 bHasStateControllerFootContactCurves=bHasStateControllerFootPhaseHistory=false;
 CachedStateControllerLeftFootContact=CachedStateControllerRightFootContact=0.f;
 StateControllerFootPhaseHistory=EProject_JStateControllerFoot::None;
 RestoreManagedControlRigGates();
 CacheManagedControlRigGates();
 Super::NativeInitializeAnimation();
}
void UProject_JCharacterAnimInstance::NativeUninitializeAnimation()
{
 RestoreManagedControlRigGates();
 Super::NativeUninitializeAnimation();
}
void UProject_JCharacterAnimInstance::CacheManagedControlRigGates()
{
 ManagedControlRigGates.Reset();
 if (!ShouldManageGenericControlRigLOD()) return;
 const IAnimClassInterface* AnimClass = IAnimClassInterface::GetFromClass(GetClass());
 if (!AnimClass) return;
 static const FName ControlRigStructName(TEXT("AnimNode_ControlRig"));
 static const FName LODThresholdPropName(TEXT("LODThreshold"));
 for (const FStructProperty* NodeProp : AnimClass->GetAnimNodeProperties())
 {
  if (!NodeProp || !NodeProp->Struct || NodeProp->Struct->GetFName() != ControlRigStructName) continue;
  if (const FIntProperty* LODProp = CastField<FIntProperty>(NodeProp->Struct->FindPropertyByName(LODThresholdPropName)))
  {
   void* NodeAddr = NodeProp->ContainerPtrToValuePtr<void>(this);
   if (int32* ThresholdPtr = LODProp->ContainerPtrToValuePtr<int32>(NodeAddr))
   {
    ManagedControlRigGates.Add({ ThresholdPtr, *ThresholdPtr });
   }
  }
 }
}
void UProject_JCharacterAnimInstance::RestoreManagedControlRigGates()
{
 for (const FManagedControlRigGate& Gate : ManagedControlRigGates)
 {
  if (Gate.LODThresholdPtr) *Gate.LODThresholdPtr = Gate.AuthoredLODThreshold;
 }
 ManagedControlRigGates.Reset();
}
void UProject_JCharacterAnimInstance::UpdateManagedControlRigGates()
{
 if (ManagedControlRigGates.IsEmpty()) return;
 bool bSuppress = IsDedicatedServerAnimationContext()
  || CurrentOptimizationPolicy.Tier == EProject_JAnimBudgetTier::Hidden;
 if (!bSuppress && CVarRemoteMidNPCControlRig.GetValueOnGameThread() == 0)
 {
  const auto* BudgetMesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(GetSkelMeshComponent());
  const bool bGameplayPose = BudgetMesh && BudgetMesh->HasGameplayPoseDemand();
  const bool bMidOrFar = CurrentOptimizationPolicy.Tier >= EProject_JAnimBudgetTier::Mid
   || (BudgetMesh && BudgetMesh->GetAnimationDistanceTier() >= 1.f);
  bSuppress = !bGameplayPose && bMidOrFar;
 }
 for (const FManagedControlRigGate& Gate : ManagedControlRigGates)
 {
  if (Gate.LODThresholdPtr) *Gate.LODThresholdPtr = bSuppress ? -2 : Gate.AuthoredLODThreshold;
 }
}
void UProject_JCharacterAnimInstance::FVisualUpdateState::UpdateForecast(const FProject_JAnimMovementThreadSafeData& Movement)
{
 FutureTrajectoryVelocity = Movement.FutureTrajectoryVelocity;
 FutureTrajectoryTurnAngle = Movement.FutureTrajectoryTurnAngle;
 bHasTrajectory = Movement.bHasTrajectory;
}

void UProject_JCharacterAnimInstance::FVisualUpdateState::Capture(const FProject_JAnimThreadSafeData& Data)
{
 Velocity = Data.Movement.Velocity;
 Acceleration = Data.Movement.Acceleration;
 GroundSpeed = Data.Movement.GroundSpeed;
 FullBodyMontageWeight = Data.Montage.FullBodyMontageWeight;
 bHasMoveInput = Data.Input.bHasMoveInput;
 bIsInAir = Data.Air.bIsInAir;
 bCombatActive = Data.Combat.bIsAttacking || Data.Combat.bIsDodging || Data.Combat.bIsHitReacting;
 UpdateForecast(Data.Movement);
}

void UProject_JCharacterAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
 TRACE_CPUPROFILER_EVENT_SCOPE(Project_J_AnimNativeUpdate);
 Super::NativeUpdateAnimation(DeltaSeconds);
 if (NeedsOwnerReferenceRefresh()) CacheOwnerReferences();
 if (IsPrimaryMeshAnimInstance()) ApplyOptimizationPolicy(BuildOptimizationPolicy());
 UpdateManagedControlRigGates();
 FProject_JAnimThreadSafeData Data;
 Data.DeltaTime=DeltaSeconds;
 if (OwningCharacter)
 {
  Data.Movement.Velocity=OwningCharacter->GetVelocity();
  Data.Movement.GroundSpeed=Data.Movement.Velocity.Size2D();
  const auto Local=OwningCharacter->GetActorQuat().UnrotateVector(Data.Movement.Velocity);
  Data.Movement.RelativeVelocityDirection=Data.Movement.GroundSpeed>UE_SMALL_NUMBER ? FMath::RadiansToDegrees(FMath::Atan2(Local.Y,Local.X)):0.f;
  // Common Mover owners include NPCs; the player-specific combat/aim helper
  // below is not a physical-state producer. Keep UObject/input queries on GT.
  const auto* Mover=OwningCharacter->GetMover();
  const FCharacterDefaultInputs* Input=nullptr;
  if (IsValid(OwningCharacter.Get()) && !OwningCharacter->IsActorBeingDestroyed() && OwningCharacter->HasActorBegunPlay() &&
      IsValid(Mover) && !Mover->IsBeingDestroyed() && Mover->IsRegistered() && Mover->HasBeenInitialized() && Mover->HasBegunPlay() &&
      Mover->GetOwner()==OwningCharacter.Get() && Mover->GetWorld()==OwningCharacter->GetWorld())
  {
   Data.Air.bIsInAir=Mover->IsAirborne();
   Data.Air.bIsFalling=Mover->IsFalling();
   Input=Mover->GetLastInputCmd().InputCollection.FindDataByType<FCharacterDefaultInputs>();
   Data.Input.bHasMoveInput=Input && !Input->GetMoveInput_WorldSpace().IsNearlyZero();
  }
  if (OwningPlayerCharacter) FillPlayerThreadSafeData(Data, Input ? Input->ControlRotation : OwningCharacter->GetBaseAimRotation());
  FillMountThreadSafeData(Data);
  FillMontageThreadSafeData(Data);
 }
 VisualUpdate.Capture(Data);
 GetProxyOnGameThread<FProject_JCharacterAnimInstanceProxy>().QueueGameThreadData(MoveTemp(Data));
}
void UProject_JCharacterAnimInstance::NativeThreadSafeUpdateAnimation(float DeltaSeconds)
{
	// NativeUpdate publishes after proxy PreUpdate. Consume before native state
	// decisions as well as graph traversal: otherwise current Strafe direction
	// reaches Chooser one frame before the trajectory used to admit its pivot.
	auto& Proxy = GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>();
	Proxy.ConsumeQueuedGameThreadData();
	// The engine owns update/evaluation ordering for both primary and linked
	// instances. Copy only immutable snapshot values here: state-controller values
	// can change later during graph traversal and must keep their existing getters.
	const auto& Snapshot = Proxy.GetThreadSafeData();
	GraphAimYaw = Snapshot.Aim.AimYaw;
	GraphAimPitch = Snapshot.Aim.AimPitch;
	GraphAimOffsetAlpha = Snapshot.Aim.AimOffsetAlpha;
	GraphCombatSpeed = Snapshot.Movement.GroundSpeed;
	GraphCombatDirection = Snapshot.Movement.RelativeVelocityDirection;
	GraphCombatWeaponLayerWeight = Snapshot.Combat.WeaponLayerWeight;
	// This callback is part of UE's thread-safe update phase, but the Task Graph
	// may execute that phase as a foreground task. Record UE's runtime state so
	// Insights distinguishes actual parallel evaluation from foreground work.
	TRACE_CPUPROFILER_EVENT_SCOPE(Project_J_AnimNativeThreadSafeUpdate);
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(IsInGameThread() ? TEXT("ProjectJ_AnimThreadSafeUpdate_GameThread") : TEXT("ProjectJ_AnimThreadSafeUpdate_Worker"));
	if (IsRunningParallelEvaluation())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Project_J_AnimNativeThreadSafeUpdate_ParallelEvaluation);
		Super::NativeThreadSafeUpdateAnimation(DeltaSeconds);
	}
	else
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Project_J_AnimNativeThreadSafeUpdate_Foreground);
		Super::NativeThreadSafeUpdateAnimation(DeltaSeconds);
	}
}
void UProject_JCharacterAnimInstance::NativePostEvaluateAnimation()
{
	// Post-evaluate is intentionally measured separately from NativeUpdate and
	// NativeThreadSafeUpdate. Its thread lane in Insights distinguishes the
	// completion-side contact-curve work from worker-side graph evaluation.
	TRACE_CPUPROFILER_EVENT_SCOPE(Project_J_AnimNativePostEvaluate);
	Super::NativePostEvaluateAnimation();

	if (!IsPrimaryMeshAnimInstance())
	{
		return;
	}
	float LeftContact = 0.0f;
	float RightContact = 0.0f;
	static const FName LeftContactName(TEXT("contact_l")), RightContactName(TEXT("contact_r"));
	const bool bHasLeftContact = GetCurveValue(LeftContactName, LeftContact);
	const bool bHasRightContact = GetCurveValue(RightContactName, RightContact);
	bHasStateControllerFootContactCurves = bHasLeftContact && bHasRightContact;
	if (bHasStateControllerFootContactCurves)
	{
		CachedStateControllerLeftFootContact = FMath::Clamp(LeftContact, 0.0f, 1.0f);
		CachedStateControllerRightFootContact = FMath::Clamp(RightContact, 0.0f, 1.0f);
		const float ContactDelta = CachedStateControllerLeftFootContact - CachedStateControllerRightFootContact;
		if (FMath::Abs(ContactDelta) >= StateControllerFootContactDifferenceThreshold)
		{
			StateControllerFootPhaseHistory = ContactDelta < 0.0f
				? EProject_JStateControllerFoot::Left
				: EProject_JStateControllerFoot::Right;
			bHasStateControllerFootPhaseHistory = true;
		}
	}
	else
	{
		CachedStateControllerLeftFootContact = 0.0f;
		CachedStateControllerRightFootContact = 0.0f;
	}
}
FAnimInstanceProxy* UProject_JCharacterAnimInstance::CreateAnimInstanceProxy()
{
	return new FProject_JCharacterAnimInstanceProxy(this);
}
void UProject_JCharacterAnimInstance::DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy)
{
	delete InProxy;
}
bool UProject_JCharacterAnimInstance::IsPrimaryMeshAnimInstance() const
{
	return OwningCharacter &&
		OwningCharacter->GetMesh() &&
		OwningCharacter->GetMesh()->GetAnimInstance() == this;
}
const UProject_JLocomotionProfile* UProject_JCharacterAnimInstance::GetLocomotionProfile() const
{
	return OwningPlayerCharacter ? OwningPlayerCharacter->GetLocomotionProfile() : nullptr;
}
EProject_JStateControllerFoot UProject_JCharacterAnimInstance::ResolveStateControllerFootFromContactCurves(
	const bool bAllowPhaseHistoryFallback,
	EProject_JStateControllerFootSelectionReason& OutReason) const
{
	auto UsePhaseHistoryOrDefault = [this, bAllowPhaseHistoryFallback, &OutReason]()
	{
		if (bAllowPhaseHistoryFallback && bHasStateControllerFootPhaseHistory)
		{
			OutReason = EProject_JStateControllerFootSelectionReason::PhaseHistoryFallback;
			return StateControllerFootPhaseHistory;
		}

		OutReason = EProject_JStateControllerFootSelectionReason::DefaultFootFallback;
		return StateControllerNoPhaseFootFallback;
	};

	if (!bHasStateControllerFootContactCurves)
	{
		OutReason = EProject_JStateControllerFootSelectionReason::MissingContactCurve;
		return UsePhaseHistoryOrDefault();
	}

	const bool bLeftUnplanted = CachedStateControllerLeftFootContact < StateControllerFootContactDifferenceThreshold;
	const bool bRightUnplanted = CachedStateControllerRightFootContact < StateControllerFootContactDifferenceThreshold;
	if (bLeftUnplanted && bRightUnplanted)
	{
		OutReason = EProject_JStateControllerFootSelectionReason::BothFeetUnplanted;
		return UsePhaseHistoryOrDefault();
	}

	const float ContactDelta = CachedStateControllerLeftFootContact - CachedStateControllerRightFootContact;
	if (FMath::Abs(ContactDelta) < StateControllerFootContactDifferenceThreshold)
	{
		OutReason = EProject_JStateControllerFootSelectionReason::ContactsTooSimilar;
		return UsePhaseHistoryOrDefault();
	}

	// A _Lfoot/_Rfoot one-shot begins by moving that foot. Pick the foot with
	// lower contact (the current swing/airborne foot) to continue the stride.
	if (ContactDelta < 0.0f)
	{
		OutReason = EProject_JStateControllerFootSelectionReason::LeftFootLowerContact;
		return EProject_JStateControllerFoot::Left;
	}

	OutReason = EProject_JStateControllerFootSelectionReason::RightFootLowerContact;
	return EProject_JStateControllerFoot::Right;
}
EProject_JAnimationLocomotionMode UProject_JCharacterAnimInstance::GetThreadSafeLocomotionMode() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().LocomotionMode;
}
bool UProject_JCharacterAnimInstance::GetThreadSafeIsFalling() const
{
 return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Air.bIsFalling;
}
FVector UProject_JCharacterAnimInstance::GetThreadSafeVelocity() const
{
 return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Movement.Velocity;
}
float UProject_JCharacterAnimInstance::GetThreadSafeFullBodyMontageWeight() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Montage.FullBodyMontageWeight;
}
bool UProject_JCharacterAnimInstance::GetThreadSafeIsCombatMode() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Combat.bIsCombatMode;
}
bool UProject_JCharacterAnimInstance::GetThreadSafeUsesFullBodyCombatLocomotion() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Combat.PresentationMode ==
		EProject_JCombatAnimationPresentationMode::FullBodyLocomotion;
}
bool UProject_JCharacterAnimInstance::GetThreadSafeIsMounted() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Mount.bIsMounted;
}
bool UProject_JCharacterAnimInstance::GetThreadSafeMountedIsFlying() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Mount.bIsFlying;
}
bool UProject_JCharacterAnimInstance::GetThreadSafeMountedIsGliding() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Mount.bIsGliding;
}
float UProject_JCharacterAnimInstance::GetThreadSafeMountedSpeed() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Mount.Speed;
}
float UProject_JCharacterAnimInstance::GetThreadSafeMountedVerticalSpeed() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Mount.VerticalSpeed;
}
bool UProject_JCharacterAnimInstance::GetThreadSafeHasMountedHandIKTargets() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Mount.bHasHandIKTargets;
}
FVector UProject_JCharacterAnimInstance::GetThreadSafeMountedLeftHandTargetComponentSpace() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Mount.LeftHandTargetComponentSpace;
}
FVector UProject_JCharacterAnimInstance::GetThreadSafeMountedRightHandTargetComponentSpace() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Mount.RightHandTargetComponentSpace;
}
FGameplayTagContainer UProject_JCharacterAnimInstance::GetThreadSafeMountedAnimationTags() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Mount.AnimationTags;
}
bool UProject_JCharacterAnimInstance::GetThreadSafeMountedHasAnimationTag(FGameplayTag Tag) const
{
	return Tag.IsValid() &&
		GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Mount.AnimationTags.HasTag(Tag);
}
float UProject_JCharacterAnimInstance::GetThreadSafeMountedTransitionBlendTime() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Mount.TransitionBlendTime;
}
void UProject_JCharacterAnimInstance::FillPlayerThreadSafeData(FProject_JAnimThreadSafeData& Data, const FRotator& AimRotation) const
{
	check(OwningPlayerCharacter);

	Data.Combat.bIsCombatMode = OwningPlayerCharacter->IsCombatModeActive();
	Data.Combat.bIsAttacking = OwningPlayerCharacter->IsAttacking();
	Data.Combat.bIsDodging = OwningPlayerCharacter->IsDodging();
	Data.Combat.bIsHitReacting = OwningPlayerCharacter->IsHitReacting();
	Data.Combat.bIsPlayingCombatIntro = OwningPlayerCharacter->IsCombatIntroPlaying();
	Data.Combat.bIsPlayingCombatOutro = OwningPlayerCharacter->IsCombatOutroPlaying();
	Data.Combat.WeaponLayerWeight = OwningPlayerCharacter->GetCombatWeaponLayerWeight();
	if (const UProject_JWeaponAnimProfile* WeaponAnimProfile = OwningPlayerCharacter->GetWeaponAnimProfile())
	{
		Data.Combat.PresentationMode = WeaponAnimProfile->CombatPresentationMode;
	}

	const FRotator ActorRotation = OwningCharacter->GetActorRotation();
	Data.Aim.AimYaw = FMath::Clamp(FMath::FindDeltaAngleDegrees(ActorRotation.Yaw, AimRotation.Yaw), -MaxAimYaw, MaxAimYaw);
	Data.Aim.AimPitch = FMath::Clamp(FRotator::NormalizeAxis(AimRotation.Pitch), -MaxAimPitch, MaxAimPitch);
	const auto* CombatProfile=OwningPlayerCharacter->GetCombatAnimProfile();
	Data.Aim.AimOffsetAlpha=Data.Combat.bIsCombatMode ? (CombatProfile?CombatProfile->CombatAimAlpha:CombatAimAlpha) : 0.f;
}
void UProject_JCharacterAnimInstance::FillMountThreadSafeData(FProject_JAnimThreadSafeData& Data) const
{
	if (!OwningPlayerCharacter)
	{
		return;
	}

	Data.LocomotionMode = OwningPlayerCharacter->GetAnimationLocomotionMode();

	const UProject_JMountComponent* MountComponent = OwningPlayerCharacter->GetMountComponent();
	const AProject_JMountCharacter* MountedMount = MountComponent ? MountComponent->GetMountedMount() : nullptr;
	if (!MountedMount)
	{
		if (const AProject_JMountMoverPawn* MoverMount = Cast<AProject_JMountMoverPawn>(OwningPlayerCharacter->GetAttachParentActor()))
		{
			Data.LocomotionMode = EProject_JAnimationLocomotionMode::Mounted;
			Data.Mount.bIsMounted = true;
			if (const UProject_JRiderAnimationProfile* RiderProfile = MoverMount->GetRiderAnimationProfile())
			{
				Data.Mount.AnimationTags = RiderProfile->AnimationTags;
				Data.Mount.TransitionBlendTime = RiderProfile->TransitionBlendTime;
			}
			const FVector MountVelocity = MoverMount->GetVelocity();
			Data.Mount.Speed = MountVelocity.Size2D();
			Data.Mount.VerticalSpeed = MountVelocity.Z;
			Data.Mount.bIsFlying = MoverMount->IsFlying();
			if (const UProject_JMountMoverComponent* MM = MoverMount->GetMountMover())
			{
				Data.Mount.bIsGliding = MM->GetLatestMountSyncState().bIsGliding;
			}
			USkeletalMeshComponent* RiderMesh = OwningPlayerCharacter->GetMesh();
			FVector LeftHandTargetWorld, RightHandTargetWorld;
			if (RiderMesh && MoverMount->GetRiderHandIKTargets(LeftHandTargetWorld, RightHandTargetWorld))
			{
				const FTransform RiderMeshTransform = RiderMesh->GetComponentTransform();
				Data.Mount.LeftHandTargetComponentSpace = RiderMeshTransform.InverseTransformPosition(LeftHandTargetWorld);
				Data.Mount.RightHandTargetComponentSpace = RiderMeshTransform.InverseTransformPosition(RightHandTargetWorld);
				Data.Mount.bHasHandIKTargets = true;
			}
		}
		return;
	}

	// This snapshot describes the physical rider/mount relation. It must not
	// depend on the broader presentation context: a future vehicle context may
	// still use the same attachment and rider hand-target contract.
	Data.Mount.bIsMounted = true;
	if (const UProject_JRiderAnimationProfile* RiderProfile = MountedMount->GetRiderAnimationProfile())
	{
		Data.Mount.AnimationTags = RiderProfile->AnimationTags;
		Data.Mount.TransitionBlendTime = RiderProfile->TransitionBlendTime;
	}
	const FVector MountVelocity = MountedMount->GetVelocity();
	Data.Mount.Speed = MountVelocity.Size2D();
	Data.Mount.VerticalSpeed = MountVelocity.Z;

	if (const AProject_JFlyingMountCharacter* FlyingMount = Cast<AProject_JFlyingMountCharacter>(MountedMount))
	{
		Data.Mount.bIsFlying = FlyingMount->IsFlyingMount();
		Data.Mount.bIsGliding = FlyingMount->IsGliding();
	}

	USkeletalMeshComponent* RiderMesh = OwningPlayerCharacter->GetMesh();
	FVector LeftHandTargetWorld;
	FVector RightHandTargetWorld;
	if (RiderMesh && MountedMount->GetRiderHandIKTargetsWorld(LeftHandTargetWorld, RightHandTargetWorld))
	{
		const FTransform RiderMeshTransform = RiderMesh->GetComponentTransform();
		Data.Mount.LeftHandTargetComponentSpace = RiderMeshTransform.InverseTransformPosition(LeftHandTargetWorld);
		Data.Mount.RightHandTargetComponentSpace = RiderMeshTransform.InverseTransformPosition(RightHandTargetWorld);
		Data.Mount.bHasHandIKTargets = true;
	}
}

void UProject_JCharacterAnimInstance::FillMontageThreadSafeData(FProject_JAnimThreadSafeData& Data) const
{
 check(IsInGameThread());
 static const FName DefaultSlotName(TEXT("DefaultSlot"));
 Data.bIsLocallyControlled=IsLocallyControlledCharacter();
 Data.Montage.bFullBodyMontageActive=false;
 Data.Montage.bDefaultSlotActive=IsSlotActive(DefaultSlotName);
 Data.Montage.DefaultSlotLocalWeight=GetSlotMontageLocalWeight(DefaultSlotName);
 Data.Montage.FullBodyMontageWeight=Data.LocomotionMode==EProject_JAnimationLocomotionMode::OnFoot
  ? FMath::Clamp(GetSlotMontageGlobalWeight(DefaultSlotName),0.f,1.f):0.f;
 if (Data.LocomotionMode==EProject_JAnimationLocomotionMode::OnFoot)
  for (const auto* Instance:MontageInstances)
   if (Instance && Instance->Montage && Instance->Montage->IsValidSlot(DefaultSlotName) &&
       (Instance->IsPlaying() || Instance->GetWeight()>ZERO_ANIMWEIGHT_THRESH))
   { Data.Montage.bFullBodyMontageActive=true; break; }
}
FProject_JAnimPlaybackSnapshot UProject_JCharacterAnimInstance::GetPlaybackSnapshot() const
{
 return GetProxyOnGameThread<FProject_JCharacterAnimInstanceProxy>().GetLatestPostSelection();
}
FString UProject_JCharacterAnimInstance::GetAnimationDebugSummary() const
{
 const auto Playback=GetPlaybackSnapshot();
 return FString::Printf(TEXT("PlayerLocomotion Playback=%s Time=%.3f/%.3f Rate=%.3f Node=%d Weight=%.3f Frame=%llu Speed=%.1f Air=%d Montage=%.3f"),
  *Playback.SelectedAnimation.ToString(),Playback.SelectedAnimationTime,Playback.SelectedAnimationLength,
  Playback.WantedPlayRate,Playback.ProducerNodeIndex,Playback.CachedNodeWeight,Playback.CaptureFrame,
  VisualUpdate.GroundSpeed,VisualUpdate.bIsInAir,VisualUpdate.FullBodyMontageWeight);
}
bool UProject_JCharacterAnimInstance::NeedsFullRateVisualUpdate() const
{
 check(IsInGameThread());
 const bool bPivot = VisualUpdate.bHasMoveInput && VisualUpdate.Velocity.SizeSquared2D() > FMath::Square(50.f) &&
  !VisualUpdate.Acceleration.IsNearlyZero() &&
  FVector::DotProduct(VisualUpdate.Velocity.GetSafeNormal2D(), VisualUpdate.Acceleration.GetSafeNormal2D()) < .5f;
 return VisualUpdate.bIsInAir || VisualUpdate.bCombatActive || VisualUpdate.FullBodyMontageWeight > ZERO_ANIMWEIGHT_THRESH ||
  bPivot || FMath::Abs(VisualUpdate.FutureTrajectoryTurnAngle) >= 60.f;
}
