#pragma once

#include "CoreMinimal.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "UObject/ObjectKey.h"
#include "Project_JInputLeaseSubsystem.generated.h"

class UInputMappingContext;

/** Controller replacement shares contexts by owner. Pre-existing mappings remain externally owned. */
UCLASS()
class PROJECT_J_API UProject_JInputLeaseSubsystem : public ULocalPlayerSubsystem
{
	GENERATED_BODY()
public:
	bool Acquire(UObject* Owner, UInputMappingContext* Context, int32 Priority = 0);
	void Release(UObject* Owner);
	void Release(UObject* Owner, UInputMappingContext* Context);
	virtual void Deinitialize() override;
private:
	struct FLease { TSet<TObjectKey<UObject>> Owners; bool bAddedMapping = false; };
	TMap<TObjectKey<UInputMappingContext>, FLease> Leases;
	bool bAccepting = true;
	void PruneOwners();
};
