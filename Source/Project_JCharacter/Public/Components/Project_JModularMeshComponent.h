#pragma once

#include "CoreMinimal.h"
#include "Components/SkeletalMeshComponent.h"
#include "Async/TaskGraphInterfaces.h"
#include "Project_JModularMeshComponent.generated.h"

/** Modular visual part with explicit shared-pose or independent extra-bone evaluation. */
UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class PROJECT_JCHARACTER_API UProject_JModularMeshComponent : public USkeletalMeshComponent
{
	GENERATED_BODY()

public:
	UProject_JModularMeshComponent();
	bool IsGPUOutfitInstanced() const { return bGPUOutfitInstanced; }
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual void Activate(bool bReset = false) override;
	virtual void SetComponentTickEnabled(bool bEnabled) override;
	/** Opt out synchronously before custom/BP/Sequencer writers change cloth controls.
	 * Same-value external writes cannot be detected. Execution ownership is exclusive.
	 */
	UFUNCTION(BlueprintCallable, Category="ModularMesh|Cloth")
	void SetClothExecutionBudgetAllowed(bool bAllowed);
	UFUNCTION(BlueprintPure, Category="ModularMesh|Cloth")
	bool IsClothExecutionBudgetAllowed() const { return bAllowClothExecutionBudget; }
	bool IsUsingRemotePresentationMesh() const;
	bool HasRemotePresentationVariant() const { return !RemotePresentationMesh.IsNull(); }
	/** Optional client-only base asset. Use in place of a hard skeletal mesh on
	 * authored shared-pose parts. Do not set both. */
	UPROPERTY(EditDefaultsOnly, Category="ModularMesh")
	TSoftObjectPtr<USkeletalMesh> ClientPresentationMesh;
	bool CanUseClothExecutionBudget(bool bBudgetRemoteVariants) const;
	virtual void SetSkeletalMesh(USkeletalMesh* NewMesh, bool bReinitPose = true) override;
	void RefreshRemotePresentationMesh();
	void RetryDeferredRemotePresentation()
	{
		if (bRemoteAdmissionDeferred) RefreshRemotePresentationMesh();
	}
    virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual bool ShouldRunClothTick() const override;

	/** Default-off native pipeline observation; never changes tick/solver/quality settings. */
	static bool IsClothExecutionObservationEnabled();
	/** GT only: the owning world's actual OnWorldPostActorTick pass calls this once. */
	void ObserveClothNativeFrameCompletion();
	/** Same-incarnation native queued-tick completion proof, not a solver-step count. */
	bool HasQualifiedClothNativeFrame(uint64 InFrame) const;

#if WITH_DEV_AUTOMATION_TESTS
	/** Isolated fixture only. Leaves the pose and native completion tick at their original cadence. */
	void RequestRemoteVariantForFixture();
#endif
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
	bool SetClothTickRateForTest(int32 Hertz);
	double GetLastClothIntervalTickForTest() const;
	bool UsesNativeClothCadenceForTest() const;
#endif

	/** Authored parts may follow their skeletal attach parent without a BP construction chain.
	 * Leave disabled for socket attachments. AttachAndSetLeader enables the same lifecycle for runtime equipment.
	 * Parts requiring their own extra-bone graph must use AttachAndCopyPose instead.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="ModularMesh")
	bool bFollowAttachParentPose = false;
	/** The character coordinator may tune this cosmetic cloth instance. Disable when another system owns its interactor. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="ModularMesh|Cloth")
	bool bAllowClothQualityBudget = true;
	/** Distant cloth keeps body collisions, using discrete detection. Local/full-quality cloth retains authored CCD. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="ModularMesh|Cloth")
	bool bAllowDiscreteRemoteClothCollision = true;

	/**
	 * Attaches this modular part to the main character mesh and forces it to use the main mesh's leader pose.
	 * This eliminates redundant animation evaluations for this component.
	 */
	UFUNCTION(BlueprintCallable, Category = "ModularMesh")
	void AttachAndSetLeader(USkeletalMeshComponent* MainMesh);

	/** Independent pose buffer for extra bones. The mesh's post-process ABP may simulate them. */
	UFUNCTION(BlueprintCallable, Category="ModularMesh")
	bool AttachAndCopyPose(USkeletalMeshComponent* MainMesh);
	/** Newly equipped skinned parts must be a hierarchy subset of their actual pose owner. */
	static bool CanShareLeaderPose(const USkeletalMesh* Source, const USkeletalMesh* Target);
	/** Common bones must keep the same parent chain; extra peripheral bones are allowed. */
	static bool CanCopyBasePose(const USkeletalMesh* Source, const USkeletalMesh* Target);
protected:
	friend struct FProjectJGPUOutfitState;
	void SetGPUOutfitInstanced(bool bActive);
	bool bGPUOutfitInstanced = false;
	virtual void OnRegister() override;
	virtual void OnPreUnregister() override;
	virtual void OnDestroyPhysicsState() override;
	virtual void OnUnregister() override;
	virtual void OnAttachmentChanged() override;
private:
	/** Optional cosmetic variant for another player's view. Keep the same skeleton and pose setup. */
	UPROPERTY(EditDefaultsOnly, Category="ModularMesh", meta=(AllowPrivateAccess="true"))
	TSoftObjectPtr<USkeletalMesh> RemotePresentationMesh;
	UPROPERTY(Transient)
	TObjectPtr<USkeletalMesh> AuthoredPresentationMesh;
	uint64 RemotePresentationLoad = 0;
	bool bRemoteAdmissionDeferred = false;
	bool bDeferredAuthoredClothForRemote = false;
	friend class FProjectJModularClothTick;
	void RestoreDeferredAuthoredCloth();
	FSoftObjectPath RequestedPresentation;
	void RefreshClientPart();
	bool WantsRemotePresentationMesh() const;
	void ReleaseRemotePresentationLoad();
	void ApplyPresentationMesh(USkeletalMesh* NewMesh, bool bReinitPose);

	/** Separate permission from solver-quality tuning. No runtime raw property writer. */
	UPROPERTY(EditDefaultsOnly, BlueprintGetter=IsClothExecutionBudgetAllowed, BlueprintSetter=SetClothExecutionBudgetAllowed,
		Category="ModularMesh|Cloth", meta=(AllowPrivateAccess="true"))
	bool bAllowClothExecutionBudget = false;
	bool bHasClothExecutionOverride = false;
#if WITH_DEV_AUTOMATION_TESTS
	bool bFixtureRemoteVariant = false;
#endif
	void ReleaseClothExecutionLease();
	void RefreshAttachParentPose();
	void RefreshSharedPoseTick();
	void ClearPosePrerequisite();
	TWeakObjectPtr<USkeletalMeshComponent> PosePrerequisite;
	void ResetClothNativeObservation();
	bool IsClothNativeObservationEligible() const;
	bool IsClothNativeObservationCurrent() const;
	uint64 ClothObservationRegistration = 0, ClothObservationArmedRegistration = 0;
	uint64 ClothObservationArmedFrame = MAX_uint64, ClothObservationQualifiedFrame = MAX_uint64;
	int32 ClothObservationLOD = INDEX_NONE;
	TWeakObjectPtr<USkeletalMesh> ClothObservationAsset;
	TWeakObjectPtr<USkinnedMeshComponent> ClothObservationLeader;
	TArray<TWeakObjectPtr<class UClothingSimulationInteractor>> ClothObservationInteractors;
	FGraphEventRef ClothObservationTickCompletion, ClothObservationEndCompletion;

};
