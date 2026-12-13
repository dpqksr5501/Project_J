// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "Mount/Project_JMountMoverComponent.h"
#include "Project_JPlayerController.generated.h"

class UInputMappingContext;
class UUserWidget;
class UProject_JProfilingCrowdComponent;
class UProject_JEquipmentClientTestComponent;
class UProject_JInputLeaseSubsystem;
class UProject_JPlayerUIComponent;
class UProject_JWorldStreamingComponent;
class UProject_JWorldPreloadStreamingComponent;
class UProject_JMMOClientBridgeComponent;

/**
 *  Basic PlayerController class for a third person game
 *  Manages input mappings
 */
UCLASS(abstract)
class AProject_JPlayerController : public APlayerController, public IProject_JFlightStreamingInputSource
{
	GENERATED_BODY()
public:
	virtual bool InputKey(const FInputKeyEventArgs& Params) override;
	virtual void AcknowledgePossession(APawn* InPawn) override;
	void RetainArrivalClass(UClass* AvatarClass);
	virtual void SetViewTarget(AActor* NewViewTarget,FViewTargetTransitionParams TransitionParams=FViewTargetTransitionParams()) override;
	virtual void UpdateCameraManager(float DeltaSeconds) override;
	virtual float GetLocalFlightStreamingSpeedScale(const APawn& Mount) const override;
	UFUNCTION(Client, Reliable)
	void ClientRequestOnlineLogin();
	/** One-use ticket sent only to the owning connection, never as a URL option. */
	UFUNCTION(Client, Reliable)
	void ClientTravelToRegion(FGuid RegionCharacterId, FGuid Ticket, const FString& Endpoint);
	UFUNCTION(Server, Reliable)
	void ServerSubmitOnlineLogin(FGuid Ticket);

protected:
	AProject_JPlayerController();
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="World")
	TObjectPtr<UProject_JWorldStreamingComponent> WorldStreamingPreparation;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="World")
	TObjectPtr<UProject_JWorldPreloadStreamingComponent> WorldStreamingPreload;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="MMO|Network")
	TObjectPtr<UProject_JMMOClientBridgeComponent> MMOClientBridge;

	/** Input Mapping Contexts */
	UPROPERTY(EditAnywhere, Category ="Input|Input Mappings")
	TArray<UInputMappingContext*> DefaultMappingContexts;

	/** Input Mapping Contexts */
	UPROPERTY(EditAnywhere, Category="Input|Input Mappings")
	TArray<UInputMappingContext*> MobileExcludedMappingContexts;

	/** Mobile controls widget to spawn */
	UPROPERTY(EditAnywhere, Category="Input|Touch Controls")
	TSubclassOf<UUserWidget> MobileControlsWidgetClass;

	/** Pointer to the mobile controls widget */
	UPROPERTY()
	TObjectPtr<UUserWidget> MobileControlsWidget;

	/** If true, the player will use UMG touch controls even if not playing on mobile platforms */
	UPROPERTY(EditAnywhere, Config, Category = "Input|Touch Controls")
	bool bForceTouchControls = false;

	/** Gameplay initialization */
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnRep_PlayerState() override;
	virtual void ReceivedPlayer() override;
	// Revocation can clear GetPawn() before the region travel RPC arrives.
	TWeakObjectPtr<UClass> LastLocalAvatarClass;
	UPROPERTY(Transient)
	TObjectPtr<UClass> ArrivalClass;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="UI")
	TObjectPtr<UProject_JPlayerUIComponent> PlayerUI;
	TWeakObjectPtr<UProject_JInputLeaseSubsystem> InputLeaseSubsystem;

	/** Input mapping context setup */
	virtual void SetupInputComponent() override;

#if WITH_EDITOR
	/** PIE-only fixture; production rewards and item use still require their normal UI paths. */
	UFUNCTION(Exec) void UIPrototypeTest(const FString& Action);
	/** PIE-only held-key regression fixture. Releases every injected key on finish/teardown. */
	UFUNCTION(Exec) void SprintInputTest();
	void TickSprintInputTest();
	void StopSprintInputTest();
	FTimerHandle SprintInputTestTimer;
	TWeakObjectPtr<APawn> SprintInputTestPawn;
	double SprintInputTestStart = 0;
	int32 SprintInputTestPhase = INDEX_NONE;
	FKey SprintInputTestDirection;
	UFUNCTION(Server, Reliable) void ServerUIPrototypeTest(const FString& Action);
	TArray<FGuid> UIPrototypeItems;
	double LastUIPrototypeRequest = -100;
	UFUNCTION(Exec)
	void DumpMMOState();

	UFUNCTION(Exec)
	void DumpAnimBudget();

	/** Prints the C++ locomotion kinematic analysis after movement has stopped. */
	UFUNCTION(Exec)
	void DumpLocomotionKinematics();

	/** Prints recent Motion Matching selection events captured while the player was moving. */
	UFUNCTION(Exec)
	void DumpPlayerLocomotionPlayback();

	UFUNCTION(Exec)
	void DumpReplicationPolicy();

	UFUNCTION(Exec)
	void DumpCharacterComponents();

	UFUNCTION(Exec)
	void DumpCombatState();

	UFUNCTION(Exec)
	void DumpMMOProfilingSnapshot(int32 MaxDetailedCharacters = 8);

	/** Starts non-replicated player-class clones for visual/animation CPU profiling only. */
	UFUNCTION(Exec)
	void StartProfilingVisualCrowd(int32 Count = 50);

	UFUNCTION(Exec)
	void StopProfilingVisualCrowd();

	UFUNCTION(Exec)
	void DumpProfilingVisualCrowd();

	/** Starts up to 50 server-authoritative, replicated movers for a bounded server-to-client movement capture. */
	UFUNCTION(Exec)
	void StartProfilingReplicatedMovementCrowd(int32 Count = 50);

	UFUNCTION(Exec)
	void StopProfilingReplicatedMovementCrowd();

	UFUNCTION(Exec)
	void DumpProfilingReplicatedMovementCrowd();

	UFUNCTION(Server, Reliable)
	void ServerStartProfilingReplicatedMovementCrowd(int32 Count);

	UFUNCTION(Server, Reliable)
	void ServerStopProfilingReplicatedMovementCrowd();

	UFUNCTION(Server, Reliable)
	void ServerDumpProfilingReplicatedMovementCrowd();

	/** Reports engine parallel-animation CVars and the current pawn's anim instance. */
	UFUNCTION(Exec)
	void DumpAnimationExecutionPolicy();
#endif

#if WITH_EDITORONLY_DATA
	UPROPERTY(VisibleAnywhere, Transient, Category = "Profiling")
	TObjectPtr<UProject_JProfilingCrowdComponent> ProfilingCrowdComponent;
#endif

#if WITH_EDITOR
	/** PIE-only inventory-ID network test. */
	UFUNCTION(Exec)
	void EquipmentClientTest(const FString& Action);
#endif

#if WITH_EDITORONLY_DATA
	UPROPERTY(Transient)
	TObjectPtr<UProject_JEquipmentClientTestComponent> EquipmentClientTestComponent;
#endif

	/** Returns true if the player should use UMG touch controls */
	bool ShouldUseTouchControls() const;

};
