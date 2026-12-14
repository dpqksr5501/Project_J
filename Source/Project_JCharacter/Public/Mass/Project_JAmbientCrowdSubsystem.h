#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Project_JAmbientCrowdSubsystem.generated.h"

class AProject_JNPCCharacter;
class UProject_JBudgetedSkeletalMeshComponent;
class UMassProcessor;
class UInstancedSkinnedMeshComponent;
class UAnimSequenceTransformProviderData;
struct FProjectJAmbientCrowdState;

/** View-local, cosmetic representation of opted-in NPCs. Mover and replication keep their existing owners. */
UCLASS()
class PROJECT_JCHARACTER_API UProject_JAmbientCrowdSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	void RegisterNPC(AProject_JNPCCharacter& NPC);
	void UnregisterNPC(AProject_JNPCCharacter& NPC);
	/** Synchronous GT handoff. Safe inside montage/pose callbacks, never advances animation. */
	void InterruptInstance(UProject_JBudgetedSkeletalMeshComponent& Mesh);
	int32 GetInstanceCount() const;
	int32 GetBackend(const AProject_JNPCCharacter& NPC) const;
	void DumpPresentation(const TCHAR* Probe) const;

protected:
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FProjectJCombatCrowdInterruptTest;
#endif
	void Update(UWorld* World, ELevelTick TickType, float DeltaSeconds);
	void ReleaseProvider(FSoftObjectPath Path);
	FDelegateHandle TickHandle;
	TSharedPtr<FProjectJAmbientCrowdState> State;
	UPROPERTY(Transient) TObjectPtr<UMassProcessor> AnimationProcessor;
	UPROPERTY(Transient) TMap<TObjectPtr<UAnimSequenceTransformProviderData>, TObjectPtr<UInstancedSkinnedMeshComponent>> Batches;
	UPROPERTY(Transient) TMap<TObjectPtr<UAnimSequenceTransformProviderData>, TObjectPtr<UInstancedSkinnedMeshComponent>> MontageBatches;
};
