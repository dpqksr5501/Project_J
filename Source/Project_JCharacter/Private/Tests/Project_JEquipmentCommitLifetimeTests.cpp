#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/Project_JPlayerMaturityFixtures.h"
#include "Components/Project_JEquipmentManagerComponent.h"
#include "Components/Project_JEquipmentRuntimeComponent.h"
#include "Components/Project_JInventoryComponent.h"
#include "GameFramework/PlayerState.h"
#include "Components/Project_JCombatStateComponent.h"
#include "Equipment/Project_JEquipmentItemDefinition.h"
#include "Project_JAttributeSet.h"
#include "Project_JAbilitySystemComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJStartingEquipmentTest,
    "ProjectJ.RuntimeOwnership.StartingEquipment",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJStartingEquipmentTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    using ESlot = EProject_JEquipmentSlot;
    using FSet = TArray<TObjectPtr<UProject_JEquipmentItemDefinition>>;
    auto MakeOwner = [World]()
    {
        auto* State = World->SpawnActor<APlayerState>();
        auto* Bag = NewObject<UProject_JInventoryComponent>(State);
        Bag->RegisterComponent();
        auto* Gear = NewObject<UProject_JEquipmentManagerComponent>(State);
        Gear->RegisterComponent();
        return Gear;
    };
    auto MakeItem = [](ESlot Slot)
    {
        auto* Def = NewObject<UProject_JEquipmentItemDefinition>();
        Def->EquipmentSlot = Slot;
        Def->ItemId = FName(*FString::Printf(TEXT("Starting.%d"), int32(Slot)));
        return Def;
    };
    auto* Weapon = MakeItem(ESlot::Weapon);
    FSet Armor;
    for (const auto Slot : {ESlot::Chest, ESlot::Hands, ESlot::Legs, ESlot::Feet, ESlot::Back})
        Armor.Add(MakeItem(Slot));
    auto* Alternate = MakeItem(ESlot::Back);
    Alternate->ItemId = TEXT("Starting.AlternateBack");
    const FSet Spares{Alternate};
    auto* Gear = MakeOwner();
    auto* Bag = Gear->GetOwner()->FindComponentByClass<UProject_JInventoryComponent>();
    if (!TestNotNull(TEXT("The PlayerState owns both components"), Bag) ||
        !TestTrue(TEXT("New owner admits the complete set"), Gear->InitializeStartingEquipment(Weapon, Armor, Spares))) return false;
    const auto Initial = Bag->GetItemInstances();
    TestEqual(TEXT("One owned instance per equipped piece and spare"), Initial.Num(), 7);
    TestEqual(TEXT("Weapon and all armor installed"), Gear->GetPrivateEquipmentCount(), 6);
    TestTrue(TEXT("Starter state passes restore validation"),
        Bag->ValidatePersistentItems(Initial) && Gear->ValidatePersistentEquipment(Gear->CapturePersistentEquipment(), Initial));
    FProject_JItemInstanceData Chest, Back, Unlocked;
    const auto* Spare = Initial.FindByPredicate([Alternate](const auto& Item) { return Item.ItemDef.Get() == Alternate; });
    if (!TestTrue(TEXT("Spare is unlocked, ordered after the worn set and has its own ID"),
        Spare && Spare->IsValid() && !Spare->bIsEquipped && !Spare->bIsLocked && Spare->BagOrder == 6 &&
        Gear->GetEquippedItemInstance(ESlot::Back, Back) && Back.ItemDef.Get() == Armor.Last().Get() &&
        Back.InstanceId != Spare->InstanceId) ||
        !TestTrue(TEXT("Chest slot has an owned ID"), Gear->GetEquippedItemInstance(ESlot::Chest, Chest))) return false;
    TestTrue(TEXT("The spare replaces the worn piece without a separate unequip"),
        Gear->TryEquipItemInstanceById(Spare->InstanceId).bSucceeded &&
        Gear->GetEquippedItemInSlot(ESlot::Back) == Alternate && Gear->GetPrivateEquipmentCount() == 6 &&
        Bag->FindItemInstance(Back.InstanceId, Unlocked) && !Unlocked.bIsLocked && !Unlocked.bIsEquipped);
    TestFalse(TEXT("The worn spare is protected"), Bag->RemoveItemInstance(Spare->InstanceId));
    TestFalse(TEXT("Equipped pieces cannot be removed from the bag"), Bag->RemoveItemInstance(Chest.InstanceId));
    Gear->UnequipSlot(ESlot::Chest);
    Gear->UnequipSlot(ESlot::Weapon);
    Gear->InitializeStartingEquipment(Weapon, Armor, Spares);
    Gear->InitializeStartingEquipment(Weapon, {});
    TestEqual(TEXT("Respawn and a weapon-only avatar preserve empty slots"), Gear->GetPrivateEquipmentCount(), 4);
    TestTrue(TEXT("The exact chest returns to the bag unlocked"), Bag->FindItemInstance(Chest.InstanceId, Unlocked)
        && !Unlocked.bIsLocked && !Unlocked.bIsEquipped);
    TestEqual(TEXT("No duplicate grant"), Bag->GetItemInstances().Num(), 7);

    auto* Restored = MakeOwner();
    auto* RestoredBag = Restored->GetOwner()->FindComponentByClass<UProject_JInventoryComponent>();
    RestoredBag->InstallPersistentItems(Bag->GetItemInstances());
    Restored->InstallPersistentEquipment(Gear->CapturePersistentEquipment());
    Restored->bPersistentProfileBound = true;
    Restored->InitializeStartingEquipment(Weapon, Armor, Spares);
    TestNull(TEXT("Saved unarmored slot stays empty"), Restored->GetEquippedItemInSlot(ESlot::Chest));
    TestTrue(TEXT("The swapped piece remains equipped after restoration"),
        Restored->GetEquippedItemInstance(ESlot::Back, Unlocked) && Unlocked.InstanceId == Spare->InstanceId &&
        Unlocked.bIsEquipped && Unlocked.bIsLocked && RestoredBag->GetItemInstances().Num() == 7);
    TestTrue(TEXT("The same item can be equipped again after restore"),
        Restored->TryEquipItemInstanceById(Chest.InstanceId).bSucceeded);
    TestTrue(TEXT("Restored chest relocks its own ID"), RestoredBag->FindItemInstance(Chest.InstanceId, Unlocked)
        && Unlocked.bIsLocked && Unlocked.bIsEquipped);
    auto* Earlier = MakeOwner();
    auto* EarlierBag = Earlier->GetOwner()->FindComponentByClass<UProject_JInventoryComponent>();
    TestTrue(TEXT("An existing six-piece loadout is not retroactively granted a spare"),
        Earlier->InitializeStartingEquipment(Weapon, Armor) && EarlierBag->GetItemInstances().Num() == 6 &&
        Earlier->InitializeStartingEquipment(Weapon, Armor, Spares) && EarlierBag->GetItemInstances().Num() == 6);
    auto* EmptyProfile = MakeOwner();
    EmptyProfile->bPersistentProfileBound = true;
    EmptyProfile->InitializeStartingEquipment(Weapon, Armor, Spares);
    TestEqual(TEXT("A saved empty bag is not a new character"), EmptyProfile->GetPrivateEquipmentCount(), 0);
    auto* Legacy = MakeOwner();
    Legacy->InitializeStartingEquipment(Weapon, {});
    Legacy->InitializeStartingEquipment(Weapon, Armor, Spares);
    TestEqual(TEXT("Switching from a weapon-only job does not mint armor"), Legacy->GetPrivateEquipmentCount(), 1);
    auto* Unarmed = MakeOwner();
    Unarmed->InitializeStartingEquipment(nullptr, {});
    Unarmed->InitializeStartingEquipment(Weapon, Armor, Spares);
    TestEqual(TEXT("Changing an unarmed job does not mint the new job's set"), Unarmed->GetPrivateEquipmentCount(), 0);
    for (int32 Index = 0; Index < 10; ++Index)
    {
        auto* Invalid = MakeOwner();
        FSet Bad = Armor;
        FSet BadSpares = Spares;
        if (Index == 0) Bad.Last() = nullptr;
        if (Index == 1) { Bad.Last() = MakeItem(ESlot::Chest); Bad.Last()->ItemId = TEXT("Starting.OtherChest"); }
        if (Index == 2) { Bad.Last() = MakeItem(ESlot::Back); Bad.Last()->ItemId = Weapon->ItemId; }
        if (Index == 3) { Bad.Last() = MakeItem(ESlot::Back); Bad.Last()->MaxStackCount = 2; }
        if (Index == 4) BadSpares.Add(nullptr);
        if (Index == 5) BadSpares.Add(Alternate);
        if (Index == 6) BadSpares.Add(MakeItem(ESlot::Back)); // Same item ID as the worn piece, distinct object.
        if (Index == 7) BadSpares.Add(MakeItem(ESlot::None));
        if (Index == 8) { BadSpares.Add(MakeItem(ESlot::Head)); BadSpares.Last()->MaxStackCount = 2; }
        if (Index == 9) { BadSpares.Add(MakeItem(ESlot::Head)); BadSpares.Last()->SchemaVersion = 0; }
        TestFalse(TEXT("Reject incomplete or ambiguous definitions"),
            Invalid->InitializeStartingEquipment(Weapon, Bad, BadSpares));
        TestTrue(TEXT("Rejected sets leave both owners empty"), Invalid->HasRejectedStartingEquipment() &&
            Invalid->GetPrivateEquipmentCount() == 0 &&
            Invalid->GetOwner()->FindComponentByClass<UProject_JInventoryComponent>()->GetItemInstances().IsEmpty());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJEquipmentCommitLifetimeTest,
    "ProjectJ.RuntimeOwnership.EquipmentCommitLifetime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJEquipmentCommitLifetimeTest::RunTest(const FString&)
{
    // Destruction, a null binding gap and a populated replacement are distinct boundaries.
    for (int32 Mode = 0; Mode < 3; ++Mode)
    {
        UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
        auto* Owner = World->SpawnActor<AProject_JPlayerMaturityASCFixture>();
        auto* ASC = NewObject<UProject_JAbilitySystemComponent>(Owner);
        Owner->CurrentASC = ASC; ASC->RegisterComponent(); ASC->InitAbilityActorInfo(Owner, Owner);
        auto* Attributes = NewObject<UProject_JAttributeSet>(Owner); ASC->AddAttributeSetSubobject(Attributes);
        ASC->SetNumericAttributeBase(UProject_JAttributeSet::GetAttackPowerAttribute(), 100.f);
        ASC->SetNumericAttributeBase(UProject_JAttributeSet::GetDefenseAttribute(), 50.f);
        auto* Manager = NewObject<UProject_JEquipmentManagerComponent>(Owner); Manager->RegisterComponent();
        auto* Runtime = NewObject<UProject_JEquipmentRuntimeComponent>(Owner); Runtime->RegisterComponent();
        Runtime->BindToEquipmentManager(Manager);
        auto* Definition = NewObject<UProject_JEquipmentItemDefinition>();
        Definition->EquipmentSlot = EProject_JEquipmentSlot::Weapon;
        Definition->StatApplicationPolicy = EProject_JEquipmentStatApplicationPolicy::StatModifiersOnly;
        FProject_JEquipmentStatModifier First; First.Stat = EProject_JEquipmentStat::AttackPower; First.Value = 10;
        FProject_JEquipmentStatModifier Second; Second.Stat = EProject_JEquipmentStat::Defense; Second.Value = 20;
        Definition->StatModifiers = {First, Second};
        auto* ReplacementManager = NewObject<UProject_JEquipmentManagerComponent>(Owner); ReplacementManager->RegisterComponent();
        auto* ReplacementDefinition = NewObject<UProject_JEquipmentItemDefinition>();
        ReplacementDefinition->StatApplicationPolicy = EProject_JEquipmentStatApplicationPolicy::StatModifiersOnly;
        FProject_JEquipmentStatModifier Replacement; Replacement.Stat = EProject_JEquipmentStat::AttackPower; Replacement.Value = 30;
        ReplacementDefinition->StatModifiers = {Replacement}; ReplacementManager->EquipItem(ReplacementDefinition);
        uint64 ReplacementRevision = 0;
        bool bRetiredDuringApply = false;
        const auto Handle = ASC->GetGameplayAttributeValueChangeDelegate(UProject_JAttributeSet::GetAttackPowerAttribute())
            .AddLambda([&](const FOnAttributeChangeData& Change)
            {
                if (!bRetiredDuringApply && Change.NewValue > 100)
                {
                    bRetiredDuringApply = true;
                    if (Mode == 0) { Runtime->DestroyComponent(); }
                    else if (Mode == 1) { Runtime->BindToEquipmentManager(nullptr); }
                    else { Runtime->BindToEquipmentManager(ReplacementManager); ReplacementRevision = Runtime->GetWeaponRevision(); }
                }
            });
        Manager->EquipItem(Definition);
        ASC->GetGameplayAttributeValueChangeDelegate(UProject_JAttributeSet::GetAttackPowerAttribute()).Remove(Handle);
        TestTrue(TEXT("Actual attribute callback retired the runtime during apply"), bRetiredDuringApply);
        TestEqual(TEXT("A retired runtime returns its unpublished attack modifier"), ASC->GetNumericAttribute(UProject_JAttributeSet::GetAttackPowerAttribute()), (Mode == 2 ? 130.f : 100.f));
        TestEqual(TEXT("Rollback includes later modifiers and preserves the previous defense"), ASC->GetNumericAttribute(UProject_JAttributeSet::GetDefenseAttribute()), 50.f);
        TestEqual(TEXT("Older apply cannot replace a subsequent binding's weapon lease"), Runtime->GetWeaponRevision(), ReplacementRevision);
        if (Mode == 2) { TestTrue(TEXT("New binding publishes its own live weapon"), ReplacementRevision != 0); }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJDestroyedCombatBindingTest,
    "ProjectJ.RuntimeOwnership.DestroyedCombatBinding",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJDestroyedCombatBindingTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    auto* Owner = World->SpawnActor<AProject_JPlayerMaturityASCFixture>();
    auto* ASC = NewObject<UProject_JAbilitySystemComponent>(Owner);
    Owner->CurrentASC = ASC; ASC->RegisterComponent(); ASC->InitAbilityActorInfo(Owner, Owner);
    auto* Combat = NewObject<UProject_JCombatStateComponent>(Owner); Combat->RegisterComponent();
    Combat->BindToAbilitySystem(ASC);
    const auto Tag = FGameplayTag::RequestGameplayTag(TEXT("State.CombatMode"));
    ASC->AddProjectJLooseGameplayTag(Tag);
    TestTrue(TEXT("Live component observes the actual ASC"), Combat->IsCombatModeActive());
    Combat->DestroyComponent();
    TestFalse(TEXT("Destroyed component cannot read or command the live ASC"), Combat->IsCombatModeActive());
    Combat->BindToAbilitySystem(ASC);
    TestFalse(TEXT("Late binding cannot revive a destroyed combat component"), Combat->IsCombatModeActive());
    TestEqual(TEXT("Retiring a listener preserves the gameplay owner's tag"), ASC->GetTagCount(Tag), 1);
    return true;
}
#endif
