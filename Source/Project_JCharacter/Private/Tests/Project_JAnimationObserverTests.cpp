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
    TestTrue(TEXT("Remote action keeps body grips"), FarAttack.bEnableHandIK);
    TestTrue(TEXT("Even a far visual montage retains foot IK and the full body chain"), FarAttack.bEnableFootIK);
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
    using ProjectJ::Animation::VisiblePoseAdmissions;
    for (int32 Attackers : {0, 5, 24, 30, 50, 100, 199})
    {
        const int32 Remaining = 199 - Attackers;
        const int32 Grants = VisiblePoseAdmissions(Remaining, 1.f / 60.f, 40);
        TestTrue(TEXT("Rotates the residual population in nine frames during sustained attacks"),
            Grants * 9 >= Remaining && Grants <= Remaining);
    }
    TestEqual(TEXT("Low FPS respects the frame cap"), VisiblePoseAdmissions(199,.1f,40),40);
    TestEqual(TEXT("Fast clients retain a ten frame limit"), VisiblePoseAdmissions(199,.008f,40),20);
    TestEqual(TEXT("All ordinary slots survive ground combat"), ProjectJ::Animation::ReserveAirWork(20,0),20);
    TestEqual(TEXT("A continuous air storm cannot starve ordinary movement"), ProjectJ::Animation::ReserveAirWork(20,90),10);
    TestEqual(TEXT("Single bystander still moves"), ProjectJ::Animation::ReserveAirWork(1,90),1);
    ProjectJ::Animation::FSecondaryMotionObservation Secondary;
    Secondary.bAssetOptIn = true; Secondary.DistanceTier = 2.f;
    TestFalse(TEXT("Opted-in observed remote Far accessory simulation can yield"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.bLocal = true;
    TestTrue(TEXT("Actual local protection is independent of gameplay pose demand"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.bLocal = false; Secondary.DistanceTier = 1.f;
    TestFalse(TEXT("The default budget starts at Mid"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.MinDisableTier = 2;
    TestTrue(TEXT("A Far threshold preserves Mid"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.MinDisableTier = 3; Secondary.DistanceTier = 2.f;
    TestTrue(TEXT("Tier 3 must not be preempted by a hard-coded Far cutoff"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.DistanceTier = 3.f;
    TestFalse(TEXT("The selected threshold is inclusive"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.MinDisableTier = 0; Secondary.DistanceTier = 0.f;
    TestTrue(TEXT("Near is always protected"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
    Secondary.DistanceTier = 4.f;
    TestTrue(TEXT("Invalid observations never reduce quality"), ProjectJ::Animation::ResolveSecondaryMotionQuality(Secondary));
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
