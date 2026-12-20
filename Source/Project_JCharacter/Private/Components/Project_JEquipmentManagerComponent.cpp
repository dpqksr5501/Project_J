#include "Components/Project_JEquipmentManagerComponent.h"
#include "Components/Project_JEquipmentRuntimeComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/Pawn.h"
#include "Combat/Project_JCombatStyleDefinition.h"
#include "Components/Project_JInventoryComponent.h"
#include "Components/Project_JCommandBudgetComponent.h"
#include "Equipment/Project_JEquipmentItemDefinition.h"
#include "Inventory/Project_JItemDefinition.h"
#include "Net/UnrealNetwork.h"
#include "Engine/World.h"
#include "UObject/StrongObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJEquipment, Log, All);

// --- FFastArraySerializer Callbacks ---

void FProject_JEquipmentArray::PostReplicatedAdd(const TArrayView<int32> &AddedIndices, int32 FinalSize)
{
	for (int32 Index : AddedIndices)
	{
		if (OwnerComponent && Items.IsValidIndex(Index))
		{
			OwnerComponent->OnRep_EquipmentAdded(Items[Index]);
		}
	}
}

void FProject_JEquipmentArray::PostReplicatedChange(const TArrayView<int32> &ChangedIndices, int32 FinalSize)
{
	for (int32 Index : ChangedIndices)
	{
		if (OwnerComponent && Items.IsValidIndex(Index))
		{
			OwnerComponent->OnRep_EquipmentChanged(Items[Index]);
		}
	}
}

void FProject_JEquipmentArray::PreReplicatedRemove(const TArrayView<int32> &RemovedIndices, int32 FinalSize)
{
	for (int32 Index : RemovedIndices)
	{
		if (OwnerComponent && Items.IsValidIndex(Index))
		{
			OwnerComponent->OnRep_EquipmentRemoved(Items[Index]);
		}
	}
}

// --- UProject_JEquipmentManagerComponent ---

void FProject_JPublicEquipmentArray::PostReplicatedReceive(const FFastArraySerializer::FPostReplicatedReceiveParameters&)
{
	if (OwnerRuntime) OwnerRuntime->OnPublicEquipmentReceived();
}

bool UProject_JEquipmentManagerComponent::UsesPublicEquipment() const
{
	// Owner-only data can arrive before the controller reference resolves.
	return GetOwner() && !GetOwner()->HasAuthority() && EquipmentArray.Items.IsEmpty() &&
		   !GetOwner()->HasLocalNetOwner();
}

const FProject_JPublicEquipmentArray* UProject_JEquipmentManagerComponent::ResolvePublicEquipment() const
{
	// A public equipment query is scoped to a currently represented Avatar.
	// A distant PlayerState intentionally has no public item payload of its own.
	const auto* State = Cast<APlayerState>(GetOwner());
	const AActor* Avatar = State ? State->GetPawn() : GetOwner();
	const auto* Runtime = IsValid(Avatar) && !Avatar->IsActorBeingDestroyed() ? Avatar->FindComponentByClass<UProject_JEquipmentRuntimeComponent>() : nullptr;
	return IsValid(Runtime) && !Runtime->IsBeingDestroyed() ? &Runtime->GetPublicEquipment() : nullptr;
}

UProject_JEquipmentManagerComponent::UProject_JEquipmentManagerComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
	EquipmentArray.OwnerComponent = this;
}

void UProject_JEquipmentManagerComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(UProject_JEquipmentManagerComponent, EquipmentArray, COND_OwnerOnly);
}

void UProject_JEquipmentManagerComponent::BeginPlay()
{
	bEnding = false;
	EquipmentArray.OwnerComponent = this;
	Super::BeginPlay();
}

void UProject_JEquipmentManagerComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	Retire();
	Super::EndPlay(Reason);
}

void UProject_JEquipmentManagerComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	Retire();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

bool UProject_JEquipmentManagerComponent::CanPublishState() const
{
	return !bEnding && !IsBeingDestroyed() && IsValid(GetOwner()) && !GetOwner()->IsActorBeingDestroyed() &&
		   GetWorld() && !GetWorld()->bIsTearingDown;
}

bool UProject_JEquipmentManagerComponent::HasMutationAuthority() const
{
	return CanPublishState() && GetOwner()->HasAuthority() && (!PersistentAdmission || PersistentAdmission());
}

void UProject_JEquipmentManagerComponent::Retire()
{
	if (bEnding)
	{
		return;
	}
	bEnding = true;
	EquipmentArray.OwnerComponent = nullptr;
	RemotePersistentRequests.Reset();
	RemotePersistentRequestOrder.Reset();
	LastRemotePersistentSessionPrefix.Invalidate();
	OnEquipmentEquipped.Clear();
	OnEquipmentUnequipped.Clear();
	OnRequestCompleted.Clear();
	auto RetiredListeners = MoveTemp(OnRetired);
	OnRetired.Clear();
	RetiredListeners.Broadcast();
}

bool UProject_JEquipmentManagerComponent::GetEquippedItemInstance(EProject_JEquipmentSlot Slot,
																  FProject_JItemInstanceData &OutItem) const
{
	OutItem = {};
	if (UsesPublicEquipment())
		return false;
	const int32 Index = FindEquipmentIndexBySlot(Slot);
	OutItem = Index != INDEX_NONE ? EquipmentArray.Items[Index].ItemInstance : FProject_JItemInstanceData();
	return Index != INDEX_NONE;
}

void UProject_JEquipmentManagerComponent::RequestEquipmentChange(FGuid RequestId, FGuid InstanceId,
																 EProject_JEquipmentSlot Slot, bool bUnequip)
{
	if (!CanPublishState() || !RequestId.IsValid())
		return;
	if (GetOwner()->HasAuthority())
	{
		ClientEquipmentRequestCompleted(RequestId, ExecuteEquipmentRequest(InstanceId, Slot, bUnequip, RequestId));
	}
	else
		ServerRequestEquipmentChange(RequestId, InstanceId, Slot, bUnequip);
}
bool UProject_JEquipmentManagerComponent::ValidatePersistentEquipment(
	const TArray<FProject_JEquipmentArrayItem> &Slots, const TArray<FProject_JItemInstanceData> &Inventory,
	bool bTrustedApply) const
{
	const bool Admitted = bTrustedApply ? (CanPublishState() && GetOwner()->HasAuthority()) : HasMutationAuthority();
	if (!Admitted || Slots.Num() > 9)
		return false;
	TSet<EProject_JEquipmentSlot> Seen;
	TSet<FGuid> Ids;
	for (const auto &Entry : Slots)
	{
		const auto *Def = Cast<UProject_JEquipmentItemDefinition>(Entry.ItemInstance.ItemDef);
		if (!Def || Entry.ItemDef != Def || !Entry.ItemInstance.IsValid() || Entry.ItemInstance.StackCount != 1 ||
			Entry.ItemInstance.ItemLevel < 1 || Entry.ItemInstance.ItemLevel > 10000 || Def->ItemId.IsNone() ||
			Def->SchemaVersion < 1 || Entry.Slot <= EProject_JEquipmentSlot::None ||
			Entry.Slot > EProject_JEquipmentSlot::Mount || Def->EquipmentSlot != Entry.Slot ||
			Seen.Contains(Entry.Slot) || Ids.Contains(Entry.ItemInstance.InstanceId) ||
			(Def->CombatStyleDefinition && !Def->CombatStyleDefinition->IsRuntimeReady()))
			return false;
		const auto *Owned = Inventory.FindByPredicate(
			[&](const auto &Item) { return Item.InstanceId == Entry.ItemInstance.InstanceId; });
		if (Owned ? (!Owned->bIsEquipped || !Owned->bIsLocked || Owned->ItemDef != Def ||
					 Owned->ItemLevel != Entry.ItemInstance.ItemLevel || Owned->StackCount != 1)
				  : Entry.ItemInstance.bIsEquipped || Entry.ItemInstance.bIsLocked)
			return false;
		Seen.Add(Entry.Slot);
		Ids.Add(Entry.ItemInstance.InstanceId);
	}
	for (const auto &Item : Inventory)
		if (Item.bIsEquipped && !Ids.Contains(Item.InstanceId))
			return false;
	return true;
}
void UProject_JEquipmentManagerComponent::InstallPersistentEquipment(const TArray<FProject_JEquipmentArrayItem> &Slots)
{
	check(IsInGameThread());
	const auto HasSlot = [&](EProject_JEquipmentSlot Slot) { return Slots.ContainsByPredicate([&](const auto& E) { return E.Slot == Slot; }); };
	if (EquipmentArray.Items.RemoveAllSwap([&](const auto& E) { return !HasSlot(E.Slot); })) EquipmentArray.MarkArrayDirty();
	for (const auto &Entry : Slots)
	{
		auto* Item = EquipmentArray.Items.FindByPredicate([&](const auto& E) { return E.Slot == Entry.Slot; });
		const bool bNewPrivate = Item == nullptr;
		if (!Item) Item = &EquipmentArray.Items.AddDefaulted_GetRef();
		if (bNewPrivate || Item->ItemDef != Entry.ItemDef || !(Item->ItemInstance == Entry.ItemInstance))
		{
			Item->ItemDef = Entry.ItemDef;
			Item->ItemInstance = Entry.ItemInstance;
			Item->Slot = Entry.Slot;
			EquipmentArray.MarkItemDirty(*Item);
		}

	}
}
void UProject_JEquipmentManagerComponent::PublishPersistentEquipment(const TArray<FProject_JEquipmentArrayItem> &Before)
{
	const auto After = EquipmentArray.Items;
	bool bChanged = Before.Num() != After.Num();
	for (const auto& Item : After)
	{
		const auto* Old = Before.FindByPredicate([&](const auto& V) { return V.Slot == Item.Slot; });
		bChanged |= !Old || Old->ItemDef != Item.ItemDef || !(Old->ItemInstance == Item.ItemInstance);
	}
	auto Equal = [](const auto &A, const auto &B) {
		return A.Slot == B.Slot && A.ItemDef == B.ItemDef && A.ItemInstance.InstanceId == B.ItemInstance.InstanceId;
	};
	for (const auto &Item : Before)
		if (!After.ContainsByPredicate([&](const auto &V) { return Equal(Item, V); }))
			BroadcastEquipmentUnequipped(Item);
	for (const auto &Item : After)
		if (!Before.ContainsByPredicate([&](const auto &V) { return Equal(Item, V); }))
			BroadcastEquipmentEquipped(Item);
	if (bChanged && CanPublishState())
		GetOwner()->ForceNetUpdate();
}

FProject_JEquipmentOperationResult UProject_JEquipmentManagerComponent::ExecuteEquipmentRequest(
	FGuid InstanceId, EProject_JEquipmentSlot Slot, bool bUnequip, FGuid RequestId, bool* OutSharedAdmission)
{
	// Stack-local observation only: direct/legacy callers keep the existing operation result and one budget charge.
	if (OutSharedAdmission) *OutSharedAdmission = false;
	using Failure = EProject_JEquipmentOperationFailure;
	if (!HasMutationAuthority())
		return FProject_JEquipmentOperationResult::FailureResult(Failure::NotAuthority);
	if (!UProject_JCommandBudgetComponent::AdmitClientCommand(GetOwner()))
		return FProject_JEquipmentOperationResult::FailureResult(Failure::RateLimited, InstanceId, Slot);
	if (OutSharedAdmission) *OutSharedAdmission = true;
	const double Now = FPlatformTime::Seconds();
	if (RequestWindowStart < 0 || Now - RequestWindowStart >= 1.0)
	{
		RequestWindowStart = Now;
		RequestsInWindow = 0;
	}
	if (++RequestsInWindow > 20)
		return FProject_JEquipmentOperationResult::FailureResult(Failure::RateLimited, InstanceId, Slot);
	if (SubmitPersistentEdit)
		return SubmitPersistentEquipment(RequestId.IsValid() ? RequestId : NewRequestId(), InstanceId, Slot, bUnequip);
	if (Slot <= EProject_JEquipmentSlot::None || Slot > EProject_JEquipmentSlot::Mount)
		return FProject_JEquipmentOperationResult::FailureResult(Failure::InvalidSlot, InstanceId, Slot);
	if (bEquipmentOperationInProgress)
		return FProject_JEquipmentOperationResult::FailureResult(Failure::OperationInProgress, InstanceId, Slot);
	if (!bUnequip)
	{
		FProject_JItemInstanceData Item;
		auto *Inventory = GetOwnerInventoryComponent();
		if (!Inventory || !Inventory->FindItemInstance(InstanceId, Item))
			return FProject_JEquipmentOperationResult::FailureResult(Failure::ItemNotOwned, InstanceId, Slot);
		const auto *Definition = Cast<UProject_JEquipmentItemDefinition>(Item.ItemDef);
		if (!Definition || Definition->EquipmentSlot != Slot)
			return FProject_JEquipmentOperationResult::FailureResult(Failure::InvalidSlot, InstanceId, Slot);
		return TryEquipItemInstanceById(InstanceId);
	}
	const int32 Index = FindEquipmentIndexBySlot(Slot);
	if (Index == INDEX_NONE)
		return FProject_JEquipmentOperationResult::FailureResult(Failure::SlotEmpty, InstanceId, Slot);
	// A stale drag must not unequip an item which replaced the dragged instance.
	if (!InstanceId.IsValid() || EquipmentArray.Items[Index].ItemInstance.InstanceId != InstanceId)
		return FProject_JEquipmentOperationResult::FailureResult(Failure::InvalidRequest, InstanceId, Slot);
	TGuardValue<bool> Guard(bEquipmentOperationInProgress, true);
	return RemoveEquipmentAt(Index)
			   ? FProject_JEquipmentOperationResult::Success(InstanceId, Slot)
			   : FProject_JEquipmentOperationResult::FailureResult(Failure::InventoryLockFailed, InstanceId, Slot);
}

void UProject_JEquipmentManagerComponent::ServerRequestEquipmentChange_Implementation(FGuid RequestId, FGuid InstanceId,
																					  EProject_JEquipmentSlot Slot,
																					  bool bUnequip)
{
	const TStrongObjectPtr<ThisClass> KeepSelf(this);
	if (!HasMutationAuthority() || !RequestId.IsValid()) return;
	bool bSharedAdmission = false;
	const auto Result = ExecuteEquipmentRequest(InstanceId, Slot, bUnequip, RequestId, &bSharedAdmission);
	// Rejected ingress has no reply; admitted domain failures and persistent Pending retain their normal response.
	if (bSharedAdmission && CanPublishState()) ClientEquipmentRequestCompleted(RequestId, Result);
}

void UProject_JEquipmentManagerComponent::ClientEquipmentRequestCompleted_Implementation(
	FGuid RequestId, FProject_JEquipmentOperationResult Result)
{
	if (CanPublishState())
	{
		OnRequestCompleted.Broadcast(RequestId, Result);
	}
}

bool UProject_JEquipmentManagerComponent::InitializeStartingEquipment(UProject_JEquipmentItemDefinition* Weapon,
	TConstArrayView<TObjectPtr<UProject_JEquipmentItemDefinition>> Armor,
	TConstArrayView<TObjectPtr<UProject_JEquipmentItemDefinition>> SpareEquipment)
{
	check(IsInGameThread());
	if (!CanPublishState() || !GetOwner()->HasAuthority()) return false;
	if (bPersistentProfileBound || SubmitPersistentEdit || StartingState == EStartingState::Owned) return true;
	if (StartingState == EStartingState::Rejected || bEquipmentOperationInProgress) return false;

	// Jobs without a set keep the existing weapon-only / unarmed bootstrap. Switching
	// an existing character to a job with a starter set must not grant that job's items.
	if (Armor.IsEmpty() && SpareEquipment.IsEmpty())
	{
		StartingState = EStartingState::Legacy;
		if (Weapon && !GetEquippedItemInSlot(EProject_JEquipmentSlot::Weapon)) EquipItem(Weapon);
		return true;
	}
	if (StartingState == EStartingState::Legacy) return true;

	TStrongObjectPtr<ThisClass> KeepSelf(this);
	TStrongObjectPtr<AActor> StartingOwner(GetOwner());
	TStrongObjectPtr<UProject_JInventoryComponent> Bag(GetOwnerInventoryComponent());
	// Only a fresh owner can receive a set. Fail closed for missing definitions or a
	// partially bound persistence adapter. Never publish a subset or recreate old slots.
	StartingState = EStartingState::Rejected;
	if (!Bag.IsValid() || !Bag->IsAcceptingRequests() || Bag->bEditingBag || Bag->bUsingItem ||
		Bag->SubmitPersistentEdit || Bag->PersistentAdmission || PersistentAdmission) return false;
	const auto Before = Bag->GetItemInstances();
	if (!EquipmentArray.Items.IsEmpty() || !Before.IsEmpty())
	{
		StartingState = EStartingState::Owned;
		return true;
	}
	constexpr int32 MaxArmorSlots = int32(EProject_JEquipmentSlot::Back) - int32(EProject_JEquipmentSlot::Head) + 1;
	if (!IsValid(Weapon) || Weapon->EquipmentSlot != EProject_JEquipmentSlot::Weapon || Armor.Num() > MaxArmorSlots)
		return false;

	TGuardValue<bool> GuardSlots(bEquipmentOperationInProgress, true);
	TGuardValue<bool> GuardBag(Bag->bEditingBag, true);
	TArray<FProject_JItemInstanceData> Items;
	TArray<FProject_JEquipmentArrayItem> Slots;
	TSet<FName> Definitions;
	Items.Reserve(Armor.Num() + 1 + SpareEquipment.Num());
	Slots.Reserve(Armor.Num() + 1);
	const auto Append = [&](UProject_JEquipmentItemDefinition* Definition, bool bEquip)
	{
		// Alternative pieces can share a slot but the entire kit must have distinct item IDs.
		if (!IsValid(Definition) || Definition->MaxStackCount != 1 || Definitions.Contains(Definition->ItemId))
			return false;
		Definitions.Add(Definition->ItemId);
		auto& Item = Items.AddDefaulted_GetRef();
		Item.InstanceId = FGuid::NewGuid();
		Item.ItemDef = Definition;
		Item.BagOrder = Items.Num() - 1;
		Item.bIsLocked = Item.bIsEquipped = bEquip;
		if (!bEquip) return true;
		auto& Entry = Slots.AddDefaulted_GetRef();
		Entry.Slot = Definition->EquipmentSlot;
		Entry.ItemDef = Definition;
		Entry.ItemInstance = Item;
		return true;
	};
	if (!Append(Weapon, true)) return false;
	for (const auto& Part : Armor)
	{
		if (!IsValid(Part.Get()) || Part->EquipmentSlot < EProject_JEquipmentSlot::Head ||
			Part->EquipmentSlot > EProject_JEquipmentSlot::Back || !Append(Part.Get(), true))
			return false;
	}
	for (const auto& Spare : SpareEquipment)
	{
		// Bag-only items bypass slot validation below. Require a usable equipment definition here.
		if (!IsValid(Spare.Get()) || Spare->EquipmentSlot < EProject_JEquipmentSlot::Weapon ||
			Spare->EquipmentSlot > EProject_JEquipmentSlot::Back ||
			(Spare->CombatStyleDefinition && !Spare->CombatStyleDefinition->IsRuntimeReady()) ||
			!Append(Spare.Get(), false))
			return false;
	}
	// The same validators enforce IDs, unique slots, stack counts and inventory locks on restore.
	if (!Bag->ValidatePersistentItems(Items) || !ValidatePersistentEquipment(Slots, Items)) return false;
	Bag->InstallPersistentItems(Items);
	InstallPersistentEquipment(Slots);
	StartingState = EStartingState::Owned;
	const auto Current = [&]
	{
		return CanPublishState() && GetOwner() == StartingOwner.Get() && Bag->IsAcceptingRequests() &&
			GetOwnerInventoryComponent() == Bag.Get();
	};
	Bag->PublishPersistentItems(Before, Current);
	if (Current()) PublishPersistentEquipment({});
	return true;
}

void UProject_JEquipmentManagerComponent::EquipItem(UProject_JEquipmentItemDefinition *ItemDef)
{
	if (SubmitPersistentEdit)
		return; // Definition-only prototype minting is not a persistent ownership command.
	FProject_JItemInstanceData ItemInstance;
	ItemInstance.InstanceId = FGuid::NewGuid();
	ItemInstance.ItemDef = ItemDef;
	CommitEquipItemInstance(ItemInstance, false);
}

void UProject_JEquipmentManagerComponent::EquipItemInstance(const FProject_JItemInstanceData &ItemInstance)
{
	CommitEquipItemInstance(ItemInstance, true);
}

void UProject_JEquipmentManagerComponent::RequestEquipItemInstanceById(FGuid InstanceId)
{
	if (!CanPublishState() || !InstanceId.IsValid())
	{
		return;
	}

	if (GetOwner() && GetOwner()->HasAuthority())
	{
		TryEquipItemInstanceById(InstanceId);
		return;
	}

	ServerRequestEquipItemInstanceById(InstanceId);
}

FProject_JEquipmentOperationResult UProject_JEquipmentManagerComponent::TryEquipItemInstanceById(FGuid InstanceId)
{
	if (!HasMutationAuthority())
	{
		return FProject_JEquipmentOperationResult::FailureResult(EProject_JEquipmentOperationFailure::NotAuthority,
																 InstanceId);
	}

	UProject_JInventoryComponent *InventoryComponent = GetOwnerInventoryComponent();
	if (!InventoryComponent)
	{
		return FProject_JEquipmentOperationResult::FailureResult(
			EProject_JEquipmentOperationFailure::InventoryUnavailable, InstanceId);
	}

	FProject_JItemInstanceData AuthoritativeItem;
	if (!InventoryComponent->FindItemInstance(InstanceId, AuthoritativeItem))
	{
		return FProject_JEquipmentOperationResult::FailureResult(EProject_JEquipmentOperationFailure::ItemNotOwned,
																 InstanceId);
	}

	return CommitEquipItemInstance(AuthoritativeItem, true);
}

void UProject_JEquipmentManagerComponent::UnequipItem(UProject_JEquipmentItemDefinition *ItemDef)
{
	check(IsInGameThread());
	if (SubmitPersistentEdit)
	{
		if (ItemDef)
			UnequipSlot(ItemDef->EquipmentSlot);
		return;
	}
	if (bEquipmentOperationInProgress)
		return;
	TGuardValue<bool> OperationGuard(bEquipmentOperationInProgress, true);
	if (!ItemDef || !HasMutationAuthority())
	{
		return;
	}

	const int32 FoundIndex = FindEquipmentIndexByItem(ItemDef);
	if (FoundIndex != INDEX_NONE)
	{
		RemoveEquipmentAt(FoundIndex);
	}
}

void UProject_JEquipmentManagerComponent::UnequipSlot(EProject_JEquipmentSlot Slot)
{
	check(IsInGameThread());
	if (SubmitPersistentEdit)
	{
		FProject_JItemInstanceData Item;
		if (GetEquippedItemInstance(Slot, Item))
			SubmitPersistentEquipment(NewRequestId(), Item.InstanceId, Slot, true);
		return;
	}
	if (bEquipmentOperationInProgress)
		return;
	TGuardValue<bool> OperationGuard(bEquipmentOperationInProgress, true);
	if (!HasMutationAuthority())
	{
		return;
	}

	const int32 FoundIndex = FindEquipmentIndexBySlot(Slot);
	if (FoundIndex != INDEX_NONE)
	{
		RemoveEquipmentAt(FoundIndex);
	}
}

void UProject_JEquipmentManagerComponent::RequestUnequipSlot(EProject_JEquipmentSlot Slot)
{
	if (!CanPublishState() || Slot == EProject_JEquipmentSlot::None)
	{
		return;
	}

	if (GetOwner() && GetOwner()->HasAuthority())
	{
		UnequipSlot(Slot);
		return;
	}

	FProject_JItemInstanceData Item;
	if (GetEquippedItemInstance(Slot, Item))
	{
		RequestEquipmentChange(NewRequestId(), Item.InstanceId, Slot, true);
	}
}

UProject_JEquipmentItemDefinition *UProject_JEquipmentManagerComponent::GetEquippedItemInSlot(
	EProject_JEquipmentSlot Slot) const
{
	if (UsesPublicEquipment())
	{
		const auto* Public = ResolvePublicEquipment();
		const auto *Item = Public ? Public->Items.FindByPredicate([Slot](const auto &Entry) { return Entry.Slot == Slot; }) : nullptr;
		return Item ? Item->ItemDef.Get() : nullptr;
	}
	const int32 FoundIndex = FindEquipmentIndexBySlot(Slot);
	return FoundIndex != INDEX_NONE ? Cast<UProject_JEquipmentItemDefinition>(EquipmentArray.Items[FoundIndex].ItemDef)
									: nullptr;
}

TArray<UProject_JEquipmentItemDefinition *> UProject_JEquipmentManagerComponent::GetAllEquippedItems() const
{
	TArray<UProject_JEquipmentItemDefinition *> Result;
	if (UsesPublicEquipment())
	{
		if (const auto* Public = ResolvePublicEquipment())
			for (const auto &Item : Public->Items)
				if (Item.ItemDef) Result.Add(Item.ItemDef);
		return Result;
	}
	for (const FProject_JEquipmentArrayItem &Item : EquipmentArray.Items)
	{
		if (UProject_JEquipmentItemDefinition *EquipDef = Cast<UProject_JEquipmentItemDefinition>(Item.ItemDef))
		{
			Result.Add(EquipDef);
		}
	}
	return Result;
}

FString UProject_JEquipmentManagerComponent::GetReplicationDiagnosticSummary() const
{
	// ArrayReplicationKey is transport bookkeeping and can legitimately differ between server/client.
	// Keep it visible in the summary, but exclude it from the payload-equivalence fingerprint.
	uint32 StateHash = 0;
	if (UsesPublicEquipment())
	{
		const auto* Public = ResolvePublicEquipment();
		if (Public) for (const auto &Item : Public->Items)
		{
			StateHash = HashCombineFast(StateHash, GetTypeHash(Item.Slot));
			StateHash = HashCombineFast(StateHash, GetTypeHash(GetNameSafe(Item.ItemDef)));
		}
		return FString::Printf(TEXT("Items=%d ArrayKey=%d StateHash=%08X"), Public ? Public->Items.Num() : 0,
							   Public ? Public->ArrayReplicationKey : 0, StateHash);
	}
	for (const FProject_JEquipmentArrayItem &Item : EquipmentArray.Items)
	{
		StateHash = HashCombineFast(StateHash, GetTypeHash(Item.Slot));
		StateHash = HashCombineFast(StateHash, GetTypeHash(GetNameSafe(Item.ItemDef)));
	}

	return FString::Printf(TEXT("Items=%d ArrayKey=%d StateHash=%08X"), EquipmentArray.Items.Num(),
						   EquipmentArray.ArrayReplicationKey, StateHash);
}

FString UProject_JEquipmentManagerComponent::GetReplicationDiagnosticDeltaSummary() const
{
#if !UE_BUILD_SHIPPING
	return FString::Printf(TEXT("Add=%d Change=%d Remove=%d"), ReplicationDiagnosticAddedCount,
						   ReplicationDiagnosticChangedCount, ReplicationDiagnosticRemovedCount);
#else
	return TEXT("Unavailable");
#endif
}

void UProject_JEquipmentManagerComponent::ResetReplicationDiagnosticDeltaCounters()
{
#if !UE_BUILD_SHIPPING
	ReplicationDiagnosticAddedCount = 0;
	ReplicationDiagnosticChangedCount = 0;
	ReplicationDiagnosticRemovedCount = 0;
#endif
}

void UProject_JEquipmentManagerComponent::ServerRequestEquipItemInstanceById_Implementation(FGuid InstanceId)
{
	FProject_JItemInstanceData Item;
	auto *Inventory = GetOwnerInventoryComponent();
	const auto *Definition = Inventory && Inventory->FindItemInstance(InstanceId, Item)
								 ? Cast<UProject_JEquipmentItemDefinition>(Item.ItemDef)
								 : nullptr;
	const FProject_JEquipmentOperationResult Result = ExecuteEquipmentRequest(
		InstanceId, Definition ? Definition->EquipmentSlot : EProject_JEquipmentSlot::None, false);
	if (!Result.bSucceeded)
	{
		UE_LOG(LogProjectJEquipment, Verbose,
			   TEXT("Equipment request rejected. Owner=%s InstanceId=%s Slot=%d Reason=%s"), *GetNameSafe(GetOwner()),
			   *InstanceId.ToString(), static_cast<int32>(Result.Slot), LexToString(Result.Failure));
	}
}

void UProject_JEquipmentManagerComponent::ServerRequestUnequipSlot_Implementation(EProject_JEquipmentSlot Slot)
{
	// Kept as a reflected compatibility sink. A slot-only packet cannot establish
	// which instance the sender saw, so it shares admission but fails closed.
	// RequestUnequipSlot now captures the instance and uses the correlated RPC.
	ExecuteEquipmentRequest(FGuid(), Slot, true);
}

bool UProject_JEquipmentManagerComponent::CanCommitEquipItemInstance(
	const FProject_JItemInstanceData &ItemInstance) const
{
	UProject_JEquipmentItemDefinition *EquipDef = Cast<UProject_JEquipmentItemDefinition>(ItemInstance.ItemDef);
	if (!EquipDef || EquipDef->EquipmentSlot == EProject_JEquipmentSlot::None)
	{
		return false;
	}

	if (ItemInstance.InstanceId.IsValid() && FindEquipmentIndexByInstanceId(ItemInstance.InstanceId) != INDEX_NONE)
	{
		return false;
	}

	return true;
}

EProject_JEquipmentOperationFailure UProject_JEquipmentManagerComponent::ValidateInventoryItemInstance(
	const FProject_JItemInstanceData &ItemInstance) const
{
	if (!ItemInstance.InstanceId.IsValid())
	{
		return EProject_JEquipmentOperationFailure::InvalidRequest;
	}

	const UProject_JInventoryComponent *InventoryComponent = GetOwnerInventoryComponent();
	if (!InventoryComponent)
	{
		return EProject_JEquipmentOperationFailure::InventoryUnavailable;
	}

	FProject_JItemInstanceData OwnedItemInstance;
	if (!InventoryComponent->FindItemInstance(ItemInstance.InstanceId, OwnedItemInstance))
	{
		return EProject_JEquipmentOperationFailure::ItemNotOwned;
	}

	if (OwnedItemInstance.ItemDef != ItemInstance.ItemDef || OwnedItemInstance.StackCount <= 0)
	{
		return EProject_JEquipmentOperationFailure::InvalidRequest;
	}

	if (OwnedItemInstance.bIsLocked)
	{
		return EProject_JEquipmentOperationFailure::ItemLocked;
	}

	return EProject_JEquipmentOperationFailure::None;
}

UProject_JInventoryComponent *UProject_JEquipmentManagerComponent::GetOwnerInventoryComponent() const
{
	const AActor *OwnerActor = GetOwner();
	return OwnerActor ? OwnerActor->FindComponentByClass<UProject_JInventoryComponent>() : nullptr;
}

bool UProject_JEquipmentManagerComponent::SetInventoryEquipmentLock(const FProject_JItemInstanceData &ItemInstance,
																	bool bLocked) const
{
	if (!ItemInstance.InstanceId.IsValid())
	{
		return true;
	}

	UProject_JInventoryComponent *InventoryComponent = GetOwnerInventoryComponent();
	if (!InventoryComponent)
	{
		return false;
	}

	return InventoryComponent->SetItemInstanceLocked(ItemInstance.InstanceId, bLocked, bLocked);
}

FProject_JEquipmentOperationResult UProject_JEquipmentManagerComponent::CommitEquipItemInstance(
	const FProject_JItemInstanceData &ItemInstance, bool bRequireInventoryOwnership)
{
	check(IsInGameThread());
	if (bEquipmentOperationInProgress)
	{
		return FProject_JEquipmentOperationResult::FailureResult(
			EProject_JEquipmentOperationFailure::OperationInProgress, ItemInstance.InstanceId);
	}
	TGuardValue<bool> OperationGuard(bEquipmentOperationInProgress, true);

	UProject_JEquipmentItemDefinition *ItemDef = Cast<UProject_JEquipmentItemDefinition>(ItemInstance.ItemDef);
	if (!HasMutationAuthority())
	{
		return FProject_JEquipmentOperationResult::FailureResult(EProject_JEquipmentOperationFailure::NotAuthority,
																 ItemInstance.InstanceId);
	}

	if (!ItemDef || (ItemDef->CombatStyleDefinition && !ItemDef->CombatStyleDefinition->IsRuntimeReady()))
	{
		return FProject_JEquipmentOperationResult::FailureResult(EProject_JEquipmentOperationFailure::InvalidDefinition,
																 ItemInstance.InstanceId);
	}

	if (ItemDef->EquipmentSlot == EProject_JEquipmentSlot::None)
	{
		return FProject_JEquipmentOperationResult::FailureResult(EProject_JEquipmentOperationFailure::InvalidSlot,
																 ItemInstance.InstanceId);
	}

	if (!CanCommitEquipItemInstance(ItemInstance))
	{
		return FProject_JEquipmentOperationResult::FailureResult(
			FindEquipmentIndexByInstanceId(ItemInstance.InstanceId) != INDEX_NONE
				? EProject_JEquipmentOperationFailure::AlreadyEquipped
				: EProject_JEquipmentOperationFailure::InvalidRequest,
			ItemInstance.InstanceId, ItemDef->EquipmentSlot);
	}

	if (bRequireInventoryOwnership)
	{
		const EProject_JEquipmentOperationFailure InventoryFailure = ValidateInventoryItemInstance(ItemInstance);
		if (InventoryFailure != EProject_JEquipmentOperationFailure::None)
		{
			return FProject_JEquipmentOperationResult::FailureResult(InventoryFailure, ItemInstance.InstanceId,
																	 ItemDef->EquipmentSlot);
		}
	}

	const EProject_JEquipmentSlot Slot = ItemDef->EquipmentSlot;
	if (SubmitPersistentEdit)
		return SubmitPersistentEquipment(NewRequestId(), ItemInstance.InstanceId, Slot, false);
	const int32 ConflictIndex = FindEquipmentIndexBySlot(Slot);
	TWeakObjectPtr<UProject_JInventoryComponent> IncomingInventory(GetOwnerInventoryComponent());
	bool bIncomingItemLocked = false;
	if (bRequireInventoryOwnership)
	{
		if (!SetInventoryEquipmentLock(ItemInstance, true))
		{
			return FProject_JEquipmentOperationResult::FailureResult(
				EProject_JEquipmentOperationFailure::InventoryLockFailed, ItemInstance.InstanceId, Slot);
		}
		bIncomingItemLocked = true;
	}
	const auto RollbackIncomingLock = [&] {
		if (bIncomingItemLocked && IncomingInventory.IsValid())
		{
			IncomingInventory->SetItemInstanceLocked(ItemInstance.InstanceId, false);
		}
	};
	const auto HasIncomingSource = [&] {
		return !bIncomingItemLocked || (IncomingInventory.IsValid() && IncomingInventory->IsAcceptingRequests() &&
										GetOwnerInventoryComponent() == IncomingInventory.Get());
	};
	if (!HasMutationAuthority() || !HasIncomingSource())
	{
		RollbackIncomingLock();
		return FProject_JEquipmentOperationResult::FailureResult(EProject_JEquipmentOperationFailure::NotAuthority,
																 ItemInstance.InstanceId, Slot);
	}

	// Lock the incoming item before mutating the occupied slot. If replacement
	// fails, restore the incoming inventory state and keep the previous item.
	if (ConflictIndex != INDEX_NONE && !RemoveEquipmentAt(ConflictIndex))
	{
		RollbackIncomingLock();
		return FProject_JEquipmentOperationResult::FailureResult(EProject_JEquipmentOperationFailure::InvalidRequest,
																 ItemInstance.InstanceId, Slot);
	}
	if (!HasMutationAuthority() || !HasIncomingSource())
	{
		RollbackIncomingLock();
		return FProject_JEquipmentOperationResult::FailureResult(EProject_JEquipmentOperationFailure::NotAuthority,
																 ItemInstance.InstanceId, Slot);
	}

	FProject_JEquipmentArrayItem &NewItem = EquipmentArray.Items.Add_GetRef(FProject_JEquipmentArrayItem());
	NewItem.ItemDef = ItemDef;
	NewItem.ItemInstance = ItemInstance;
	// Preserve the committed inventory lock contract in the slot snapshot.
	// Definition-only prototype equipment owns no inventory lock.
	NewItem.ItemInstance.bIsLocked = bIncomingItemLocked;
	NewItem.ItemInstance.bIsEquipped = bIncomingItemLocked;
	NewItem.Slot = Slot;

	EquipmentArray.MarkItemDirty(NewItem);
	BroadcastEquipmentEquipped(NewItem);

	return FProject_JEquipmentOperationResult::Success(ItemInstance.InstanceId, Slot);
}
FGuid UProject_JEquipmentManagerComponent::ResolvePersistentRequestId(FGuid ClientCorrelationId)
{
	if (!CreatePersistentRequest || !ClientCorrelationId.IsValid())
	{
		return ClientCorrelationId;
	}
	const UWorld* World = GetWorld();
	if (!World || World->GetNetMode() == NM_Standalone)
	{
		return ClientCorrelationId;
	}
	const APlayerState* OwnerState = Cast<APlayerState>(GetOwner());
	const APlayerController* OwnerPC = OwnerState ? OwnerState->GetPlayerController() : nullptr;
	if (OwnerPC && OwnerPC->IsLocalController())
	{
		return ClientCorrelationId;
	}
	if (const FGuid* Existing = RemotePersistentRequests.Find(ClientCorrelationId))
	{
		return *Existing;
	}
	const FGuid ServerRequestId = CreatePersistentRequest();
	if (!ServerRequestId.IsValid())
	{
		return ClientCorrelationId;
	}
	const FGuid SessionPrefix(ServerRequestId.A, ServerRequestId.B, ServerRequestId.C, 0);
	if (LastRemotePersistentSessionPrefix.IsValid() && LastRemotePersistentSessionPrefix != SessionPrefix)
	{
		RemotePersistentRequests.Reset();
		RemotePersistentRequestOrder.Reset();
	}
	LastRemotePersistentSessionPrefix = SessionPrefix;
	if (RemotePersistentRequestOrder.Num() >= 64)
	{
		RemotePersistentRequests.Remove(RemotePersistentRequestOrder[0]);
		RemotePersistentRequestOrder.RemoveAt(0);
	}
	RemotePersistentRequestOrder.Add(ClientCorrelationId);
	RemotePersistentRequests.Add(ClientCorrelationId, ServerRequestId);
	return ServerRequestId;
}

FProject_JEquipmentOperationResult UProject_JEquipmentManagerComponent::SubmitPersistentEquipment(
	FGuid RequestId, FGuid InstanceId, EProject_JEquipmentSlot Slot, bool bUnequip)
{
	FProject_JPersistentEdit Edit;
	Edit.Kind = bUnequip ? EProject_JPersistentEdit::Unequip : EProject_JPersistentEdit::Equip;
	Edit.Request = ResolvePersistentRequestId(RequestId);
	Edit.Instance = InstanceId;
	Edit.Slot = Slot;
	TWeakObjectPtr<UProject_JEquipmentManagerComponent> WeakThis(this);
	const bool Accepted = SubmitPersistentEdit(Edit, [WeakThis, RequestId, InstanceId, Slot](bool OK, bool) {
		if (auto *Self = WeakThis.Get(); Self && Self->CanPublishState())
			Self->ClientEquipmentRequestCompleted(
				RequestId, OK ? FProject_JEquipmentOperationResult::Success(InstanceId, Slot)
							  : FProject_JEquipmentOperationResult::FailureResult(
									EProject_JEquipmentOperationFailure::InvalidRequest, InstanceId, Slot));
	});
	return FProject_JEquipmentOperationResult::FailureResult(
		Accepted ? EProject_JEquipmentOperationFailure::Pending
				 : EProject_JEquipmentOperationFailure::OperationInProgress,
		InstanceId, Slot);
}

void UProject_JEquipmentManagerComponent::BroadcastEquipmentEquipped(const FProject_JEquipmentArrayItem &Item)
{
	if (CanPublishState() && Item.ItemDef)
	{
		OnEquipmentEquipped.Broadcast(Item.Slot, Item.ItemDef);
	}
}

void UProject_JEquipmentManagerComponent::BroadcastEquipmentUnequipped(const FProject_JEquipmentArrayItem &Item)
{
	if (CanPublishState() && Item.ItemDef)
	{
		OnEquipmentUnequipped.Broadcast(Item.Slot, Item.ItemDef);
	}
}

int32 UProject_JEquipmentManagerComponent::FindEquipmentIndexByItem(
	const UProject_JEquipmentItemDefinition *ItemDef) const
{
	for (int32 Index = 0; Index < EquipmentArray.Items.Num(); ++Index)
	{
		if (EquipmentArray.Items[Index].ItemDef == ItemDef)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

int32 UProject_JEquipmentManagerComponent::FindEquipmentIndexByInstanceId(const FGuid &InstanceId) const
{
	for (int32 Index = 0; Index < EquipmentArray.Items.Num(); ++Index)
	{
		if (EquipmentArray.Items[Index].ItemInstance.InstanceId == InstanceId)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

int32 UProject_JEquipmentManagerComponent::FindEquipmentIndexBySlot(EProject_JEquipmentSlot Slot) const
{
	for (int32 Index = 0; Index < EquipmentArray.Items.Num(); ++Index)
	{
		if (EquipmentArray.Items[Index].Slot == Slot)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

bool UProject_JEquipmentManagerComponent::RemoveEquipmentAt(int32 Index)
{
	if (!EquipmentArray.Items.IsValidIndex(Index))
	{
		return false;
	}

	const FProject_JEquipmentArrayItem RemovedItem = EquipmentArray.Items[Index];
	if (RemovedItem.ItemInstance.bIsEquipped && !SetInventoryEquipmentLock(RemovedItem.ItemInstance, false))
	{
		return false;
	}
	// Unlock notifies synchronously; a retired manager cannot continue commit.
	if (!HasMutationAuthority())
	{
		return false;
	}
	EquipmentArray.Items.RemoveAt(Index);
	EquipmentArray.MarkArrayDirty();
	BroadcastEquipmentUnequipped(RemovedItem);
	return true;
}

void UProject_JEquipmentManagerComponent::OnRep_EquipmentAdded(FProject_JEquipmentArrayItem &Item)
{
#if !UE_BUILD_SHIPPING
	++ReplicationDiagnosticAddedCount;
#endif
	BroadcastEquipmentEquipped(Item);
}

void UProject_JEquipmentManagerComponent::OnRep_EquipmentChanged(FProject_JEquipmentArrayItem &Item)
{
#if !UE_BUILD_SHIPPING
	++ReplicationDiagnosticChangedCount;
#endif
	// Notify listeners on in-place persistent slot swaps so owning client updates visuals/profiles.
	BroadcastEquipmentEquipped(Item);
}

void UProject_JEquipmentManagerComponent::OnRep_EquipmentRemoved(FProject_JEquipmentArrayItem &Item)
{
#if !UE_BUILD_SHIPPING
	++ReplicationDiagnosticRemovedCount;
#endif
	BroadcastEquipmentUnequipped(Item);
}
