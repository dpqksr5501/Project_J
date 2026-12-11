#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "Project_JNPCCharacter.h"
#include "Project_JHuntMonster.generated.h"

class AProject_JPlayerState;
class UNiagaraSystem;
class USoundBase;
class UAnimMontage;

UCLASS()
class PROJECT_J_API UProject_JHuntAnimInstance : public UAnimInstance
{
    GENERATED_BODY()
public:
    virtual void NativeUpdateAnimation(float DeltaSeconds) override;
    UPROPERTY(BlueprintReadOnly, Transient, Category="Hunt") float WalkWeight = 0;
    UPROPERTY(BlueprintReadOnly, Transient, Category="Hunt") float RunWeight = 0;
};

/** Ordinary PvE combatant. Each spawn has its own damage credit and replicated corpse state. */
UCLASS()
class PROJECT_J_API AProject_JHuntMonster : public AProject_JNPCCharacter
{
    GENERATED_BODY()
public:
    AProject_JHuntMonster();
    /** Field bosses settle personal loot/quests through their encounter's contribution ledger. */
    UPROPERTY(EditDefaultsOnly, Category="Hunt|Rewards") bool bEncounterOwnsRewards = false;
    UPROPERTY(EditDefaultsOnly, Category="Hunt", meta=(ClampMin="1", ClampMax="1000000")) int32 KillExperience = 25;
    UPROPERTY(EditDefaultsOnly, Category="Hunt", meta=(ClampMin="1")) float WalkSpeed = 150;
    UPROPERTY(EditDefaultsOnly, Category="Hunt", meta=(ClampMin="0")) float RunBlendFullSpeed = 0;
    UPROPERTY(EditDefaultsOnly, Category="Hunt", meta=(ClampMin="50")) float MeleeReach = 125;
    UPROPERTY(EditDefaultsOnly, Category="Hunt", meta=(ClampMin=".1")) float AttackInterval = 1.7f;
    UPROPERTY(EditDefaultsOnly, Category="Hunt", meta=(ClampMin="1")) float BodyRadius = 44;
    UPROPERTY(EditDefaultsOnly, Category="Hunt") TObjectPtr<UAnimMontage> HitMontage;
    UPROPERTY(EditDefaultsOnly, Category="Hunt", meta=(ClampMin="0")) float StaggerDamage = 1;
    UPROPERTY(EditDefaultsOnly, Category="Hunt", meta=(ClampMin="0.1")) float StaggerImmunitySeconds = 1.3f;
    UPROPERTY(EditDefaultsOnly, Category="Hunt") TObjectPtr<UAnimMontage> DeathMontage;
    UPROPERTY(EditDefaultsOnly, Category="Hunt") TObjectPtr<USoundBase> HitSound;
    UPROPERTY(EditDefaultsOnly, Category="Hunt") TObjectPtr<USoundBase> DeathSound;
    UPROPERTY(EditDefaultsOnly, Category="Hunt") TObjectPtr<UNiagaraSystem> ImpactEffect;
    UPROPERTY(EditDefaultsOnly, Category="Hunt") TObjectPtr<class UProject_JCombatPresentationSet> AttackPresentationSet;
    UPROPERTY(EditDefaultsOnly, Category="Hunt") TObjectPtr<UStaticMesh> RightHandMesh;
    UPROPERTY(EditDefaultsOnly, Category="Hunt") TObjectPtr<UStaticMesh> LeftHandMesh;
    UPROPERTY(EditDefaultsOnly, Category="Hunt") TObjectPtr<USkeletalMesh> ArmorMesh;
    UPROPERTY(EditDefaultsOnly, Category="Hunt") FName RightHandSocket = TEXT("weapon_rSocket");
    UPROPERTY(EditDefaultsOnly, Category="Hunt") FName LeftHandSocket = TEXT("weapon_lSocket");

    bool UpdateHuntingArea(class AProject_JWorldEncounter& Encounter, bool bHasObservers);
    bool IsDefeated() const { return DeathServerTime >= 0; }
    bool AdmitPendingRewards();
    virtual void OnMeleeDamageDealt(const FVector& Contact) override;
    virtual float GetMoverMaxSpeed(bool) const override { return WalkSpeed; }
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
protected:
    virtual void PostInitializeComponents() override;
    virtual void BeginPlay() override;
    virtual void EndPlay(EEndPlayReason::Type Reason) override;
private:
    void HandleLoss(const FProject_JConfirmedHealthGELoss& Loss);
    void PayContributors();
    struct FPendingCredit
    {
        FGuid Key;
        TSharedRef<class FJsonObject> Terms;
        bool bSubmitted = false;
    };
    TArray<FPendingCredit> PendingCredits;
    bool bReportedBackpressure = false;
    UFUNCTION(NetMulticast, Unreliable) void MulticastHit(FVector_NetQuantize Location, bool bReact, bool bPlayImpact);
    UFUNCTION() void OnRep_Death();
    UPROPERTY(ReplicatedUsing=OnRep_Death) double DeathServerTime = -1;
    TMap<FGuid,TWeakObjectPtr<AProject_JPlayerState>> Contributors;
    FDelegateHandle LossHandle;
    double NextHitCue = 0;
    double NextStagger = 0;
    double BackoffStart = -1;
    double LastReturnMovementAt = 0;
    FVector LastReturnLocation = FVector::ZeroVector;
    double LastEngagedAt = -1;
};
