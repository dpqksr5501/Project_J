#include "Misc/AutomationTest.h"
#include "GameFramework/Character.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/ScopedCVar.h"
#include "Tests/Project_JInternalTestReceiver.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JAnimNotifyState_MeleeHit.h"
#include "System/Project_JCharacterAnimationBudgetSubsystem.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Components/Project_JAnimationUpdateCoordinatorComponent.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Components/Project_JCombatIntroComponent.h"
#include "Components/Project_JCombatPresentationComponent.h"
#include "UI/Project_JCharacterUIBindingComponent.h"
#include "UI/Project_JCharacterViewModel.h"
#include "Project_JAbilitySystemComponent.h"
#include "Project_JAttributeSet.h"
#include "Project_JGameplayTags.h"
#include "Project_JNPCCharacter.h"
#include "Project_JPlayerCharacter.h"
#include "Project_JSpellbladeCharacter.h"
#include "Project_JLocomotionAnimStateComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/WorldSettings.h"
#include <limits>

namespace
{
struct FComponentOwnershipWorld
{
	UWorld* World;
	explicit FComponentOwnershipWorld(EWorldType::Type Type = EWorldType::Game, EWorldType::Type ContextType = EWorldType::None)
	{
		World = UWorld::CreateWorld(Type, false);
		GEngine->CreateNewWorldContext(ContextType == EWorldType::None ? Type : ContextType).SetCurrentWorld(World);
	}
	void BeginPlay()
	{
		World->InitializeActorsForPlay(FURL());
		World->GetWorldSettings()->NotifyBeginPlay();
	}
	~FComponentOwnershipWorld()
	{
		if (World->GetBegunPlay()) { World->EndPlay(EEndPlayReason::LevelTransition); }
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	}
};
constexpr auto ComponentFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJAnimationDemandCompositionTest, "ProjectJ.Components.AnimationDemandComposition", ComponentFlags)
bool FProjectJAnimationDemandCompositionTest::RunTest(const FString&)
{
	FComponentOwnershipWorld Scope;
	auto* Owner = Scope.World->SpawnActor<AProject_JNPCCharacter>();
	Owner->SwapRoles();
	auto* Mesh = CastChecked<UProject_JBudgetedSkeletalMeshComponent>(Owner->GetMesh());
	auto* MeshAsset = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple"));
	if (!TestNotNull(TEXT("Budget fixture mesh"), MeshAsset)) { return false; }
	Mesh->SetSkeletalMesh(MeshAsset);
	Mesh->SetAnimInstanceClass(UAnimInstance::StaticClass());
	Scope.BeginPlay();
	auto* Budget = Scope.World->GetSubsystem<UProject_JCharacterAnimationBudgetSubsystem>();
	if (!TestNotNull(TEXT("World budget service"), Budget)) { return false; }
	Budget->SetEnabledOverride(true);
	TestTrue(TEXT("Fixture begins under actual ABA ownership"), Mesh->IsManagedByBudget());
	auto* Urgent = NewObject<UProject_JAnimationUpdateCoordinatorComponent>(Owner); Urgent->RegisterComponent();
	auto* Hit = NewObject<UProject_JCombatHitValidationComponent>(Owner); Hit->RegisterComponent();
	auto* SecondHit = NewObject<UProject_JCombatHitValidationComponent>(Owner); SecondHit->RegisterComponent();
	auto* Attack = NewObject<UProject_JAttackDefinition>(Owner);
	const auto Tag = FProject_JGameplayTags::Get().InputTag_Weapon_LMB;
	const auto Reset = [&]
	{
		Mesh->bEnableUpdateRateOptimizations = true;
		Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
		Mesh->bSuppressNotifyEventDispatch = true;
	};
	Reset();
	// Restore the authored baseline through ABA before exercising request overlap.
	Budget->SetEnabledOverride(false);
	Reset();
	Budget->SetEnabledOverride(true);
	Urgent->RequestUrgentRemoteAnimationUpdate(0.5f);
	TestFalse(TEXT("Urgent request immediately exits ABA"), Mesh->IsManagedByBudget());
	TestFalse(TEXT("Urgent presentation prevents ABA ownership too"), Mesh->CanUseBudget());
	Hit->BeginAttackNode(Tag, Attack);
	SecondHit->BeginAttackNode(Tag, Attack);
	Urgent->DestroyComponent();
	TestFalse(TEXT("Urgent teardown cannot release attack URO demand"), Mesh->bEnableUpdateRateOptimizations);
	Hit->EndAttack();
	TestTrue(TEXT("Another attack still protects pose"), Mesh->IsCombatCritical());
	SecondHit->EndAttack();
	TestTrue(TEXT("Last caller restores original URO"), Mesh->bEnableUpdateRateOptimizations);
	TestTrue(TEXT("Last gameplay caller restores notify policy"), Mesh->bSuppressNotifyEventDispatch);
	TestTrue(TEXT("Last gameplay caller restores visibility"), Mesh->VisibilityBasedAnimTickOption == EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered);
	Budget->Refresh();
	TestTrue(TEXT("Last release permits ABA reentry"), Mesh->IsManagedByBudget());
	Budget->SetEnabledOverride(false);

	Reset();
	Hit->BeginAttackNode(Tag, Attack);
	Urgent = NewObject<UProject_JAnimationUpdateCoordinatorComponent>(Owner); Urgent->RegisterComponent();
	Urgent->RequestUrgentRemoteAnimationUpdate(0.5f);
	Hit->EndAttack();
	TestFalse(TEXT("Attack end cannot release urgent URO demand"), Mesh->bEnableUpdateRateOptimizations);
	TestFalse(TEXT("Urgent window alone is not a gameplay pose"), Mesh->IsCombatCritical());
	TestTrue(TEXT("Pose-only settings restore while urgency remains"), Mesh->bSuppressNotifyEventDispatch);
	Urgent->DestroyComponent();
	TestTrue(TEXT("Reverse release order also restores the baseline"), Mesh->bEnableUpdateRateOptimizations);
	Mesh->bEnableUpdateRateOptimizations = false;
	Hit->BeginAttackNode(Tag, Attack); Hit->DestroyComponent();
	TestFalse(TEXT("Originally disabled URO remains disabled"), Mesh->bEnableUpdateRateOptimizations);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJMontageBudgetDrainTest, "ProjectJ.RuntimeOwnership.MontageBlendOutDrainsBeforeBudget", ComponentFlags)
bool FProjectJMontageBudgetDrainTest::RunTest(const FString&)
{
	FComponentOwnershipWorld Scope;
	auto* Owner = Scope.World->SpawnActor<AProject_JNPCCharacter>();
	auto* Mesh = CastChecked<UProject_JBudgetedSkeletalMeshComponent>(Owner->GetMesh());
	auto* MeshAsset = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple"));
	auto* Montage = LoadObject<UAnimMontage>(nullptr, TEXT("/Game/Anim_Assets/Great_Sword/Animations/Sword/Montage/AM_Greatsword_UnEquip.AM_Greatsword_UnEquip"));
	if (!TestNotNull(TEXT("Fixture mesh"), MeshAsset) || !TestNotNull(TEXT("Fixture montage"), Montage)) { return false; }
	Mesh->SetSkeletalMesh(MeshAsset);
	Mesh->SetAnimInstanceClass(UAnimInstance::StaticClass());
	Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	Mesh->SetComponentTickEnabled(true);
	Scope.BeginPlay();
	auto* Budget = Scope.World->GetSubsystem<UProject_JCharacterAnimationBudgetSubsystem>();
	Budget->SetEnabledOverride(true);
	TestTrue(TEXT("Idle mesh starts under ABA"), Mesh->IsManagedByBudget());
	auto* Anim = Mesh->GetAnimInstance();
	TestTrue(TEXT("Real montage starts"), Anim->Montage_Play(Montage) > 0.0f);
	TestFalse(TEXT("Montage start exits ABA"), Mesh->IsManagedByBudget());
	Anim->Montage_Stop(0.2f, Montage);
	TestFalse(TEXT("Stopped montage is no longer active"), Anim->Montage_IsPlaying(nullptr));
	TestTrue(TEXT("Blend-out instance remains pending"), Anim->IsAnyMontagePlaying());
	Budget->Refresh();
	TestFalse(TEXT("Pending blend-out cannot reenter ABA"), Mesh->IsManagedByBudget());
	TestTrue(TEXT("Pending end callbacks retain normal ticking"), Mesh->IsComponentTickEnabled());
	TestTrue(TEXT("Pending end callbacks retain offscreen pose updates"),
		Mesh->VisibilityBasedAnimTickOption == EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones);
	for (int32 Tick = 0; Tick < 20 && Anim->IsAnyMontagePlaying(); ++Tick)
	{
		Scope.World->Tick(LEVELTICK_All, 0.05f);
	}
	TestFalse(TEXT("Animation ticks drain the stopped instance"), Anim->IsAnyMontagePlaying());
	Budget->Refresh();
	TestTrue(TEXT("Drained mesh returns to ABA"), Mesh->IsManagedByBudget());
	Budget->SetEnabledOverride(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJUIDemandTest, "ProjectJ.Components.UIDemand", ComponentFlags)
bool FProjectJUIDemandTest::RunTest(const FString&)
{
	FComponentOwnershipWorld Scope;
	auto* Owner = Scope.World->SpawnActor<ACharacter>();
	auto* Binding = NewObject<UProject_JCharacterUIBindingComponent>(Owner); Binding->RegisterComponent();
	auto* ASC = NewObject<UProject_JAbilitySystemComponent>(Owner); ASC->RegisterComponent();
	auto* Attributes = NewObject<UProject_JAttributeSet>(Owner); ASC->AddAttributeSetSubobject(Attributes);
	Attributes->InitHealth(75); Attributes->InitMaxHealth(100);
	Binding->InitializeFromAttributes(ASC, Attributes, 3);
	TestNull(TEXT("An unobserved remote has no ViewModel"), Binding->PeekCharacterViewModel());
	auto* PanelA = NewObject<UProject_JInternalTestReceiver>(Owner);
	auto* PanelB = NewObject<UProject_JInternalTestReceiver>(Owner);
	auto* View = Binding->AcquireCharacterViewModel(PanelA);
	if (!TestNotNull(TEXT("A panel requests presentation"), View)) { return false; }
	TestEqual(TEXT("First bind captures current attributes"), View->GetHealth(), 75.0f);
	TestEqual(TEXT("Consumers share a ViewModel"), Binding->AcquireCharacterViewModel(PanelB), View);
	Binding->ReleaseCharacterViewModel(PanelA);
	ASC->SetNumericAttributeBase(Attributes->GetHealthAttribute(), 42);
	TestEqual(TEXT("Remaining panel receives real GAS changes"), View->GetHealth(), 42.0f);
	Binding->InitializeFromAttributes(ASC, Attributes, 8);
	TestEqual(TEXT("Same source preserves ViewModel identity"), Binding->PeekCharacterViewModel(), View);
	TestEqual(TEXT("Level refresh updates existing binding"), View->GetLevel(), 8);
	Binding->InitializeFromAttributes(nullptr, nullptr, 8);
	TestEqual(TEXT("Source loss clears stale health"), View->GetHealth(), 0.0f);
	Binding->InitializeFromAttributes(ASC, Attributes, 8);
	Binding->ReleaseCharacterViewModel(PanelB);
	TestNull(TEXT("Last remote panel releases presentation"), Binding->PeekCharacterViewModel());
	Binding->UpdateCharacterLevel(9);
	TestNull(TEXT("Progression alone does not allocate presentation"), Binding->PeekCharacterViewModel());
	View = Binding->GetCharacterViewModel();
	TestEqual(TEXT("Legacy getter remains compatible"), View->GetLevel(), 9);
	Binding->ReleaseLegacyViewModelRequest();
	Scope.BeginPlay();
	auto* Controller = Scope.World->SpawnActor<APlayerController>();
	Controller->SetAsLocalPlayerController(); Controller->Possess(Owner);
	TestNotNull(TEXT("Local HUD activates automatically"), Binding->PeekCharacterViewModel());
	Binding->GetCharacterViewModel(); // A normal HUD getter must not pin the old avatar.
	Controller->UnPossess();
	TestNull(TEXT("Ownership loss releases automatic HUD demand"), Binding->PeekCharacterViewModel());
	Binding->AcquireCharacterViewModel(PanelA); Binding->DestroyComponent();
	TestNull(TEXT("Teardown releases presentation"), Binding->PeekCharacterViewModel());
	TestNull(TEXT("Late consumer cannot revive a destroyed binding"), Binding->AcquireCharacterViewModel(PanelA));
	return true;
}

#if WITH_EDITOR
namespace
{
class FDedicatedMeleeMontageCommand final : public IAutomationLatentCommand
{
public:
	explicit FDedicatedMeleeMontageCommand(FAutomationTestBase* InTest)
		: Test(InTest), Scope(EWorldType::PIE, EWorldType::Game)
	{
		// Use PIE's net-mode override without registering a PIE session for the editor to tick.
		Scope.World->SetPlayInEditorInitialNetMode(NM_DedicatedServer);
	}

	bool Update() override
	{
		if (!Hit && !Start()) { return true; }
		Scope.World->Tick(LEVELTICK_All, 1.f / 30.f);
		if (bVerifiedSweep)
		{
			if (Mesh->HasAnimationUpdateRequirement() && ++Ticks < 150) { return false; }
			CheckRestoredPolicy();
			Hit->BeginAttackNode(Live->AttackTag, Live);
			Test->TestEqual(TEXT("The unbaked socket attack requires gameplay bones"), Mesh->VisibilityBasedAnimTickOption,
				EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones);
			Hit->EndAttack();
			CheckRestoredPolicy();
			return true;
		}
		if (!Test->TestEqual(TEXT("Baked attack retains montage-only ticking"), Mesh->VisibilityBasedAnimTickOption,
			EVisibilityBasedAnimTickOption::OnlyTickMontagesWhenNotRendered)) { return true; }
		FProject_JAuthoritativeSweepRecord Packet;
		if (Hit->FindAuthoritativeTracePacketAtTime(Scope.World->GetTimeSeconds(), 0, Baked->AttackTag, Packet)
			&& Packet.bHitWindowOpen && Packet.bAtomicPath && !Packet.Segments.IsEmpty())
		{
			Test->TestTrue(TEXT("A real post-pose callback produced the root-anchored authoritative sweep"), PostPoseTicks > 1);
			Test->TestEqual(TEXT("No bones were finalized while producing the sweep"), Mesh->GetBoneTransformRevisionNumber(), BoneRevision);
			bVerifiedSweep = true;
			Hit->EndAttack();
			Test->TestTrue(TEXT("The active montage still owns its separate timing request"), Mesh->HasAnimationUpdateRequirement());
			Anim->Montage_Stop(0.f, Baked->Montage);
			return false;
		}
		if (Anim->Montage_IsPlaying(Baked->Montage) && ++Ticks < 150) { return false; }
		Test->AddError(FString::Printf(TEXT("The authored montage ended without a root-anchored sweep (post pose ticks %d)"), PostPoseTicks));
		return true;
	}

private:
	bool Start()
	{
		auto* NPCClass = LoadClass<AProject_JNPCCharacter>(nullptr, TEXT("/Game/NPCs/BP_NPC_Test.BP_NPC_Test_C"));
		Baked = LoadObject<UProject_JAttackDefinition>(nullptr, TEXT("/Game/DataAssetSets/AttackDefinition/NPC/DA_Attack_NPC_PrototypeCleave_Canonical.DA_Attack_NPC_PrototypeCleave_Canonical"));
		Live = LoadObject<UProject_JAttackDefinition>(nullptr, TEXT("/Game/DataAssetSets/AttackDefinition/NPC/DA_Attack_NPC_PrototypeCleave.DA_Attack_NPC_PrototypeCleave"));
		if (!Test->TestTrue(TEXT("The authored NPC and both attack definitions load"), NPCClass && Baked && Live)) { return false; }
		auto* NPC = Scope.World->SpawnActor<AProject_JNPCCharacter>(NPCClass);
		if (!Test->TestNotNull(TEXT("The dedicated NPC spawns"), NPC)) { return false; }
		Hit = NewObject<UProject_JCombatHitValidationComponent>(NPC);
		NPC->AddInstanceComponent(Hit);
		Hit->RegisterComponent();
		auto* Presentation = NewObject<UProject_JCombatPresentationComponent>(NPC);
		NPC->AddInstanceComponent(Presentation);
		Presentation->RegisterComponent();
		Scope.BeginPlay();
		Mesh = CastChecked<UProject_JBudgetedSkeletalMeshComponent>(NPC->GetMesh());
		Anim = Mesh->GetAnimInstance();
		Test->TestEqual(TEXT("PIE world uses dedicated server policy"), NPC->GetNetMode(), NM_DedicatedServer);
		Test->TestTrue(TEXT("Dedicated NPC post-process blueprint is disabled"), Mesh->GetDisablePostProcessBlueprint());
		if (!Test->TestTrue(TEXT("The runtime mesh accepts the saved baked path and the live path remains unbaked"),
			Anim && Baked->MeleeTrajectory.bEnabled && !Live->MeleeTrajectory.bEnabled
			&& Baked->GetMeleeTrajectoryFailure(Mesh->GetSkeletalMeshAsset()).IsEmpty())) { return false; }
		SavedVisibility = Mesh->VisibilityBasedAnimTickOption;
		bSavedURO = Mesh->bEnableUpdateRateOptimizations;
		bSavedSuppressNotifies = Mesh->bSuppressNotifyEventDispatch;
		Mesh->OnPostTickPose.AddLambda([this] { ++PostPoseTicks; });
		Hit->BeginAttackNode(Baked->AttackTag, Baked);
		BoneRevision = Mesh->GetBoneTransformRevisionNumber();
		return Test->TestTrue(TEXT("The actual baked montage starts"), Anim->Montage_Play(Baked->Montage) > 0.f);
	}

	void CheckRestoredPolicy() const
	{
		Test->TestEqual(TEXT("Attack restores the original visibility policy"), Mesh->VisibilityBasedAnimTickOption, SavedVisibility);
		Test->TestEqual(TEXT("Attack restores URO"), bool(Mesh->bEnableUpdateRateOptimizations), bSavedURO);
		Test->TestEqual(TEXT("Attack restores notify suppression"), bool(Mesh->bSuppressNotifyEventDispatch), bSavedSuppressNotifies);
	}

	FAutomationTestBase* Test;
	FComponentOwnershipWorld Scope;
	UProject_JCombatHitValidationComponent* Hit = nullptr;
	UProject_JBudgetedSkeletalMeshComponent* Mesh = nullptr;
	UAnimInstance* Anim = nullptr;
	UProject_JAttackDefinition* Baked = nullptr;
	UProject_JAttackDefinition* Live = nullptr;
	EVisibilityBasedAnimTickOption SavedVisibility = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	uint32 BoneRevision = 0;
	int32 PostPoseTicks = 0;
	int32 Ticks = 0;
	bool bSavedURO = false;
	bool bSavedSuppressNotifies = false;
	bool bVerifiedSweep = false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJDedicatedMeleeMontageTest, "ProjectJ.Combat.DedicatedMeleeMontageTiming", ComponentFlags)
bool FProjectJDedicatedMeleeMontageTest::RunTest(const FString&)
{
	ADD_LATENT_AUTOMATION_COMMAND(FDedicatedMeleeMontageCommand(this));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJDedicatedGreatswordPoseDemandTest, "ProjectJ.Combat.DedicatedGreatswordLMB1PoseDemand", ComponentFlags)
bool FProjectJDedicatedGreatswordPoseDemandTest::RunTest(const FString&)
{
	const auto Scope = MakeShared<FComponentOwnershipWorld>(EWorldType::PIE, EWorldType::Game);
	Scope->World->SetPlayInEditorInitialNetMode(NM_DedicatedServer);
	auto* PlayerClass = LoadClass<AProject_JPlayerCharacter>(nullptr,
		TEXT("/Game/Character_BPs/GreatSword/BP_Greatsword.BP_Greatsword_C"));
	auto* Attack = LoadObject<UProject_JAttackDefinition>(nullptr,
		TEXT("/Game/DataAssetSets/AttackDefinition/GreatSword/DA_Attack_Greatsword_LMB1.DA_Attack_Greatsword_LMB1"));
	if (!TestTrue(TEXT("The production Greatsword character and LMB1 montage are available"),
		PlayerClass && Attack && Attack->Montage))
	{
		return false;
	}
	auto* Player = Scope->World->SpawnActor<AProject_JPlayerCharacter>(PlayerClass);
	if (!TestNotNull(TEXT("The dedicated Greatsword player spawns"), Player)) { return false; }
	Scope->BeginPlay();
	auto* Mesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(Player->GetMesh());
	UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
	auto* Hit = Player->GetCombatHitValidationComponent();
	if (!TestTrue(TEXT("The authoritative pose and production hit validation component are available"), Anim && Hit))
	{
		return false;
	}
	const auto PolicyBefore = Mesh->VisibilityBasedAnimTickOption;
	TestEqual(TEXT("The fixture uses dedicated-server animation policy"), Player->GetNetMode(), NM_DedicatedServer);
	TestFalse(TEXT("The production Greatsword LMB1 uses live sockets"), Attack->MeleeTrajectory.bEnabled);
	const auto* Window = Attack->Montage->Notifies.FindByPredicate([](const FAnimNotifyEvent& Event)
	{
		return Cast<UProject_JAnimNotifyState_MeleeHit>(Event.NotifyStateClass.Get()) != nullptr;
	});
	if (!TestNotNull(TEXT("Live window"), Window)) return false;
	Hit->BeginAttackNode(Attack->AttackTag, Attack);
	TestEqual(TEXT("The real attack demands skeletal pose and socket refresh on the server"),
		Mesh->VisibilityBasedAnimTickOption, EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones);
	TestTrue(TEXT("The server can play the actual LMB1 montage"), Anim->Montage_Play(Attack->Montage, Attack->PlayRate) > 0.f);
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FFunctionLatentCommand>(
		[this, Scope, Mesh, Anim, Hit, Attack, PolicyBefore, TriggerTime = Window->GetTriggerTime(), Ticks = 0]() mutable
		{
			const uint32 Before = Mesh->GetBoneTransformRevisionNumber();
			// Skeletal components admit one pose update per engine frame.
			Scope->World->Tick(LEVELTICK_All, 1.f / 30.f);
			// Check live bones at contact, independently of the length of the anticipation.
			++Ticks;
			if (Ticks < 60 && Anim->Montage_GetPosition(Attack->Montage) < TriggerTime) return false;
			TestTrue(TEXT("Reached live window"), Anim->Montage_GetPosition(Attack->Montage) >= TriggerTime);
			TestTrue(TEXT("The server advances the LMB1 montage"), Anim->Montage_GetPosition(Attack->Montage) > 0.f);
			TestTrue(TEXT("The live attack refreshes gameplay bones"), Mesh->GetBoneTransformRevisionNumber() != Before);
			Anim->Montage_Stop(0.f, Attack->Montage);
			Hit->EndAttack();
			TestEqual(TEXT("Animation policy is restored after the attack"), Mesh->VisibilityBasedAnimTickOption, PolicyBefore);
			return true;
		}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJServerWindowTest, "ProjectJ.Combat.DedicatedLiveSocketWindows", ComponentFlags)
bool FProjectJServerWindowTest::RunTest(const FString&)
{
	const auto Scope = MakeShared<FComponentOwnershipWorld>(EWorldType::PIE, EWorldType::Game);
	Scope->World->SetPlayInEditorInitialNetMode(NM_DedicatedServer);
	auto* Class = LoadClass<AProject_JPlayerCharacter>(nullptr,
		TEXT("/Game/Character_BPs/Spellblade/BP_Spellblade.BP_Spellblade_C"));
	auto* Attack = LoadObject<UProject_JAttackDefinition>(nullptr,
		TEXT("/Game/DataAssetSets/AttackDefinition/GreatSword/DA_Attack_Greatsword_LMB1.DA_Attack_Greatsword_LMB1"));
	if (!Class || !Attack || !Attack->Montage) return false;
	FName Socket;
	float Start=0.f, End=0.f;
	for (const auto& Event : Attack->Montage->Notifies)
	{
		if (const auto* Hit = Cast<UProject_JAnimNotifyState_MeleeHit>(Event.NotifyStateClass.Get()))
		{
			Socket = Hit->GetTraceSocketName();
			Start = Event.GetTriggerTime();
			End = Event.GetEndTriggerTime();
		}
	}
	auto* Player = Scope->World->SpawnActor<AProject_JPlayerCharacter>(Class);
	auto* Reference = Scope->World->SpawnActor<AProject_JPlayerCharacter>(Class, FVector(2000,0,0), FRotator::ZeroRotator);
	if (!Player || !Reference || Socket.IsNone()) return false;
	Scope->BeginPlay();
	auto* A = CastChecked<UProject_JBudgetedSkeletalMeshComponent>(Player->GetMesh());
	auto* B = CastChecked<UProject_JBudgetedSkeletalMeshComponent>(Reference->GetMesh());
	if (!A->DoesSocketExist(Socket) || !B->DoesSocketExist(Socket)) return false;
	const auto Policy = A->VisibilityBasedAnimTickOption;
	B->RequestAnimationUpdate(Reference, EProject_JAnimationUpdateRequirement::GameplayPose);
	for (auto* P : {Player,Reference})
	{
		P->GetCombatHitValidationComponent()->BeginAttackNode(Attack->AttackTag, Attack);
		if (P->GetMesh()->GetAnimInstance()->Montage_Play(Attack->Montage, Attack->PlayRate) <= 0.f) return false;
	}
	const auto* Hit = Player->GetCombatHitValidationComponent();
	TestFalse(TEXT("Long tick crossing contact requires pose"), Hit->CanAdvanceWithoutMeleeBones(*A, Attack->Montage->GetPlayLength()));
	TestFalse(TEXT("Another mesh cannot share this attack's permission"), Hit->CanAdvanceWithoutMeleeBones(*B, 1.f / 30.f));
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FFunctionLatentCommand>(
		[this,Scope,A,B,Player,Reference,Socket,Start,End,Attack,Policy,Ticks=0,Saved=0,Compared=0,MaxError=0.,Travel=0.,Previous=FVector::ZeroVector,HandTravel=0.,Hand=FVector::ZeroVector,FirstPose=-1.f]() mutable
		{
			const FScopedCVar<int32> Window(TEXT("ProjectJ.Animation.ServerMeleeWindow"),1);
			const uint32 Before=A->GetBoneTransformRevisionNumber(), Control=B->GetBoneTransformRevisionNumber();
			Scope->World->Tick(LEVELTICK_All,1.f/30.f);
			const float Time=A->GetAnimInstance()->Montage_GetPosition(Attack->Montage);
			TestEqual(TEXT("Server playback stays aligned"),Time,B->GetAnimInstance()->Montage_GetPosition(Attack->Montage));
			const bool bHeld=Before==A->GetBoneTransformRevisionNumber();
			Saved += bHeld && Control!=B->GetBoneTransformRevisionNumber();
			if (!bHeld && FirstPose < 0.f) FirstPose=Time;
			if (FirstPose >= 0.f && Time > 0.f && Time <= Start)
			{
				TestFalse(TEXT("Shorter next tick cannot reopen a gap before contact"),
					Player->GetCombatHitValidationComponent()->CanAdvanceWithoutMeleeBones(*A, 1.f/120.f));
			}
			if (Time >= Start-Attack->PlayRate/30.f && Time <= End+Attack->PlayRate/30.f)
			{
				TestFalse(TEXT("Never hold either endpoint"), bHeld);
				const FVector Tip=Attack->HitSpec.GetSweepTipOffset();
				const FTransform Actual = A->GetSocketTransform(Socket, RTS_Component);
				const FTransform Expected = B->GetSocketTransform(Socket, RTS_Component);
				TestTrue(TEXT("Live socket orientation matches full evaluation"), Actual.GetRotation().AngularDistance(Expected.GetRotation()) < .0001);
				const FVector X = Actual.TransformPosition(Tip);
				const FVector Y = Expected.TransformPosition(Tip);
				if (!Compared) AddInfo(FString::Printf(TEXT("Live socket=%s first=%s"), *Socket.ToString(), *Y.ToString()));
				MaxError=FMath::Max(MaxError,FVector::Distance(X,Y));
				const auto ControlHand=B->GetSocketTransform(TEXT("hand_r"),RTS_Component);
				const auto ActualHand=A->GetSocketTransform(TEXT("hand_r"),RTS_Component);
				MaxError=FMath::Max(MaxError,FVector::Distance(ControlHand.GetLocation(),ActualHand.GetLocation()));
				if (Compared++)
				{
					Travel+=FVector::Distance(Previous,Y);
					HandTravel+=FVector::Distance(Hand,ControlHand.GetLocation());
				}
				Hand=ControlHand.GetLocation();
				Previous=Y;
			}
			if (++Ticks < 55 && A->GetAnimInstance()->IsAnyMontagePlaying()) return false;
			AddInfo(FString::Printf(TEXT("Live window evaluated=%d saved=%d travel=%.4f maxError=%.6f first=%.4f start=%.4f blend=%.4f"),
				Compared,Saved,Travel,MaxError,FirstPose,Start,Attack->Montage->BlendIn.GetBlendTime()));
			TestTrue(TEXT("Live history starts before the first contact"), FirstPose>=0.f && FirstPose<Start);
			AddInfo(FString::Printf(TEXT("Trace parent=%s hand travel=%.4f"),*B->GetSocketBoneName(Socket).ToString(),HandTravel));
			TestTrue(TEXT("Live motion preserved and unused poses skipped"), Compared>=3 && HandTravel>1. && MaxError<.01 && Saved>0);
			B->ReleaseAnimationUpdate(Reference);
			for (auto* P : {Player,Reference}) P->GetCombatHitValidationComponent()->EndAttack();
			TestEqual(TEXT("Window releases pose policy"), A->VisibilityBasedAnimTickOption, Policy);
			TestFalse(TEXT("Ended attack cannot skip another pose"), Player->GetCombatHitValidationComponent()->CanAdvanceWithoutMeleeBones(*A, 1.f / 30.f));
			return true;
		}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJUIDedicatedServerTest, "ProjectJ.Components.UIDedicatedServer", ComponentFlags)
bool FProjectJUIDedicatedServerTest::RunTest(const FString&)
{
	FComponentOwnershipWorld Scope(EWorldType::PIE);
	Scope.World->SetPlayInEditorInitialNetMode(NM_DedicatedServer);
	auto* Owner = Scope.World->SpawnActor<ACharacter>();
	auto* Binding = NewObject<UProject_JCharacterUIBindingComponent>(Owner); Binding->RegisterComponent();
	TestEqual(TEXT("Fixture uses dedicated server mode"), Owner->GetNetMode(), NM_DedicatedServer);
	Binding->InitializeFromAttributes(nullptr, nullptr, 1);
	TestNull(TEXT("Legacy query does not allocate on a dedicated server"), Binding->GetCharacterViewModel());
	TestNull(TEXT("Explicit demand does not allocate on a dedicated server"), Binding->AcquireCharacterViewModel(Owner));
	return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJCombatTransitionOwnershipTest, "ProjectJ.Components.CombatTransitionOwnership", ComponentFlags)
bool FProjectJCombatTransitionOwnershipTest::RunTest(const FString&)
{
	FComponentOwnershipWorld Scope;
	auto* Owner = Scope.World->SpawnActor<ACharacter>();
	auto* Transition = NewObject<UProject_JCombatIntroComponent>(Owner); Transition->RegisterComponent();
	auto* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple"));
	auto* Montage = LoadObject<UAnimMontage>(nullptr, TEXT("/Game/Anim_Assets/Great_Sword/Animations/Sword/Montage/AM_Greatsword_LMB1.AM_Greatsword_LMB1"));
	if (!TestNotNull(TEXT("Existing mesh fixture"), Mesh) || !TestNotNull(TEXT("Existing montage fixture"), Montage)) { return false; }
	Owner->GetMesh()->SetSkeletalMesh(Mesh); Owner->GetMesh()->SetAnimInstanceClass(UAnimInstance::StaticClass());
	TestTrue(TEXT("Real montage starts a draw transition"), Transition->PlayIntro(*Owner, Montage, 1));
	TestEqual(TEXT("A draw starts over the current unarmed base"),
		Transition->GetIncomingPoseWeight(Owner->GetMesh()->GetAnimInstance(), Montage), 0.f);
	const uint64 OldRevision = Transition->TransitionRevision;
	TestFalse(TEXT("Draw and sheathe cannot overlap"), Transition->PlayOutro(*Owner, Montage, 1));
	Transition->CancelIntro(*Owner, Montage);
	TestEqual(TEXT("A canceled draw cannot hold back a future weapon layer"),
		Transition->GetIncomingPoseWeight(Owner->GetMesh()->GetAnimInstance(), Montage), 1.f);
	TestFalse(TEXT("Cancel clears pending combat before callbacks"), Transition->IsPendingCombatMode());
	TestTrue(TEXT("Sheathe can start after cancellation"), Transition->PlayOutro(*Owner, Montage, 1));
	Transition->HandleMontageEnded(Montage, false, OldRevision);
	TestTrue(TEXT("Stale callback for the same asset cannot end the newer sheathe"), Transition->IsPlayingOutro());
	TestTrue(TEXT("Sheathe keeps its outgoing pose during blend-in"), Transition->IsBlendingIntoOutro());
	TestTrue(TEXT("The outgoing pose starts with nonzero weight"), Transition->GetOutgoingPoseWeight() > 0.f);
	Transition->ReleaseOutroSourcePose(Montage, OldRevision);
	TestTrue(TEXT("A stale blend callback cannot release the outgoing pose"), Transition->IsBlendingIntoOutro());
	Transition->ReleaseOutroSourcePose(Montage, Transition->TransitionRevision);
	TestFalse(TEXT("Full slot weight releases the outgoing pose"), Transition->IsBlendingIntoOutro());
	TestEqual(TEXT("The released pose cannot contribute weight"), Transition->GetOutgoingPoseWeight(), 0.f);
	TestTrue(TEXT("The sheathe still plays after the blend is complete"), Transition->IsPlayingOutro());
	Transition->HandleMontageEnded(Montage, false, Transition->TransitionRevision);
	TestFalse(TEXT("Current completion ends the sheathe"), Transition->IsPlayingOutro());
	TestTrue(TEXT("Draw can restart"), Transition->PlayIntro(*Owner, Montage, 1));
	Transition->HandleMontageEnded(Montage, false, Transition->TransitionRevision);
	TestFalse(TEXT("Unconsumed pending activation cannot leak beyond completion"), Transition->IsPendingCombatMode());
	TestTrue(TEXT("Another draw starts before component teardown"), Transition->PlayIntro(*Owner, Montage, 1));
	Transition->DestroyComponent();
	TestFalse(TEXT("Teardown clears state"), Transition->IsPlayingIntro() || Transition->IsPendingCombatMode());
	TestFalse(TEXT("Teardown prevents new playback"), Transition->PlayIntro(*Owner, Montage, 1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJLocomotionCadenceTest, "ProjectJ.Components.LocomotionCadence", ComponentFlags)
bool FProjectJLocomotionCadenceTest::RunTest(const FString&)
{
	FComponentOwnershipWorld Scope;
	auto* Owner = Scope.World->SpawnActor<AProject_JSpellbladeCharacter>();
	if (!TestNotNull(TEXT("Concrete player fixture"), Owner)) { return false; }
	Owner->SwapRoles();
	auto* State = Owner->FindComponentByClass<UProject_JLocomotionAnimStateComponent>();
	State->RefreshCachedReferences();
	State->HiddenRemoteUpdateInterval = 0.1f;
	State->bUseInputDerivedRequestsForRemotePlayers = false;
	// Run after the initial render timestamp tolerance, without ticking the actor.
	Scope.World->Tick(LEVELTICK_All, 1.0f);
	float Delta = 0.04f;
	TestTrue(TEXT("Hidden sample waits for its cadence"), State->ShouldSkipUpdateForCurrentContext(Delta));
	Delta = 0.04f;
	TestTrue(TEXT("Second frame also waits"), State->ShouldSkipUpdateForCurrentContext(Delta));
	Delta = 0.04f;
	TestFalse(TEXT("Third frame samples"), State->ShouldSkipUpdateForCurrentContext(Delta));
	TestTrue(TEXT("Sample receives all elapsed time"), FMath::IsNearlyEqual(Delta, 0.12f));
	Delta = 0.04f; State->ShouldSkipUpdateForCurrentContext(Delta);
	State->HiddenRemoteUpdateInterval = 0;
	Delta = 0.02f; State->ShouldSkipUpdateForCurrentContext(Delta);
	TestTrue(TEXT("Disabling throttling flushes the skipped time"), FMath::IsNearlyEqual(Delta, 0.06f));
	State->HiddenRemoteUpdateInterval = 1;
	State->bIsJumping = true; State->JumpStartElapsedTime = 0;
	State->UpdateState(0.02f);
	TestTrue(TEXT("Semantic jump clock advances even on a skipped sample"), FMath::IsNearlyEqual(State->JumpStartElapsedTime, 0.02f));
	State->UpdateState(std::numeric_limits<float>::quiet_NaN());
	TestTrue(TEXT("Invalid deltas cannot poison clocks"), FMath::IsFinite(State->JumpStartElapsedTime));
	return true;
}
#endif
