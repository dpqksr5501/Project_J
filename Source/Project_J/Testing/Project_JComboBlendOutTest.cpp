#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Testing/Project_JAuthoredAnimationFixture.h"
#include "Combat/Project_JGameplayAbility_Melee.h"
#include "Project_JAbilitySystemComponent.h"
#include "Project_JGameplayTags.h"
#include "Project_JAttributeSet.h"
#include "Combat/Project_JCombatNodeEffects.h"
#include "Combat/Project_JCombatStyleDefinition.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "GameFramework/WorldSettings.h"
#include "GameFramework/Character.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJComboBlendOutTest, "ProjectJ.Combat.ComboBlendOutWindows",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJComboBlendOutTest::RunTest(const FString&)
{
 auto* World = UWorld::CreateWorld(EWorldType::Game, false);
 GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
 World->InitializeActorsForPlay(FURL());
 World->GetWorldSettings()->NotifyBeginPlay(); World->GetWorldSettings()->NotifyMatchStarted();
 const auto Cleanup = [&]
 {
  World->BeginTearingDown(); World->EndPlay(EEndPlayReason::Quit);
  World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
 };
 FActorSpawnParameters Params; Params.ObjectFlags |= RF_Transient;
 auto* Controller = World->SpawnActor<AAIController>(Params);
 auto* State = World->SpawnActor<AProject_JPlayerState>(Params);
 if (!Controller || !State) { AddError(TEXT("Failed to create combo fixture")); Cleanup(); return false; }
 State->SetOwner(Controller); Controller->SetPlayerState(State);
 auto* Player = ProjectJAuthoredAnimationFixture::Spawn(World, Controller, State, FVector(0, 0, 1000));
 if (!TestNotNull(TEXT("Authored greatsword player"), Player)) { Cleanup(); return false; }
 auto* ASC = CastChecked<UProject_JAbilitySystemComponent>(Player->GetAbilitySystemComponent());
 const auto& Tags = FProject_JGameplayTags::Get();
 ASC->AddLooseGameplayTag(Tags.State_CombatMode);
 Player->GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
 Player->GetMesh()->bEnableUpdateRateOptimizations = false;
 const auto Tick = [&] { ++GFrameCounter; World->Tick(LEVELTICK_All, 1.f / 60.f); };
 for (int32 Frame = 0; Frame < 5; ++Frame) Tick();

 struct FRoute { const TCHAR* Expected; TArray<FGameplayTag> Inputs; TArray<int32> Frames; int32 ObserveFrame; };
 const TArray<FRoute> Routes = {
  { TEXT("Combo.Greatsword.Arts.G25"), {Tags.InputTag_Weapon_LMB, Tags.InputTag_Weapon_LMB}, {0, 31}, 79 },
  { TEXT("Combo.Greatsword.Arts.G27"), {Tags.InputTag_Weapon_RMB, Tags.InputTag_Weapon_RMB}, {0, 31}, 100 },
  { TEXT("Combo.Greatsword.Arts.G28"), {Tags.InputTag_Weapon_RMB, Tags.InputTag_Skill_Q}, {0, 31}, 63 },
  { TEXT("Combo.Greatsword.Arts.G26"), {Tags.InputTag_Weapon_LMB, Tags.InputTag_Weapon_LMB,
    Tags.InputTag_Weapon_LMB}, {0, 31, 67}, 145 }
 };
 for (const FRoute& Route : Routes)
 {
  UProject_JGameplayAbility_Melee* Ability = nullptr;
  int32 Input = 0;
  for (int32 Frame = 0; Frame <= Route.ObserveFrame; ++Frame)
  {
   if (Input < Route.Frames.Num() && Frame == Route.Frames[Input])
   {
    Player->HandleSkillInputTagPressed(Route.Inputs[Input]);
    Player->HandleSkillInputTagReleased(Route.Inputs[Input++]);
    for (const auto& Spec : ASC->GetActivatableAbilities())
     if (Spec.IsActive()) if (auto* Melee = Cast<UProject_JGameplayAbility_Melee>(Spec.GetPrimaryInstance())) Ability = Melee;
   }
   Tick();
  }
  if (TestNotNull(TEXT("Actual granted combo ability"), Ability))
  {
   TestTrue(TEXT("Combo remains active after its authored window"), Ability->IsActive());
   TestEqual(TEXT("Buffered inputs traverse real authored montage notifies"), Ability->CurrentComboNodeTag.ToString(), FString(Route.Expected));
   ASC->CancelAbilityHandle(Ability->GetCurrentAbilitySpecHandle());
   TestFalse(TEXT("Cancellation retires combo windows"), Ability->bIsComboWindowOpen);
   TestNull(TEXT("Cancellation releases montage ownership"), ASC->GetAnimatingAbility());
  }
  for (int32 Frame = 0; Frame < 30; ++Frame) Tick();
 }
 const auto CancelMelee = [&]
 {
  for (const auto& Spec : ASC->GetActivatableAbilities())
  {
   if (!Spec.IsActive() || !Cast<UProject_JGameplayAbility_Melee>(Spec.GetPrimaryInstance())) continue;
   ASC->CancelAbilityHandle(Spec.Handle);
   break;
  }
  for (int32 Frame = 0; Frame < 24; ++Frame) Tick();
 };
 const auto Press = [&](FGameplayTag Tag)
 {
  Player->HandleSkillInputTagPressed(Tag);
  Player->HandleSkillInputTagReleased(Tag);
 };
 const auto Health = UProject_JAttributeSet::GetHealthAttribute();
 const auto Resolve = FGameplayTag::RequestGameplayTag(TEXT("State.Combat.Resolve"));
 const auto Counter = FGameplayTag::RequestGameplayTag(TEXT("State.Combat.GuardConfirmed"));
 ASC->SetNumericAttributeBase(UProject_JAttributeSet::GetMaxHealthAttribute(), 100.f);
 ASC->SetNumericAttributeBase(Health, 100.f);
 Press(Tags.InputTag_Skill_T);
 TestEqual(TEXT("Resolve pays four percent exactly once"), ASC->GetNumericAttribute(Health), 96.f);
 TestTrue(TEXT("Resolve owns resistance during the action"), ASC->HasMatchingGameplayTag(Resolve));
 CancelMelee();
 TestFalse(TEXT("Cancellation removes resistance"), ASC->HasMatchingGameplayTag(Resolve));
 Press(Tags.InputTag_Skill_T);
 TestFalse(TEXT("Cooldown survives cancellation"), ASC->HasMatchingGameplayTag(Tags.State_Attacking));
 ASC->SetNumericAttributeBase(Health, 4.f);
 Press(FGameplayTag::RequestGameplayTag(TEXT("InputTag.Skill.Shift.T")));
 TestTrue(TEXT("Low health still allows the ordinary attack"), ASC->HasMatchingGameplayTag(Tags.State_Attacking));
 TestFalse(TEXT("Insufficient payment grants no resistance"), ASC->HasMatchingGameplayTag(Resolve));
 TestEqual(TEXT("Cannot spend the last health point"), ASC->GetNumericAttribute(Health), 4.f);
 CancelMelee();
 ASC->SetNumericAttributeBase(Health, 100.f);

 auto* Opponent = World->SpawnActor<AProject_JPlayerState>(Params);
 auto* Attacker = Opponent ? Opponent->GetAbilitySystemComponent() : nullptr;
 if (!TestNotNull(TEXT("Second ability system"), Attacker)) { Cleanup(); return false; }
 auto* Body = World->SpawnActor<ACharacter>(Params);
 if (!TestNotNull(TEXT("Attacker avatar"), Body)) { Cleanup(); return false; }
 Attacker->InitAbilityActorInfo(Opponent, Body);
 const auto Strike = [&](float Side)
 {
  Body->SetActorLocation(Player->GetActorLocation() + Side * Player->GetActorForwardVector());
  auto Effect = Attacker->MakeOutgoingSpec(UProject_JCombatNodeDamage::StaticClass(),1.f,Attacker->MakeEffectContext());
  Effect.Data->SetSetByCallerMagnitude(FGameplayTag::RequestGameplayTag(TEXT("Data.Combat.HealthDelta")), -9.f);
  Attacker->ApplyGameplayEffectSpecToTarget(*Effect.Data.Get(),ASC);
 };
 Press(Tags.InputTag_Skill_Q);
 for (int32 Frame=0;Frame<12;++Frame) Tick();
 TestFalse(TEXT("Guard alone has no counter"), ASC->HasMatchingGameplayTag(Counter));
 Strike(-250.f);
 TestEqual(TEXT("Rear hit bypasses guard"), ASC->GetNumericAttribute(Health), 91.f);
 Strike(250.f);
 TestEqual(TEXT("First frontal hit is blocked"), ASC->GetNumericAttribute(Health), 91.f);
 TestTrue(TEXT("Frontal hit opens a counter"), ASC->HasMatchingGameplayTag(Counter));
 Strike(250.f);
 TestEqual(TEXT("Guard does not give sustained invulnerability"), ASC->GetNumericAttribute(Health), 82.f);
 Press(Tags.InputTag_Weapon_LMB);
 Tick();
 TestFalse(TEXT("Counter consumes confirmation"), ASC->HasMatchingGameplayTag(Counter));
 TestFalse(TEXT("Counter releases guard"), ASC->InterceptHealthHit.IsBound());
 CancelMelee();
 auto* Sword = LoadObject<UProject_JEquipmentItemDefinition>(nullptr,
  TEXT("/Game/DataAssetSets/Animation_Profiles/Equip/DA_Spellblade_Equip.DA_Spellblade_Equip"));
 if (!TestNotNull(TEXT("Spellblade weapon"), Sword)) { Cleanup(); return false; }
 State->GetEquipmentManagerComponent()->UnequipSlot(EProject_JEquipmentSlot::Weapon);
 State->GetEquipmentManagerComponent()->EquipItem(Sword);
 for (int32 Frame=0; Frame<12; ++Frame) Tick();
 if (!ASC->HasMatchingGameplayTag(Tags.State_CombatMode)) ASC->AddLooseGameplayTag(Tags.State_CombatMode);
 TestTrue(TEXT("Spellblade style activated"), GetNameSafe(Player->GetCombatStyleDefinition()).Contains(TEXT("Spellblade")));
 const auto Ward = FGameplayTag::RequestGameplayTag(TEXT("InputTag.Skill.S.G"));
 // The fixture has no floor. Explicitly publish the physical mode used by input matching.
 TestTrue(TEXT("Airborne input frame"), ProjectJ::Tests::PublishMoverFrame(Player,MOVE_Falling));
 Press(FGameplayTag::RequestGameplayTag(TEXT("InputTag.Skill.V")));
 const auto* Air = Player->GetMesh()->GetAnimInstance()->GetCurrentActiveMontage();
 TestTrue(TEXT("Air V retains DownCut"), Air && Air->GetName()==TEXT("AM_Spellblade_Longblade_GroundSkill"));
 CancelMelee();
 const auto GroundTick = [&] { Tick(); ProjectJ::Tests::PublishMoverFrame(Player,MOVE_Walking); };
 TestTrue(TEXT("Grounded input frame"), ProjectJ::Tests::PublishMoverFrame(Player,MOVE_Walking));
 Press(Ward);
 for (int32 Frame=0; Frame<6; ++Frame) GroundTick();
 TestTrue(TEXT("Ward intercept installed"), ASC->InterceptHealthHit.IsBound());
 Strike(250.f);
 TestTrue(TEXT("Lunar guard confirms first hit"), ASC->HasMatchingGameplayTag(Counter));
 for (int32 Frame=0; Frame<12; ++Frame) GroundTick();
 Press(Tags.InputTag_Weapon_LMB);
 for (int32 Frame=0; Frame<15; ++Frame) GroundTick();
 const auto* Active = Player->GetMesh()->GetAnimInstance()->GetCurrentActiveMontage();
 TestTrue(TEXT("Confirmed lunar counter enters Riposte"), Active && Active->GetName().EndsWith(TEXT("_Riposte")));
 TestFalse(TEXT("Riposte releases confirmation"), ASC->HasMatchingGameplayTag(Counter));
 const auto Advance = FGameplayTag::RequestGameplayTag(TEXT("InputTag.Skill.W.V"));
 const auto CheckFlashpoint = [&]
 {
  Press(Advance);
  for (int32 Frame=0; Frame<18; ++Frame) GroundTick();
  const auto* Dash = Player->GetMesh()->GetAnimInstance()->GetCurrentActiveMontage();
  TestTrue(TEXT("Confirmed W+V enters Flashpoint"), Dash && Dash->GetName().EndsWith(TEXT("_Flashpoint")));
  TestFalse(TEXT("Flashpoint retires guard state"), ASC->HasMatchingGameplayTag(Counter) || ASC->InterceptHealthHit.IsBound());
  CancelMelee();
  GroundTick();
 };
 // Riposte has already paid the guard condition, whereas the direct route
 // from Ward must see the successful block at command consumption.
 CheckFlashpoint();
 Press(Ward);
 for (int32 Frame=0; Frame<6; ++Frame) GroundTick();
 Strike(250.f);
 for (int32 Frame=0; Frame<12; ++Frame) GroundTick();
 CheckFlashpoint();
 GroundTick();
 Press(Ward);
 for (int32 Frame=0; Frame<18; ++Frame) GroundTick();
 Strike(250.f);
 TestFalse(TEXT("Late hit cannot confirm lunar guard"), ASC->HasMatchingGameplayTag(Counter));
 CancelMelee();
 Cleanup(); return true;
}
#endif
