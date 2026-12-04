#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemInterface.h"
#include "Engine/NetSerialization.h"
#include "GameFramework/Pawn.h"
#include "Project_JCombatInterface.h"
#include "Project_JTrainingDummy.generated.h"

class UCapsuleComponent;
class UNiagaraSystem;
class UProject_JAbilitySystemComponent;
class UProject_JAttributeSet;
class UStaticMeshComponent;
class UTextRenderComponent;
struct FProject_JHealthGEExecutionProof;

USTRUCT(BlueprintType)
struct FProject_JTrainingHitStats
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Training") int32 HitCount = 0;
	UPROPERTY(BlueprintReadOnly, Category="Training") float LastDamage = 0.f;
};

/** A stationary GAS target for player combat practice, with no AI controller or reward owner. */
UCLASS()
class PROJECT_J_API AProject_JTrainingDummy : public APawn, public IAbilitySystemInterface, public IProject_JCombatInterface
{
	GENERATED_BODY()

public:
	AProject_JTrainingDummy();
	virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;
	virtual int32 GetCharacterLevel_Implementation() const override { return 1; }
	virtual bool IsDead_Implementation() const override { return false; }
	virtual FVector GetCombatSocketLocation_Implementation(const FName& SocketName) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Training") TObjectPtr<UCapsuleComponent> HitBody;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Training") TObjectPtr<UStaticMeshComponent> DisplayMesh;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Training") TObjectPtr<UTextRenderComponent> Readout;
	UPROPERTY(EditDefaultsOnly, Category="Training") TObjectPtr<UNiagaraSystem> ContactEffect;
	UPROPERTY(ReplicatedUsing=RefreshReadout, VisibleInstanceOnly, BlueprintReadOnly, Category="Training")
	FProject_JTrainingHitStats StrikeStats;

private:
	void HandleDamage(const FProject_JHealthGEExecutionProof& Proof, float Damage);
	UFUNCTION() void RefreshReadout();
	UFUNCTION(NetMulticast, Unreliable) void MulticastContact(FVector_NetQuantize Point, FVector_NetQuantizeNormal Push);

	UPROPERTY(VisibleAnywhere, Category="Training") TObjectPtr<UProject_JAbilitySystemComponent> AbilitySystem;
	UPROPERTY() TObjectPtr<UProject_JAttributeSet> Attributes;
	double NextContactAt = 0.;
	FQuat RestRotation = FQuat::Identity;
	FQuat ReactionStart = FQuat::Identity;
	FVector ReactionAxis = FVector::RightVector;
	float ReactionAge = 0.f;
};
