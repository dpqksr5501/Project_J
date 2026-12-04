#pragma once

#include "World/Project_JHuntMonster.h"
#include "Animation/Project_JAnimNotifyState_MeleeHit.h"
#include "Project_JMountainDragon.generated.h"

USTRUCT(BlueprintType)
struct FProject_JDragonAttackCycle
{
    GENERATED_BODY()
    UPROPERTY(EditDefaultsOnly, Category="Combat") TArray<TObjectPtr<UProject_JAttackDefinition>> Attacks;
};

UCLASS()
class PROJECT_J_API AProject_JMountainDragon : public AProject_JHuntMonster
{
    GENERATED_BODY()
public:
    AProject_JMountainDragon();
    UPROPERTY(EditDefaultsOnly, Category="Dragon") TArray<FProject_JDragonAttackCycle> PhaseCycles;
    UPROPERTY(EditDefaultsOnly, Category="Dragon") TObjectPtr<UStaticMesh> BreathCone;
    UPROPERTY(EditDefaultsOnly, Category="Dragon") TObjectPtr<UMaterialInterface> BreathMaterial;
    virtual UProject_JAttackDefinition* ChooseCombatAttack(UProject_JAttackDefinition* Granted) const override;
    virtual void OnCombatAttackStarted(const UProject_JAttackDefinition* Attack) override;
    virtual double GetCombatCommitRange(double DefaultRange) const override;
    void ShowBreath(const FVector& Mouth, const FVector& End, float Radius);
    void HideBreath();
protected:
    virtual void BeginPlay() override;
private:
    UPROPERTY() TObjectPtr<class UProject_JCombatHitValidationComponent> HitAuthority;
    UFUNCTION() void ResetCycle();
    UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> BreathVisual;
    int32 LastAttackPhase = 0;
    int32 NextAttackIndex = 0;
};

UCLASS()
class PROJECT_J_API UProject_JDragonBreathNotify : public UProject_JAnimNotifyState_MeleeHit
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="Breath") float Reach = 750;
    UPROPERTY(EditAnywhere, Category="Breath") float PlumeRadius = 135;
    virtual void NotifyTick(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Anim, float Delta, const FAnimNotifyEventReference& Event) override;
    virtual void NotifyEnd(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Anim, const FAnimNotifyEventReference& Event) override;
protected:
    virtual void AdjustLiveSweep(USkeletalMeshComponent& Mesh, FVector& Start, FVector& End) const override;
};

UCLASS()
class PROJECT_J_API UProject_JMountainDragonAnimInstance : public UProject_JHuntAnimInstance
{
    GENERATED_BODY()
public:
    virtual void NativeUpdateAnimation(float Delta) override;
    UPROPERTY(BlueprintReadOnly, Transient, Category="Grounding") FTransform FrontLeft;
    UPROPERTY(BlueprintReadOnly, Transient, Category="Grounding") FTransform FrontRight;
    UPROPERTY(BlueprintReadOnly, Transient, Category="Grounding") FTransform RearLeft;
    UPROPERTY(BlueprintReadOnly, Transient, Category="Grounding") FTransform RearRight;
private:
    float TimeUntilSample = 0;
    float Goal[4] = {};
    float Smoothed[4] = {};
};
