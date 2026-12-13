#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Project_JPlayerGPUOutfitSubsystem.generated.h"

class UProject_JModularMeshComponent;
class UProject_JBudgetedSkeletalMeshComponent;
struct FProjectJCrowdPoseCache;
struct FProjectJCrowdPoseSample;

// Opt in the complete authoring tuple. Paths are compared to loaded objects
// only. The attack catalog and the appearance still own loading and playback.
USTRUCT()
struct FProjectJCrowdAttackRule
{
	GENERATED_BODY()
	UPROPERTY() FSoftObjectPath Leader;
	UPROPERTY() FSoftObjectPath MasterClass;
	UPROPERTY() FSoftObjectPath PostClass;
	UPROPERTY() FSoftObjectPath Montage;
	UPROPERTY() FSoftObjectPath Sequence;
};

struct FProjectJCrowdPoseStats
{
	int32 Candidates = 0, Sampled = 0, Reused = 0, Full = 0;
	int32 Hits = 0, Diverged = 0, Compared = 0, MaxAnchorMM = 0, MaxBoneMM = 0, MaxAngleCD = 0;
};
struct FProjectJGPUOutfitState;

struct FProjectJGPUOutfitMetrics
{
	int32 SkippedPacks = 0, HeldInputs = 0, SourcePoses = 0, FullSources = 0, DrivenSources = 0;
	int32 Samples = 0, SharedSamples = 0;
};

/** Client-only renderer for compatible leader-pose parts. The original components retain all gameplay ownership. */
UCLASS(Config=Game)
class PROJECT_JCHARACTER_API UProject_JPlayerGPUOutfitSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	void RegisterPart(UProject_JModularMeshComponent& Part);
	void UnregisterPart(UProject_JModularMeshComponent& Part);
	void RestorePart(UProject_JModularMeshComponent& Part);
	int32 GetInstanceCount() const;
	int32 GetClipInstanceCount() const;
	FProjectJGPUOutfitMetrics GetMetrics() const;
	void Dump() const;
	/** Evaluated on the game thread. Never grants animation budget by itself. */
	static bool CoordinatesRemotePoses();
	static int32 CrowdPoseMode();
	TSharedPtr<FProjectJCrowdPoseSample> PrepareCrowdPose(UProject_JBudgetedSkeletalMeshComponent& Source);
	FProjectJCrowdPoseStats GetCrowdPoseStats() const;
protected:
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
private:
	void Update(UWorld* World, ELevelTick Tick, float DeltaSeconds);
	friend class FProjectJCrowdAttackPoseTest;
	void RetireCrowdPoses();
	FDelegateHandle TickHandle;
	UPROPERTY(Config)
	TArray<FProjectJCrowdAttackRule> RemoteAttackPoses;
	TSharedPtr<FProjectJCrowdPoseCache> PoseCache;
	TSharedPtr<FProjectJGPUOutfitState> State;
};
