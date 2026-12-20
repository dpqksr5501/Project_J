#pragma once

#if !UE_BUILD_SHIPPING

#include "Components/Project_JEquipmentManagerComponent.h"
#include "Components/Project_JInventoryComponent.h"
#include "Equipment/Project_JEquipmentItemDefinition.h"
#include "Game/Project_JPlayerState.h"
#include "Project_JPlayerCharacter.h"

/** Read the authored defaults without exposing inventory mutation or testing switches to Blueprints. */
struct FProjectJStartingInventoryFixture
{
	static void UseComparisonLoadout(AProject_JPlayerCharacter& Avatar)
	{
		// The fixed one-weapon comparison owns its loadout, even before possession.
		Avatar.PrototypeStartingArmor.Reset();
		Avatar.PrototypeStartingSpareEquipment.Reset();
		Avatar.PrototypeStartingWeapon = nullptr;
	}

	static bool Initialize(const AProject_JPlayerCharacter& Defaults, UProject_JEquipmentManagerComponent& Equipment)
	{
		return Equipment.InitializeStartingEquipment(Defaults.PrototypeStartingWeapon, Defaults.PrototypeStartingArmor,
			Defaults.PrototypeStartingSpareEquipment);
	}

	/** Validate exact ownership before excluding the initial set from an isolated materials assertion.
	 * Never filter by type or by slot alone. Reconnect witnesses still capture the full production bag. */
	static bool ReadMaterials(const AProject_JPlayerCharacter& Avatar, const AProject_JPlayerState& Player,
		TArray<FProject_JItemInstanceData>& Out)
	{
		const auto* Inventory = Player.GetInventoryComponent();
		const auto* Equipment = Player.GetEquipmentManagerComponent();
		if (!Inventory || !Equipment) return false;
		Out = Inventory->GetItemInstances();
		if (Avatar.PrototypeStartingArmor.IsEmpty() && Avatar.PrototypeStartingSpareEquipment.IsEmpty()) return true;
		if (Equipment->GetPrivateEquipmentCount() != Avatar.PrototypeStartingArmor.Num() + 1) return false;
		const auto TakeOwned = [&](const UProject_JEquipmentItemDefinition* Expected)
		{
			FProject_JItemInstanceData Slot;
			return IsValid(Expected) && Equipment->GetEquippedItemInstance(Expected->EquipmentSlot, Slot) &&
				Slot.IsValid() && Slot.ItemDef.Get() == Expected && Slot.StackCount == 1 && Slot.bIsEquipped &&
				Slot.bIsLocked && Out.RemoveSingle(Slot) == 1;
		};
		if (!TakeOwned(Avatar.PrototypeStartingWeapon.Get())) return false;
		for (const auto& Part : Avatar.PrototypeStartingArmor)
			if (!TakeOwned(Part.Get())) return false;
		for (const auto& Spare : Avatar.PrototypeStartingSpareEquipment)
		{
			const int32 Index = Out.IndexOfByPredicate([&](const auto& Item)
			{
				return Item.IsValid() && Item.ItemDef.Get() == Spare.Get() && Item.StackCount == 1 &&
					Item.ItemLevel == 1 && !Item.bIsEquipped && !Item.bIsLocked;
			});
			if (Index == INDEX_NONE) return false;
			Out.RemoveAt(Index);
		}
		return true;
	}
};

#endif
