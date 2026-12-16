#pragma once
#include "CoreMinimal.h"
#include "Animation/Project_JCharacterAnimInstanceBase.h"
#include "Animation/Project_JAnimationSnapshot.h"
#include "Animation/Project_JAnimationBudgetTypes.h"
#include "Project_JCharacterAnimInstance.generated.h"

class UProject_JLocomotionProfile;

/** Common combat, rider and quality snapshot. GASP owns locomotion selection and playback. */
UCLASS(Blueprintable, BlueprintType)
class PROJECT_JCHARACTER_API UProject_JCharacterAnimInstance : public UProject_JCharacterAnimInstanceBase
{
 GENERATED_BODY()
public:
 UProject_JCharacterAnimInstance();
 virtual void NativeInitializeAnimation() override;
 virtual void NativeUninitializeAnimation() override;
 virtual void NativeUpdateAnimation(float DeltaSeconds) override;
 virtual void NativeThreadSafeUpdateAnimation(float DeltaSeconds) override;
 virtual void NativePostEvaluateAnimation() override;
 virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
 virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override;
 FProject_JAnimOptimizationPolicy BuildOptimizationPolicy() const;
 void ApplyOptimizationPolicy(const FProject_JAnimOptimizationPolicy& NewPolicy);
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 EProject_JAnimationLocomotionMode GetThreadSafeLocomotionMode() const;
 /** Current proxy values; physical owner/Mover observation occurs on the game thread. */
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 bool GetThreadSafeIsFalling() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 FVector GetThreadSafeVelocity() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 float GetThreadSafeFullBodyMontageWeight() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 bool GetThreadSafeIsCombatMode() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 bool GetThreadSafeUsesFullBodyCombatLocomotion() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 bool GetThreadSafeIsMounted() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 bool GetThreadSafeMountedIsFlying() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 bool GetThreadSafeMountedIsGliding() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 float GetThreadSafeMountedSpeed() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 float GetThreadSafeMountedVerticalSpeed() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 bool GetThreadSafeHasMountedHandIKTargets() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 FVector GetThreadSafeMountedLeftHandTargetComponentSpace() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 FVector GetThreadSafeMountedRightHandTargetComponentSpace() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 FGameplayTagContainer GetThreadSafeMountedAnimationTags() const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 bool GetThreadSafeMountedHasAnimationTag(FGameplayTag Tag) const;
 UFUNCTION(BlueprintPure, Category="Animation|Snapshot", meta=(BlueprintThreadSafe))
 float GetThreadSafeMountedTransitionBlendTime() const;

 FString GetAnimationDebugSummary() const;
 FProject_JAnimPlaybackSnapshot GetPlaybackSnapshot() const;
 bool NeedsFullRateVisualUpdate() const;
 const FProject_JAnimOptimizationPolicy& GetCurrentOptimizationPolicy() const { return CurrentOptimizationPolicy; }
 UPROPERTY(Transient, BlueprintReadOnly, Category="Animation|Quality")
 FProject_JAnimOptimizationPolicy CurrentOptimizationPolicy;
 UPROPERTY(Transient, BlueprintReadOnly, Category="Animation|Graph Snapshot")
 float GraphAimYaw=0.f;
 UPROPERTY(Transient, BlueprintReadOnly, Category="Animation|Graph Snapshot")
 float GraphAimPitch=0.f;
 UPROPERTY(Transient, BlueprintReadOnly, Category="Animation|Graph Snapshot")
 float GraphAimOffsetAlpha=0.f;
 UPROPERTY(Transient, BlueprintReadOnly, Category="Animation|Graph Snapshot")
 float GraphCombatSpeed=0.f;
 UPROPERTY(Transient, BlueprintReadOnly, Category="Animation|Graph Snapshot")
 float GraphCombatDirection=0.f;
 UPROPERTY(Transient, BlueprintReadOnly, Category="Animation|Graph Snapshot")
 float GraphCombatWeaponLayerWeight=1.f;
 UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Animation|Presentation", meta=(ClampMin="0.0"))
 float MaxAimYaw=90.f;
 UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Animation|Presentation", meta=(ClampMin="0.0"))
 float MaxAimPitch=60.f;
 UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Animation|Presentation", meta=(ClampMin="0.0"))
 float CombatAimAlpha=1.f;
 UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Animation|Presentation", meta=(ClampMin="0.0"))
 float RecentlyRenderedTolerance=.25f;
 UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Animation|Presentation", meta=(ClampMin="0.0"))
 float StateControllerFootContactDifferenceThreshold=.20f;

 UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Animation|Air")
 EProject_JStateControllerFoot StateControllerNoPhaseFootFallback=EProject_JStateControllerFoot::Left;
protected:
 virtual bool ShouldManageGenericControlRigLOD() const { return true; }
 // Only the proxy owns the full graph snapshot. GT reads these values for
 // update cadence, diagnostics and the last completed prediction.
 struct FVisualUpdateState
 {
  FVector Velocity = FVector::ZeroVector;
  FVector Acceleration = FVector::ZeroVector;
  FVector FutureTrajectoryVelocity = FVector::ZeroVector;
  float FutureTrajectoryTurnAngle = 0.f;
  float GroundSpeed = 0.f;
  float FullBodyMontageWeight = 0.f;
  bool bHasMoveInput = false;
  bool bIsInAir = false;
  bool bCombatActive = false;
  bool bHasTrajectory = false;

  void Capture(const FProject_JAnimThreadSafeData& Data);
  void UpdateForecast(const FProject_JAnimMovementThreadSafeData& Movement);
 };
 FVisualUpdateState VisualUpdate;
 void FillMontageThreadSafeData(FProject_JAnimThreadSafeData& Data) const;
 const UProject_JLocomotionProfile* GetLocomotionProfile() const;
 FProject_JAnimationBudgetSettings GetEffectiveAnimationBudgetSettings() const;
 bool IsPrimaryMeshAnimInstance() const;
 void FillPlayerThreadSafeData(FProject_JAnimThreadSafeData& Data, const FRotator& AimRotation) const;
 void FillMountThreadSafeData(FProject_JAnimThreadSafeData& Data) const;
 EProject_JStateControllerFoot ResolveStateControllerFootFromContactCurves(
	const bool bAllowPhaseHistoryFallback,
	EProject_JStateControllerFootSelectionReason& OutReason) const;

private:
 struct FManagedControlRigGate
 {
	int32* LODThresholdPtr = nullptr;
	int32 AuthoredLODThreshold = INDEX_NONE;
 };
 TArray<FManagedControlRigGate, TInlineAllocator<2>> ManagedControlRigGates;
 void CacheManagedControlRigGates();
 void UpdateManagedControlRigGates();
 void RestoreManagedControlRigGates();
 friend class UProject_JAnimationUpdateCoordinatorComponent;
 friend class UProject_JCharacterAnimationBudgetSubsystem;
 friend class FProjectJPlayerLocomotionSnapshotBoundaryTest;
 friend class FProjectJPlayerLocomotionMoverAimPublication;
 friend class FProjectJAnimationProxyLifetimeTest;
 friend class FProjectJPlaybackObservationLifetimeTest;
 bool bHasStateControllerFootContactCurves=false;
 bool bHasStateControllerFootPhaseHistory=false;
 float CachedStateControllerLeftFootContact=0.f;
 float CachedStateControllerRightFootContact=0.f;
 EProject_JStateControllerFoot StateControllerFootPhaseHistory=EProject_JStateControllerFoot::None;
};
