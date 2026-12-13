#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JCharacterAnimInstance.h"
#include "Animation/Project_JAnimationQualityPolicy.h"
#include "System/Project_JCharacterAnimationBudgetSubsystem.h"
#include "Project_JNPCCharacter.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Tests/Project_JMoverFrameFixture.h"
#include "GameFramework/WorldSettings.h"
#include "SignificanceManager.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJAnimationObserverRuntime, "ProjectJ.Animation.Budget.ObserverRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJAnimationObserverRuntime::RunTest(const FString&)
{
    ProjectJ::Animation::FCombatPressure Pressure;
    Pressure.Observe(.080f);
    TestFalse(TEXT("One hitch cannot downgrade a crowd"), Pressure.bActive);
    for (int32 I = 0; I < 5; ++I) Pressure.Observe(.045f);
    TestTrue(TEXT("Sustained frame cost admits small bodies"), Pressure.bActive);
    Pressure.Observe(.032f);
    TestTrue(TEXT("Dead band avoids toggling"), Pressure.bActive);
    for (int32 I = 0; I < 30; ++I) Pressure.Observe(.016f);
    TestFalse(TEXT("Recovered frame cost restores quality"), Pressure.bActive);
    TestTrue(TEXT("Small remote proxy"), ProjectJ::Animation::SmallInView(2000., 180., 2., false));
    TestFalse(TEXT("Zoom protects readable detail"), ProjectJ::Animation::SmallInView(2000., 180., 4., false));
    TestFalse(TEXT("Missing perspective projection"), ProjectJ::Animation::SmallInView(2000., 180., 0., false));
    TestFalse(TEXT("Near body stays protected"), ProjectJ::Animation::SmallInView(1350., 160., 1., false));
    TestTrue(TEXT("Keep an admitted proxy in the hysteresis band"), ProjectJ::Animation::SmallInView(1800., 180., 3., true));
    ProjectJ::Animation::FQualityObservation Remote;
    Remote.bVisualMontage = Remote.bHasOwner = Remote.bRecentlyRendered = Remote.bHasSignificance = true;
    Remote.Significance = 2.f;
    const auto FarAttack = ProjectJ::Animation::ResolveSourceQuality(Remote);
    TestTrue(TEXT("The world distance tier applies to visual attacks"), FarAttack.Tier == EProject_JAnimBudgetTier::Far);
    TestTrue(TEXT("Remote action keeps grips and retargeting"), FarAttack.bEnableHandIK && FarAttack.bEnableRetargetIK && FarAttack.bEnableFollowerRetarget);
    TestTrue(TEXT("Even a far visual montage retains foot IK and the full body chain"), FarAttack.bEnableFootIK && FarAttack.RetargetLODThreshold == -1);
    Remote.bGameplayPose = true;
    const auto Gameplay = ProjectJ::Animation::ResolveSourceQuality(Remote);
    TestTrue(TEXT("Gameplay overrides the distant visual tier"), Gameplay.Tier == EProject_JAnimBudgetTier::Near && Gameplay.bEnableFootIK);
    int32 FirstFrame = 0, Periodic = 0, MaxInFrame = 0;
    float Discovery[200];
    for (int32 Index = 0; Index < 200; ++Index)
    {
        Discovery[Index] = -1.f;
        FirstFrame += ProjectJ::Animation::AdvanceMeshDiscovery(Discovery[Index], 0.f, Index);
    }
    for (int32 Frame = 0; Frame < 32; ++Frame)
    {
        int32 Due = 0;
        for (int32 Index = 0; Index < 200; ++Index)
            Due += ProjectJ::Animation::AdvanceMeshDiscovery(Discovery[Index], 1.f / 64.f, Index);
        Periodic += Due;
        MaxInFrame = FMath::Max(MaxInFrame, Due);
    }
    TestEqual(TEXT("Every newly bound actor discovers components immediately"), FirstFrame, 200);
    TestEqual(TEXT("Rescans preserve a half-second period"), Periodic, 200);
    TestTrue(TEXT("A simultaneous cohort does not scan together again"), MaxInFrame <= 12);
    using ProjectJ::Animation::VisibleLeaderAgeBoost;
    TestEqual(TEXT("A new evaluation releases accumulated priority"), VisibleLeaderAgeBoost(1.f, 100, 100), 0.f);
    TestTrue(TEXT("Near regular ABA eligibility starts at eight missed frames"),
        VisibleLeaderAgeBoost(0.f, 100, 93) < 1.f && VisibleLeaderAgeBoost(0.f, 100, 92) >= 1.f);
    TestTrue(TEXT("Mid does not compete for early near recovery"),
        VisibleLeaderAgeBoost(1.f, 100, 92) < 1.f && VisibleLeaderAgeBoost(1.f, 100, 84) >= 1.f);
    for (int32 Tier = 1; Tier <= 3; ++Tier)
    {
        const float Base = 1.f / (1.f + Tier);
        TestTrue(TEXT("Near wins for equal pose ages"),
            Base + VisibleLeaderAgeBoost(Tier, 100, 36) < 1.f + VisibleLeaderAgeBoost(0.f, 100, 36));
        TestTrue(TEXT("A visible overdue leader can compete even among continuously visible near bodies"),
            Base + VisibleLeaderAgeBoost(Tier, 100, 36) > 1.f + VisibleLeaderAgeBoost(0.f, 100, 96));
    }
    TestEqual(TEXT("Uninitialized age has bounded priority"), VisibleLeaderAgeBoost(1.f, 100, MAX_uint64),
        VisibleLeaderAgeBoost(1.f, 1024, 0));
    ProjectJ::Animation::FSecondaryMotionObservation Secondary;
    Secondary.bAssetOptIn = true; Secondary.DistanceTier = 2.f;
    TestFalse(TEXT("Opted-in observed remote Far accessory simulation can yield"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.bLocal = true;
    TestTrue(TEXT("Actual local protection is independent of gameplay pose demand"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.bLocal = false; Secondary.DistanceTier = 1.f;
    TestTrue(TEXT("Near/Mid accessory quality remains full"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.DistanceTier.Reset();
    TestTrue(TEXT("Unknown view observation preserves accessory quality"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.DistanceTier = 3.f; Secondary.bOptOut = true;
    TestTrue(TEXT("NoVisualBudget/actor opt-out preserves authored accessory policy"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.bOptOut = false; Secondary.bAssetOptIn = false;
    TestTrue(TEXT("Uninspected assets do not opt into new reductions"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.bAssetOptIn = true; Secondary.bEnabled = false;
    TestTrue(TEXT("Rollback restores the previous accessory admission"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.bRouteAllows = false;
    TestFalse(TEXT("No available body route cannot be resurrected by rollback"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->InitializeActorsForPlay(FURL());
    World->GetWorldSettings()->NotifyBeginPlay(); World->GetWorldSettings()->NotifyMatchStarted();
    ON_SCOPE_EXIT
    {
        World->BeginTearingDown(); World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
    };
    auto* Character = World->SpawnActor<AProject_JNPCCharacter>();
    Character->SetActorLocation(FVector(30000, 0, 0));
    Character->SetActorTickEnabled(false);
    // Keep the observer fixture stationary through the real Mover publication.
    // Component tick alone does not suspend Network Prediction simulation.
    TestTrue(TEXT("Publish stationary observer fixture"),ProjectJ::Tests::PublishMoverFrame(Character,MOVE_None));
    auto* Mesh = CastChecked<UProject_JBudgetedSkeletalMeshComponent>(Character->GetMesh());
    auto* Anim = NewObject<UProject_JCharacterAnimInstance>(Mesh);
    Anim->NativeInitializeAnimation();
    auto* Service = World->GetSubsystem<UProject_JCharacterAnimationBudgetSubsystem>();
    Service->SetEnabledOverride(false); // Observation must work without ABA ownership.
    auto* Viewer = World->SpawnActor<APlayerController>();
    Viewer->SetAsLocalPlayerController();
    auto* Camera = World->SpawnActor<ACameraActor>();
    Viewer->SetViewTarget(Camera);
    if (!TestNotNull(TEXT("Local view has a camera manager"), Viewer->PlayerCameraManager.Get())) return false;
    Viewer->PlayerCameraManager->UpdateCamera(0.f);
    for (int32 Frame = 0; Frame < 3; ++Frame)
    {
        Mesh->SetLastRenderTime(World->GetTimeSeconds());
        World->Tick(LEVELTICK_All, 1.f / 60);
    }
    Mesh->SetLastRenderTime(World->GetTimeSeconds());
    const float OriginalGlobalSignificance = Character->GetSignificance();
    const auto Far = Anim->BuildOptimizationPolicy();
    const auto* Manager = USignificanceManager::Get(World);
    AddInfo(FString::Printf(TEXT("ObserverRuntime LocalViews=1 Distance=30000 LegacyViewpoints=%d GlobalSignificance=%.1f AnimationTier=%d"),
        Manager ? Manager->GetViewpoints().Num() : -1, OriginalGlobalSignificance, int32(Far.Tier)));
    TestEqual(TEXT("Visible far character uses animation Far without manually injected significance"), Far.Tier, EProject_JAnimBudgetTier::Far);
    TestTrue(TEXT("Far still evaluates a visible body"), Far.bEnableFollowerRetarget);
    Mesh->RequestAnimationUpdate(Viewer, EProject_JAnimationUpdateRequirement::GameplayPose);
    TestTrue(TEXT("Gameplay pose retains hand and foot quality at any observer distance"),
        Anim->BuildOptimizationPolicy().bEnableHandIK && Anim->BuildOptimizationPolicy().bEnableFootIK);
    Mesh->ReleaseAnimationUpdate(Viewer);
    Camera->SetActorLocation(Character->GetActorLocation());
    Viewer->PlayerCameraManager->UpdateCamera(0.f);
    Service->Refresh();
    TestEqual(TEXT("Moving the actual view near restores Near"), Anim->BuildOptimizationPolicy().Tier, EProject_JAnimBudgetTier::Near);
    Camera->SetActorLocation(FVector::ZeroVector);
    Viewer->PlayerCameraManager->UpdateCamera(0.f);
    Service->Refresh();
    TestEqual(TEXT("The view can move far again"), Anim->BuildOptimizationPolicy().Tier, EProject_JAnimBudgetTier::Far);
    auto* SecondViewer = World->SpawnActor<APlayerController>();
    SecondViewer->SetAsLocalPlayerController();
    auto* SecondCamera = World->SpawnActor<ACameraActor>();
    SecondCamera->SetActorLocation(Character->GetActorLocation());
    SecondViewer->SetViewTarget(SecondCamera);
    SecondViewer->PlayerCameraManager->UpdateCamera(0.f);
    Service->Refresh();
    TestEqual(TEXT("Nearest local view wins when another local view is far"), Anim->BuildOptimizationPolicy().Tier, EProject_JAnimBudgetTier::Near);
    SecondViewer->Destroy(); SecondCamera->Destroy();
    Service->Refresh();
    TestEqual(TEXT("Removing the near view restores the remaining far view"), Anim->BuildOptimizationPolicy().Tier, EProject_JAnimBudgetTier::Far);
    Viewer->Possess(Character);
    TestEqual(TEXT("Local distance protection is immediate before the next observation pass"), Mesh->GetAnimationDistanceTier(), 0.f);
    TestEqual(TEXT("Local control keeps full quality regardless of camera distance"), Anim->BuildOptimizationPolicy().Tier, EProject_JAnimBudgetTier::Local);
    TestEqual(TEXT("Animation observation does not write the shared AI/BP significance"), Character->GetSignificance(), OriginalGlobalSignificance);
    Viewer->UnPossess();
    Viewer->Destroy(); Camera->Destroy();
    Service->Refresh();
    TestEqual(TEXT("No view clears the old observation and restores the existing tier"), Mesh->GetAnimationDistanceTier(), OriginalGlobalSignificance);
    if (auto* LegacyTier = FindFProperty<FFloatProperty>(AProject_JBaseCharacter::StaticClass(), TEXT("CurrentSignificance")))
    {
        LegacyTier->SetPropertyValue_InContainer(Character, 2.f);
        Service->Refresh();
        TestEqual(TEXT("No-view fixtures retain explicitly injected legacy tiers"), Mesh->GetAnimationDistanceTier(), 2.f);
        LegacyTier->SetPropertyValue_InContainer(Character, OriginalGlobalSignificance);
    }
    Service->UnregisterMesh(Mesh);
    TestEqual(TEXT("Unregister cannot retain an observer value"), Mesh->GetAnimationDistanceTier(), OriginalGlobalSignificance);
    Service->RegisterMesh(Mesh);
    Anim->NativeUninitializeAnimation();
    return true;
}
#endif
