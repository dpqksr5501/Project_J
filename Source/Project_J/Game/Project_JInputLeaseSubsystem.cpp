#include "Game/Project_JInputLeaseSubsystem.h"
#include "EnhancedInputSubsystems.h"
#include "InputMappingContext.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/Actor.h"
#include "Components/ActorComponent.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
bool CanOwnMapping(UObject* Owner)
{
	if (!IsValid(Owner)) { return false; }
	if (const auto* Actor = Cast<AActor>(Owner); Actor && Actor->IsActorBeingDestroyed()) { return false; }
	if (const auto* Component = Cast<UActorComponent>(Owner); Component && Component->IsBeingDestroyed()) { return false; }
	return true;
}
}

bool UProject_JInputLeaseSubsystem::Acquire(UObject* Owner, UInputMappingContext* Context, int32 Priority)
{
	check(IsInGameThread());
	if (!bAccepting || !CanOwnMapping(Owner) || !IsValid(Context)) { return false; }
	// Retain participants only through synchronous mapping callbacks, not in storage.
	TStrongObjectPtr<UProject_JInputLeaseSubsystem> ThisOperation(this);
	TStrongObjectPtr<UObject> OwnerOperation(Owner);
	TStrongObjectPtr<UInputMappingContext> ContextOperation(Context);
	PruneOwners();
	if (!bAccepting || !CanOwnMapping(Owner)) { return false; }
	TStrongObjectPtr<UEnhancedInputLocalPlayerSubsystem> Input(GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>());
	if (!Input.IsValid()) { return false; }
	const TObjectKey<UInputMappingContext> ContextKey(Context);
	const TObjectKey<UObject> OwnerKey(Owner);
	auto* Lease = Leases.Find(ContextKey);
	if (!Lease)
	{
		FLease NewLease;
		NewLease.bAddedMapping = !Input->HasMappingContext(Context);
		NewLease.Owners.Add(OwnerKey);
		const bool bAdd = NewLease.bAddedMapping;
		Leases.Add(ContextKey, MoveTemp(NewLease));
		if (bAdd) { Input->AddMappingContext(Context, Priority); }
	}
	else { Lease->Owners.Add(OwnerKey); }
	PruneOwners();
	// Re-query after callbacks; they may have released, deinitialized or rehashed.
	const auto* Current = Leases.Find(ContextKey);
	return bAccepting && CanOwnMapping(Owner) && Current && Current->Owners.Contains(OwnerKey) && Input->HasMappingContext(Context);
}

void UProject_JInputLeaseSubsystem::PruneOwners()
{
	check(IsInGameThread());
	TStrongObjectPtr<UProject_JInputLeaseSubsystem> ThisOperation(this);
	TStrongObjectPtr<UEnhancedInputLocalPlayerSubsystem> Input(GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>());
	TArray<TObjectKey<UInputMappingContext>> Contexts;
	Leases.GenerateKeyArray(Contexts);
	for (const auto& ContextKey : Contexts)
	{
		auto* Lease = Leases.Find(ContextKey); if (!Lease) { continue; }
		for (auto OwnerIt = Lease->Owners.CreateIterator(); OwnerIt; ++OwnerIt)
		{
			if (!CanOwnMapping(OwnerIt->ResolveObjectPtr())) { OwnerIt.RemoveCurrent(); }
		}
		UInputMappingContext* ResolvedContext = ContextKey.ResolveObjectPtr();
		if (Lease->Owners.IsEmpty() || !IsValid(ResolvedContext))
		{
			const bool bRemove = Lease->bAddedMapping;
			Leases.Remove(ContextKey);
			TStrongObjectPtr<UInputMappingContext> ContextOperation(ResolvedContext);
			if (Input.IsValid() && bRemove && ContextOperation.IsValid()) { Input->RemoveMappingContext(ContextOperation.Get()); }
		}
	}
}

void UProject_JInputLeaseSubsystem::Release(UObject* Owner)
{
	check(IsInGameThread());
	const TObjectKey<UObject> OwnerKey(Owner);
	for (auto& Pair : Leases) { Pair.Value.Owners.Remove(OwnerKey); }
	PruneOwners();
}

void UProject_JInputLeaseSubsystem::Release(UObject* Owner, UInputMappingContext* Context)
{
	check(IsInGameThread());
	if (!Context) { return; }
	if (auto* Lease = Leases.Find(TObjectKey<UInputMappingContext>(Context)))
	{
		Lease->Owners.Remove(TObjectKey<UObject>(Owner));
	}
	PruneOwners();
}

void UProject_JInputLeaseSubsystem::Deinitialize()
{
	check(IsInGameThread());
	TStrongObjectPtr<UProject_JInputLeaseSubsystem> ThisOperation(this);
	bAccepting = false;
	for (auto& Pair : Leases) { Pair.Value.Owners.Reset(); }
	PruneOwners();
	Super::Deinitialize();
}
