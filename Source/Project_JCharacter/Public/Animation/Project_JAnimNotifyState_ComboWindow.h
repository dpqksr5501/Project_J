#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "GameplayTagContainer.h"
#include "UObject/ObjectKey.h"
#include "Project_JAnimNotifyState_ComboWindow.generated.h"

UCLASS(Blueprintable, meta = (DisplayName = "Combo Window"))
class PROJECT_JCHARACTER_API UProject_JAnimNotifyState_ComboWindow : public UAnimNotifyState
{
	GENERATED_BODY()

public:
	UProject_JAnimNotifyState_ComboWindow();
	virtual void BeginDestroy() override;

	virtual void NotifyBegin(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, float TotalDuration, const FAnimNotifyEventReference& EventReference) override;
	virtual void NotifyEnd(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& EventReference) override;
	virtual void BranchingPointNotifyBegin(FBranchingPointNotifyPayload& Payload) override;
	virtual void BranchingPointNotifyEnd(FBranchingPointNotifyPayload& Payload) override;
	virtual void NotifyTick(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, float DeltaSeconds, const FAnimNotifyEventReference& EventReference) override;
	virtual void BranchingPointNotifyTick(FBranchingPointNotifyPayload& Payload, float DeltaSeconds) override;

protected:
	/** The gameplay event tag to send to the owner when the window opens */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combo")
	FGameplayTag ComboWindowTag;

	struct FWindowLease
	{
		TWeakObjectPtr<class UProject_JGameplayAbility_Melee> Ability;
		uint64 Token = 0;
	};
	TMap<TObjectKey<USkeletalMeshComponent>, TMap<int32, FWindowLease>> Windows;
	void AdvanceLease(USkeletalMeshComponent* Mesh, int32 ID);
	void PruneCollectedMeshes();
	FDelegateHandle PostGCHandle;
};
