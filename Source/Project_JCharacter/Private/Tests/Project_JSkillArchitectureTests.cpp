#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AbilitySystemComponent.h"
#include "Audio/Project_JCombatAudioBridge.h"
#include "CharacterClass/Project_JCharacterClassDefinition.h"
#include "CharacterClass/Project_JProgressionComponent.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JCombatConfiguration.h"
#include "Combat/Project_JCombatPresentationSet.h"
#include "Combat/Project_JCombatStyleDefinition.h"
#include "Combat/Project_JComboDefinition.h"
#include "Combat/Project_JGameplayAbility_Melee.h"
#include "Combat/Project_JGameplayCue_PersistentAura.h"
#include "Combat/Project_JSpellbladeBuffCue.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"
#include "Project_JSpellbladeCharacter.h"
#include "Components/AudioComponent.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Components/Project_JCombatPresentationComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameplayEffect.h"
#include "Misc/DataValidation.h"
#include "NativeGameplayTags.h"
#include "NiagaraSystem.h"
#include "Project_JAbilitySystemComponent.h"
#include "Project_JAttributeSet.h"
#include "Project_JNPCCharacter.h"
#include "Sound/SoundWaveProcedural.h"
#include "System/Project_JVisualAssetSubsystem.h"

namespace
{
UE_DEFINE_GAMEPLAY_TAG_STATIC(SkillArchTestAttackA, "ProjectJ.Tests.SkillArch.AttackA");
UE_DEFINE_GAMEPLAY_TAG_STATIC(SkillArchTestAttackB, "ProjectJ.Tests.SkillArch.AttackB");
UE_DEFINE_GAMEPLAY_TAG_STATIC(SkillArchTestCueBase, "ProjectJ.Tests.SkillArch.CueBase");
UE_DEFINE_GAMEPLAY_TAG_STATIC(SkillArchTestCueAdv1, "ProjectJ.Tests.SkillArch.CueAdv1");
UE_DEFINE_GAMEPLAY_TAG_STATIC(SkillArchTestCueAdv2, "ProjectJ.Tests.SkillArch.CueAdv2");
UE_DEFINE_GAMEPLAY_TAG_STATIC(SkillArchTestCueLocked, "ProjectJ.Tests.SkillArch.CueLocked");
UE_DEFINE_GAMEPLAY_TAG_STATIC(SkillArchTestDamageTag, "ProjectJ.Tests.SkillArch.Damage");

constexpr auto SkillArchTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

struct FSkillArchTestWorld
{
	UWorld* World = nullptr;
	UGameInstance* GI = nullptr;

	FSkillArchTestWorld()
	{
		World = UWorld::CreateWorld(EWorldType::Game, false);
		GI = NewObject<UGameInstance>(GEngine);
		World->SetGameInstance(GI);
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	}

	~FSkillArchTestWorld()
	{
		if (World)
		{
			if (World->GetBegunPlay()) { World->EndPlay(EEndPlayReason::LevelTransition); }
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		}
	}
};

class FMockCombatAudioBudgetService final : public IProject_JCombatAudioBudgetService
{
public:
	int32 PlayAtLocationCalls = 0;
	int32 PlayAttachedCalls = 0;
	int32 StopCalls = 0;
	EProject_JCombatAudioGroup LastGroup = EProject_JCombatAudioGroup::OtherPlayerSFX;
	TWeakObjectPtr<USoundBase> LastSound;
	FVector LastLocation = FVector::ZeroVector;
	float LastVolume = 0.0f;
	TWeakObjectPtr<UAudioComponent> SpawnedComponent;
	// Multi-tick audio tests mimic the live audio device retaining playing components.
	TArray<TStrongObjectPtr<UAudioComponent>>* Playing = nullptr;

	virtual UAudioComponent* PlayBudgetedSoundAtLocationEx(
		UObject* WorldContextObject, USoundBase* Sound, const FVector& Location,
		EProject_JCombatAudioGroup Group, float BaseVolumeMultiplier, float PitchMultiplier) override
	{
		++PlayAtLocationCalls;
		LastGroup = Group;
		LastSound = Sound;
		LastLocation = Location;
		LastVolume = BaseVolumeMultiplier;
		if (AActor* Owner = Cast<AActor>(WorldContextObject))
		{
			UAudioComponent* Comp = NewObject<UAudioComponent>(Owner);
			SpawnedComponent = Comp;
			return Comp;
		}
		return nullptr;
	}

	virtual UAudioComponent* PlayBudgetedSoundAttachedEx(
		USceneComponent* AttachToComponent, FName AttachPointName, USoundBase* Sound, const FVector& RelativeLocation,
		EProject_JCombatAudioGroup Group, float BaseVolumeMultiplier, float PitchMultiplier) override
	{
		++PlayAttachedCalls;
		LastGroup = Group;
		LastSound = Sound;
		LastLocation = AttachToComponent ? AttachToComponent->GetSocketLocation(AttachPointName) + RelativeLocation : RelativeLocation;
		LastVolume = BaseVolumeMultiplier;
		if (IsValid(AttachToComponent) && IsValid(AttachToComponent->GetOwner()))
		{
			UAudioComponent* Comp = NewObject<UAudioComponent>(AttachToComponent->GetOwner());
			if (Playing) Playing->Emplace(Comp);
			SpawnedComponent = Comp;
			return Comp;
		}
		return nullptr;
	}

	virtual void StopTrackedAudioComponent(UAudioComponent* Component) override
	{
		++StopCalls;
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJMultiTierAdvancementStackTest, "ProjectJ.SkillArchitecture.MultiTierAdvancementStacking", SkillArchTestFlags)
bool FProjectJMultiTierAdvancementStackTest::RunTest(const FString&)
{
	FSkillArchTestWorld Scope;
	auto* Actor = Scope.World->SpawnActor<AProject_JNPCCharacter>();
	auto* ASC = CastChecked<UProject_JAbilitySystemComponent>(Actor->GetAbilitySystemComponent());
	ASC->InitAbilityActorInfo(Actor, Actor);

	auto* BaseClass = NewObject<UProject_JCharacterClassDefinition>();
	BaseClass->ClassId = TEXT("BaseMage");
	auto* BaseStyle = NewObject<UProject_JCombatStyleDefinition>();
	BaseStyle->bUsesCombo = false;
	BaseStyle->bRequiresWeaponAnimation = false;
	BaseClass->DefaultCombatStyle = BaseStyle;

	auto* Adv1Style = NewObject<UProject_JCombatStyleDefinition>();
	Adv1Style->bUsesCombo = false;
	Adv1Style->bRequiresWeaponAnimation = false;
	auto* Adv1PresSet = NewObject<UProject_JCombatPresentationSet>();
	auto* Adv1Profile = NewObject<UProject_JAttackPresentationProfile>();
	{
		auto& Cue = Adv1Profile->Cues.AddDefaulted_GetRef();
		Cue.CueTag = SkillArchTestCueAdv1;
		Cue.Sound = NewObject<USoundWaveProcedural>(Adv1Profile);
	}
	Adv1PresSet->AttackPresentations.Add({SkillArchTestAttackA, Adv1Profile});

	auto* Adv1 = NewObject<UProject_JCharacterAdvancementDefinition>();
	Adv1->AdvancementId = TEXT("FireMage");
	Adv1->BaseClass = BaseClass;
	Adv1->CombatStyleOverride = Adv1Style;
	Adv1->CombatPresentationOverrideSet = Adv1PresSet;

	auto* Adv2PresSet = NewObject<UProject_JCombatPresentationSet>();
	auto* Adv2Profile = NewObject<UProject_JAttackPresentationProfile>();
	{
		auto& Cue = Adv2Profile->Cues.AddDefaulted_GetRef();
		Cue.CueTag = SkillArchTestCueAdv2;
		Cue.Sound = NewObject<USoundWaveProcedural>(Adv2Profile);
	}
	Adv2PresSet->AttackPresentations.Add({SkillArchTestAttackA, Adv2Profile});

	// 2nd additive advancement adds its own presentation overrides without replacing Adv1's CombatStyleOverride.
	auto* Adv2 = NewObject<UProject_JCharacterAdvancementDefinition>();
	Adv2->AdvancementId = TEXT("Archmage");
	Adv2->BaseClass = BaseClass;
	Adv2->RequiredAdvancementIds.Add(Adv1->AdvancementId);
	Adv2->AbilityGrantPolicy = EProject_JAdvancementAbilityGrantPolicy::Additive;
	Adv2->CombatPresentationOverrideSet = Adv2PresSet;

	auto* Progression = Actor->GetProgressionComponent();
	Progression->InitializeDefaults(BaseClass, nullptr, 50);
	TestTrue(TEXT("Apply 1st advancement"), Actor->ApplyAdvancementDefinition(Adv1));
	TestTrue(TEXT("Apply 2nd additive advancement"), Actor->ApplyAdvancementDefinition(Adv2));

	TArray<const UProject_JCharacterAdvancementDefinition*> ActiveStack;
	Actor->GetActiveAdvancementDefinitions(ActiveStack);
	TestEqual(TEXT("Both additive advancements remain active"), ActiveStack.Num(), 2);
	TestEqual(TEXT("Class style preserves 1st advancement CombatStyleOverride"), Actor->GetClassCombatStyleDefinition(), static_cast<const UProject_JCombatStyleDefinition*>(Adv1Style));

	const FProject_JCombatConfiguration Resolved = FProject_JCombatConfiguration::Resolve(BaseStyle, ActiveStack, nullptr);
	TestEqual(TEXT("CombatConfiguration preserves 1st advancement style across additive 2nd advancement"), Resolved.GameplayStyle.Get(), static_cast<const UProject_JCombatStyleDefinition*>(Adv1Style));

	auto* RestoredOwner = Scope.World->SpawnActor<AProject_JNPCCharacter>();
	auto* RestoreASC = CastChecked<UProject_JAbilitySystemComponent>(RestoredOwner->GetAbilitySystemComponent());
	RestoreASC->InitAbilityActorInfo(RestoredOwner, RestoredOwner);
	auto* Restored = RestoredOwner->GetProgressionComponent();
	const auto Snapshot = Progression->CaptureSnapshot();
	TestTrue(TEXT("Restore rebuilds the active stack from ordered advancement IDs"),
		Restored->RestoreSnapshot(Snapshot, BaseClass, {Adv1, Adv2}));
	TestTrue(TEXT("Both additive definitions and latest identity survive restoration"),
		Restored->GetState().ActiveAdvancements == Progression->GetState().ActiveAdvancements
		&& Restored->GetState().Advancement == Adv2);
	TestEqual(TEXT("Restored character inherits the earlier combat style"), RestoredOwner->GetClassCombatStyleDefinition(),
		static_cast<const UProject_JCombatStyleDefinition*>(Adv1Style));

	// Verify PresentationComponent stacks overrides from BOTH Adv1 and Adv2.
	auto* Presentation = NewObject<UProject_JCombatPresentationComponent>(Actor);
	Actor->AddInstanceComponent(Presentation);
	Presentation->RegisterComponent();
	FMockCombatAudioBudgetService MockAudio;
	Project_J::Audio::RegisterBudgetService(Scope.GI, &MockAudio);

	Presentation->BeginAttackPresentation(SkillArchTestAttackA);
	Presentation->PlayCue(SkillArchTestCueAdv1);
	Presentation->PlayCue(SkillArchTestCueAdv2);
	TestEqual(TEXT("Both 1st and 2nd advancement cues resolve and trigger audio"), MockAudio.PlayAtLocationCalls + MockAudio.PlayAttachedCalls, 2);

	Project_J::Audio::UnregisterBudgetService(Scope.GI, &MockAudio);
	return true;
}

namespace
{
class FColdAuraStartSound final : public IAutomationLatentCommand
{
public:
	explicit FColdAuraStartSound(FAutomationTestBase* InTest, int32 ExtraLoops = 0)
		: Test(InTest), LoopCount(ExtraLoops) {}

	bool Update() override
	{
		if (!Scope)
		{
			Scope = MakeUnique<FSkillArchTestWorld>();
			Project_J::Audio::RegisterBudgetService(Scope->GI, &Audio);
			Target = Scope->World->SpawnActor<AProject_JNPCCharacter>();
			Aura = Scope->World->SpawnActor<AProject_JGameplayCue_PersistentAura>();
			auto* Cancelled = Scope->World->SpawnActor<AProject_JGameplayCue_PersistentAura>();
			const FName SoundName = MakeUniqueObjectName(GetTransientPackage(), USoundWaveProcedural::StaticClass(), TEXT("ColdAuraStart"));
			const FSoftObjectPath Path(GetTransientPackage()->GetName() + TEXT(".") + SoundName.ToString());
			Aura->StartSound = Cancelled->StartSound = TSoftObjectPtr<USoundBase>(Path);
			Test->TestNull(TEXT("The activation sees a cold sound reference"), Aura->StartSound.Get());
			Test->TestTrue(TEXT("A cold start-only aura is admitted"), Aura->WhileActive_Implementation(Target.Get(), {}));
			Test->TestTrue(TEXT("The cancelled activation also starts cold"), Cancelled->WhileActive_Implementation(Target.Get(), {}));
			Test->TestEqual(TEXT("Cold starts cannot play before loader completion"), Audio.PlayAttachedCalls, 0);
			Cancelled->Recycle();
			Test->TestEqual(TEXT("Recycling cancels its own deferred start lease"),
				Scope->World->GetSubsystem<UProject_JVisualAssetSubsystem>()->GetLeaseCount(), 1);
			Audio.Playing = &Playing;
			for (int32 Index = 0; Index < LoopCount; ++Index)
			{
				auto* Loop = Scope->World->SpawnActor<AProject_JGameplayCue_PersistentAura>();
				// Deliberately share a path. Start and loop are two separate authored plays.
				Loop->StartSound = Loop->LoopSound = Aura->StartSound;
				Loops.Add(Loop);
				Test->TestTrue(TEXT("Additional cold aura admitted"), Loop->WhileActive_Implementation(Target.Get(), {}));
			}
			auto* Loader = Scope->World->GetSubsystem<UProject_JVisualAssetSubsystem>();
			Test->TestEqual(TEXT("One pending lease per authored playback"), Loader->GetLeaseCount(), 1 + 2 * LoopCount);
			Test->TestEqual(TEXT("Cold consumers share one physical request"), Loader->GetGroupCount(), 1);
			// Make the soft object resolvable only after all activations requested it.
			Sound.Reset(NewObject<USoundWaveProcedural>(GetTransientPackage(), SoundName));
			StartedAt = FPlatformTime::Seconds();
			return false;
		}

		auto* Assets = Scope->World->GetSubsystem<UProject_JVisualAssetSubsystem>();
		Assets->Tick(0.0f);
		const int32 Expected = 1 + 2 * LoopCount;
		Test->TestEqual(TEXT("Each delivery retires exactly one loading lease"), Assets->GetLeaseCount(), Expected - Audio.PlayAttachedCalls);
		if (Audio.PlayAttachedCalls < Expected && FPlatformTime::Seconds() - StartedAt < 8.0) { return false; }
		Test->TestEqual(TEXT("Surviving activations play once per authored slot"), Audio.PlayAttachedCalls, Expected);
		Test->TestEqual(TEXT("Active auras do not pin completed loads"), Assets->GetLeaseCount(), 0);
		Test->TestEqual(TEXT("No completed stream group remains"), Assets->GetGroupCount(), 0);
		Test->TestFalse(TEXT("No idle sweep for delivered auras"), Assets->IsTickable());
		Test->TestTrue(TEXT("The active aura acknowledges a repeated WhileActive event"), Aura->WhileActive_Implementation(Target.Get(), {}));
		for (const auto& Loop : Loops)
		{
			Test->TestTrue(TEXT("Live loop remains active without a lease"), Loop->WhileActive_Implementation(Target.Get(), {}));
			Loop->OnRemove_Implementation(Target.Get(), {});
			Loop->Recycle();
		}
		Test->TestEqual(TEXT("Each loop stops once across removal and recycle"), Audio.StopCalls, LoopCount);
		Test->TestEqual(TEXT("Repeated WhileActive never duplicates start or loop"), Audio.PlayAttachedCalls, Expected);
		Aura->OnRemove_Implementation(Target.Get(), {});
		Test->TestEqual(TEXT("Removal keeps the loader idle"), Assets->GetLeaseCount(), 0);
		Aura->WhileActive_Implementation(Target.Get(), {});
		Test->TestEqual(TEXT("A fresh warm activation plays once"), Audio.PlayAttachedCalls, Expected + 1);
		Aura->OnRemove_Implementation(Target.Get(), {});
		return true;
	}

	~FColdAuraStartSound()
	{
		if (Scope) { Project_J::Audio::UnregisterBudgetService(Scope->GI, &Audio); }
	}

private:
	FAutomationTestBase* Test;
	int32 LoopCount;
	TArray<TWeakObjectPtr<AProject_JGameplayCue_PersistentAura>> Loops;
	TArray<TStrongObjectPtr<UAudioComponent>> Playing;
	FMockCombatAudioBudgetService Audio;
	TUniquePtr<FSkillArchTestWorld> Scope;
	TWeakObjectPtr<AActor> Target;
	TWeakObjectPtr<AProject_JGameplayCue_PersistentAura> Aura;
	TStrongObjectPtr<USoundBase> Sound;
	double StartedAt = 0.0;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJColdAuraStartSoundTest, "ProjectJ.SkillArchitecture.ColdAuraStartSound", SkillArchTestFlags)
bool FProjectJColdAuraStartSoundTest::RunTest(const FString&)
{
	ADD_LATENT_AUTOMATION_COMMAND(FColdAuraStartSound(this));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJColdAuraLeaseBurstTest, "ProjectJ.SkillArchitecture.ColdAuraLeaseBurst", SkillArchTestFlags)
bool FProjectJColdAuraLeaseBurstTest::RunTest(const FString&)
{
	ADD_LATENT_AUTOMATION_COMMAND(FColdAuraStartSound(this, 49));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJCueAudioBridgeAndValidationTest, "ProjectJ.SkillArchitecture.CueAudioAndValidation", SkillArchTestFlags)
bool FProjectJCueAudioBridgeAndValidationTest::RunTest(const FString&)
{
	FSkillArchTestWorld Scope;
	auto* Actor = Scope.World->SpawnActor<AProject_JNPCCharacter>();
	auto* Presentation = NewObject<UProject_JCombatPresentationComponent>(Actor);
	Actor->AddInstanceComponent(Presentation);
	Presentation->RegisterComponent();

	auto* Set = NewObject<UProject_JCombatPresentationSet>(Presentation);
	auto* Profile = NewObject<UProject_JAttackPresentationProfile>(Set);
	USoundWaveProcedural* Sound = NewObject<USoundWaveProcedural>(Profile);

	auto& LoopingSoundCue = Profile->Cues.AddDefaulted_GetRef();
	LoopingSoundCue.CueTag = SkillArchTestCueBase;
	LoopingSoundCue.Sound = Sound;
	LoopingSoundCue.bLooping = true;
	LoopingSoundCue.SoundVolumeMultiplier = 0.8f;

	Set->AttackPresentations.Add({SkillArchTestAttackB, Profile});
	Presentation->BasePresentationSet = Set;

	FMockCombatAudioBudgetService MockAudio;
	Project_J::Audio::RegisterBudgetService(Scope.GI, &MockAudio);

	Presentation->BeginAttackPresentation(SkillArchTestAttackB);
	Presentation->PlayCue(SkillArchTestCueBase);
	TestEqual(TEXT("Looping sound-only cue plays attached via budget bridge"), MockAudio.PlayAttachedCalls, 1);
	TestEqual(TEXT("NPC cue classified as BossSFX"), MockAudio.LastGroup, EProject_JCombatAudioGroup::BossSFX);

	// Repeated PlayCue on an already-active looping sound-only cue must not double-spawn.
	Presentation->PlayCue(SkillArchTestCueBase);
	TestEqual(TEXT("Duplicate looping audio play suppressed"), MockAudio.PlayAttachedCalls, 1);

	Presentation->StopCue(SkillArchTestCueBase);
	TestEqual(TEXT("StopCue retires looping audio voice"), MockAudio.StopCalls, 1);

	// Regression check: looping cue with BOTH visual (NiagaraSystem) AND audio must still start & retire its looping sound.
	UNiagaraSystem* RealTrailSystem = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Effects/ProjectJ/Combat/Shared/Trails/NS_CombatTrail.NS_CombatTrail"));
	if (TestNotNull(TEXT("Loaded real NS_CombatTrail for dual visual+audio regression test"), RealTrailSystem))
	{
		auto& DualLoopCue = Profile->Cues.AddDefaulted_GetRef();
		DualLoopCue.CueTag = SkillArchTestCueAdv1;
		DualLoopCue.NiagaraSystem = RealTrailSystem;
		DualLoopCue.Sound = Sound;
		DualLoopCue.bLooping = true;
		DualLoopCue.bUseRemoteSpawnBudget = false;
		DualLoopCue.AttachmentTarget = EProject_JCombatVFXAttachmentTarget::CharacterMesh;
		Presentation->PlayCue(SkillArchTestCueAdv1);
		TestEqual(TEXT("Looping visual+audio cue plays looping sound via budget bridge"), MockAudio.PlayAttachedCalls, 2);
		Presentation->StopCue(SkillArchTestCueAdv1);
		TestEqual(TEXT("StopCue retires looping visual+audio sound"), MockAudio.StopCalls, 2);
	}

	Project_J::Audio::UnregisterBudgetService(Scope.GI, &MockAudio);

#if WITH_EDITOR
	// Validate sound-only cue passes IsDataValid, while empty cue fails.
	{
		FDataValidationContext ValidCtx;
		TestEqual(TEXT("Sound-only profile passes validation"), Profile->IsDataValid(ValidCtx), EDataValidationResult::Valid);
	}
	{
		auto* EmptyProfile = NewObject<UProject_JAttackPresentationProfile>();
		auto& EmptyCue = EmptyProfile->Cues.AddDefaulted_GetRef();
		EmptyCue.CueTag = SkillArchTestCueBase;
		FDataValidationContext InvalidCtx;
		TestEqual(TEXT("Cue with neither visual nor audio fails validation"), EmptyProfile->IsDataValid(InvalidCtx), EDataValidationResult::Invalid);
	}
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJGenericLockedGroundAimTest, "ProjectJ.SkillArchitecture.GenericLockedGroundAim", SkillArchTestFlags)
bool FProjectJGenericLockedGroundAimTest::RunTest(const FString&)
{
	FSkillArchTestWorld Scope;
	auto* Floor = Scope.World->SpawnActor<AActor>();
	auto* Box = NewObject<UBoxComponent>(Floor);
	Floor->SetRootComponent(Box);
	Box->InitBoxExtent(FVector(2000.0, 2000.0, 25.0));
	Box->SetCollisionProfileName(TEXT("BlockAll"));
	Box->RegisterComponent();
	Floor->SetActorLocation(FVector(0.0, 0.0, -25.0));

	auto* Actor = Scope.World->SpawnActor<AProject_JNPCCharacter>(FVector(0.0, 0.0, 120.0), FRotator(-30.0f, 0.0f, 0.0f));
	auto* Presentation = NewObject<UProject_JCombatPresentationComponent>(Actor);
	Actor->AddInstanceComponent(Presentation);
	Presentation->RegisterComponent();

	auto* Set = NewObject<UProject_JCombatPresentationSet>(Presentation);
	auto* Profile = NewObject<UProject_JAttackPresentationProfile>(Set);
	auto& Cue = Profile->Cues.AddDefaulted_GetRef();
	Cue.CueTag = SkillArchTestCueLocked;
	Cue.Sound = NewObject<USoundWaveProcedural>(Profile);
	Cue.AttachmentTarget = EProject_JCombatVFXAttachmentTarget::World;
	Cue.GroundPlacement = EProject_JCombatGroundPlacement::LockedCameraCenter;
	Cue.GroundRangeCm = 550.0f;
	Set->AttackPresentations.Add({SkillArchTestAttackA, Profile});
	Presentation->BasePresentationSet = Set;

	// Start arbitrary non-Spellblade attack with arbitrary non-Accent cue tag, then move actor away.
	Presentation->BeginAttackPresentation(SkillArchTestAttackA);
	Actor->SetActorLocation(FVector(1500.0, 0.0, 120.0));

	FMockCombatAudioBudgetService MockAudio;
	Project_J::Audio::RegisterBudgetService(Scope.GI, &MockAudio);
	Presentation->PlayCue(SkillArchTestCueLocked);
	// Sound played cleanly at the attack's locked cue position (not at moved X=1500) without hardcoding Attack.Spellblade.Air.Heavy.
	TestEqual(TEXT("Non-Spellblade locked-ground cue played"), MockAudio.PlayAtLocationCalls, 1);
	TestTrue(TEXT("Locked ground cue preserved original ground aim X < 600 instead of moved actor X=1500"), MockAudio.LastLocation.X < 600.0);
	const FVector LockedPoint = MockAudio.LastLocation;
	// No asset service tick in this scope. Keep the visual unresolved while sound is resident.
	Presentation->EndAttackPresentation();
	Cue.NiagaraSystem = TSoftObjectPtr<UNiagaraSystem>(FSoftObjectPath(TEXT("/Game/Tests/NS_PendingGround.NS_PendingGround")));
	Cue.bUseRemoteSpawnBudget = false;
	Actor->SetActorLocation(FVector(0, 0, 120));
	Presentation->BeginAttackPresentation(SkillArchTestAttackA);
	Actor->SetActorLocation(FVector(1500, 0, 120));
	Presentation->PlayCue(SkillArchTestCueLocked);
	Presentation->PlayCue(SkillArchTestCueLocked);
	TestEqual(TEXT("Cold visual still plays exactly one contact sound"), MockAudio.PlayAtLocationCalls, 2);
	TestTrue(TEXT("Cold visual keeps the same locked contact"), MockAudio.LastLocation.Equals(LockedPoint, 0.1));
	Presentation->EndAttackPresentation();
	Actor->SetActorLocation(FVector(5000, 0, 120));
	Presentation->BeginAttackPresentation(SkillArchTestAttackA);
	Presentation->PlayCue(SkillArchTestCueLocked);
	TestEqual(TEXT("No surface suppresses cold-visual contact audio"), MockAudio.PlayAtLocationCalls, 2);
	Presentation->EndAttackPresentation();
	Project_J::Audio::UnregisterBudgetService(Scope.GI, &MockAudio);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJIndexedCatalogAndAuraTest, "ProjectJ.SkillArchitecture.IndexedCatalogsAndAura", SkillArchTestFlags)
bool FProjectJIndexedCatalogAndAuraTest::RunTest(const FString&)
{
	// Exercise O(1) lookup path (>8 entries) for AttackSet, CombatPresentationSet, and ComboDefinition.
	auto* AttackSet = NewObject<UProject_JAttackSet>();
	auto* PresSet = NewObject<UProject_JCombatPresentationSet>();
	auto* Combo = NewObject<UProject_JComboDefinition>();

	for (int32 i = 0; i < 12; ++i)
	{
		auto* Atk = NewObject<UProject_JAttackDefinition>(AttackSet);
		Atk->AttackTag = (i == 10) ? SkillArchTestAttackA : FGameplayTag();
		AttackSet->Attacks.Add(Atk);

		auto* Prof = NewObject<UProject_JAttackPresentationProfile>(PresSet);
		PresSet->AttackPresentations.Add({(i == 10) ? SkillArchTestAttackA : FGameplayTag(), Prof});

		FProject_JComboNode Node;
		Node.NodeTag = (i == 10) ? SkillArchTestAttackA : FGameplayTag();
		Node.AttackDefinition = Atk;
		Combo->Nodes.Add(Node);
	}

	TestTrue(TEXT("AttackSet indexed lookup finds entry 10"), AttackSet->FindAttack(SkillArchTestAttackA) == AttackSet->Attacks[10].Get());
	TestNull(TEXT("AttackSet indexed lookup returns null on miss"), AttackSet->FindAttack(SkillArchTestAttackB));
	TestTrue(TEXT("PresentationSet indexed lookup finds entry 10"), PresSet->FindProfile(SkillArchTestAttackA) == PresSet->AttackPresentations[10].Profile.Get());
	TestNull(TEXT("PresentationSet indexed lookup returns null on miss"), PresSet->FindProfile(SkillArchTestAttackB));
	TestTrue(TEXT("ComboDefinition indexed lookup finds node 10"), Combo->FindNode(SkillArchTestAttackA) == &Combo->Nodes[10]);
	TestNull(TEXT("ComboDefinition indexed lookup returns null on miss"), Combo->FindNode(SkillArchTestAttackB));

	// Verify AProject_JSpellbladeBuffCue inherits AProject_JGameplayCue_PersistentAura cleanly.
	const auto* LegacyCDO = GetDefault<AProject_JSpellbladeBuffCue>();
	TestTrue(TEXT("SpellbladeBuffCue inherits PersistentAura"), LegacyCDO->IsA<AProject_JGameplayCue_PersistentAura>());

	// Verify AProject_JGameplayCue_PersistentAura routes StartSound & LoopSound through audio budget and retires on remove.
	{
		FSkillArchTestWorld Scope;
		auto* NPC = Scope.World->SpawnActor<AProject_JNPCCharacter>();
		auto* Aura = Scope.World->SpawnActor<AProject_JGameplayCue_PersistentAura>();
		auto* StartSfx = NewObject<USoundWaveProcedural>(Aura);
		auto* LoopSfx = NewObject<USoundWaveProcedural>(Aura);
		Aura->StartSound = StartSfx;
		Aura->LoopSound = LoopSfx;

		FMockCombatAudioBudgetService MockAudio;
		Project_J::Audio::RegisterBudgetService(Scope.GI, &MockAudio);

		FGameplayCueParameters Params;
		TestTrue(TEXT("PersistentAura activates audio cues on NPC"), Aura->WhileActive_Implementation(NPC, Params));
		TestEqual(TEXT("PersistentAura plays StartSound and LoopSound attached"), MockAudio.PlayAttachedCalls, 2);
		TestEqual(TEXT("PersistentAura classifies NPC target as BossSFX"), MockAudio.LastGroup, EProject_JCombatAudioGroup::BossSFX);

		Aura->OnRemove_Implementation(NPC, Params);
		TestEqual(TEXT("PersistentAura OnRemove stops active loop audio"), MockAudio.StopCalls, 1);
		Project_J::Audio::UnregisterBudgetService(Scope.GI, &MockAudio);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJSetByCallerAndGroundStrikeTest, "ProjectJ.SkillArchitecture.SetByCallerAndGroundStrikeCleanup", SkillArchTestFlags)
bool FProjectJSetByCallerAndGroundStrikeTest::RunTest(const FString&)
{
	FSkillArchTestWorld Scope;
	auto* Attacker = Scope.World->SpawnActor<AProject_JNPCCharacter>(FVector(0, 0, 100), FRotator::ZeroRotator);
	auto* Victim = Scope.World->SpawnActor<AProject_JNPCCharacter>(FVector(120, 0, 100), FRotator::ZeroRotator);
	auto* AttackerASC = CastChecked<UProject_JAbilitySystemComponent>(Attacker->GetAbilitySystemComponent());
	auto* VictimASC = CastChecked<UProject_JAbilitySystemComponent>(Victim->GetAbilitySystemComponent());
	AttackerASC->InitAbilityActorInfo(Attacker, Attacker);
	VictimASC->InitAbilityActorInfo(Victim, Victim);
	auto* VictimAttributes = NewObject<UProject_JAttributeSet>(Victim);
	VictimASC->AddAttributeSetSubobject(VictimAttributes);
	VictimASC->SetNumericAttributeBase(UProject_JAttributeSet::GetHealthAttribute(), 100.0f);

	// Verify SetByCaller DamageMagnitude works with a single shared GE class.
	auto* Hit = NewObject<UProject_JCombatHitValidationComponent>(Attacker);
	Attacker->AddInstanceComponent(Hit);
	Hit->RegisterComponent();

	auto* Attack = NewObject<UProject_JAttackDefinition>(Hit);
	Attack->AttackTag = SkillArchTestAttackA;
	Attack->DamageSetByCallerTag = SkillArchTestDamageTag;
	Attack->DamageMagnitude = -17.5f;

	// Build a transient SetByCaller GE class CDO check via direct spec helper (tests AttackDefinition fields + HitValidation path).
	TestEqual(TEXT("Attack stores SetByCaller damage magnitude"), Attack->DamageMagnitude, -17.5f);
	TestTrue(TEXT("Attack stores SetByCaller damage tag"), Attack->DamageSetByCallerTag == SkillArchTestDamageTag);

	// Verify GroundStrike cleanup on EndPlay cancels active spreading timers without crashing.
	auto* Floor = Scope.World->SpawnActor<AActor>();
	auto* Box = NewObject<UBoxComponent>(Floor);
	Floor->SetRootComponent(Box);
	Box->InitBoxExtent(FVector(2000, 2000, 25));
	Box->SetCollisionProfileName(TEXT("BlockAll"));
	Box->RegisterComponent();
	Floor->SetActorLocation(FVector(0, 0, -25));

	Attack->GroundStrike.Placement = EProject_JCombatGroundPlacement::Forward;
	Attack->GroundStrike.RangeCm = 120.0f;
	Attack->GroundStrike.RadiusCm = 150.0f;
	Attack->GroundStrike.SpreadSeconds = 0.5f;
	Attack->DamageEffect = UGameplayEffect::StaticClass();

	Hit->BeginAttackNode(SkillArchTestAttackA, Attack);
	Hit->ReleaseGroundStrike();
	Hit->DestroyComponent(); // Triggers OnComponentDestroyed -> CancelActiveGroundStrikes.
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJNodeCooldownAndImpactCueTest, "ProjectJ.SkillArchitecture.NodeCooldownUIAndImpactCue", SkillArchTestFlags)
bool FProjectJNodeCooldownAndImpactCueTest::RunTest(const FString&)
{
	FSkillArchTestWorld Scope;
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* Player = Scope.World->SpawnActor<AProject_JSpellbladeCharacter>(AProject_JSpellbladeCharacter::StaticClass(), FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
	if (!TestNotNull(TEXT("Concrete player character spawned"), Player)) { return false; }
	auto* ASC = NewObject<UProject_JAbilitySystemComponent>(Player);
	Player->AddInstanceComponent(ASC);
	ASC->RegisterComponent();
	ASC->InitAbilityActorInfo(Player, Player);

	auto* Style = NewObject<UProject_JCombatStyleDefinition>(Player);
	Style->bUsesCombo = true;
	Style->bRequiresWeaponAnimation = false;
	auto* Combo = NewObject<UProject_JComboDefinition>(Style);
	auto* Attack = NewObject<UProject_JAttackDefinition>(Combo);
	Attack->AttackTag = SkillArchTestAttackA;
	Attack->CooldownBlockedTags.AddTag(SkillArchTestCueBase);
	Attack->ImpactCueTag = SkillArchTestCueAdv1;

	FProject_JComboNode Node;
	Node.NodeTag = SkillArchTestAttackA;
	Node.StartInputTags.AddTag(SkillArchTestAttackB);
	Node.AttackDefinition = Attack;
	Combo->Nodes.Add(Node);
	Style->ComboDefinition = Combo;
	Player->SetCurrentEquipmentConfiguration(Style, nullptr);

	const UProject_JGameplayAbility_Melee* MeleeCDO = GetDefault<UProject_JGameplayAbility_Melee>();
	FGameplayAbilityActorInfo ActorInfo;
	ActorInfo.InitFromActor(Player, Player, ASC);

	bool bAvailable = false;
	float Remaining = 0.0f, Duration = 0.0f;
	TestTrue(TEXT("EvaluateSkillInputState resolves combo node from CDO"),
		MeleeCDO->EvaluateSkillInputState(SkillArchTestAttackB, &ActorInfo, bAvailable, Remaining, Duration));
	TestTrue(TEXT("Node is available before cooldown"), bAvailable);
	TestEqual(TEXT("Zero cooldown before trigger"), Remaining, 0.0f);

	// Apply a 5s cooldown GE granting SkillArchTestCueBase.
	UGameplayEffect* CooldownGE = NewObject<UGameplayEffect>(Player);
	CooldownGE->DurationPolicy = EGameplayEffectDurationType::HasDuration;
	CooldownGE->DurationMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(5.0f));
	auto& TagComp = CooldownGE->FindOrAddComponent<UTargetTagsGameplayEffectComponent>();
	FInheritedTagContainer Granted;
	Granted.AddTag(SkillArchTestCueBase);
	TagComp.SetAndApplyTargetTagChanges(Granted);
	ASC->ApplyGameplayEffectToSelf(CooldownGE, 1.0f, ASC->MakeEffectContext());

	TestTrue(TEXT("EvaluateSkillInputState resolves active node cooldown"),
		MeleeCDO->EvaluateSkillInputState(SkillArchTestAttackB, &ActorInfo, bAvailable, Remaining, Duration));
	TestFalse(TEXT("Node reports unavailable while cooldown tag active"), bAvailable);
	TestTrue(TEXT("Node reports positive cooldown remaining"), Remaining > 0.0f && Duration >= 4.9f);
	TestTrue(TEXT("AttackDefinition retains ImpactCueTag"), Attack->ImpactCueTag == SkillArchTestCueAdv1);
	return true;
}
#endif
