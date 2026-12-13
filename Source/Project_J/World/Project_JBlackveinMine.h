#pragma once

#include "CoreMinimal.h"
#include "Components/Project_JNPCActionComponent.h"
#include "DefaultMovementSet/LayeredMoves/BasicLayeredMoves.h"
#include "GameFramework/Info.h"
#include "Project_JBlackveinMine.generated.h"

class AProject_JNPCCharacter;
class AProject_JPlayerCharacter;
class AProject_JWorldEncounter;
class UAnimMontage;
class UCapsuleComponent;
class UGameplayEffect;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
struct FProject_JHitQuerySpec;

/** A finite Mover command owned by one boss mechanic. It can be cancelled independently of navigation. */
USTRUCT()
struct PROJECT_J_API FProject_JArenaBossMove : public FLayeredMove_LinearVelocity
{
	GENERATED_BODY()
	virtual FLayeredMoveBase* Clone() const override { return new FProject_JArenaBossMove(*this); }
	virtual UScriptStruct* GetScriptStruct() const override { return StaticStruct(); }
	virtual void GetGameplayTags(FGameplayTagContainer& OutTags) const override;
};
template<>
struct TStructOpsTypeTraits<FProject_JArenaBossMove> : TStructOpsTypeTraitsBase2<FProject_JArenaBossMove>
{
	enum { WithCopy = true };
};

UENUM(BlueprintType)
enum class EProject_JMineStage : uint8 { Workshop, Checkpoint, Boss, Resetting, Cleared };

UENUM(BlueprintType)
enum class EProject_JRailPulsePhase : uint8 { Inactive, Warning, Impact };

UENUM(BlueprintType)
enum class EProject_JMineAttack : uint8 { Shockwave, Charge, Stomp, RunawayCarts, CrossingCarts };

USTRUCT(BlueprintType)
struct FProject_JMinePattern
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Pattern") EProject_JMineAttack Attack = EProject_JMineAttack::Shockwave;
	UPROPERTY(EditAnywhere, Category="Pattern", meta=(ClampMin="0.6")) float WarningSeconds = 1.65f;
	UPROPERTY(EditAnywhere, Category="Pattern", meta=(ClampMin="0.2")) float RecoverySeconds = 2.6f;
	/** Time of the committed contact pose in the montage. The warning ends at this pose. */
	UPROPERTY(EditAnywhere, Category="Pattern", meta=(ClampMin="0.1")) float ContactMontageTime = 0.9f;
	UPROPERTY(EditAnywhere, Category="Pattern") TObjectPtr<UAnimMontage> Montage;
	UPROPERTY(EditAnywhere, Category="Pattern") TSubclassOf<UGameplayEffect> Damage;
};

USTRUCT(BlueprintType)
struct FProject_JMineState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Mine") EProject_JMineStage Stage = EProject_JMineStage::Workshop;
	UPROPERTY(BlueprintReadOnly, Category="Mine") EProject_JRailPulsePhase Pulse = EProject_JRailPulsePhase::Inactive;
	UPROPERTY(BlueprintReadOnly, Category="Mine") int32 Lane = INDEX_NONE;
	UPROPERTY(BlueprintReadOnly, Category="Mine") int32 BossAttempt = 0;
	UPROPERTY(BlueprintReadOnly, Category="Mine") bool bWorkshopCleared = false;
	UPROPERTY(BlueprintReadOnly, Category="Mine") double PulseDeadline = 0.0;
	UPROPERTY(BlueprintReadOnly, Category="Mine") EProject_JMineAttack Attack = EProject_JMineAttack::Shockwave;
	UPROPERTY(BlueprintReadOnly, Category="Mine") FVector_NetQuantize HazardCenter = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Mine") float HazardHalfLength = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Mine") double WarningStart = 0.0;
	/** Montage timeline seconds per server second, including the asset's RateScale. */
	UPROPERTY(BlueprintReadOnly, Category="Mine") float MontageRate = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category="Mine") int32 AttackRevision = 0;
	UPROPERTY() TObjectPtr<AProject_JNPCCharacter> AttackingBoss;
	UPROPERTY() TObjectPtr<AProject_JNPCCharacter> ActiveBoss;
};

/** Owns the two-room run in the loaded mine. Existing encounters own each mob's spawn and combat lifetime. */
UCLASS()
class PROJECT_J_API AProject_JBlackveinMine : public AInfo
{
	GENERATED_BODY()

public:
	AProject_JBlackveinMine();
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
	virtual void Tick(float DeltaSeconds) override;
	const AProject_JNPCCharacter* GetActiveBoss() const;

	UFUNCTION(BlueprintPure, Category="Mine") FProject_JMineState GetMineState() const { return State; }
	/** Centre at floor height. Local X runs along the rails. */
	UFUNCTION(BlueprintPure, Category="Mine") FVector GetRailLaneCenter(int32 Lane) const;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;

private:
	UPROPERTY(EditInstanceOnly, Category="Mine") TArray<TObjectPtr<AProject_JWorldEncounter>> WorkshopEncounters;
	UPROPERTY(EditInstanceOnly, Category="Mine") TObjectPtr<AProject_JWorldEncounter> BossEncounter;
	UPROPERTY(EditInstanceOnly, Category="Mine") TObjectPtr<AActor> WorkshopGate;
	UPROPERTY(EditInstanceOnly, Category="Mine") TObjectPtr<AActor> ArenaGate;
	UPROPERTY(EditInstanceOnly, Category="Mine") TObjectPtr<AActor> EntryCheckpoint;
	UPROPERTY(EditInstanceOnly, Category="Mine") TObjectPtr<AActor> BossCheckpoint;
	UPROPERTY(EditInstanceOnly, Category="Mine") TObjectPtr<AActor> ClearSign;
	UPROPERTY(EditInstanceOnly, Category="Mine|Rail") TSubclassOf<UGameplayEffect> RailDamage;
	UPROPERTY(EditInstanceOnly, Category="Mine|Rail") TObjectPtr<UStaticMesh> RailMarkerMesh;
	UPROPERTY(EditInstanceOnly, Category="Mine|Rail") TObjectPtr<UMaterialInterface> WarningMaterial;
	UPROPERTY(EditInstanceOnly, Category="Mine|Rail") TObjectPtr<UMaterialInterface> ImpactMaterial;
	UPROPERTY(EditInstanceOnly, Category="Mine|Boss") TObjectPtr<UStaticMesh> StompMarkerMesh;
	UPROPERTY(EditInstanceOnly, Category="Mine|Boss") TObjectPtr<UMaterialInterface> ChargeWarningMaterial;
	UPROPERTY(EditInstanceOnly, Category="Mine|Boss") TArray<FProject_JMinePattern> Patterns;

	UPROPERTY(ReplicatedUsing=ApplyPresentation) FProject_JMineState State;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> RailMarker;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> CrossingMarker;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Carts;
	UPROPERTY() TSoftObjectPtr<UStaticMesh> CartMesh;
	UPROPERTY() TSoftObjectPtr<UAnimMontage> CartReleaseMontage;
	uint64 CartMeshLease = 0;
	uint64 CartMontageLease = 0;
	FTimerHandle UpdateTimer;
	TSet<FName> DefeatedWorkshopEncounters;
	double NextActionTime = 0;
	double ResumeActionsTime = 0;
	double BossSpawnDeadline = 0;
	int32 NextLane = 0;
	int32 NextPattern = 0;
	bool bPairFollowup = false;
	bool bOwnsReviveLock = false;
	FVector ChargeEnd = FVector::ZeroVector;
	FVector LastChargePosition = FVector::ZeroVector;
	TSet<TWeakObjectPtr<AProject_JPlayerCharacter>> ChargeVictims;
	FProjectJNPCActionSuspension SuspendedActions;
	TWeakObjectPtr<UProject_JNPCActionComponent> ActionOwner;
	TWeakObjectPtr<AProject_JNPCCharacter> PreparedBoss;
	TWeakObjectPtr<AProject_JNPCCharacter> MontageBoss;
	TWeakObjectPtr<UAnimMontage> PlayedMontage;
	TWeakObjectPtr<UCapsuleComponent> ChargeCapsule;
	ECollisionResponse SavedPawnResponse = ECR_Block;
	int32 PresentedAttackRevision = 0;

	void UpdateRun();
	void BeginReset(double Now, bool bEvacuate = false);
	void TryFinishReset(double Now, TConstArrayView<AProject_JPlayerCharacter*> Players);
	void RegisterCheckpoint(const AActor& Marker, bool bBoss);
	FVector GetCheckpointSlot(const AActor& Marker, bool bBoss, int32 Slot) const;
	void SetReviveLock(bool bLocked);
	bool IsInArena(const FVector& Location) const;
	void PrepareBoss(AProject_JNPCCharacter& Boss, int32 PlayerCount, double Now);
	void AdvancePattern(AProject_JNPCCharacter& Boss, double Now, TConstArrayView<AProject_JPlayerCharacter*> Players);
	bool StartWarning(AProject_JNPCCharacter& Boss, const FProject_JMinePattern& Pattern, double Now, float WarningSeconds);
	bool BeginCharge(AProject_JNPCCharacter& Boss);
	void HitChargePath(AProject_JNPCCharacter& Boss, TConstArrayView<AProject_JPlayerCharacter*> Players);
	void HitCartPaths(AProject_JNPCCharacter& Boss, double Now, TConstArrayView<AProject_JPlayerCharacter*> Players);
	void UpdateCartPresentation();
	void InitializeCartPatterns(UAnimMontage* Montage);
	void CreateCarts(UStaticMesh* Mesh);
	FVector GetCartLocation(int32 Index, double Now) const;
	bool IsCartAttack() const;
	double LastCartSample = 0.0;
	void DealDamage(AProject_JNPCCharacter& Boss, const FProject_JHitQuerySpec& Query,
		TConstArrayView<AProject_JPlayerCharacter*> Players, bool bDuringCharge);
	FProject_JHitQuerySpec MakeHazardQuery() const;
	void ReleaseBossAction(bool bResume);
	void ApplyMontagePresentation();
	void ApplyChargeCollision();
	const FProject_JMinePattern* FindPattern(EProject_JMineAttack Attack) const;
	bool bEvacuateAfterReset = false;
	void ClearPulse();
	void PublishState();
	UFUNCTION() void ApplyPresentation();
	UFUNCTION() void HandleEncounterDefeat(FName EncounterId, int32 SpawnRevision);
};
