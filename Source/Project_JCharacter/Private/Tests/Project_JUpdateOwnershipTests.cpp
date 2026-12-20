#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/App.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/Project_JAnimationQualityPolicy.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JBodyAnimInstance.h"
#include "Animation/Project_JCharacterAnimInstance.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "Animation/Project_JWeaponAnimProfile.h"
#include "Animation/Project_JCombatAnimProfile.h"
#include "Movement/Project_JMoverComponent.h"
#include "Combat/Project_JServerSideRewindComponent.h"
#include "Components/Project_JAnimationUpdateCoordinatorComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/Project_JModularMeshComponent.h"
#include "Engine/Engine.h"
#if WITH_EDITOR
#include "AssetRegistry/AssetRegistryModule.h"
#endif
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/WorldSettings.h"
#include "GameFramework/PlayerState.h"
#include "Misc/ScopedCVar.h"
#include "Misc/ScopeExit.h"
#include "Mount/Project_JMountMoverComponent.h"
#include "Project_JSpellbladeCharacter.h"
#include "System/Project_JCharacterAnimationBudgetSubsystem.h"
#include "System/Project_JCrowdWork.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"
#include <limits>

namespace
{
struct FUpdateOwnershipWorld
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	FUpdateOwnershipWorld() { GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World); }
	void BeginPlay()
	{
		World->InitializeActorsForPlay(FURL());
		World->GetWorldSettings()->NotifyBeginPlay();
		World->GetWorldSettings()->NotifyMatchStarted();
	}
	void Step(float Delta)
	{
		++GFrameCounter;
		World->Tick(LEVELTICK_All, Delta);
	}
	~FUpdateOwnershipWorld()
	{
		if (World->GetBegunPlay()) { World->EndPlay(EEndPlayReason::LevelTransition); }
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	}
};
constexpr auto UpdateTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
#if WITH_EDITOR
constexpr auto RemoteTimingName = TEXT("Project_J.Anim.RemoteProxyMontageTimingOnly");
constexpr auto EarlyLeaderName = TEXT("Project_J.Anim.EarlyRenderedLeaders");
constexpr auto RemoteHoldName = TEXT("ProjectJ.AnimationBudget.RemotePoseHold");
#endif
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJPlayerBudgetSourcesTest, "ProjectJ.Animation.Budget.PlayerSources", UpdateTestFlags)
bool FProjectJPlayerBudgetSourcesTest::RunTest(const FString&)
{
	// Follow the authored parent, including indirect job BPs. No runtime
	// scan, forced load of unrelated BPs or per-job optimization switch.
	auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
	Registry.WaitForCompletion();
	const FTopLevelAssetPath Parent(TEXT("/Game/Character_BPs/BP_Player_Master.BP_Player_Master_C"));
	TSet<FTopLevelAssetPath> Derived;
	Registry.GetDerivedClassNames({Parent}, {}, Derived);
	TArray<FString> Paths;
	for (const auto& Child : Derived)
		if (Child != Parent && Child.GetPackageName().ToString().StartsWith(TEXT("/Game/")))
			Paths.Add(Child.ToString());
	Paths.Sort();
	if (!TestTrue(TEXT("Registry includes the two production children"),
		Paths.Contains(TEXT("/Game/Character_BPs/Spellblade/BP_Spellblade.BP_Spellblade_C")) &&
		Paths.Contains(TEXT("/Game/Character_BPs/GreatSword/BP_Greatsword.BP_Greatsword_C")))) return false;
	for (const FString& Path : Paths)
	{
		FUpdateOwnershipWorld Scope;
		auto* Class = LoadClass<AProject_JPlayerCharacter>(nullptr, *Path);
		if (!TestNotNull(*Path, Class)) return false;
		if (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated)) continue;
		auto* Player = Scope.World->SpawnActor<AProject_JPlayerCharacter>(Class);
		if (!TestNotNull(TEXT("Authored player spawns"), Player)) return false;
		Scope.BeginPlay();
		Scope.Step(1.f / 60.f);
		auto* Mesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(Player->GetMesh());
		auto* Coordinator = Player->FindComponentByClass<UProject_JAnimationUpdateCoordinatorComponent>();
		auto* Mover = Cast<UProject_JMoverComponent>(Player->GetMover());
		auto* Anim = Mesh ? Cast<UProject_JPlayerAnimInstance>(Mesh->GetAnimInstance()) : nullptr;
		AddInfo(FString::Printf(TEXT("Source %s parent=%s mesh=%s anim=%s post=%s mover=%s coordinator=%s"),
			*GetNameSafe(Class), *GetNameSafe(Class->GetSuperClass()), *GetNameSafe(Mesh),
			*GetNameSafe(Mesh ? Mesh->GetAnimInstance() : nullptr), *GetNameSafe(Mesh ? Mesh->GetPostProcessInstance() : nullptr),
			*GetNameSafe(Mover), *GetNameSafe(Coordinator)));
		if (!TestNotNull(TEXT("Budgeted leader"), Mesh) || !TestNotNull(TEXT("Project Mover"), Mover) ||
			!TestNotNull(TEXT("Player animation graph"), Anim) || !TestNotNull(TEXT("Coordinator"), Coordinator)) return false;
		TestTrue(TEXT("Leader uses the shared budget"), Mesh->bAllowProjectBudget && Coordinator->IsVisualBudgetEnabled());
		const auto* Weapon = Player->GetWeaponAnimProfile();
		const auto* Profile = Player->GetCombatAnimProfile();
		const bool bHasIntro = Player->CombatIntroMontage || (Weapon && Weapon->CombatIntroMontage);
		TestEqual(TEXT("Only a playable intro may delay combat entry"), Player->ShouldPlayCombatIntroMontage(),
			bHasIntro && (!Profile || Profile->bPlayIntroMontageWhenEnteringCombat));
		AddInfo(FString::Printf(TEXT("Style for %s configured=%d profile=%d intro=%d"),
			*GetNameSafe(Class), Player->GetCombatStyleDefinition() != nullptr, Weapon != nullptr, bHasIntro));
		TestFalse(TEXT("No early GT blueprint consumer"), Anim->GetClass()->IsFunctionImplementedInScript(TEXT("BlueprintUpdateAnimation")));
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJRemoteMontageTimingTest, "ProjectJ.Animation.RemoteMontageTiming", UpdateTestFlags)
bool FProjectJRemoteMontageTimingTest::RunTest(const FString&)
{
	auto* World = UWorld::CreateWorld(EWorldType::PIE, false);
	GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::LevelTransition); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	auto* PlayerClass = LoadClass<AProject_JPlayerCharacter>(nullptr,
		TEXT("/Game/Character_BPs/Spellblade/BP_Spellblade.BP_Spellblade_C"));
	auto* Attack = LoadObject<UAnimMontage>(nullptr, TEXT("/Game/Anim_Assets/Spellblade/Animations/Sword/Montage/Longblade/CombatRevision/AM_Spellblade_Longblade_BasicCut01.AM_Spellblade_Longblade_BasicCut01"));
	if (!TestNotNull(TEXT("Saved Spellblade loads"), PlayerClass) || !TestNotNull(TEXT("Saved attack montage loads"), Attack)) return false;
	auto* Player = World->SpawnActor<AProject_JPlayerCharacter>(PlayerClass);
	if (!TestNotNull(TEXT("Spellblade fixture spawns"), Player)) return false;
	World->InitializeActorsForPlay(FURL());
	World->GetWorldSettings()->NotifyBeginPlay();
	World->GetWorldSettings()->NotifyMatchStarted();
	auto* Mesh = CastChecked<UProject_JBudgetedSkeletalMeshComponent>(Player->GetMesh());
	auto* Anim = Mesh->GetAnimInstance();
	auto* Coordinator = Player->FindComponentByClass<UProject_JAnimationUpdateCoordinatorComponent>();
	auto* Budget = World->GetSubsystem<UProject_JCharacterAnimationBudgetSubsystem>();
	if (!TestNotNull(TEXT("Authored master animation instance"), Anim) ||
		!TestNotNull(TEXT("Animation coordinator"), Coordinator) || !TestNotNull(TEXT("Animation budget subsystem"), Budget)) return false;
	const FScopedCVar<int32> Timing(RemoteTimingName, 1);
	using enum EVisibilityBasedAnimTickOption;
	Budget->SetEnabledOverride(false);
	AddInfo(FString::Printf(TEXT("Saved Spellblade source policy=%d visible=%d hidden=%d"), int32(Mesh->VisibilityBasedAnimTickOption),
		Mesh->IsVisible(), Mesh->bHiddenInGame));
	// Model an authored visible source independently of the actual Blueprint's
	// render-part visibility and full-pose policy.
	Mesh->SetVisibility(true);
	Mesh->SetHiddenInGame(false);
	Mesh->bAllowProjectBudget = true;
	Mesh->VisibilityBasedAnimTickOption = OnlyTickPoseWhenRendered;
	if (auto* LocalController = Player->GetController()) LocalController->UnPossess();
	World->SetPlayInEditorInitialNetMode(NM_Client);
	Player->SetRole(ROLE_SimulatedProxy);
	Mesh->SetLastRenderTime(-100.f);
	TestEqual(TEXT("PIE runs as a client"), Player->GetNetMode(), NM_Client);
	TestFalse(TEXT("Client simulated player is not locally controlled"), Player->IsLocallyControlled());
	if (!TestTrue(TEXT("A real compatible attack montage starts"), Anim->Montage_Play(Attack) > 0.f)) return false;
	TestEqual(TEXT("A simulated client player on a visibility baseline leases montage timing"),
		Mesh->VisibilityBasedAnimTickOption, OnlyTickMontagesWhenNotRendered);
	Coordinator->RequestUrgentRemoteAnimationUpdate(.5f);
	TestEqual(TEXT("Urgent presentation composes with montage timing"), Mesh->VisibilityBasedAnimTickOption, OnlyTickMontagesWhenNotRendered);

	const auto Step = [&]()
	{
		++GFrameCounter;
		World->Tick(LEVELTICK_All, 1.f / 60.f);
	};
	const float Start = Anim->Montage_GetPosition(Attack);
	Step();
	TestTrue(TEXT("An off-screen attack advances through the engine montage tick"), Anim->Montage_GetPosition(Attack) > Start);
	Mesh->SetLastRenderTime(World->GetTimeSeconds());
	Step();
	TestTrue(TEXT("A rendered source resumes skinned transform updates"), Mesh->ShouldUpdateTransform(false));
	Mesh->SetHiddenInGame(true);
	Budget->Refresh();
	TestEqual(TEXT("A hidden source that could drive a visible follower keeps full pose"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	Mesh->SetHiddenInGame(false);
	Budget->Refresh();
	TestEqual(TEXT("Returning to direct visibility restores montage timing"), Mesh->VisibilityBasedAnimTickOption, OnlyTickMontagesWhenNotRendered);
	{
		const FScopedCVar<int32> DisableTiming(RemoteTimingName, 0, TEXT("DisableTiming"));
		Budget->Refresh();
		TestEqual(TEXT("Live switch disable restores full protected pose"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	}

	Player->SetRole(ROLE_AutonomousProxy);
	Budget->Refresh();
	TestEqual(TEXT("An autonomous player keeps full pose"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	Player->SetRole(ROLE_SimulatedProxy);
	World->SetPlayInEditorInitialNetMode(NM_ListenServer);
	Budget->Refresh();
	TestEqual(TEXT("The listen server keeps full pose"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	World->SetPlayInEditorInitialNetMode(NM_Client);
	Budget->Refresh();
	Anim->Montage_Stop(0.f, Attack);
	for (int32 Frame = 0; Frame < 4; ++Frame) Step();
	Budget->Refresh();
	TestEqual(TEXT("Ending the last montage restores the exact visibility option"),
		Mesh->VisibilityBasedAnimTickOption, OnlyTickPoseWhenRendered);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJBodyMontageTimingTest, "ProjectJ.Animation.BodyMontageTiming", UpdateTestFlags)
bool FProjectJBodyMontageTimingTest::RunTest(const FString&)
{
	auto* World = UWorld::CreateWorld(EWorldType::PIE, false);
	GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::LevelTransition); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	auto* PlayerClass = LoadClass<AProject_JPlayerCharacter>(nullptr,
		TEXT("/Game/Character_BPs/Spellblade/BP_Spellblade.BP_Spellblade_C"));
	auto* Attack = LoadObject<UAnimMontage>(nullptr, TEXT("/Game/Anim_Assets/Spellblade/Animations/Sword/Montage/Longblade/CombatRevision/AM_Spellblade_Longblade_BasicCut01.AM_Spellblade_Longblade_BasicCut01"));
	if (!TestNotNull(TEXT("Saved Spellblade"), PlayerClass) || !TestNotNull(TEXT("Saved montage"), Attack)) return false;
	auto* Player = World->SpawnActor<AProject_JPlayerCharacter>(PlayerClass);
	if (!TestNotNull(TEXT("Spellblade instance"), Player)) return false;
	World->InitializeActorsForPlay(FURL());
	World->GetWorldSettings()->NotifyBeginPlay();
	World->GetWorldSettings()->NotifyMatchStarted();
	if (auto* Controller = Player->GetController()) Controller->UnPossess();
	World->SetPlayInEditorInitialNetMode(NM_Client);
	Player->SetRole(ROLE_SimulatedProxy);
	auto* Mesh = CastChecked<UProject_JBudgetedSkeletalMeshComponent>(Player->GetMesh());
	auto* Anim = Mesh->GetAnimInstance();
	auto* Budget = World->GetSubsystem<UProject_JCharacterAnimationBudgetSubsystem>();
	auto* Coordinator = Player->FindComponentByClass<UProject_JAnimationUpdateCoordinatorComponent>();
	if (!TestNotNull(TEXT("Animation instance"), Anim) || !TestNotNull(TEXT("Budget subsystem"), Budget)
		|| !TestNotNull(TEXT("Coordinator"), Coordinator)) return false;
	const FScopedCVar<int32> Timing(RemoteTimingName, 1);
	const FScopedCVar<int32> Quality(TEXT("ProjectJ.AnimationQuality.SourcePolicy.Enabled"), 1);
	Budget->SetEnabledOverride(false);
	using enum EVisibilityBasedAnimTickOption;
	TestTrue(TEXT("The saved primary mesh is visible"), !Mesh->bHiddenInGame && Mesh->IsVisible() && Mesh->bUseVisibleLeaderBudget);
	TestEqual(TEXT("The actual saved source drives full pose by default"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	{
		auto* Body = Cast<UProject_JBodyAnimInstance>(Mesh->GetPostProcessInstance());
		if (!TestNotNull(TEXT("Production body post process"), Body)) return false;
		const FScopedCVar<int32> Post(TEXT("ProjectJ.AnimationQuality.RemoteMidPostProcess"), 0);
		const FScopedCVar<int32> Secondary(TEXT("ProjectJ.AnimationQuality.SecondaryMotionBudget.Enabled"), 1);
		const FScopedCVar<int32> Mid(TEXT("ProjectJ.AnimationQuality.SecondaryMotionBudget.MinDisableTier"), 1);
		const auto OriginalDistance = Mesh->ObservedDistanceTier;
		Mesh->ObservedDistanceTier = 1.f;
		const bool bOriginalMotion = Body->bEnableSecondaryMotion;
		Body->bEnableSecondaryMotion = false;
		{
			TGuardValue<bool> OptOut(Body->bAllowSecondaryMotionBudget, false);
			Mesh->ApplyRemotePostProcessPolicy(true);
			TestFalse(TEXT("Body graph opt-out survives the mesh budget"), Mesh->GetDisablePostProcessBlueprint());
		}
		Mesh->ApplyRemotePostProcessPolicy(true);
		TestTrue(TEXT("Eligible mid body still suppresses unused work"), Mesh->GetDisablePostProcessBlueprint());
		{
			const FScopedCVar<int32> Restore(TEXT("ProjectJ.AnimationQuality.SecondaryMotionBudget.MinDisableTier"), 2);
			Mesh->ApplyRemotePostProcessPolicy(true);
			TestFalse(TEXT("Changed motion threshold wakes the suspended graph"), Mesh->GetDisablePostProcessBlueprint());
		}
		for (const TCHAR* Key : {TEXT("ProjectJ.AnimationQuality.RemoteMidHandIK"), TEXT("ProjectJ.AnimationQuality.RemoteMidFootClearance")})
		{
			Body->bEnableSecondaryMotion = false;
			Mesh->ApplyRemotePostProcessPolicy(true);
			TestTrue(TEXT("Budget reapplies between independent overrides"), Mesh->GetDisablePostProcessBlueprint());
			const FScopedCVar<int32> ForceContact(Key, 1);
			Mesh->ApplyRemotePostProcessPolicy(true);
			TestFalse(TEXT("Contact opt-in wakes the suspended graph"), Mesh->GetDisablePostProcessBlueprint());
		}
		Mesh->ApplyRemotePostProcessPolicy(false);
		Mesh->ObservedDistanceTier = OriginalDistance;
		Body->bEnableSecondaryMotion = bOriginalMotion;
	}
	const ETickingGroup InitialTickGroup = Mesh->PrimaryComponentTick.TickGroup.GetValue();
	if (!TestTrue(TEXT("The saved avatar starts without pose followers"), Mesh->GetFollowerPoseComponents().IsEmpty())
		|| !TestTrue(TEXT("A real attack starts"), Anim->Montage_Play(Attack) > 0.f)) return false;
	TestEqual(TEXT("An unresolved remote identity keeps its original tick group"), Mesh->PrimaryComponentTick.TickGroup.GetValue(), InitialTickGroup);

	const auto Step = [&](bool bInView, bool bProvideView = true, float DeltaSeconds = 1.f / 60.f)
	{
		++GFrameCounter;
		Budget->MontageViewsFrame = GFrameCounter;
		Budget->MontageViews.Reset();
		if (bProvideView)
		{
			auto& Volume = Budget->MontageViews.AddDefaulted_GetRef();
			// A deterministic viewport substitute for the late game tick. This
			// does not modify the Blueprint's render, tick or LeaderPose flags.
			Volume.Planes.Add(FPlane(1., 0., 0., bInView ? 1.e8 : -1.e8));
			Volume.Init();
		}
		World->Tick(LEVELTICK_All, DeltaSeconds);
		TestFalse(TEXT("A later evaluation can prepare contacts"), Mesh->IsPreparingUpdateOnly());
	};

	Step(false, false);
	TestEqual(TEXT("Missing view keeps full pose"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	TestTrue(TEXT("A direct body owns visual montage timing without a follower"), Mesh->HasRemoteVisualPoseDemand());
	TestFalse(TEXT("The direct body did not request gameplay sockets"), Mesh->HasGameplayPoseDemand());
	{
		TGuardValue<bool> OptOut(Mesh->bUseVisibleLeaderBudget, false);
		Budget->Refresh();
		TestTrue(TEXT("Opting out keeps a direct body on full gameplay pose"), Mesh->HasGameplayPoseDemand());
	}
	Budget->Refresh();
	TestTrue(TEXT("Opting back in restores direct visual ownership"), Mesh->HasRemoteVisualPoseDemand());

	// Add an independent visible consumer only after exercising the saved body
	// by itself. The reader must follow the live pose without evaluating a second graph.
	auto* Follower = NewObject<UProject_JModularMeshComponent>(Player, NAME_None, RF_Transient);
	Player->AddInstanceComponent(Follower);
	Follower->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Follower->SetAllowClothActors(false);
	Follower->SetDisablePostProcessBlueprint(true);
	Follower->SetSkeletalMeshAsset(Mesh->GetSkeletalMeshAsset());
	Follower->AttachAndSetLeader(Mesh);
	Follower->RegisterComponent();
	if (!TestTrue(TEXT("Temporary equipment is a visible pose consumer"),
		Follower->IsRegistered() && Follower->LeaderPoseComponent.Get() == Mesh && Follower->GetSkinnedAsset() &&
		Follower->IsVisible() && !Follower->bHiddenInGame && !Follower->IsComponentTickEnabled())) return false;
	if (!FApp::CanEverRender())
	{
		// Exercise the game-only visibility decision without ticking a PIE
		// world with different networking or modifying its authored mesh.
		TGuardValue<decltype(World->WorldType)> Game(World->WorldType, EWorldType::Game);
		constexpr auto HeadlessViews = TEXT("ProjectJ.AnimationBudget.HeadlessViews");
		const FScopedCVar<int32> NoRenderer(HeadlessViews, 0);
		TestTrue(TEXT("A renderless game cannot consume source pixels either"), Budget->HasNoRenderViews());
		TestTrue(TEXT("A headless game cannot display follower poses"), Budget->IsOutsideEveryLocalView(Follower->Bounds));
		const FScopedCVar<int32> DiagnosticCamera(HeadlessViews, 1);
		TestFalse(TEXT("A diagnostic view also protects the source"), Budget->HasNoRenderViews());
		TestFalse(TEXT("A pose diagnostic can retain the normal view checks"), Budget->IsOutsideEveryLocalView(Follower->Bounds));
	}
	TestFalse(TEXT("A PIE world has no headless exception"), Budget->HasNoRenderViews());
	TestFalse(TEXT("An unknown PIE camera remains protected"), Budget->IsOutsideEveryLocalView(Follower->Bounds));
	const float Before = Anim->Montage_GetPosition(Attack);
	Step(false);
	TestEqual(TEXT("A visible body cannot infer culling from its outfit"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	TestTrue(TEXT("Native montage progresses on the body"), Anim->Montage_GetPosition(Attack) > Before);
	TestTrue(TEXT("The body maintains its own transform contract"), Mesh->ShouldUpdateTransform(false));
	Step(true);
	TestEqual(TEXT("View entry restores full pose in that mesh tick"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	TestTrue(TEXT("Transforms recompute on view entry"), Mesh->ShouldUpdateTransform(false));
	TestTrue(TEXT("A simulated visible follower owns visual bones"), Mesh->HasRemoteVisualPoseDemand());
	TestFalse(TEXT("Visual bones do not imply gameplay sockets"), Mesh->HasGameplayPoseDemand());
	Mesh->RequestAnimationUpdate(Follower, EProject_JAnimationUpdateRequirement::GameplayPose);
	TestFalse(TEXT("A gameplay consumer takes precedence"), Mesh->HasRemoteVisualPoseDemand());
	TestTrue(TEXT("An explicit socket reader keeps gameplay pose"), Mesh->HasGameplayPoseDemand());
	Mesh->ReleaseAnimationUpdate(Follower);
	TestTrue(TEXT("Releasing the last reader restores visual ownership"), Mesh->HasRemoteVisualPoseDemand());
	Follower->SetLastRenderTime(World->GetTimeSeconds());
	Step(false);
	TestEqual(TEXT("One recently drawn follower keeps full pose"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	const FScopedCVar<int32> Early(EarlyLeaderName, 1);
	Budget->Refresh();
	TestEqual(TEXT("A drawn follower no longer defers the full pose to the camera"), Mesh->PrimaryComponentTick.TickGroup.GetValue(), InitialTickGroup);
	auto* Hold = IConsoleManager::Get().FindConsoleVariable(RemoteHoldName);
	if (!TestNotNull(TEXT("Visual hold policy"), Hold)) return false;
	const int32 PreviousHold = Hold->GetInt();
	const auto PreviousPriority = Hold->GetFlags() & ECVF_SetByMask;
	ON_SCOPE_EXIT
	{
		TestEqual(TEXT("The test restores the pose hold value"), Hold->GetInt(), PreviousHold);
		TestEqual(TEXT("The test preserves scalability priority"), Hold->GetFlags() & ECVF_SetByMask, PreviousPriority);
	};
	const FScopedCVar<int32> HoldPose(RemoteHoldName, 1);
	// A proxy awaiting its replicated identity is deliberately protected.
	Mesh->RemoteEvaluationGrant = GFrameCounter + 1;
	Step(true);
	TestTrue(TEXT("An unresolved player identity keeps full evaluation"), Mesh->LastRemotePoseDispatch != GFrameCounter);
	auto* RemoteState = World->SpawnActor<APlayerState>();
	if (!TestNotNull(TEXT("Remote player identity"), RemoteState)) return false;
	Player->SetPlayerState(RemoteState);
	if (!TestTrue(TEXT("Both sides of the pawn binding are ready"), RemoteState->GetPawn() == Player)) return false;
	// Inject only the world's one-frame grant. The real mesh still has to veto
	// unsafe reuse, dispatch native tasks, and keep the authored montage alive.
	bool bHeldLast = false;
	int32 Held = 0;
	const auto* SourceAnim = Cast<UProject_JCharacterAnimInstance>(Anim);
	if (!TestNotNull(TEXT("Native player quality policy"), SourceAnim)) return false;
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Follower->SetLastRenderTime(World->GetTimeSeconds());
		Mesh->RemoteEvaluationGrant = GFrameCounter + 1;
		const float PreviousPosition = Anim->Montage_GetPosition(Attack);
		Mesh->ObservedDistanceTier = 2.f;
		Step(true);
		const auto& Policy = SourceAnim->GetCurrentOptimizationPolicy();
		TestTrue(TEXT("Remote distance grant keeps authored contacts without a GPU policy"),
			Policy.Tier == EProject_JAnimBudgetTier::Far && Policy.bEnableFootIK && Policy.bEnableHandIK);
		const bool bHeld = Mesh->HeldRemoteVisualPoseThisFrame();
		TestFalse(TEXT("No cold or consecutive holds"), bHeld && (Index == 0 || bHeldLast));
		TestFalse(TEXT("Holding never also requests interpolation"), Mesh->RequestedRemoteInterpolationThisFrame());
		TestTrue(TEXT("Graph update keeps montage time advancing"), Anim->Montage_GetPosition(Attack) > PreviousPosition);
		Held += bHeld;
		bHeldLast = bHeld;
	}
	if (!TestTrue(TEXT("Eligible remote visual pose is actually held"), Held > 0))
	{
		AddInfo(FString::Printf(TEXT("Frame=%llu dispatch=%llu evaluated=%llu rootMotion=%llu budget=%d urgent=%d visual=%d"),
			GFrameCounter, Mesh->LastRemotePoseDispatch, Mesh->LastRemoteEvaluation, Mesh->RequiredRootMotionFrame,
			Mesh->bAllowProjectBudget, Coordinator->HasUrgentRemoteAnimationUpdate(), Mesh->HasRemoteVisualPoseDemand()));
	}
	Mesh->RemoteEvaluationGrant = GFrameCounter + 1;
	Step(true, true, .10f);
	TestFalse(TEXT("A long tick always evaluates"), Mesh->HeldRemoteVisualPoseThisFrame());
	TestEqual(TEXT("Long tick seeds the next short tick"), Mesh->LastRemoteEvaluation, GFrameCounter);
	// UE can refresh bones while the animation clock is paused. This does
	// not supply a new pose for the first frame after resuming playback.
	Mesh->bPauseAnims = true;
	Mesh->RemoteEvaluationGrant = GFrameCounter + 1;
	const float PausedAt = Anim->Montage_GetPosition(Attack);
	Step(true);
	Mesh->bPauseAnims = false;
	TestEqual(TEXT("Pause preserves montage time"), Anim->Montage_GetPosition(Attack), PausedAt);
	TestTrue(TEXT("A paused tick cannot seed pose reuse"), Mesh->LastRemoteEvaluation != GFrameCounter);
	Mesh->RemoteEvaluationGrant = GFrameCounter + 1;
	Step(true);
	TestFalse(TEXT("Resume refreshes the pose immediately"), Mesh->HeldRemoteVisualPoseThisFrame());
	TestTrue(TEXT("The montage resumes"), Anim->Montage_GetPosition(Attack) > PausedAt);
	const FScopedCVar<int32> MontageClock(RemoteHoldName, 2, TEXT("MontageClock"));
	Mesh->SetLastRenderTime(-100.f);
	bool bLastClock = false;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		Follower->SetLastRenderTime(World->GetTimeSeconds());
		Mesh->RemoteEvaluationGrant = GFrameCounter + 1;
		const float Position = Anim->Montage_GetPosition(Attack);
		Step(true);
		const bool bClock = Mesh->AdvancedMontageOnlyThisFrame();
		TestFalse(TEXT("Clock-only ticks cannot be consecutive"), bClock && bLastClock);
		TestTrue(TEXT("Clock-only ticks preserve the visible evaluation budget"), !bClock || Mesh->HeldRemoteVisualPoseThisFrame());
		TestTrue(TEXT("Montage time advances on each granted tick"), Anim->Montage_GetPosition(Attack) > Position);
		TestEqual(TEXT("No temporary visibility mode survives TickPose"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
		bLastClock = bClock;
	}
	int32 Consecutive = 0, Longest = 0;
	for (int32 Index = 0; Index < 9; ++Index)
	{
		Follower->SetLastRenderTime(World->GetTimeSeconds());
		Mesh->RemoteEvaluationGrant = Budget->CrowdFrame = GFrameCounter + 1;
		Budget->CrowdWork = ProjectJ::CrowdWork::ExtendMontageClock | ProjectJ::CrowdWork::IndexOnlyPoseAnnotations;
		Mesh->ObservedDistanceTier = 1.f;
		const float Position = Anim->Montage_GetPosition(Attack);
		Step(true);
		Consecutive = Mesh->AdvancedMontageOnlyThisFrame() ? Consecutive + 1 : 0;
		Longest = FMath::Max(Longest, Consecutive);
		TestTrue(TEXT("Staggered pose always advances the montage"), Anim->Montage_GetPosition(Attack) > Position);
		TestTrue(TEXT("Second clock still holds the matching bones"),
			!Mesh->AdvancedMontageOnlyThisFrame() || Mesh->HeldRemoteVisualPoseThisFrame());
	}
	TestEqual(TEXT("Visible bodies never reuse a hidden montage clock"), Longest, 0);
	Budget->CrowdWork = 0;
	Mesh->RequestAnimationUpdate(Follower, EProject_JAnimationUpdateRequirement::GameplayPose);
	Mesh->RemoteEvaluationGrant = GFrameCounter + 1;
	Step(true);
	TestFalse(TEXT("A fresh socket request prevents montage-only dispatch"), Mesh->AdvancedMontageOnlyThisFrame());
	TestFalse(TEXT("Socket request supersedes a previously issued grant"), Mesh->HeldRemoteVisualPoseThisFrame());
	TestTrue(TEXT("The socket reader restores gameplay quality"), SourceAnim->GetCurrentOptimizationPolicy().Tier == EProject_JAnimBudgetTier::Near);
	Mesh->ReleaseAnimationUpdate(Follower);
	Step(true);
	TestFalse(TEXT("Expired grant cannot suppress a fresh evaluation"), Mesh->HeldRemoteVisualPoseThisFrame());
	// The slot leaves the active lookup as soon as blending starts. Its
	// underlying graph must keep updating while visual bones alternate.
	Anim->Montage_Stop(.25f, Attack);
	int32 TailHolds = 0;
	bool bPreviousHold = false;
	for (int32 Frame = 0; Frame < 6; ++Frame)
	{
		Follower->SetLastRenderTime(World->GetTimeSeconds());
		Mesh->RemoteEvaluationGrant = GFrameCounter + 1;
		Step(true);
		TestTrue(TEXT("The same tail is still blending"), Anim->IsAnyMontagePlaying() && !Anim->GetCurrentActiveMontage());
		TestFalse(TEXT("Blend-out always updates the graph"), Mesh->AdvancedMontageOnlyThisFrame());
		const bool bHold = Mesh->HeldRemoteVisualPoseThisFrame();
		TestFalse(TEXT("A tail needs a fresh predecessor and cannot hold twice"), bHold && (Frame == 0 || bPreviousHold));
		bPreviousHold = bHold;
		TailHolds += bHold;
	}
	TestTrue(TEXT("A fading remote slot retains its visual budget"), TailHolds > 0);
	Mesh->RequestAnimationUpdate(Follower, EProject_JAnimationUpdateRequirement::GameplayPose);
	Mesh->RemoteEvaluationGrant = GFrameCounter + 1;
	Step(true);
	TestFalse(TEXT("Gameplay overrides tail reuse"), Mesh->HeldRemoteVisualPoseThisFrame());
	Mesh->ReleaseAnimationUpdate(Follower);
	{
		const FScopedCVar<int32> DisableEarly(EarlyLeaderName, 0, TEXT("DisableEarly"));
		Budget->Refresh();
		TestEqual(TEXT("Switch restores the post-camera path"), Mesh->PrimaryComponentTick.TickGroup.GetValue(), TG_PostUpdateWork);
	}
	Follower->SetLastRenderTime(-100.f);
	Step(false);
	Coordinator->RequestUrgentRemoteAnimationUpdate(.5f);
	TestEqual(TEXT("Urgent publication immediately restores full pose"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	Anim->Montage_Stop(0.f, Attack);
	for (int32 Frame = 0; Frame < 18; ++Frame) Step(false);
	TestFalse(TEXT("The fading instance drains"), Anim->IsAnyMontagePlaying());
	TestEqual(TEXT("Ending the montage restores the saved bone policy"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	TestEqual(TEXT("Ending the montage restores the original tick group"), Mesh->PrimaryComponentTick.TickGroup.GetValue(), InitialTickGroup);

	// An independent clock reader can outlive the offscreen montage. Its
	// timing request alone may not demote an authored full-pose baseline.
	for (int32 Frame = 0; Frame < 20 && Coordinator->HasUrgentRemoteAnimationUpdate(); ++Frame) Step(false);
	if (!TestTrue(TEXT("A second attack starts"), Anim->Montage_Play(Attack) > 0.f)) return false;
	Step(false);
	TestEqual(TEXT("Visible replay retains its own full pose"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	Mesh->RequestAnimationUpdate(Follower, EProject_JAnimationUpdateRequirement::MontageTiming);
	Anim->Montage_Stop(0.f, Attack);
	for (int32 Frame = 0; Frame < 3; ++Frame) Step(false);
	TestFalse(TEXT("The montage releases its request"), Mesh->bMontageUpdateRequirement);
	TestTrue(TEXT("The independent clock reader is still active"), Mesh->HasTimingOnlyDemand());
	TestEqual(TEXT("The expired visibility decision no longer limits the reader"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	Mesh->ReleaseAnimationUpdate(Follower);
	TestEqual(TEXT("Releasing the last reader preserves the baseline"), Mesh->VisibilityBasedAnimTickOption, AlwaysTickPoseAndRefreshBones);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJAuditMountedClothTest, "ProjectJ.AuditFollowup.RemoteMoverRiderCloth", UpdateTestFlags)
bool FProjectJAuditMountedClothTest::RunTest(const FString&)
{
	auto* World = UWorld::CreateWorld(EWorldType::PIE, false);
	GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::LevelTransition); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	auto* Mount = World->SpawnActor<AProject_JMountMoverPawn>(FVector(250, 0, 100), FRotator::ZeroRotator);
	auto* Rider = World->SpawnActor<AProject_JSpellbladeCharacter>(FVector(0, 0, 100), FRotator::ZeroRotator);
	auto* State = World->SpawnActor<APlayerState>();
	auto* ReplicatedRider = FindFProperty<FObjectPropertyBase>(AProject_JMountMoverPawn::StaticClass(), TEXT("Rider"));
	if (!Mount || !Rider || !State || !ReplicatedRider) return false;
	World->InitializeActorsForPlay(FURL());
	World->GetWorldSettings()->NotifyBeginPlay();
	World->SetPlayInEditorInitialNetMode(NM_Client);
	Mount->SetRole(ROLE_SimulatedProxy);
	Rider->SetRole(ROLE_SimulatedProxy);
	Mount->SetPlayerState(State);
	ReplicatedRider->SetObjectPropertyValue_InContainer(Mount, Rider);
	TestTrue(TEXT("Rider attaches to the Mover mount"), Rider->AttachToActor(Mount, FAttachmentTransformRules::KeepWorldTransform));
	TestEqual(TEXT("PIE fixture models a simulated remote client"), Rider->GetNetMode(), NM_Client);
	TestFalse(TEXT("A settled remote Mover rider is eligible for cloth budgeting"), ProjectJ::Animation::IsClothExecutionProtected(Rider));
	ReplicatedRider->SetObjectPropertyValue_InContainer(Mount, nullptr);
	TestTrue(TEXT("An unsettled rider still receives the ownership protection"), ProjectJ::Animation::IsClothExecutionProtected(Rider));
	return !HasAnyErrors();
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJRewindSchedulingTest, "ProjectJ.Internal.Updates.RewindScheduling", UpdateTestFlags)
bool FProjectJRewindSchedulingTest::RunTest(const FString&)
{
	FUpdateOwnershipWorld Scope;
	auto* Owner = Scope.World->SpawnActor<ACharacter>();
	Owner->GetCharacterMovement()->SetComponentTickEnabled(false);
	auto* Rewind = NewObject<UProject_JServerSideRewindComponent>(Owner);
	Rewind->MaxRecordTime = 10.0f;
	Rewind->RecordRateHz = 30.0f;
	Rewind->RegisterComponent();
	auto* Remote = Scope.World->SpawnActor<ACharacter>();
	Remote->SetReplicates(true);
	Remote->SwapRoles(); // Spawn has already consumed ExchangeNetRoles' one-shot guard.
	TestEqual(TEXT("Fixture models a simulated proxy"), Remote->GetLocalRole(), ROLE_SimulatedProxy);
	auto* RemoteRewind = NewObject<UProject_JServerSideRewindComponent>(Remote);
	RemoteRewind->RegisterComponent();
	Scope.BeginPlay();
	TestFalse(TEXT("Remote actors do not schedule capture"), RemoteRewind->IsComponentTickEnabled());
	TestEqual(TEXT("Remote actors allocate no history"), RemoteRewind->PoseHistory.Num(), 0);
	TestEqual(TEXT("Capture follows movement and physics"), Rewind->PrimaryComponentTick.TickGroup.GetValue(), TG_PostPhysics);
	TestTrue(TEXT("Engine owns the authored record interval"), FMath::IsNearlyEqual(Rewind->GetComponentTickInterval(), 1.0f / 30));
	for (int32 Frame = 0; Frame < 120; ++Frame)
	{
		Owner->SetActorLocation(FVector(Frame, 0, 100));
		Scope.Step(1.0f / 120);
	}
	TestTrue(TEXT("120 frames produce approximately 30 real poses, not 120 polls"), Rewind->PoseHistoryCount >= 28 && Rewind->PoseHistoryCount <= 32);
	const int32 BeforeHitch = Rewind->PoseHistoryCount;
	Scope.Step(0.2f);
	TestEqual(TEXT("A hitch records one actual pose, without fabricated catch-up history"), Rewind->PoseHistoryCount, BeforeHitch + 1);
	Rewind->ResetHistory();
	TestEqual(TEXT("Teleport reset clears history"), Rewind->PoseHistoryCount, 0);
	for (int32 Frame = 0; Frame < 12; ++Frame) { Scope.Step(1.0f / 120); }
	TestTrue(TEXT("The interval resumes after reset"), Rewind->PoseHistoryCount > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJUrgentAnimationWindowTest, "ProjectJ.Internal.Updates.UrgentAnimationWindow", UpdateTestFlags)
bool FProjectJUrgentAnimationWindowTest::RunTest(const FString&)
{
	FUpdateOwnershipWorld Scope;
	auto* Owner = Scope.World->SpawnActor<AProject_JSpellbladeCharacter>();
	if (!TestNotNull(TEXT("Current player pawn spawned"), Owner)) return false;
	auto* Coordinator = Owner->FindComponentByClass<UProject_JAnimationUpdateCoordinatorComponent>();
	auto* Mesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(Owner->GetMesh());
	if (!TestNotNull(TEXT("Current pawn owns the coordinator"), Coordinator) ||
		!TestNotNull(TEXT("Current pawn uses the budgeted skeletal mesh"), Mesh)) return false;
	Mesh->bAllowProjectBudget = false;
	Scope.BeginPlay();
	Owner->SetRole(ROLE_SimulatedProxy);
	TestEqual(TEXT("Urgent-window fixture models a simulated proxy"), Owner->GetLocalRole(), ROLE_SimulatedProxy);
	Mesh->bEnableUpdateRateOptimizations = true;
	Coordinator->RequestUrgentRemoteAnimationUpdate(0.5f);
	TestFalse(TEXT("Urgent presentation temporarily bypasses URO"), Mesh->bEnableUpdateRateOptimizations);
	Scope.Step(0.1f);
	Coordinator->RequestUrgentRemoteAnimationUpdate(0.01f);
	Coordinator->RequestUrgentRemoteAnimationUpdate(0.0f);
	Coordinator->RequestUrgentRemoteAnimationUpdate(-1.0f);
	Coordinator->RequestUrgentRemoteAnimationUpdate(std::numeric_limits<float>::quiet_NaN());
	Coordinator->RequestUrgentRemoteAnimationUpdate(std::numeric_limits<float>::infinity());
	TestTrue(TEXT("Short and invalid requests cannot shorten the active window"),
		Scope.World->GetTimerManager().GetTimerRemaining(Coordinator->RestoreAnimationUpdateRateTimer) >= 0.39f);
	for (int32 Frame = 0; Frame < 8; ++Frame) { Scope.Step(0.1f); }
	TestTrue(TEXT("The original mesh policy is restored on expiry"), Mesh->bEnableUpdateRateOptimizations);
	using EPose = UProject_JAnimationUpdateCoordinatorComponent::EUrgentPose;
	Coordinator->RequestUrgentRemoteAnimationUpdate(.12f, EPose::Takeoff);
	TestFalse(TEXT("A ground sample cannot settle a takeoff"), Coordinator->CompleteAirPose(*Mesh, false));
	TestTrue(TEXT("Takeoff releases only after an airborne sample"), Coordinator->CompleteAirPose(*Mesh, true));
	TestTrue(TEXT("The original policy is returned and the timer retired"), Mesh->bEnableUpdateRateOptimizations &&
		!Scope.World->GetTimerManager().IsTimerActive(Coordinator->RestoreAnimationUpdateRateTimer));
	Coordinator->RequestUrgentRemoteAnimationUpdate(.12f, EPose::Takeoff);
	Coordinator->RequestUrgentRemoteAnimationUpdate(.12f, EPose::Landing);
	TestFalse(TEXT("The new landing supersedes takeoff"), Coordinator->CompleteAirPose(*Mesh, true));
	TestTrue(TEXT("Ground settles the landing"), Coordinator->CompleteAirPose(*Mesh, false));
	Coordinator->RequestUrgentRemoteAnimationUpdate(.12f, EPose::Landing);
	TestTrue(TEXT("Air edge alone can request the reduced visual cadence"), Coordinator->IsExclusiveAirUpdate());
	Coordinator->RequestUrgentRemoteAnimationUpdate(.05f);
	Coordinator->RequestUrgentRemoteAnimationUpdate(.2f, EPose::Takeoff);
	TestFalse(TEXT("A matching sample cannot end a mixed window"), Coordinator->CompleteAirPose(*Mesh, true));
	TestFalse(TEXT("Overlapping presentation preserves full rate even after another edge"), Coordinator->IsExclusiveAirUpdate());
	for (int32 Frame = 0; Frame < 4; ++Frame) Scope.Step(.1f);
	TestFalse(TEXT("Expired window cannot authorize reuse"), Coordinator->IsExclusiveAirUpdate());
	TestTrue(TEXT("Air window restores original URO"), Mesh->bEnableUpdateRateOptimizations);
	Mesh->bEnableUpdateRateOptimizations = false;
	Coordinator->RequestUrgentRemoteAnimationUpdate(0.1f);
	for (int32 Frame = 0; Frame < 3; ++Frame) { Scope.Step(0.1f); }
	TestFalse(TEXT("An originally disabled URO policy stays disabled"), Mesh->bEnableUpdateRateOptimizations);
	Mesh->bEnableUpdateRateOptimizations = true;
	Coordinator->RequestUrgentRemoteAnimationUpdate(1.0f);
	Coordinator->UnregisterComponent();
	TestTrue(TEXT("Unregistration restores the mesh's authored URO immediately"), Mesh->bEnableUpdateRateOptimizations);
	Coordinator->RequestUrgentRemoteAnimationUpdate(1.0f);
	TestFalse(TEXT("Late replicated requests cannot reopen an unregistered window"), Coordinator->HasUrgentRemoteAnimationUpdate());
	TestTrue(TEXT("Late requests preserve the restored mesh policy"), Mesh->bEnableUpdateRateOptimizations);
	Coordinator->RegisterComponent();
	Coordinator->RequestUrgentRemoteAnimationUpdate(1.0f);
	TestTrue(TEXT("Registration permits new urgent requests"), Coordinator->HasUrgentRemoteAnimationUpdate());
	Coordinator->DestroyComponent();
	TestTrue(TEXT("Component teardown releases its override immediately"), Mesh->bEnableUpdateRateOptimizations);
	return !HasAnyErrors();
}
#endif
