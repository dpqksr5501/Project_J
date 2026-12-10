#pragma once

#include "Components/ActorComponent.h"
#include "Project_JAnimNotify_DodgeWake.generated.h"

class AProject_JPlayerCharacter;
struct FProject_JDodgePresentationStart;
class UDynamicMeshComponent;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UNiagaraComponent;
class UNiagaraSystem;
class UProject_JDodgePresentationProfile;
class UStaticMeshComponent;
class UStaticMesh;
class USkeletalMeshComponent;

/** Local, finite world-space presentation for one accepted dodge. */
UCLASS(Transient, NotBlueprintable)
class PROJECT_JCHARACTER_API UProject_JDodgeWakeComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UProject_JDodgeWakeComponent();
	static void Play(AProject_JPlayerCharacter& Player, const FProject_JDodgePresentationStart& Start);

protected:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Function) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	struct FSmokePoint
	{
		FVector Location = FVector::ZeroVector;
		FVector Normal = FVector::UpVector;
		float Distance = 0.f;
		float Born = 0.f;
	};

	void CreateSmokeMesh(UMaterialInterface* Material);
	void Start(const FProject_JDodgePresentationStart& Start, bool bDetail, bool bLocalView);
	void CreateAccents(UStaticMesh* Card, UMaterialInterface* Material);
	void EmitAccents(const FSmokePoint& Point, int32 Count, float Spread, float Lift);
	void SpawnLaunch(FVector Position, float Age);
	void StopLaunch();
	void SpawnArrival(const FSmokePoint& Point);
	UNiagaraComponent* SpawnStageSystem(UNiagaraSystem* System, FVector Position);
	bool SampleGround(FVector Position, float Age, FSmokePoint& OutPoint) const;
	void AppendSmokeSample(FSmokePoint Sample, float SegmentLength);
	void RefreshSmokeMesh();
	void UpdateSmoke(FVector Position, float Age);
	void FinishMotion(float Age, bool bEmitArrival);
	FVector GetObservedPosition() const;

	UPROPERTY(Transient) TObjectPtr<UDynamicMeshComponent> SmokeMesh;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> SmokeMaterial;
	UPROPERTY(Transient) TObjectPtr<UInstancedStaticMeshComponent> AccentCards;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> AccentMaterial;
	UPROPERTY(Transient) TObjectPtr<UProject_JDodgePresentationProfile> Presentation;
	UPROPERTY(Transient) TObjectPtr<UDynamicMeshComponent> LaunchMesh;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> LaunchMaterial;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> AuraMesh;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> AuraMaterial;
	TArray<TWeakObjectPtr<UNiagaraComponent>, TInlineAllocator<6>> StageSystems;
	TWeakObjectPtr<UNiagaraComponent> TravelEmitter;
	TWeakObjectPtr<UNiagaraComponent> LaunchEmitter;
	TWeakObjectPtr<USkeletalMeshComponent> VisualMesh;
	FVector VisualOffset = FVector::ZeroVector;
	FVector LastFramePosition = FVector::ZeroVector;
	FVector LastHeading = FVector::ForwardVector;
	FVector SmokeOrigin = FVector::ZeroVector;
	TArray<FSmokePoint> Path;
	FSmokePoint Head;
	int32 DodgeSequence = 0;
	float TravelDuration = 0.f;
	float TravelDistanceLimit = 0.f;
	float LaunchDistanceLimit = 0.f;
	float LastMovementAge = 0.f;
	float LastSmokeAge = 0.f;
	float NextAccentDistance = 112.f;
	float TravelDetailSpacing = 0.f;
	float NextTravelDetailDistance = 0.f;
	int32 TravelDetailCount = 0;
	float LaunchAge = -1.f;
	float ArrivalAge = -1.f;
	float VisibilityScale = 1.f;
	double StartTime = 0.;
	bool bTracking = false;
	bool bShowTravelDetail = false;
	bool bRemoteObservation = false;
	bool bSawMoverDash = false;
	bool bRebasedStart = false;
	bool bTravelEmitterStarted = false;
};
