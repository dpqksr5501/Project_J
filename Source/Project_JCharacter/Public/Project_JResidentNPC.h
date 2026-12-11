#pragma once

#include "Engine/TimerHandle.h"
#include "Project_JNPCCharacter.h"
#include "Project_JResidentNPC.generated.h"

/** Noncombat resident whose nearby greeting is shared by all observers. */
UCLASS()
class PROJECT_JCHARACTER_API AProject_JResidentNPC : public AProject_JNPCCharacter
{
	GENERATED_BODY()

public:
	AProject_JResidentNPC();
	UFUNCTION(BlueprintPure, Category = "NPC|Greeting")
	APawn* GetLookTarget() const { return LookTarget.Get(); }
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;

	UPROPERTY(EditAnywhere, Category = "NPC|Greeting", meta = (ClampMin = "0", ClampMax = "1000", Units = "cm"))
	float GreetingRadius = 500.0f;

private:
	friend class FProjectJResidentGreetingTest;
	void ScheduleLookRefresh(float Delay);
	void RefreshLookTarget();
	void SetLookTarget(APawn* NewTarget);

	UPROPERTY(Transient, Replicated)
	TObjectPtr<APawn> LookTarget;
	FTimerHandle LookTimer;
};
