#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Tests/Project_JMoverFrameFixture.h"
#include "Testing/Project_JAuthoredAnimationFixture.h"
#include "Components/Project_JAnimationUpdateCoordinatorComponent.h"
#include "Components/Project_JModularMeshComponent.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JCharacterAnimInstance.h"
#include "Animation/Project_JBodyAnimInstance.h"
#include "Animation/AnimClassInterface.h"
#include "Animation/Project_JCharacterAnimProfile.h"
#include "Animation/Project_JLocomotionProfile.h"
#include "System/Project_JCharacterAnimationBudgetSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/WorldSettings.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"
#include "UObject/StrongObjectPtr.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/CapsuleComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "RHI.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJAuthoredObserverProfile, "ProjectJ.Animation.Budget.AuthoredObserverProfile",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJAuthoredObserverProfile::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->InitializeActorsForPlay(FURL());
    World->GetWorldSettings()->NotifyBeginPlay(); World->GetWorldSettings()->NotifyMatchStarted();
    ON_SCOPE_EXIT
    {
        World->BeginTearingDown(); World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false); GEngine->DestroyWorldContext(World);
    };
    auto* Controller = World->SpawnActor<AAIController>();
    auto* State = World->SpawnActor<AProject_JPlayerState>();
    State->SetOwner(Controller); Controller->SetPlayerState(State);
    auto* Player = ProjectJAuthoredAnimationFixture::Spawn(World, Controller, State, FVector(4000, 0, 1000));
    if (!TestNotNull(TEXT("Authored production pawn exists"), Player)) return false;
    Controller->UnPossess(); Player->SetPlayerState(State);
    auto* Source = CastChecked<UProject_JBudgetedSkeletalMeshComponent>(Player->GetMesh());
    TestNotNull(TEXT("Production source runs the native Master"), Cast<UProject_JCharacterAnimInstance>(Source->GetAnimInstance()));
    auto* Viewer = World->SpawnActor<APlayerController>(); Viewer->SetAsLocalPlayerController();
    auto* Camera = World->SpawnActor<ACameraActor>(); Viewer->SetViewTarget(Camera);
    Viewer->PlayerCameraManager->UpdateCamera(0.f);
    auto* Service = World->GetSubsystem<UProject_JCharacterAnimationBudgetSubsystem>();
    Service->SetEnabledOverride(false);
    auto* Profile = NewObject<UProject_JCharacterAnimProfile>(Player);
    auto* Locomotion = NewObject<UProject_JLocomotionProfile>(Player);
    Profile->LocomotionProfile = Locomotion;
    const auto* OriginalProfile = Player->GetCharacterAnimProfile();
    auto* ProfileProperty = FindFProperty<FObjectProperty>(AProject_JPlayerCharacter::StaticClass(), TEXT("CharacterAnimProfile"));
    if (!TestNotNull(TEXT("Player profile property exists"), ProfileProperty)) return false;
    ProfileProperty->SetObjectPropertyValue_InContainer(Player, Profile);
    ON_SCOPE_EXIT { ProfileProperty->SetObjectPropertyValue_InContainer(Player, const_cast<UProject_JCharacterAnimProfile*>(OriginalProfile)); };
    Locomotion->AnimationBudget.NearDistance = 10000; Locomotion->AnimationBudget.MidDistance = 20000; Locomotion->AnimationBudget.FarDistance = 30000;
    Service->Refresh();
    TestEqual(TEXT("Authored profile's Near distance owns observer classification"), Source->GetAnimationDistanceTier(), 0.f);
    Locomotion->AnimationBudget.NearDistance = 1000; Locomotion->AnimationBudget.MidDistance = 2000; Locomotion->AnimationBudget.FarDistance = 3000;
    Service->Refresh();
    TestEqual(TEXT("Runtime profile changes are observed without a stale settings cache"), Source->GetAnimationDistanceTier(), 3.f);
    Source->InitAnim(true);
    TestEqual(TEXT("Animation reinitialization clears the observation"), Source->GetAnimationDistanceTier(), Player->GetSignificance());
    Service->Refresh();
    TestEqual(TEXT("Reinitialized Master resolves its current profile again"), Source->GetAnimationDistanceTier(), 3.f);
    Locomotion->AnimationBudget.MidDistance = 500;
    Service->Refresh();
    TestEqual(TEXT("Invalid authored distance ordering preserves Near"), Source->GetAnimationDistanceTier(), 0.f);
    Source->EnableExternalTickRateControl(true);
    Source->SetExternalTickRate(7);
    Service->SetEnabledOverride(true);
    TestFalse(TEXT("Project ABA cannot claim a mesh controlled by another allocator"),Source->IsManagedByBudget());
    TestTrue(TEXT("Foreign external control remains installed"),Source->IsUsingExternalTickRateControl());
    TestEqual(TEXT("Foreign external cadence is not overwritten"),Source->GetExternalTickRate(),7);
    Source->EnableExternalTickRateControl(false);
    Service->Refresh();
    TestTrue(TEXT("Project ABA can acquire after the external owner releases"),Source->IsManagedByBudget());
    Service->Refresh();
    TestTrue(TEXT("Project ABA does not reject its own external control"),Source->IsManagedByBudget());
    Service->SetEnabledOverride(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJVisualBudgetLifecycleTest, "ProjectJ.Animation.VisualBudget.Lifecycle",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJVisualBudgetLifecycleTest::RunTest(const FString&)
{
 auto* World = UWorld::CreateWorld(EWorldType::Game, false);
 GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
 ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
 auto* Class = LoadClass<AProject_JPlayerCharacter>(nullptr, ProjectJAuthoredAnimationFixture::AvatarClassPath());
 if (!Class) return false;
 auto* Avatar = World->SpawnActor<AProject_JPlayerCharacter>(Class);
 if (!TestNotNull(TEXT("Authored avatar"), Avatar)) return false;
 auto* Source = CastChecked<UProject_JBudgetedSkeletalMeshComponent>(Avatar->GetMesh());
 TestTrue(TEXT("The gameplay mesh owns visible pose dispatch"), Source->GetVisibleFlag() && !Source->bHiddenInGame && Source->bUseVisibleLeaderBudget);
 TestNotNull(TEXT("Body post process is installed"), Cast<UProject_JBodyAnimInstance>(Source->GetPostProcessInstance()));
 TInlineComponentArray<UProject_JModularMeshComponent*> Parts(Avatar);
 TestTrue(TEXT("The equipped body owns its skin and pose"), Source->GetSkinnedAsset() && !Source->LeaderPoseComponent.IsValid());
 TestTrue(TEXT("The integrated outfit has no extra modular skins"), Parts.IsEmpty() && Source->GetFollowerPoseComponents().IsEmpty());
 World->InitializeActorsForPlay(FURL());
 World->GetWorldSettings()->NotifyBeginPlay();
 auto* Service = World->GetSubsystem<UProject_JCharacterAnimationBudgetSubsystem>();
 Service->SetEnabledOverride(true);
 Source->RequestAnimationUpdate(Avatar,EProject_JAnimationUpdateRequirement::GameplayPose);
 Service->Refresh();
 TestTrue(TEXT("Gameplay reclaims the primary tick"), Source->IsComponentTickEnabled() && !Source->IsManagedByBudget());
 Source->ReleaseAnimationUpdate(Avatar);
 Service->SetEnabledOverride(false);
 TestTrue(TEXT("Disabling budget releases external control"), !Source->IsUsingExternalTickRateControl() && Source->IsComponentTickEnabled());
 World->EndPlay(EEndPlayReason::Quit);
 return true;
}
#endif
