#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Combat/Project_JGameplayAbility_Melee.h"
#include "Combat/Project_JCombatStyleDefinition.h"
#include "Combat/Project_JComboDefinition.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Components/Project_JCombatPresentationComponent.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Components/Project_JSkillInputExecutionComponent.h"
#include "Components/Project_JEquipmentRuntimeComponent.h"
#include "Components/Project_JEquipmentManagerComponent.h"
#include "Equipment/Project_JEquipmentItemDefinition.h"
#include "Project_JSpellbladeCharacter.h"
#include "Project_JAbilitySystemComponent.h"
#include "Project_JGameplayTags.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/ActiveMontageInstanceScope.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/Project_JAnimNotifyState_ComboWindow.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJMeleeLifetimeTest, "ProjectJ.Combat.MeleeLifetime",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJMeleeLifetimeTest::RunTest(const FString& Parameters)
{
 UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
 GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
 // Combo facing queues a Mover effect. Initialize its backend on spawn without starting gameplay grants.
 World->InitializeActorsForPlay(FURL());
 auto* Player = World->SpawnActor<AProject_JSpellbladeCharacter>();
 auto* ASC = NewObject<UProject_JAbilitySystemComponent>(Player);
 FindFProperty<FObjectPropertyBase>(AProject_JBaseCharacter::StaticClass(), TEXT("AbilitySystemComponent"))->SetObjectPropertyValue_InContainer(Player, ASC);
 ASC->RegisterComponent(); ASC->InitAbilityActorInfo(Player, Player);
 auto* Style = LoadObject<UProject_JCombatStyleDefinition>(nullptr, TEXT("/Game/DataAssetSets/CombatStyle/Greatsword/DA_CombatStyle_Greatsword.DA_CombatStyle_Greatsword"));
 auto* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple"));
 UClass* AbilityClass = LoadClass<UProject_JGameplayAbility_Melee>(nullptr, TEXT("/Game/GAs/Spellblade/GA_Spellblade.GA_Spellblade_C"));
 if (!TestNotNull(TEXT("Existing combat style"), Style) || !TestNotNull(TEXT("Existing mesh"), Mesh) || !TestNotNull(TEXT("Existing melee Blueprint class"), AbilityClass))
 { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); return false; }
 FindFProperty<FObjectPropertyBase>(AProject_JPlayerCharacter::StaticClass(), TEXT("CurrentCombatStyle"))->SetObjectPropertyValue_InContainer(Player, Style);
 Player->GetMesh()->SetSkeletalMesh(Mesh); Player->GetMesh()->SetAnimInstanceClass(UAnimInstance::StaticClass());
 // Supply a real equipped slot without granting extra abilities from authored assets.
 auto* Equipment = NewObject<UProject_JEquipmentManagerComponent>(Player); Equipment->RegisterComponent();
 Player->FindComponentByClass<UProject_JEquipmentRuntimeComponent>()->BindToEquipmentManager(Equipment);
 auto* Item = NewObject<UProject_JEquipmentItemDefinition>(Player); Item->EquipmentSlot = EProject_JEquipmentSlot::Weapon;
 auto* EquippedStyle = DuplicateObject(Style, Item); EquippedStyle->AbilitySets.Reset();
 EquippedStyle->InlineAbilities.Reset();
 EquippedStyle->InlineEffects.Reset();
 Item->CombatStyleDefinition = EquippedStyle;
 EquippedStyle->ComboDefinition = DuplicateObject(Style->ComboDefinition.Get(), EquippedStyle);
 TestTrue(TEXT("Fixture supplies no implicit equipment grants"), EquippedStyle->GetRuntimeAbilitySets().IsEmpty());
 Equipment->EquipItem(Item);
 const auto& Tags = FProject_JGameplayTags::Get();
 ASC->AddLooseGameplayTag(Tags.State_CombatMode);
 auto* Input = Player->FindComponentByClass<UProject_JSkillInputExecutionComponent>(); Input->Initialize(Player);
 auto* Presentation = Player->FindComponentByClass<UProject_JCombatPresentationComponent>();
 auto* Hit = Player->FindComponentByClass<UProject_JCombatHitValidationComponent>();
 // Separate grant sources may supply the same combo class. Neither grant is silently removed.
 FGameplayAbilitySpec FirstSpec(AbilityClass, 1); FirstSpec.GetDynamicSpecSourceTags().AddTag(Tags.InputTag_Weapon_LMB);
 FGameplayAbilitySpec SecondSpec(AbilityClass, 1); SecondSpec.GetDynamicSpecSourceTags().AddTag(Tags.InputTag_Weapon_LMB);
 const auto FirstHandle = ASC->GiveAbility(FirstSpec); const auto SecondHandle = ASC->GiveAbility(SecondSpec);
 auto* First = CastChecked<UProject_JGameplayAbility_Melee>(ASC->FindAbilitySpecFromHandle(FirstHandle)->GetPrimaryInstance());
 auto* Second = CastChecked<UProject_JGameplayAbility_Melee>(ASC->FindAbilitySpecFromHandle(SecondHandle)->GetPrimaryInstance());
 int32 Commits = 0;
 const FDelegateHandle CommitObserver = ASC->AbilityCommittedCallbacks.AddLambda([&Commits](UGameplayAbility*) { ++Commits; });
 TestTrue(TEXT("A combo can wait for its first input"), ASC->TryActivateAbility(FirstHandle));
 TestEqual(TEXT("Waiting without a selected attack does not commit"), Commits, 0);
 ASC->CancelAbilityHandle(FirstHandle);
 FGameplayTagContainer InitialTags;
 ASC->GetOwnedGameplayTags(InitialTags);
 InitialTags.AddTag(Tags.State_Attacking);
 const auto* Selected = EquippedStyle->ComboDefinition->FindStartNode(Tags.InputTag_Weapon_LMB, InitialTags);
 if (TestNotNull(TEXT("Equipped starting attack"), Selected))
 {
  auto& Opening = EquippedStyle->ComboDefinition->Nodes[Selected - EquippedStyle->ComboDefinition->Nodes.GetData()];
  auto* Invalid = DuplicateObject(Opening.AttackDefinition.Get(), EquippedStyle);
  Invalid->WarningPolicy = EProject_JAttackWarningPolicy::MontageAttention;
  Invalid->RequiredWarningCue = FGameplayTag();
  TGuardValue<TObjectPtr<UProject_JAttackDefinition>> ReplaceOpening(Opening.AttackDefinition, Invalid);
  Input->HandleInputTagPressed(Tags.InputTag_Weapon_LMB);
  TestFalse(TEXT("Malformed required warning rejects the opening swing"), First->IsActive());
  TestEqual(TEXT("Invalid opening attack does not commit any cost or cooldown"), Commits, 0);
 }
 Input->ClearCommandInputHistory();
 Input->HandleInputTagPressed(Tags.InputTag_Weapon_LMB);
 TestEqual(TEXT("The accepted opening commits once"), Commits, 1);
 TestTrue(TEXT("First combo owns the attack"), First->IsActive());
 TestFalse(TEXT("Second grant cannot interrupt the same input's attack"), Second->IsActive());
 TestTrue(TEXT("Presentation remains active before the authored trail notify"), Presentation->GetActiveAttackTag().IsValid());
 TestNotNull(TEXT("Hit definition remains active"), Hit->GetActiveAttackDefinition());
 TestTrue(TEXT("Montage is playing"), Player->GetMesh()->GetAnimInstance()->IsAnyMontagePlaying());
 FAnimNotifyEvent WindowEvent;
 FAnimNotifyEventReference OldWindow(&WindowEvent, ASC->GetCurrentMontage());
 const auto* OriginalInstance = Player->GetMesh()->GetAnimInstance()->GetActiveInstanceForMontage(ASC->GetCurrentMontage());
 if (TestNotNull(TEXT("First montage has an execution identity"), OriginalInstance))
 {
  OldWindow.AddContextData<UE::Anim::FAnimNotifyMontageInstanceContext>(OriginalInstance->GetInstanceID());
  TestTrue(TEXT("Current execution can open an authored window"), First->MatchesAttackMontageSource(Player->GetMesh(), OldWindow));
  TestTrue(TEXT("Current execution can dispatch a hit or cosmetic cue"),
   UProject_JGameplayAbility_Melee::CanDispatchAttackNotify(*Player->GetMesh(), OldWindow));
 }
 ASC->CancelAbilityHandle(FirstHandle); ASC->CancelAbilityHandle(SecondHandle);
 TestFalse(TEXT("Cancellation clears presentation"), Presentation->GetActiveAttackTag().IsValid());
 Input->ClearCommandInputHistory(); Input->HandleInputTagPressed(Tags.InputTag_Weapon_LMB);
 TestTrue(TEXT("A fresh attack starts after cancellation"), First->IsActive());
 TestFalse(TEXT("A late Begin from a cancelled copy of the same montage is rejected"),
  First->MatchesAttackMontageSource(Player->GetMesh(), OldWindow));
 TestFalse(TEXT("A previous execution cannot start a hit or cosmetic cue on its replacement"),
  UProject_JGameplayAbility_Melee::CanDispatchAttackNotify(*Player->GetMesh(), OldWindow));
 TestTrue(TEXT("Repeated attack restores presentation"), Presentation->GetActiveAttackTag().IsValid());
 Second->EndAbility(SecondHandle, First->GetCurrentActorInfo(), FGameplayAbilityActivationInfo(), true, true);
 TestTrue(TEXT("Inactive sibling's late end cannot clear current presentation"), Presentation->GetActiveAttackTag().IsValid());
 TestNotNull(TEXT("Inactive sibling's late end cannot clear the hit definition"), Hit->GetActiveAttackDefinition());
 FGameplayTagContainer OwnerTags; ASC->GetOwnedGameplayTags(OwnerTags);
 const auto* StartNode = Style->ComboDefinition->FindStartNode(Tags.InputTag_Weapon_LMB, OwnerTags);
 const auto* Transition = StartNode ? Style->ComboDefinition->FindTransition(*StartNode, Tags.InputTag_Weapon_LMB, OwnerTags) : nullptr;
 const auto* NextNode = Transition ? Style->ComboDefinition->FindNode(Transition->TargetNodeTag) : nullptr;
 if (TestNotNull(TEXT("Existing LMB combo transition"), NextNode))
 {
  // This test drives the branching point manually, without ticking the world.
  // Reserve the input inside the real transition's buffer and advance to its open time.
  auto* Anim = Player->GetMesh()->GetAnimInstance();
  auto* Montage = ASC->GetCurrentMontage();
  FProject_JComboInterval Interval;
  if (TestNotNull(TEXT("Repeated attack plays a montage"), Montage)
   && TestTrue(TEXT("LMB has an authored transition window"), StartNode->FindInterval(0.f, Transition->OpenDelay, Interval)))
  {
   const float Rate = Anim->Montage_GetPlayRate(Montage) * Montage->RateScale;
   const float ReserveAt = FMath::Max(StartNode->BufferStart, Interval.Open - 0.5f * StartNode->BufferSeconds * Rate);
   TestTrue(TEXT("LMB can be reserved ahead of the window"), ReserveAt < Interval.Open
    && Interval.CanReserve(ReserveAt, Rate, StartNode->BufferStart, StartNode->BufferSeconds));
   Anim->Montage_SetPosition(Montage, ReserveAt);
  }
  FGameplayEventData Payload; Payload.EventTag = Tags.InputTag_Weapon_LMB;
  ASC->HandleGameplayEvent(Payload.EventTag, &Payload);
  TestEqual(TEXT("Buffered input preserves the current attack"), Presentation->GetActiveAttackTag(), StartNode->AttackDefinition->AttackTag);
  if (Montage) { Anim->Montage_SetPosition(Montage, Interval.Open); }
  const auto* Instance = Anim->GetActiveInstanceForMontage(Montage);
  if (TestNotNull(TEXT("The new montage has an execution identity"), Instance))
  {
   auto* Notify = NewObject<UProject_JAnimNotifyState_ComboWindow>(Montage);
   FBranchingPointNotifyPayload Branch(Player->GetMesh(), Montage, &WindowEvent, Instance->GetInstanceID());
   Notify->BranchingPointNotifyBegin(Branch);
   Notify->BranchingPointNotifyEnd(Branch);
  }
  TestTrue(TEXT("Same ability continues the combo"), First->IsActive());
  TestEqual(TEXT("Opening the combo window advances presentation"), Presentation->GetActiveAttackTag(), NextNode->AttackDefinition->AttackTag);
  TestTrue(TEXT("Opening the combo window advances hit validation"), Hit->GetActiveAttackDefinition() == NextNode->AttackDefinition);
 }
 ASC->CancelAllAbilities();
 Input->ClearCommandInputHistory(); Input->HandleInputTagPressed(Tags.InputTag_Weapon_LMB);
 TestTrue(TEXT("Class-granted attack is active before unequip"), First->IsActive());
 UAnimMontage* RevokedMontage = ASC->GetCurrentMontage();
 Equipment->UnequipSlot(EProject_JEquipmentSlot::Weapon);
 TestFalse(TEXT("Unequip immediately ends class-granted melee"), First->IsActive());
 // IsAnyMontagePlaying counts stopped instances awaiting the next animation tick.
 TestTrue(TEXT("Unequip stops the owned montage immediately"), Player->GetMesh()->GetAnimInstance()->Montage_GetIsStopped(RevokedMontage));
 TestFalse(TEXT("Revoked montage is no longer playing"), Player->GetMesh()->GetAnimInstance()->Montage_IsPlaying(RevokedMontage));
 TestFalse(TEXT("Unequip clears owned attacking state"), ASC->HasMatchingGameplayTag(Tags.State_Attacking));
 TestNull(TEXT("Unequip clears authoritative hit definition immediately"), Hit->GetActiveAttackDefinition());
 TestFalse(TEXT("Unequip clears presentation immediately"), Presentation->GetActiveAttackTag().IsValid());
 TestTrue(TEXT("Class grant is retained for future equipment"), ASC->FindAbilitySpecFromHandle(FirstHandle) != nullptr);
 Input->ClearCommandInputHistory(); Input->HandleInputTagPressed(Tags.InputTag_Weapon_LMB);
 TestFalse(TEXT("Retained class grant cannot attack without a weapon"), First->IsActive());
 Equipment->EquipItem(Item);
 Input->ClearCommandInputHistory(); Input->HandleInputTagPressed(Tags.InputTag_Weapon_LMB);
 TestTrue(TEXT("Same item can attack after re-equip"), First->IsActive());
 Equipment->EquipItem(Item);
 TestFalse(TEXT("Replacing with the same definition still revokes the old swing"), First->IsActive());
 ASC->CancelAllAbilities();
 ASC->AbilityCommittedCallbacks.Remove(CommitObserver);
 World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
 return true;
}
#endif
