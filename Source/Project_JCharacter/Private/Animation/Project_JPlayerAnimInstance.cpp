#include "Animation/Project_JPlayerAnimInstance.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Movement/Project_JMontageDashMove.h"
#include "Movement/Project_JMontageLocomotionHandoff.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Project_JHandContact.h"
#include "Animation/Project_JHandGripProfile.h"
#include "Animation/Project_JCharacterAnimProfile.h"
#include "Equipment/Project_JWeaponPresentationProfile.h"
#include "Components/Project_JWeaponPresentationComponent.h"
#include "Animation/Project_JAnimNotifyState_ComboWindow.h"
#include "Animation/Project_JAnimNotifyState_CombatPresentationCue.h"
#include "Animation/Project_JAnimNotifyState_TwoHandIK.h"
#include "Animation/Project_JAnimNotify_FoleyEvent.h"
#include "Movement/Project_JMoverLifecycle.h"
#include "Animation/Project_JCharacterAnimInstanceProxy.h"

#include "Animation/Project_JPreparedAnimTrajectory.h"
#include "Movement/Project_JMoverPawn.h"
#include "Movement/Project_JMoverComponent.h"
#include "Animation/Project_JLocomotionProfile.h"
#include "Movement/Project_JMoverInputs.h"
#include "Movement/Project_JMovementQueries.h"
#include "Project_JPlayerCharacter.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JCombatStyleDefinition.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Project_JLocomotionAnimStateComponent.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "DefaultMovementSet/Settings/CommonLegacyMovementSettings.h"
#include "MoverPoseSearchTrajectoryPredictor.h"
#include "PoseSearch/PoseSearchTrajectoryLibrary.h"
#include "Animation/AnimClassInterface.h"
#include "BlendStack/AnimNode_BlendStack.h"
#include "BoneControllers/AnimNode_Steering.h"
#include "Animation/AnimRootMotionProvider.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionLayeredMove.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "HAL/IConsoleManager.h"
#include "GameFramework/PlayerController.h"
#include "Animation/Project_JAnimationQualityPolicy.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#if !UE_BUILD_SHIPPING
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#endif

namespace
{
TAutoConsoleVariable<int32> PredictionRate(TEXT("ProjectJ.PlayerTrajectory.RemotePredictionHz"),60,
 TEXT("Mover presentation prediction for unprotected Mid/Far ground actors, 30..60 Hz. Local, air, attacks and sharp turns retain 60 Hz. Simulation rate is unchanged."));
TAutoConsoleVariable<int32> AttackRecoveryPresentation(TEXT("ProjectJ.Animation.AttackRecoveryPose"), 1,
 TEXT("Post-attack & cast recovery presentation: 0 = Off (Baseline), 1 = Pure Runtime Biomechanical Recovery (Default)."));
TAutoConsoleVariable<float> AttackRecoveryDurationScale(TEXT("ProjectJ.Animation.RecoveryDurationScale"), 1.0f,
 TEXT("Global runtime multiplier for post-attack recovery duration (clamped 0.4..2.0) for quick PIE tuning."));
}

int32 UProject_JPlayerAnimInstance::GetTrajectoryPredictionRate() const
{
 return MoverPredictor ? MoverPredictor->GetPredictionSamplingFrameRate().Numerator : 60;
}

void UProject_JPlayerAnimInstance::NativeInitializeAnimation()
{
#if WITH_EDITOR
 PendingGroundPoseIndexes.Reset();
 GroundPoseIndexStartup = EGroundPoseIndexStartup::Unrequested;
#endif
 bGroundSelectionDeferred = false;
 BindLocomotionSource(nullptr);
 // A retained anim instance must wait for this owner's first completed source
 // frame. Proxy reinitialization alone does not clear these graph admission flags.
 PlayerHasOwningActor = PlayerHasLocomotionSource = PlayerUseThreadSafeUpdateAnimation = false;
	Super::NativeInitializeAnimation();
	OnMontageBlendingOut.AddUniqueDynamic(this, &ThisClass::OnAttackRecoveryMontageBlendingOut);
}

void UProject_JPlayerAnimInstance::NativeUninitializeAnimation()
{
#if WITH_EDITOR
 PendingGroundPoseIndexes.Empty();
 GroundPoseIndexStartup = EGroundPoseIndexStartup::Unrequested;
#endif
 bGroundSelectionDeferred = false;
 OnMontageBlendingOut.RemoveDynamic(this, &ThisClass::OnAttackRecoveryMontageBlendingOut);
 BindLocomotionSource(nullptr);
 PlayerHasOwningActor = PlayerHasLocomotionSource = PlayerUseThreadSafeUpdateAnimation = false;
 Super::NativeUninitializeAnimation();
}

void UProject_JPlayerAnimInstance::BindLocomotionSource(UMoverComponent* Source)
{
 check(IsInGameThread());
 if (Source && LocomotionSource.Get()==Source) return;
 if(LocomotionSourceGeneration<MAX_uint64) ++LocomotionSourceGeneration;
 auto& Proxy = GetProxyOnGameThread<FProject_JCharacterAnimInstanceProxy>();
 Proxy.RetirePreparedTrajectory();
 Proxy.SetAttackRecoveryFrame({});
 SteeringSampleSequence.Reset();
 AttackRecoveryFrame = {};
 ObservedRecoveryMontage = INDEX_NONE;
 ObservedRecoveryAsset.Reset();
 CompletedRecoveryOwnership = {};
 bRecoveryPresentationEnabled = false;
 LastLocomotionEvaluationFrame = MAX_uint64;
 bGroundGraph = false;
 FutureMotion.Reset();
 if (auto* Previous=LocomotionSource.Get()) Previous->OnBasedMovementApplied.RemoveAll(this);
 LocomotionSource=Source;
 // These values belong to one physical source, not to the retained AnimInstance.
 // Prediction, direction derivatives and air episode identity must change owners
 // together with the based-movement subscription.
 PendingBasedMovementDelta=FTransform::Identity;
 MoverPredictor=nullptr;MoverTrajectory.Samples.Reset();PredictorYaw=0.f;
 bNeedsLocomotionHistorySeed=true;PlayerHasLocomotionSource=false;
 bGroundRecoveryEligible=true;
 GroundPresentationSeconds=TNumericLimits<double>::Max();
 ActiveAirEpisode=0;bAirEntryPending=bAirLoop=false;AirSelectedAsset=nullptr;
 CommittedAirQuery={};AirEntryStartTime=0.f;LastAirReselection=-1.;LastAirBlendTime=.15f;
 AirReselectionCount=AirTransitionEntryCount=AirLoopEntryCount=0;
 LastAirReselectionFromTime=LastAirReselectionToTime=0.f;
 PlayerCharacterProperties.LandVelocity = FVector::ZeroVector;
 PlayerHeavyLandSpeedThreshold = GetDefault<UProject_JLocomotionAnimStateComponent>()->HeavyLandSpeedThreshold;
 if (Source) Source->OnBasedMovementApplied.AddUniqueDynamic(this,&ThisClass::AccumulateBasedMovement);
}

void UProject_JPlayerAnimInstance::AccumulateBasedMovement(const FTransform& Delta,const FMoverTimeStep&)
{
 check(IsInGameThread());
 // Preserve Mover's world-space translation / quaternion delta convention.
 PendingBasedMovementDelta.AddToTranslation(Delta.GetTranslation());
 PendingBasedMovementDelta.SetRotation((Delta.GetRotation()*PendingBasedMovementDelta.GetRotation()).GetNormalized());
}

void UProject_JPlayerAnimInstance::UpdateActionLocomotionHandoff(FProject_JAnimThreadSafeData& Data)
{
	const FAnimMontageInstance* Instance = GetActiveMontageInstance();
	if (!Instance && HandoffMontageInstanceId != INDEX_NONE)
	{
		// A naturally fading montage is still a pose source after it leaves the active map.
		Instance = GetMontageInstanceForID(HandoffMontageInstanceId);
	}
	const auto* Handoff = Instance && Instance->Montage
		? Instance->Montage->FindMetaDataByClass<UProject_JMontageLocomotionHandoff>() : nullptr;
	if (!Handoff)
	{
		HandoffMontageInstanceId = INDEX_NONE;
		GraphRecoveryLocomotionWeight = GraphStationaryCastLegWeight = 0.f;
		return;
	}
	if (HandoffMontageInstanceId != Instance->GetInstanceID())
	{
		HandoffMontageInstanceId = Instance->GetInstanceID();
		GraphRecoveryLocomotionWeight = GraphStationaryCastLegWeight = 0.f;
		bRecoveryHasHandedOffLegs = false;
		bCastHasHandedOffLegs = false;
	}
	const float Position = Instance->GetPosition();
	Data.Montage.bReleasedLocomotion = Handoff->RecoveryStart >= 0.f && Position >= Handoff->RecoveryStart
		&& !Data.Movement.bHasGameplayRootMotion;
	// Root travel can create apparent speed even with no movement request. Observe
	// motion only after Mover has released it, and latch only within this montage visit.
	const bool bMoving = Data.Air.bIsInAir || Data.Input.bHasMoveInput || Data.Movement.GroundSpeed >= 20.f;
	// The optional authored return can still carry planar velocity after root ownership ends.
	const bool bHasIntent = Data.Air.bIsInAir || Data.Input.bHasMoveInput;
	bRecoveryHasHandedOffLegs |= Data.Montage.bReleasedLocomotion
		&& (Handoff->bKeepReturnTravelUntilMoveInput ? bHasIntent : bMoving);
	const float Target = bRecoveryHasHandedOffLegs ? 1.f : 0.f;
	const float Rate = FMath::Abs(Instance->GetPlayRate() * Instance->Montage->RateScale);
	const float MinBlendTime = AttackRecoveryPresentation.GetValueOnGameThread() > 0 ? 0.22f : 0.01f;
	// The previous evaluated pose owns the stance. Feed its IK release the
	// clean moving legs, not a second FK fade through the same attack pose.
	const bool bReleasingPlantedStep = bRecoveryHasHandedOffLegs
		&& CompletedRecoveryOwnership.PlantedVisit == HandoffMontageInstanceId
		&& CompletedRecoveryOwnership.StyleCacheKey == AttackRecoveryFrame.StyleCacheKey
		&& AttackRecoveryFrame.Visit == HandoffMontageInstanceId && AttackRecoveryFrame.bSettle
		&& AttackRecoveryFrame.bIsMoving && !AttackRecoveryFrame.bWeaponOwnsGrip;
	GraphRecoveryLocomotionWeight = bReleasingPlantedStep ? 1.f
		: FMath::FInterpConstantTo(GraphRecoveryLocomotionWeight, Target, Data.DeltaTime,
			Rate / FMath::Max(MinBlendTime, Handoff->RecoveryBlendTime));

	bCastHasHandedOffLegs |= bMoving;
	const bool bStationaryPose = !bCastHasHandedOffLegs
		&& Position >= Handoff->StationaryPoseWindow.X && Position < Handoff->StationaryPoseWindow.Y;
	const float CastTarget = bStationaryPose ? FMath::Clamp(Handoff->StationaryPoseWeight, 0.f, 1.f) : 0.f;
	GraphStationaryCastLegWeight = FMath::FInterpConstantTo(GraphStationaryCastLegWeight, CastTarget, Data.DeltaTime,
		CastTarget > GraphStationaryCastLegWeight ? 4.f : 12.f);
}

void UProject_JPlayerAnimInstance::OnAttackRecoveryMontageBlendingOut(UAnimMontage* Montage, bool bInterrupted)
{
	const auto* Observed = GetMontageInstanceForID(ObservedRecoveryMontage);
	if (bInterrupted && ObservedRecoveryAsset.Get() == Montage && (!Observed || Observed->IsStopped()))
	{
		AttackRecoveryFrame.bInterrupted = true;
		AttackRecoveryFrame.bSettle = AttackRecoveryFrame.bCapture = false;
		AttackRecoveryFrame.bGroundedStance = false;
		AttackRecoveryFrame.Visit = INDEX_NONE;
		CompletedRecoveryOwnership = {};
	}
}

bool UProject_JPlayerAnimInstance::GetAttackRecoveryOwnership(float& OutPhase) const
{
	check(IsInGameThread());
	OutPhase = CompletedRecoveryOwnership.UpperPhase;
	return CompletedRecoveryOwnership.Matches(AttackRecoveryFrame);
}

void UProject_JPlayerAnimInstance::UpdateAttackRecoveryPresentation(const FProject_JAnimThreadSafeData& Data, bool bDodgeTravel)
{
	const auto* Player = Cast<AProject_JPlayerCharacter>(TryGetPawnOwner());
	const auto* Mesh = GetSkelMeshComponent();
	const auto& Combat = Data.Combat;
	const auto* ActiveInstance = GetActiveMontageInstance();
	AttackRecoveryFrame.BladePlane.Shape.Reset();
	const bool bEnabled = Player && Mesh && !IsDedicatedServerAnimationContext()
		&& AttackRecoveryPresentation.GetValueOnGameThread() > 0
		&& Mesh->GetPredictedLODLevel() <= 1
		&& (Data.bIsLocallyControlled || (CurrentOptimizationPolicy.Tier <= EProject_JAnimBudgetTier::Near
			&& RemoteLocomotionLOD <= EProject_JRemoteLocomotionLOD::NearCompactMM))
		&& Data.LocomotionMode == EProject_JAnimationLocomotionMode::OnFoot && Combat.bIsCombatMode
		&& !Combat.bIsDodging && !Combat.bIsHitReacting && !Combat.bIsPlayingCombatIntro && !Combat.bIsPlayingCombatOutro
		&& !Player->IsDead_Implementation() && !bDodgeTravel;
	if (!bEnabled)
	{
		AttackRecoveryFrame = {};
		if (ActiveInstance) { ObservedRecoveryMontage = ActiveInstance->GetInstanceID(); }
		ObservedRecoveryAsset.Reset();
		CompletedRecoveryOwnership = {};
		bRecoveryPresentationEnabled = false;
		return;
	}

	auto* const Style = Player->GetCurrentCombatStyle();
	const auto* WeaponComp = Player->GetWeaponPresentationComponent();
	const FObjectKey StyleKey(Style);
	const auto* WeaponProfile = Player->GetCurrentWeaponPresentationProfile();
	const FObjectKey WeaponProfileKey(WeaponProfile);
	const FObjectKey WeaponKey(WeaponComp ? WeaponComp->GetSpawnedWeapon() : nullptr);
	const FObjectKey BodyProfileKey(Player->GetCharacterAnimProfile());
	const bool bIdentityChanged = bRecoveryPresentationEnabled && (RecoveryStyle != StyleKey
		|| RecoveryWeaponProfile != WeaponProfileKey || RecoveryWeapon != WeaponKey || RecoveryBodyProfile != BodyProfileKey);
	if (!bRecoveryPresentationEnabled || bIdentityChanged)
	{
		CachedBladeShape.Reset();
		RecoveryStyle = StyleKey;
		RecoveryWeaponProfile = WeaponProfileKey;
		RecoveryWeapon = WeaponKey;
		RecoveryBodyProfile = BodyProfileKey;
		// Preserve the revision even when input is temporarily disabled and no pose is evaluated.
		AttackRecoveryFrame.StyleCacheKey = ++RecoveryPresentationRevision;
		CompletedRecoveryOwnership = {};
		if (bIdentityChanged)
		{
			AttackRecoveryFrame.Visit = INDEX_NONE;
			AttackRecoveryFrame.bSettle = AttackRecoveryFrame.bCapture = false;
		}
	}
	bRecoveryPresentationEnabled = true;
	AttackRecoveryFrame.Mode = 1;
	AttackRecoveryFrame.ActorYawDeg = Player->GetActorRotation().Yaw;
	AttackRecoveryFrame.MontageSlotWeight = 0.f;
	const bool bIncoming = ActiveInstance && ActiveInstance->Montage &&
		(ActiveInstance->Montage->IsValidSlot(TEXT("DefaultSlot")) ||
		 ActiveInstance->Montage->IsValidSlot(Project_J::Animation::CastUpperBodySlot));
	AttackRecoveryFrame.IncomingVisit = bIncoming ? ActiveInstance->GetInstanceID() : INDEX_NONE;
	AttackRecoveryFrame.IncomingWeight = bIncoming ? ActiveInstance->GetWeight() : 0.f;
	AttackRecoveryFrame.bCanCacheIdle = ActiveInstance == nullptr;
	AttackRecoveryFrame.bWeaponOwnsGrip = WeaponComp && WeaponComp->OwnsAttackRecoveryGrip();

	// Distinguish real player movement intent from residual root-motion deceleration right after a lunge!
	// Remote simulated proxies lack local key input (bHasMoveInput), so use a tighter GroundSpeed threshold for crisp MMO sync.
	const bool bIsCastMoving = Data.Air.bIsInAir || Data.Input.bHasMoveInput || Data.Movement.GroundSpeed >= 20.f;
	const float SpeedDelay = Data.bIsLocallyControlled ? 0.14f : 0.06f;
	const float SpeedThresh = Data.bIsLocallyControlled ? 38.f : 35.f;
	const bool bIsRecoveryMoving = Data.Air.bIsInAir || Data.Input.bHasMoveInput
		|| (!Data.Movement.bHasGameplayRootMotion && Data.Movement.GroundSpeed >= SpeedThresh && RecoveryPhaseAge > SpeedDelay);
	AttackRecoveryFrame.bIsMoving = bIsRecoveryMoving;

	// 1. Track any active CastUpperBody montage (standing brace + walking spine coupling).
	const FAnimMontageInstance* ActiveCastInstance = nullptr;
	for (const FAnimMontageInstance* Candidate : MontageInstances)
	{
		if (!Candidate || !Candidate->Montage) { continue; }
		if (Candidate->Montage->IsValidSlot(TEXT("DefaultSlot")))
		{
			AttackRecoveryFrame.MontageSlotWeight += Candidate->GetWeight();
		}
		if (!ActiveCastInstance && Candidate->IsActive() && Candidate->Montage->IsValidSlot(Project_J::Animation::CastUpperBodySlot))
		{
			ActiveCastInstance = Candidate;
		}
	}
	AttackRecoveryFrame.MontageSlotWeight = FMath::Clamp(AttackRecoveryFrame.MontageSlotWeight, 0.f, 1.f);
	if (ActiveCastInstance && ActiveCastInstance->Montage)
	{
		const float CastLen = FMath::Max(0.1f, ActiveCastInstance->Montage->GetPlayLength());
		const float CastPos = FMath::Clamp(ActiveCastInstance->GetPosition(), 0.f, CastLen);
		const float CastRate = FMath::Max(0.01f, FMath::Abs(ActiveCastInstance->GetPlayRate() * ActiveCastInstance->Montage->RateScale));
		const auto* CastHandoff = ActiveCastInstance->Montage->FindMetaDataByClass<UProject_JMontageLocomotionHandoff>();
		AttackRecoveryFrame.bCastUsesAuthoredLegs = CastHandoff && CastHandoff->StationaryPoseWeight > 0.f
			&& CastHandoff->StationaryPoseWindow.Y > CastHandoff->StationaryPoseWindow.X;
		AttackRecoveryFrame.bCastActive = true;
		AttackRecoveryFrame.bCastStationary = !bIsCastMoving;
		AttackRecoveryFrame.CastVisit = ActiveCastInstance->GetInstanceID();
		AttackRecoveryFrame.CastDuration = CastLen / CastRate;
		AttackRecoveryFrame.CastElapsed = CastPos / CastRate;
	}
	else
	{
		AttackRecoveryFrame.bCastActive = false;
		AttackRecoveryFrame.bCastStationary = false;
		AttackRecoveryFrame.CastVisit = INDEX_NONE;
		AttackRecoveryFrame.CastDuration = 0.f;
		AttackRecoveryFrame.CastElapsed = 0.f;
	}

	// 2. Track combat attack montages for post-attack recovery (all grounded DefaultSlot attacks + upper settle).
	const auto* Instance = ActiveInstance;
	if (!Instance && ObservedRecoveryMontage != INDEX_NONE) { Instance = GetMontageInstanceForID(ObservedRecoveryMontage); }
	if (Instance && Instance->GetInstanceID() != ObservedRecoveryMontage)
	{
		ObservedRecoveryMontage = Instance->GetInstanceID();
		ObservedContactAttack.Reset();
		ObservedRecoveryAsset = Instance->Montage;
		AttackRecoveryFrame.bInterrupted = false;
		AttackRecoveryFrame.Visit = INDEX_NONE;
		AttackRecoveryFrame.bSettle = false;
		AttackRecoveryFrame.bCapture = false;
		AttackRecoveryFrame.bGroundedStance = false;
		AttackRecoveryFrame.bHasTimeForPlantedStep = false;
		PreviousRecoveryPosition = 0.f;
		RecoveryPhaseAge = 0.f;
		AttackRecoveryFrame.bAuthoredUpperReturn = false;
		AttackRecoveryFrame.bPreserveUpperPose = false;
		const auto* Catalog = Style ? Style->GetRuntimeAttackSet() : nullptr;
		const auto* Montage = Instance->Montage.Get();
		if (Montage && Montage->CompositeSections.Num() == 1 && Instance->GetNextSection().IsNone() && Catalog)
		{
			const auto* Entry = Catalog->Attacks.FindByPredicate([Montage](const auto& Attack)
			{
				return Attack && Attack->bMontageDriven && Attack->Montage == Montage;
			});
			if (Entry)
			{
				const bool bIsDefaultSlot = Montage->IsValidSlot(TEXT("DefaultSlot"));
				// CastUpperBody montages (Focus/Mend/Haste) are handled exclusively by EvaluateCastStanceBrace;
				// never run DefaultSlot post-attack weapon recovery on them.
				if (bIsDefaultSlot)
				{
					const float End = Montage->GetPlayLength();
					const float PlayRate = FMath::Max(0.01f, FMath::Abs(Instance->GetPlayRate() * Montage->RateScale));
					// Handle BlendOutTriggerTime <= 0 (e.g. Bash/Twin/GroundGush where trigger time is 0.0) using BlendOut.GetBlendTime()!
					const float DefaultBlendOut = FMath::Max(0.15f, Montage->BlendOut.GetBlendTime());
					const float EffectiveFade = (Montage->BlendOutTriggerTime <= 0.01f)
						? (DefaultBlendOut * PlayRate)
						: Montage->BlendOutTriggerTime;
					const float FadeStart = FMath::Max(0.05f, End - EffectiveFade);
					float LastMontageNotifyTime = 0.f;
					for (const auto& Event : Montage->Notifies)
					{
						const auto* Grip = Cast<UProject_JAnimNotifyState_TwoHandIK>(Event.NotifyStateClass);
						const auto* Cue = Cast<UProject_JAnimNotifyState_CombatPresentationCue>(Event.NotifyStateClass);
						// Cosmetic lifetime and secondary contact can overlap primary return.
						// Hit windows, primary overrides, and gameplay warnings still protect the source pose.
						if (Event.NotifyStateClass.IsA<UProject_JAnimNotifyState_ComboWindow>()
							|| Event.Notify.IsA<UProject_JAnimNotify_FoleyEvent>()
							|| (Grip && (!Grip->bOverridePrimaryIK || Grip->PrimaryIKAlpha <= UE_SMALL_NUMBER))
							|| (Cue && !Cue->IsGameplayWarning()))
						{
							continue;
						}
						LastMontageNotifyTime = FMath::Max(LastMontageNotifyTime, FMath::Min(End, Event.GetEndTriggerTime() + 1.f / 120.f));
					}
					bool bHasSpedUpTail = false;
					float SpedUpTailStart = FadeStart;
					for (const auto& Slot : Montage->SlotAnimTracks)
					{
						const int32 NumSegs = Slot.AnimTrack.AnimSegments.Num();
						for (int32 SegIdx = 0; SegIdx < NumSegs; ++SegIdx)
						{
							const auto& Segment = Slot.AnimTrack.AnimSegments[SegIdx];
							const float SegRate = FMath::Max(0.01f, FMath::Abs(Segment.AnimPlayRate));
							// Detect sped-up montage return tails (e.g. Spellblade 1.6x..2.23x compressed tails).
							if (SegIdx == NumSegs - 1 && SegRate > 1.25f && Segment.StartPos > 0.10f)
							{
								bHasSpedUpTail = true;
								SpedUpTailStart = Segment.StartPos;
							}
						}
					}
					const auto* Handoff = Montage->FindMetaDataByClass<UProject_JMontageLocomotionHandoff>();
					const float AuthoredReturnLen = (Handoff && Handoff->RecoveryStart >= 0.f)
						? (FadeStart - Handoff->RecoveryStart) : 0.f;
					const auto Authored = Handoff ? Handoff->AuthoredReturn : EProject_JAuthoredReturn::Auto;
					// Visit stays invalid for a fully authored attack. Re-evaluation of the
					// same montage cannot start a second recovery during its blend-out.
					if (Authored == EProject_JAuthoredReturn::FullBody) return;
					AttackRecoveryFrame.bPreserveUpperPose = Authored == EProject_JAuthoredReturn::UpperBody;
					AttackRecoveryFrame.bAuthoredUpperReturn = AttackRecoveryFrame.bPreserveUpperPose ||
						(Authored == EProject_JAuthoredReturn::Auto &&
							((!bHasSpedUpTail && AuthoredReturnLen >= 0.55f) || (Handoff && Handoff->bKeepReturnTravelUntilMoveInput)));
					if (AttackRecoveryFrame.bAuthoredUpperReturn && !AttackRecoveryFrame.bPreserveUpperPose)
					{
						RecoveryPoseStart = FMath::Max(LastMontageNotifyTime, FadeStart - 0.04f);
					}
					else if (Handoff && Handoff->RecoveryStart >= 0.f)
					{
						RecoveryPoseStart = bHasSpedUpTail
							? FMath::Min(Handoff->RecoveryStart, SpedUpTailStart)
							: FMath::Min(Handoff->RecoveryStart, FadeStart - 0.04f);
					}
					else if (bHasSpedUpTail)
					{
						RecoveryPoseStart = FMath::Max(LastMontageNotifyTime, SpedUpTailStart);
					}
					else
					{
						RecoveryPoseStart = FMath::Max(LastMontageNotifyTime, FadeStart - 0.04f);
					}
					RecoveryPoseStart = FMath::Clamp(RecoveryPoseStart, 0.05f, FMath::Max(0.05f, End - 0.03f));
					const auto& Attack = **Entry;
					if (!Attack.BladeWindows.IsEmpty() && WeaponProfile && WeaponProfile->MotionPresentation.GroundContact.bEnableGroundContact
						&& !WeaponProfile->ContactHull.IsEmpty()) ObservedContactAttack = Entry->Get();
					// A grounded return may step even while the action still suppresses
					// movement input. Honor authored travel on proxies without a local move.
					RecoveryPoseStart = FMath::Max(RecoveryPoseStart, LastMontageNotifyTime);
					if (Attack.HasAuthoredTravel())
					{
						RecoveryPoseStart = FMath::Max(RecoveryPoseStart, Attack.TravelEndPosition);
					}
					AttackRecoveryFrame.bHasTimeForPlantedStep = Authored != EProject_JAuthoredReturn::LowerBody
						&& !Attack.bUseFlyingMovementModeForRootMotion
						&& Attack.MovementPolicy != EProject_JAttackMovementPolicy::RootMotionWarped;
					AttackRecoveryFrame.Visit = ObservedRecoveryMontage;
				}
			}
		}
	}
	if (AttackRecoveryFrame.Visit == INDEX_NONE) { return; }

	if (Instance)
	{
		if (Instance->GetNextSection() != NAME_None)
		{
			AttackRecoveryFrame.Visit = INDEX_NONE;
			AttackRecoveryFrame.bSettle = AttackRecoveryFrame.bCapture = false;
			return;
		}
		PreviousRecoveryPosition = Instance->GetPosition();
		AttackRecoveryFrame.bSettle = !Data.Movement.bMovementDashTravel && PreviousRecoveryPosition >= RecoveryPoseStart;
		AttackRecoveryFrame.bCapture = PreviousRecoveryPosition + 0.24f >= RecoveryPoseStart;
		// Only explicitly authored montage windows can wake the cosmetic solver. No extra
		// world query, component scan or IK on other attacks. Legacy contact owns its window.
		if (const auto* Attack = ObservedContactAttack.Get(); Attack && ActiveInstance == Instance && !AttackRecoveryFrame.bSettle
			&& !AttackRecoveryFrame.bInterrupted && !AttackRecoveryFrame.bWeaponOwnsGrip
			&& WeaponComp && WeaponProfile && !WeaponComp->HasGroundContactWindow())
		{
			const float Pos = Instance->GetPosition();
			for (const auto& Window : Attack->BladeWindows)
			{
				if (Pos <= Window.Begin || Pos >= Window.End || !Window.IsValid(Instance->Montage->GetPlayLength())) continue;
				const auto& Motion = WeaponProfile->MotionPresentation;
				if (!Motion.GroundContact.bEnableGroundContact || WeaponProfile->ContactHull.Num() < 2
					|| WeaponProfile->ContactHull.Num() > FProject_JBladeShape::Capacity) break;
				auto* Part = Cast<UStaticMeshComponent>(WeaponComp->GetWeaponVFXAttachmentComponent(Motion.PrimaryGripSocketName));
				const auto* Weapon = WeaponComp->GetSpawnedWeapon();
				const auto* Mount = Weapon ? Weapon->GetRootComponent() : nullptr;
				if (!Part || !Part->GetStaticMesh() || WeaponProfile->ContactMesh.Get() != Part->GetStaticMesh()
					|| !Mount || Mount->GetAttachParent() != Mesh || Mount->GetAttachSocketName() != WeaponProfile->DrawnSocketName) break;
				const FName Bone = Mesh->GetSocketBoneName(Mount->GetAttachSocketName());
				static const FName Left(TEXT("hand_l")), Right(TEXT("hand_r"));
				if (Bone != Left && Bone != Right) break;
				if (!CachedBladeShape || CachedBladePart.Get() != Part)
				{
					// Capture the rigid mount, never an animated world-space goal.
					const FTransform Local = Part->GetComponentTransform().GetRelativeTransform(Mesh->GetSocketTransform(Bone));
					if (Local.ContainsNaN() || !Motion.GroundContact.GetValidationFailure().IsNone()) break;
					auto Shape = MakeShared<FProject_JBladeShape, ESPMode::ThreadSafe>();
					for (const FVector& V : WeaponProfile->ContactHull)
					{
						const FVector Point = Local.TransformPosition(V);
						if (!Point.ContainsNaN()) Shape->Samples.Add(Point);
					}
					if (Shape->Samples.Num() != WeaponProfile->ContactHull.Num()) break;
					CachedBladeShape = Shape;
					CachedBladePart = Part;
				}
				auto& Plane = AttackRecoveryFrame.BladePlane;
				Plane.Shape = CachedBladeShape;
				Plane.bPrimaryLeft = Bone == Left;
				Plane.Weight = Window.Weight(Pos) * FMath::Clamp(Instance->GetWeight(), 0.f, 1.f);
				Plane.OffHand = Motion.bEnableSecondaryGripContact ? Window.OffHand : 0.f;
				// Airborne attacks may be in flying mode until montage exit. The mesh
				// origin supplies the authored stance plane until Mover has fresh support.
				Plane.Normal = FVector::UpVector;
				Plane.PlaneOffset = 0.;
				const auto* Owner = Cast<AProject_JMoverPawn>(Player);
				FHitResult Floor;
				if (const auto* Mover = Owner ? Owner->GetMover() : nullptr; Mover
					&& Mover->TryGetFloorCheckHitResult(Floor) && Floor.IsValidBlockingHit()
					&& Floor.ImpactNormal.Z > 0.75 && !Floor.ImpactNormal.ContainsNaN() && !Floor.ImpactPoint.ContainsNaN())
				{
					const FTransform& TM = Mesh->GetComponentTransform();
					const FVector N = TM.InverseTransformVectorNoScale(Floor.ImpactNormal).GetSafeNormal();
					const double Height = N.Dot(TM.InverseTransformPosition(Floor.ImpactPoint));
					if (FMath::Abs(Height) < 10. && N.Z > 0.75)
					{
						Plane.Normal = N;
						Plane.PlaneOffset = Height;
					}
				}
				Plane.PlaneOffset += Window.Intent == EProject_JBladeContact::Pierce ? -Window.Depth : Motion.GroundContact.SurfaceClearance;
				break;
			}
		}
		if (!AttackRecoveryFrame.bCapture) return;
	}

	// Only a capture or active solve needs grip calibration and socket queries.
	const FProject_JHandGripCalibration GripCal = Project_J::Animation::ResolveHandGripCalibration(Player, nullptr);
	FName PrimaryHand = GripCal.PrimaryArm.Hand;
	if (PrimaryHand.IsNone())
	{
		PrimaryHand = Mesh->GetSocketBoneName(GripCal.PrimaryPalmSocketName);
	}
	const bool bPrimaryIsLeft = FProject_JGripArmBones::IsLeftHandBone(
		PrimaryHand.IsNone() ? GripCal.PrimaryPalmSocketName : PrimaryHand);
	if (PrimaryHand.IsNone() || !Mesh->DoesSocketExist(PrimaryHand))
	{
		PrimaryHand = bPrimaryIsLeft ? FName(TEXT("hand_l")) : FName(TEXT("hand_r"));
	}
	AttackRecoveryFrame.bPrimaryHandIsLeft = bPrimaryIsLeft;
	const float RequestedScale = AttackRecoveryDurationScale.GetValueOnGameThread();
	const float DurScale = FMath::IsFinite(RequestedScale) ? FMath::Clamp(RequestedScale, 0.4f, 2.0f) : 1.f;
	const FProject_JAttackRecoverySettings Durations = GripCal.AttackRecovery.IsValid()
		? GripCal.AttackRecovery : FProject_JAttackRecoverySettings{};
	AttackRecoveryFrame.MinRecoveryDuration = Durations.MinRecoveryDuration * DurScale;
	AttackRecoveryFrame.MaxRecoveryDuration = Durations.MaxRecoveryDuration * DurScale;
	AttackRecoveryFrame.AuthoredReturnMinLowerDuration = Durations.AuthoredReturnMinLowerDuration * DurScale;
	AttackRecoveryFrame.AuthoredReturnMaxLowerDuration = Durations.AuthoredReturnMaxLowerDuration * DurScale;
	AttackRecoveryFrame.MovingUpperDurationMin = Durations.MovingUpperDurationMin * DurScale;
	AttackRecoveryFrame.MovingUpperDurationMax = Durations.MovingUpperDurationMax * DurScale;
	AttackRecoveryFrame.OffHandReachability = GripCal.OffHandReachability.IsValid()
		? GripCal.OffHandReachability : FProject_JOffHandReachabilitySettings{};
	FTransform SecondaryGrip;
	const auto* Motion = WeaponProfile ? &WeaponProfile->MotionPresentation : nullptr;
	const FName SecondarySocket = Motion && !Motion->SecondaryGripSocketName.IsNone()
		? Motion->SecondaryGripSocketName : FName(TEXT("WeaponGrip_L"));
	AttackRecoveryFrame.bHasSecondaryGrip = WeaponComp && (!Motion || Motion->bEnableSecondaryGripContact)
		&& WeaponComp->GetWeaponSocketTransform(SecondarySocket, SecondaryGrip);
	AttackRecoveryFrame.bHasWeaponBladeAxis = false;
	if (!AttackRecoveryFrame.bWeaponOwnsGrip && WeaponComp && Mesh->DoesSocketExist(PrimaryHand))
	{
		FTransform TipWorld;
		if (WeaponComp->GetWeaponSocketTransform(TEXT("WeaponGroundProbe_Tip"), TipWorld))
		{
			const FTransform PrimaryHandWorld = Mesh->GetSocketTransform(PrimaryHand, RTS_World);
			const FVector WorldDelta = TipWorld.GetLocation() - PrimaryHandWorld.GetLocation();
			const double BladeLen = WorldDelta.Size();
			if (BladeLen >= 18.0 && BladeLen <= 240.0)
			{
				AttackRecoveryFrame.WeaponBladeAxisInHandLocal = PrimaryHandWorld.InverseTransformVectorNoScale(WorldDelta / BladeLen).GetSafeNormal();
				AttackRecoveryFrame.WeaponBladeLengthCm = static_cast<float>(BladeLen);
				AttackRecoveryFrame.bHasWeaponBladeAxis = true;
			}
		}
	}

	AttackRecoveryFrame.bGroundedStance = AttackRecoveryFrame.bHasTimeForPlantedStep && !bIsRecoveryMoving;
	if (!Instance)
	{
		// Retire from the last completed solve. Keep a bounded lifetime for a source that no longer evaluates.
		const bool bFinished = CompletedRecoveryOwnership.bFinished && CompletedRecoveryOwnership.IsCurrent(AttackRecoveryFrame);
		const float MaxDuration = AttackRecoveryFrame.bAuthoredUpperReturn
			? FMath::Max(AttackRecoveryFrame.AuthoredReturnMaxLowerDuration, 1.05f)
			: AttackRecoveryFrame.MaxRecoveryDuration;
		const float MaxRunway = FMath::Max(1.85f, MaxDuration + 0.65f);
		if (bFinished || PreviousRecoveryPosition + 0.14f < RecoveryPoseStart || RecoveryPhaseAge >= MaxRunway)
		{
			AttackRecoveryFrame.Visit = INDEX_NONE;
			AttackRecoveryFrame.bSettle = false;
			AttackRecoveryFrame.bCapture = false;
			AttackRecoveryFrame.bGroundedStance = false;
			AttackRecoveryFrame.bAuthoredUpperReturn = false;
		}
		else
		{
			AttackRecoveryFrame.bSettle = true;
			RecoveryPhaseAge += FMath::Clamp(Data.DeltaTime, 0.f, 0.1f);
		}
		return;
	}
	if (AttackRecoveryFrame.bSettle)
	{
		RecoveryPhaseAge += FMath::Clamp(Data.DeltaTime, 0.f, 0.1f);
	}
}

void UProject_JPlayerAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Anim_PlayerGTUpdate);
	bGroundGraph = false;
	FutureMotion.Reset();
#if WITH_EDITOR
	if (GroundPoseIndexStartup != EGroundPoseIndexStartup::Settled && GetWorld() && GetWorld()->IsGameWorld())
		PrepareGroundPoseSearch();
#endif
	auto* Pawn = TryGetPawnOwner();
	const auto* ComparisonPawn = Cast<AProject_JMoverPawn>(Pawn);
	auto* Mover = ComparisonPawn ? ComparisonPawn->GetMover() : nullptr;
	if (!IsValid(Mover) || Mover->GetOwner() != Pawn || Mover->IsBeingDestroyed())
		Mover = Project_J::Movement::FindMover(Pawn);
	if (!Mover)
	{
		HandoffMontageInstanceId = INDEX_NONE;
		GraphRecoveryLocomotionWeight = GraphStationaryCastLegWeight = 0.f;
		BindLocomotionSource(nullptr);
		PlayerHasOwningActor = TryGetPawnOwner() != nullptr;
		PlayerUseThreadSafeUpdateAnimation = TryGetPawnOwner() != nullptr;
		PlayerHasLocomotionSource = false;
		Super::NativeUpdateAnimation(DeltaSeconds);
		return;
	}
	if (!Mover->HasBeenInitialized() || !Mover->HasBegunPlay())
	{
		HandoffMontageInstanceId = INDEX_NONE;
		GraphRecoveryLocomotionWeight = GraphStationaryCastLegWeight = 0.f;
		BindLocomotionSource(nullptr);
		return;
	}
	UAnimInstance::NativeUpdateAnimation(DeltaSeconds);
	BindLocomotionSource(Mover);
	if (NeedsOwnerReferenceRefresh()) CacheOwnerReferences();
	if (IsPrimaryMeshAnimInstance()) ApplyOptimizationPolicy(BuildOptimizationPolicy());
	UpdateNativeConsoleVariables();
	FProject_JAnimThreadSafeData Data;
	Data.DeltaTime = DeltaSeconds;
	// Read this command once. Publish values, never pointers into Mover's
	// mutable input history, to the combat layers and the locomotion graph.
	const auto& Inputs = Mover->GetLastInputCmd().InputCollection;
	const auto* Input = Inputs.FindDataByType<FCharacterDefaultInputs>();
	const bool bHasInput = Input != nullptr;
	const auto* Intent = Inputs.FindDataByType<FProject_JMoverInputs>();
	const FVector Move = Input ? Input->GetMoveInput_WorldSpace() : FVector::ZeroVector;
	const FVector Facing = Input ? Input->GetOrientationIntentDir_WorldSpace() : FVector::ZeroVector;
	const FRotator AimRotation = Input ? Input->ControlRotation : Pawn->GetBaseAimRotation();
	const uint8 InputDirection = Intent ? FMath::Min<uint8>(Intent->MovementDirection, 5) : 0;
	const bool bWalk = Intent && Intent->bWalk;
	const auto* PhysicalLife = Mover->GetSyncState().SyncStateCollection.FindDataByType<FProject_JMoverLifecycle>();
	const bool bStrafe = PhysicalLife ? PhysicalLife->bStrafe : Intent ? Intent->bStrafe : ComparisonPawn && ComparisonPawn->WantsStrafe();
	const bool bSprint = PhysicalLife ? PhysicalLife->bSprint : Intent ? Intent->bSprint : ComparisonPawn && ComparisonPawn->WantsSprint();
	const bool bHasLife = PhysicalLife != nullptr;
	const bool bJumpEpisode = PhysicalLife && PhysicalLife->bJumpEpisode;
	Data.PlayerLocomotionAir.Episode = PhysicalLife ? PhysicalLife->AirSequence : 0;
	if (OwningPlayerCharacter) FillPlayerThreadSafeData(Data, AimRotation);
	FillMountThreadSafeData(Data);
	FillMontageThreadSafeData(Data);
	Data.bIsLocallyControlled = Pawn->IsLocallyControlled();
	Data.Movement.Velocity = Mover->GetVelocity();
	Data.Movement.GroundSpeed = Data.Movement.Velocity.Size2D();
	Data.Air.bIsInAir = Mover->IsAirborne();
	Data.Air.bIsFalling = Mover->IsFalling();
	Data.Movement.bHasGameplayRootMotion = Mover->HasFeaturesWithTag(Mover_AnimRootMotion_Montage,false);
	const auto* DashTravel = Mover->GetSyncState().LayeredMoves.FindActiveMove<FProject_JMontageDashMove>();
	Data.Movement.bMovementDashTravel = DashTravel != nullptr;
	const auto* Settings = Mover->FindSharedSettings<UCommonLegacyMovementSettings>();
	Data.Input.bHasMoveInput = !Move.IsNearlyZero();
	// Dodges and committed attacks share the same move implementation.
	// A strike must keep its montage visit while travelling so it can settle.
	UpdateAttackRecoveryPresentation(Data, DashTravel && !DashTravel->IsCommittedStrike());
	UpdateActionLocomotionHandoff(Data);
	auto& Proxy = GetProxyOnGameThread<FProject_JCharacterAnimInstanceProxy>();
	Proxy.SetAttackRecoveryFrame(AttackRecoveryFrame);
	const double ActorYaw = Pawn->GetActorRotation().Yaw;
	Data.Input.MovementDirection = Data.Input.bHasMoveInput ? FMath::FindDeltaAngleDegrees(ActorYaw,Move.Rotation().Yaw) : 0.f;
	Data.Movement.Acceleration = Move.GetSafeNormal() * (Settings ? Settings->Acceleration : 4000.f);
	Data.Movement.RelativeVelocityDirection = FMath::UnwindDegrees(Data.Movement.Velocity.Rotation().Yaw - ActorYaw);
	Data.LocomotionContext.DesiredFacingYaw = bStrafe && bHasInput ? AimRotation.Yaw : Facing.IsNearlyZero() ? ActorYaw : Facing.Rotation().Yaw;
	Data.LocomotionContext.RotationMode = bStrafe ? EProject_JLocomotionRotationMode::Strafe : EProject_JLocomotionRotationMode::OrientToMovement;
	Data.LocomotionContext.GaitIntent = bWalk && !bSprint ? EProject_JLocomotionGaitIntent::Walk : EProject_JLocomotionGaitIntent::Run;
	Data.Ground.bWantsSprint = bSprint;
	if (const auto* ProjectMover=Cast<UProject_JMoverComponent>(Mover))
	{
		Data.Ground.RunSpeed=ProjectMover->GroundMovementSettings.RunSpeed;
		Data.Ground.SprintSpeed=ProjectMover->GroundMovementSettings.SprintSpeed;
	}
	if (const auto* Player = Cast<AProject_JPlayerCharacter>(Pawn))
	{
		if (const auto* Profile=Player->GetLocomotionProfile()) Data.Ground.bScalePlayRateWithSpeed=Profile->bScaleGroundPlayRateWithSpeed;
		if (const auto* State = Player->GetLocomotionAnimStateComponent())
		{
			Data.Air.bIsJumping = State->bIsJumping;
			Data.Air.bIsFallOffStart = State->bIsFallOffStart;
			PlayerHeavyLandSpeedThreshold = State->HeavyLandSpeedThreshold;

		}
	}
	if (bHasLife) Data.Air.bIsJumping = bJumpEpisode && Data.Air.bIsInAir;
	Data.PlayerLocomotionAir.Query.bFallOff = bHasLife ? !bJumpEpisode : !Data.Air.bIsJumping;
	FProject_JPreparedAnimTrajectory Prepared;
	bool bPreparedTrajectory = false;
	if (!IsDedicatedServerAnimationContext())
	{
		Proxy.ReuseTrajectoryStorage(Data.Movement.Trajectory);
		if (!MoverPredictor)
		{
			MoverPredictor = NewObject<UMoverTrajectoryPredictor>(this);
			MoverPredictor->Setup(Mover);
		}
		// At the default rate both branches produce the same sampling interval.
		// Still restore 60 Hz after a policy change or a previous reduced update.
		const int32 RemoteHz = FMath::Clamp(PredictionRate.GetValueOnGameThread(), 30, 60);
		int32 PredictionHz = 60;
		if (RemoteHz < 60 && !Data.Air.bIsInAir && !Data.Combat.bIsAttacking &&
			!Data.Combat.bIsDodging && !Data.Combat.bIsHitReacting &&
			(CurrentOptimizationPolicy.Tier == EProject_JAnimBudgetTier::Mid || CurrentOptimizationPolicy.Tier == EProject_JAnimBudgetTier::Far))
		{
			const bool bSettledTranslation = Data.Input.bHasMoveInput
				? Settings && FMath::Abs(Data.Movement.GroundSpeed - Settings->MaxSpeed) < 1.f &&
					FVector::DotProduct(Move.GetSafeNormal2D(), Data.Movement.Velocity.GetSafeNormal2D()) > .999f
				: Data.Movement.GroundSpeed < 1.f;
			if (bSettledTranslation && FMath::Abs(FMath::FindDeltaAngleDegrees(ActorYaw, Data.LocomotionContext.DesiredFacingYaw)) < 1.f &&
				!ProjectJ::Animation::IsLocalPlayerAvatar(Pawn) && !IsAnyMontagePlaying() && !NeedsFullRateVisualUpdate())
			{
				PredictionHz = RemoteHz;
			}
		}
		const FFrameRate& CurrentRate = MoverPredictor->GetPredictionSamplingFrameRate();
		if (CurrentRate.Numerator != PredictionHz || CurrentRate.Denominator != 1)
			MoverPredictor->SetPredictionSamplingFrameRate(FFrameRate(PredictionHz, 1));
#if !UE_BUILD_SHIPPING
		// GT capture/history or synchronous fallback time only; the existing worker scope
		// measures deferred calculation separately. Sampling density and simulation are unchanged.
		static const bool bMeasureTrajectory = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdTrajectoryMetrics"));
		const uint64 TrajectoryStarted = bMeasureTrajectory ? FPlatformTime::Cycles64() : 0;
#endif
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Anim_MoverTrajectoryGenerate);
			const bool bCovered = PrepareRemotePose(DeltaSeconds, Data, Proxy);
			bPreparedTrajectory = !bCovered && TryPrepareNativeTrajectory(DeltaSeconds,PredictionHz,Data,Prepared);
			if (bPreparedTrajectory && Prepared.Input.IsType<FProject_JGroundTrajectoryPrediction>() &&
				!Data.Movement.bHasGameplayRootMotion && !Data.Movement.bMovementDashTravel &&
				!Data.Air.bIsInAir && !GetActiveMontageInstance())
			{
				if (auto* Mesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(GetSkelMeshComponent()))
				{
					Prepared.GroundGraphMode = Mesh->GetRemoteMotionMode() & 5;
					bGroundGraph = (Prepared.GroundGraphMode & 1) != 0;
				}
			}
			if (!bCovered && !bPreparedTrajectory)
			{
				TScriptInterface<IPoseSearchTrajectoryPredictorInterface> Predictor(MoverPredictor);
				UPoseSearchTrajectoryLibrary::PoseSearchGenerateTransformTrajectoryWithPredictor(Predictor, DeltaSeconds,
					MoverTrajectory, PredictorYaw, Data.Movement.Trajectory, .033f, 15, .1f, 15);
			}
		}
#if !UE_BUILD_SHIPPING
		if (bMeasureTrajectory)
		{
			TrajectoryDiagnosticCounters.Cycles += FPlatformTime::Cycles64() - TrajectoryStarted;
			++TrajectoryDiagnosticCounters.Calls;
			TrajectoryDiagnosticCounters.LastUpdateFrame = GFrameCounter;
		}
#endif
		if(bPreparedTrajectory)
		{
			// GT policy uses the previous completed forecast until this update completes.
			// The worker fills this frame's prediction before any trajectory graph consumer.
			Data.Movement.FutureTrajectoryVelocity=ThreadSafeData.Movement.FutureTrajectoryVelocity;
			Data.Movement.FutureTrajectoryTurnAngle=ThreadSafeData.Movement.FutureTrajectoryTurnAngle;
			Data.Movement.bHasTrajectory=ThreadSafeData.Movement.bHasTrajectory;
		}
		else
		{
			static const auto* SourcePolicy=IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectJ.AnimationQuality.SourcePolicy.Enabled"));
			TOptional<float> ReferenceYaw;
			if(SourcePolicy && SourcePolicy->GetInt()==0) ReferenceYaw=Pawn->GetActorRotation().Yaw;
			FProject_JPreparedAnimTrajectory::UpdateDerivedMovement(Data,ReferenceYaw);
		}
	}
	BuildProjectAirFrame(Data);
	ThreadSafeData = Data;
	if (Settings)
	{
		// Read the same simulation snapshot as movement mode. Never reuse an earlier fall's impact.
		if (!Data.Air.bIsInAir)
		{
			PlayerCharacterProperties.LandVelocity = PhysicalLife && PhysicalLife->AirSequence != 0 &&
				PhysicalLife->LandingSequence == PhysicalLife->AirSequence
				? FVector(PhysicalLife->LandingVelocity) : FVector::ZeroVector;
		}
		PublishPlayerLocomotionSourceFrame(Data, Move, AimRotation, InputDirection);
	}
 if(bPreparedTrajectory) Proxy.QueueGameThreadData(MoveTemp(Data),MoveTemp(Prepared));
 else Proxy.QueueGameThreadData(MoveTemp(Data));
}

void UProject_JPlayerAnimInstance::CommitPreparedTrajectorySnapshot(const FProject_JAnimThreadSafeData& Data,uint64 SourceGeneration)
{
 check(IsInGameThread());
 const auto* Source=LocomotionSource.Get();
 if(SourceGeneration!=LocomotionSourceGeneration || !IsValid(Source) || Source->IsBeingDestroyed() || !PlayerHasLocomotionSource) return;
 // Keep the completed proxy output owned there. These GT copies preserve the
 // next history update and quality policy's completed-forecast mirror.
 MoverTrajectory=Data.Movement.Trajectory;
 ThreadSafeData.Movement.Trajectory=Data.Movement.Trajectory;
 ThreadSafeData.Movement.FutureTrajectoryVelocity=Data.Movement.FutureTrajectoryVelocity;
 ThreadSafeData.Movement.FutureTrajectoryTurnAngle=Data.Movement.FutureTrajectoryTurnAngle;
 ThreadSafeData.Movement.bHasTrajectory=Data.Movement.bHasTrajectory;
}

FString UProject_JPlayerAnimInstance::InspectFoundationPlayback() const
{
	FString Result;
	const auto* Mesh = GetSkelMeshComponent();
	if (Mesh && !Mesh->IsRunningParallelEvaluation())
	{
		const auto* Attribute = Mesh->GetCustomAttributes().Find<FTransformAnimationAttribute>(
			UE::Anim::FAttributeId(UE::Anim::IAnimRootMotionProvider::AttributeName, FCompactPoseBoneIndex(0)));
		Result += Attribute ? FString::Printf(TEXT("RootDelta=%s Yaw=%.6f; "),
			*Attribute->Value.GetTranslation().ToCompactString(), Attribute->Value.Rotator().Yaw) : TEXT("RootDelta=Missing; ");
	}
	const auto& Proxy = GetProxyOnGameThread<FProject_JCharacterAnimInstanceProxy>();
	const auto& Air=Proxy.GetThreadSafeData().PlayerLocomotionAir;
	Result+=FString::Printf(TEXT("RecoveryEligible=%d ActionOwns=%d GroundPresentation=%.3f; "),bGroundRecoveryEligible,IsActionControllingLocomotion(),GroundPresentationSeconds==TNumericLimits<double>::Max()?-1.:GroundPresentationSeconds);
	Result+=FString::Printf(TEXT("AirEpisode=%llu FallOff=%d Jumping=%d LiveAngle=%.2f Gait=%d AirEntries=%d/%d QueryMode=%d QueryDir=%d AirAsset=%s; "),Air.Episode,Air.Query.bFallOff,Proxy.GetThreadSafeData().Air.bIsJumping,Air.LiveDirectionDegrees,int32(Air.Query.Gait),AirTransitionEntryCount,AirLoopEntryCount,int32(CommittedAirQuery.RotationMode),int32(CommittedAirQuery.Direction),*GetNameSafe(AirSelectedAsset));
	const auto* Interface = Proxy.GetAnimClassInterface();
	if (!Interface) return TEXT("No generated animation class");
	for (int32 Index = 0; Index < Interface->GetAnimNodeProperties().Num(); ++Index)
	{
		const auto* Node = Proxy.GetNodeFromIndex<FAnimNode_BlendStack_Standalone>(Index);
		if (!Node) continue;
		Result += FString::Printf(TEXT("Index=%d Asset=%s Time=%.3f Length=%.3f Weight=%.3f Players=%d Rate=%.3f; "),
			Index, *GetPathNameSafe(Node->GetAnimAsset()), Node->GetCurrentAssetTime(), Node->GetCurrentAssetLength(),
			Node->GetCachedBlendWeight(), Node->AnimPlayers.Num(), Node->AnimPlayers.IsEmpty() ? 0.f : Node->AnimPlayers[0].GetPlayRate());
	}
	for (int32 Index = 0; Index < Interface->GetAnimNodeProperties().Num(); ++Index)
	{
		if (const auto* Steering = Proxy.GetNodeFromIndex<FAnimNode_Steering>(Index))
			Result += FString::Printf(TEXT("Steering=%d Alpha=%.3f Actual=%.3f Enabled=%d Target=%.3f Asset=%s SpeedGate=%.3f; "),
				Index, Steering->Alpha, Steering->ActualAlpha, Steering->bAlphaBoolEnabled, Steering->TargetOrientation.Rotator().Yaw,
				*GetNameSafe(Steering->CurrentAnimAsset), Steering->DisableSteeringBelowSpeed);
	}
	return Result;
}

FTransformTrajectory UProject_JPlayerAnimInstance::GetFoundationTrajectory() const
{
	return GetProxyOnAnyThread<FProject_JCharacterAnimInstanceProxy>().GetThreadSafeData().Movement.Trajectory;
}

void UProject_JPlayerAnimInstance::PublishPlayerLocomotionSourceFrame(const FProject_JAnimThreadSafeData& Data,
	const FVector& Move, const FRotator& AimRotation, uint8 InputDirection)
{
	auto* Pawn = TryGetPawnOwner();
	const auto* Mover = LocomotionSource.Get();
	if (!Pawn || Pawn != OwningPawn || !Mover || Mover->GetOwner() != Pawn) return;
 PlayerCharacterProperties.ActorTransform = Pawn->GetActorTransform();
 PlayerCharacterProperties.Velocity = Data.Movement.Velocity;
 PlayerCharacterProperties.InputAcceleration=Move;
 // Preserve the sample's zero-valued legacy acceleration fields.
 PlayerCharacterProperties.CurrentMaxAcceleration=0.;
 PlayerCharacterProperties.OrientationIntent=FRotator(0.f,Data.LocomotionContext.DesiredFacingYaw,0.f);
 PlayerCharacterProperties.AimingRotation=AimRotation;
 FHitResult Floor;Mover->TryGetFloorCheckHitResult(Floor);
 PlayerCharacterProperties.GroundNormal=Floor.bBlockingHit?Floor.ImpactNormal:FVector::UpVector;
 PlayerCharacterProperties.BasedMovementDelta=PendingBasedMovementDelta;
 PendingBasedMovementDelta=FTransform::Identity;
 PlayerCharacterProperties.MovementMode=Data.Air.bIsInAir?EProject_JPlayerMovementMode::InAir:EProject_JPlayerMovementMode::OnGround;
 PlayerCharacterProperties.Stance=EProject_JPlayerStance::Stand;
 const bool bStrafe=Data.LocomotionContext.RotationMode==EProject_JLocomotionRotationMode::Strafe;
 PlayerCharacterProperties.RotationMode=bStrafe?EProject_JPlayerRotationMode::Strafe:EProject_JPlayerRotationMode::OrientToMovement;
 const uint8 Direction=bStrafe && !Data.Ground.bWantsSprint ? InputDirection : 0;
 PlayerCharacterProperties.MovementDirection=static_cast<EProject_JPlayerMovementDirection>(Direction);
 PlayerCharacterProperties.Gait=Data.Ground.bWantsSprint?EProject_JLocomotionGaitIntent::Sprint:Data.LocomotionContext.GaitIntent==EProject_JLocomotionGaitIntent::Walk?EProject_JLocomotionGaitIntent::Walk:EProject_JLocomotionGaitIntent::Run;
 PlayerCharacterProperties.InputState.WantsToSprint=Data.Ground.bWantsSprint;
 PlayerCharacterProperties.InputState.WantsToStrafe=bStrafe;
 PlayerHasLocomotionSource=PlayerHasOwningActor=PlayerUseThreadSafeUpdateAnimation=true;
}


FName UProject_JPlayerAnimInstance::GetFoundationStateName() const
{
 check(IsInGameThread());
 return PlayerStateName;
}
