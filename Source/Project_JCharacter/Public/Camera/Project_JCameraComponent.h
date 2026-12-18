// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Camera/Project_JCameraContextProfile.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "Project_JCameraComponent.generated.h"

class APawn;
class AController;
class USpringArmComponent;
class UCameraComponent;
class UAbilitySystemComponent;

/**
 * 전담 카메라 컴포넌트
 * 캐릭터(God Class)로부터 스프링암과 카메라 제어 로직을 독립시킨 컴포넌트입니다.
 * 원격 프록시(Simulated Proxy)일 경우 최적화를 위해 틱과 카메라를 비활성화합니다.
 */
UCLASS(ClassGroup=(Camera), meta=(BlueprintSpawnableComponent))
class PROJECT_JCHARACTER_API UProject_JCameraComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UProject_JCameraComponent();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

public:
	void Initialize(USpringArmComponent* InCameraBoom, UCameraComponent* InFollowCamera);
	void RefreshAbilitySystemBinding();
	float GetDashMotionAlpha() const { return DashMotionAlpha; }
	bool ApplyWheelZoom(float WheelDelta);

	UPROPERTY()
	TObjectPtr<USpringArmComponent> CameraBoom;

	UPROPERTY()
	TObjectPtr<UCameraComponent> FollowCamera;

	/** 평상시 카메라 거리 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Camera|Zoom")
	float NormalTargetArmLength = ProjectJCamera::OnFootArmCm;

	/** 전투 모드 시 카메라 거리 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Camera|Zoom")
	float CombatTargetArmLength = ProjectJCamera::CombatArmCm;

	/** 줌인/아웃 보간 속도 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Camera|Zoom")
	float ZoomInterpolationSpeed = 5.0f;

	/** Camera socket offset while not in combat. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Camera|Framing")
	FVector NormalSocketOffset = FVector::ZeroVector;

	/** Over-the-shoulder offset used by the local combat camera. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Camera|Framing")
	FVector CombatSocketOffset = FVector(0.0f, 55.0f, 20.0f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Camera|Framing", meta=(ClampMin="1.0", ClampMax="170.0"))
	float NormalFieldOfView = 90.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Camera|Framing", meta=(ClampMin="1.0", ClampMax="170.0"))
	float CombatFieldOfView = 85.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Camera|Framing", meta=(ClampMin="0.0", UIMin="0.0"))
	float FramingInterpolationSpeed = 8.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Camera|Motion", meta=(ClampMin="0.0", ClampMax="15.0"))
	float DashFieldOfViewBoost = 11.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Camera|Motion", meta=(ClampMin="0.0", ClampMax="10.0"))
	float SprintFieldOfViewBoost = 6.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Camera|Motion", meta=(ClampMin="1.0", Units="cm/s"))
	float DashFullEffectSpeed = 1500.0f;

	/** Switches the local over-the-shoulder framing without changing gameplay facing. */
	UFUNCTION(BlueprintCallable, Category="Camera|Framing")
	void SetCombatRightShoulder(bool bUseRightShoulder);

	/** Optional DataAsset overriding arm length, FOV, and offset for giant bosses, mounts, and dive flight. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Camera|Context")
	TObjectPtr<UProject_JCameraPolicyAsset> CameraPolicyAsset;

	UFUNCTION(BlueprintCallable, Category="Camera|Context")
	void SetCameraContextMode(EProject_JCameraContextMode NewMode);

	UFUNCTION(BlueprintCallable, Category="Camera|Context")
	void ClearCameraContextOverride();

	UFUNCTION(BlueprintPure, Category="Camera|Context")
	EProject_JCameraContextMode GetActiveCameraContextMode() const;

	void SetBossCameraSource(AActor* Encounter, bool bActive);

protected:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	/** GAS 상태 변경 콜백 (전투 모드 전환 감지) */
	UFUNCTION()
	void OnCombatStateTagChanged(const FGameplayTag CallbackTag, int32 NewCount);

	UFUNCTION()
	void OnControllerChanged(APawn* Pawn, AController* OldController, AController* NewController);

	void UnregisterAbilitySystemBinding();
	void UpdateMotionFraming(float DeltaTime);
	float GetBaseArmLength() const;
	float GetTargetArmLength() const;

	TWeakObjectPtr<UAbilitySystemComponent> BoundAbilitySystemComponent;
	FDelegateHandle CombatModeTagEventHandle;
	float BaseFieldOfView = 90.0f;
	float DashMotionAlpha = 0.0f;
	float SprintMotionAlpha = 0.0f;
	float WheelZoomOffset = 0.0f;
	bool bIsCombatMode = false;
	bool bIsLocallyControlled = false;
	bool bUseRightCombatShoulder = true;
	bool bHasContextOverride = false;
	EProject_JCameraContextMode ActiveContextMode = EProject_JCameraContextMode::OnFoot;
	TArray<TWeakObjectPtr<AActor>, TInlineAllocator<2>> BossCameraSources;
};
