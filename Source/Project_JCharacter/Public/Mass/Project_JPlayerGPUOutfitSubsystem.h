#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Project_JPlayerGPUOutfitSubsystem.generated.h"

class UProject_JModularMeshComponent;
struct FProjectJGPUOutfitState;

struct FProjectJGPUOutfitMetrics
{
	int32 SkippedPacks = 0, HeldInputs = 0, SourcePoses = 0, FullSources = 0, DrivenSources = 0;
	int32 Samples = 0, SharedSamples = 0;
};

/** Client-only renderer for compatible leader-pose parts. The original components retain all gameplay ownership. */
UCLASS()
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
protected:
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
private:
	void Update(UWorld* World, ELevelTick Tick, float DeltaSeconds);
	FDelegateHandle TickHandle;
	TSharedPtr<FProjectJGPUOutfitState> State;
};
