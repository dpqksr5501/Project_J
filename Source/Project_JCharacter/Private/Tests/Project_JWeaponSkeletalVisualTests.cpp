#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Components/Project_JWeaponPresentationComponent.h"
#include "Equipment/Project_JWeaponPresentationActor.h"
#include "Equipment/Project_JWeaponPresentationProfile.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Animation/Skeleton.h"
#include "HAL/IConsoleManager.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "Misc/App.h"
#include "Rendering/SkeletalMeshRenderData.h"

namespace Project_J::WeaponPresentation
{
 bool ResolveRigidGripInRoot(const USceneComponent*,FName,const USceneComponent*,FTransform&,FName&);
}

namespace
{
// Editor PIE does not expose the engine's LOD observation to Python.
FAutoConsoleCommandWithWorldAndArgs DumpWeaponLOD(
 TEXT("ProjectJ.WeaponLOD.Dump"), TEXT("Report automatic LOD selection for Spellblade weapon visuals in PIE."),
 FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
 {
  if (!World || World->WorldType != EWorldType::PIE || Args.Num() != 1) return;
  for (TActorIterator<AProject_JWeaponPresentationActor> Weapon(World); Weapon; ++Weapon)
  {
   const AActor* Owner = Weapon->GetOwner();
   if (!Owner) continue;
   for (const UMeshComponent* Visual : Weapon->GetVisualMeshes())
   {
    const auto* Mesh = Cast<USkeletalMeshComponent>(Visual);
    if (!Mesh || !Mesh->GetSkeletalMeshAsset() || !Mesh->ComponentHasTag(TEXT("Blade"))) continue;
    UE_LOG(LogTemp, Display, TEXT("WeaponLODSample id=%s owner=%s mesh=%s lod=%d forced=%d rendered=%d"),
     *Args[0], *Owner->GetName(), *Mesh->GetSkeletalMeshAsset()->GetName(),
     Mesh->GetPredictedLODLevel(), Mesh->GetForcedLOD(), Mesh->WasRecentlyRendered() ? 1 : 0);
   }
  }
 }));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJWeaponSkeletalVisualTest,"ProjectJ.Combat.WeaponSkeletalVisualLifecycle",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FProjectJWeaponSkeletalVisualTest::RunTest(const FString&)
{
 auto* Class=LoadClass<AProject_JWeaponPresentationActor>(nullptr,TEXT("/Game/Character_BPs/GreatSword/BP_Greatsword_Basic.BP_Greatsword_Basic_C"));
 auto* Drawn=LoadObject<USkeletalMesh>(nullptr,TEXT("/Game/Weapons/Spellblade/SK_Spellblade_longblade.SK_Spellblade_longblade"));
 auto* Sheathed=LoadObject<USkeletalMesh>(nullptr,TEXT("/Game/Weapons/Spellblade/SK_Spellblade_longblade_in.SK_Spellblade_longblade_in"));
 if (!TestNotNull(TEXT("Preserved Basic class"),Class) || !TestNotNull(TEXT("Drawn rig"),Drawn) || !TestNotNull(TEXT("Sheathed rig"),Sheathed)) return false;
 if (!TestNotNull(TEXT("Persistent drawn Skeleton"),Drawn->GetSkeleton()) || !TestNotNull(TEXT("Persistent sheath Skeleton"),Sheathed->GetSkeleton())) return false;
 TestEqual(TEXT("Variants share the saved independent weapon Skeleton"),Drawn->GetSkeleton(),Sheathed->GetSkeleton());
 TestEqual(TEXT("Shared Skeleton has the same complete eight-bone rig"),Drawn->GetSkeleton()->GetReferenceSkeleton().GetNum(),8);
 const auto* DrawnRender = Drawn->GetResourceForRendering();
 const auto* SheathedRender = Sheathed->GetResourceForRendering();
 if (TestNotNull(TEXT("Drawn blade render data"), DrawnRender) &&
     TestNotNull(TEXT("Sheathed blade render data"), SheathedRender))
 {
  const auto& Levels = SheathedRender->LODRenderData;
  TestTrue(TEXT("Both blade variants have the three production LODs"),
   Levels.Num() == 3 && DrawnRender->LODRenderData.Num() == Levels.Num());
  for (int32 LOD = 0; LOD < Levels.Num() && DrawnRender->LODRenderData.IsValidIndex(LOD); ++LOD)
  {
   AddInfo(FString::Printf(TEXT("Longblade LOD%d triangles: drawn=%d sheathed=%d"),
    LOD, DrawnRender->LODRenderData[LOD].GetTotalFaces(), Levels[LOD].GetTotalFaces()));
  }
  for (int32 LOD = 1; LOD < Levels.Num(); ++LOD)
  {
   TestTrue(TEXT("Each lower sheathed LOD reduces triangles"),
    Levels[LOD].GetTotalFaces() > 0 && Levels[LOD].GetTotalFaces() < Levels[LOD - 1].GetTotalFaces());
   TestTrue(TEXT("Sheathed LOD keeps the baseline required bones"), Levels[LOD].RequiredBones == Levels[0].RequiredBones);
   const auto* DrawnInfo = Drawn->GetLODInfo(LOD);
   const auto* SheathedInfo = Sheathed->GetLODInfo(LOD);
   if (TestNotNull(TEXT("Drawn LOD settings"), DrawnInfo) && TestNotNull(TEXT("Sheathed LOD settings"), SheathedInfo))
   {
    TestEqual(TEXT("Drawn and sheathed use the same screen thresholds"), SheathedInfo->ScreenSize.Default, DrawnInfo->ScreenSize.Default);
    TestEqual(TEXT("Drawn and sheathed use the same LOD hysteresis"), SheathedInfo->LODHysteresis, DrawnInfo->LODHysteresis);
   }
  }
 }
 const auto* Profile=LoadObject<UProject_JWeaponPresentationProfile>(nullptr,TEXT("/Game/DataAssetSets/Presentation/Spellblade/DA_Spellblade_Presentation.DA_Spellblade_Presentation"));
 auto* Body=LoadObject<USkeletalMesh>(nullptr,TEXT("/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader.SK_Spellblade_Leader"));
 if (TestNotNull(TEXT("Saved Spellblade presentation profile"),Profile) && TestNotNull(TEXT("Saved Spellblade attachment mesh"),Body))
 {
  const FName Stow=Profile->SheathedSocketName;
  TestTrue(TEXT("Spellblade's configured sheath anchor resolves on the production pose source"),
   !Stow.IsNone() && (Body->FindSocket(Stow) || Body->GetRefSkeleton().FindBoneIndex(Stow)!=INDEX_NONE));
 }
 UWorld* World=UWorld::CreateWorld(EWorldType::Game,false);
 GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
 auto* Actor=World->SpawnActor<AProject_JWeaponPresentationActor>(Class);
 if (TestNotNull(TEXT("Spawn"),Actor))
 {
  auto* Legacy=Actor->GetWeaponMesh();
  TestTrue(TEXT("Basic still uses original serialized static subobject"),Legacy && Legacy->GetFName()==TEXT("WeaponMesh") && Legacy->GetStaticMesh());
  FProject_JWeaponSkeletalPart Part;
  Part.PartId=TEXT("Blade");Part.DrawnMesh=Drawn;Part.SheathedMesh=Sheathed;
  Actor->SkeletalParts.Add(Part);
  Actor->RerunConstructionScripts();
  TestEqual(TEXT("Legacy subobject identity survives reconstruction"),Actor->GetWeaponMesh(),Legacy);
  for (int32 Pass=0;Pass<6;++Pass)
  {
   const bool bDrawn=Pass%2==0;
   Actor->SetPresentationDrawnState(bDrawn);
   const auto Visuals=Actor->GetVisualMeshes();
   TestEqual(TEXT("Exactly one configured skeletal part plus the preserved static mesh"),Visuals.Num(),2);
   if (Visuals.Num()==2)
   {
    auto* Mesh=Cast<USkeletalMeshComponent>(Visuals[1]);
    TestNotNull(TEXT("Skinned visual retained"),Mesh);
    if (Mesh)
    {
     TestEqual(TEXT("Draw/sheath selects data, no duplicate actor"),Mesh->GetSkeletalMeshAsset(),bDrawn ? Drawn : Sheathed);
     TestEqual(TEXT("Reference pose part tick matches multi-LOD UpdateLODStatus requirement"),Mesh->IsComponentTickEnabled(),Mesh->GetSkeletalMeshAsset() && Mesh->GetSkeletalMeshAsset()->GetLODNum()>1);
     TestNull(TEXT("No character ABP on each weapon"),Mesh->GetAnimClass());
     TestEqual(TEXT("Cosmetic collision disabled"),Mesh->GetCollisionEnabled(),ECollisionEnabled::NoCollision);
    }
   }
  }
  Actor->RerunConstructionScripts();
  TInlineComponentArray<USkeletalMeshComponent*> Skinned(Actor);
  TestEqual(TEXT("Reconstruction does not leak registered parts"),Skinned.Num(),1);
  TestEqual(TEXT("Independent rig contains eight weapon bones, not the character rig"),Drawn->GetRefSkeleton().GetNum(),8);
  if (Skinned.Num()==1)
  {
   auto* Copy=DuplicateObject<USkeletalMesh>(Drawn,Actor);
   auto* Socket=NewObject<USkeletalMeshSocket>(Copy);
   Socket->SocketName=TEXT("ReferenceMountTest");Socket->BoneName=Copy->GetRefSkeleton().GetBoneName(0);
   Socket->RelativeLocation=FVector(2,3,4);
   Copy->GetMeshOnlySocketList().Add(Socket);
   Skinned[0]->SetSkeletalMesh(Copy);
   FTransform Before,After;FName Reason;
   TestTrue(TEXT("Root reference socket is an eligible fixed mount"),Project_J::WeaponPresentation::ResolveRigidGripInRoot(
    Skinned[0],Socket->SocketName,Actor->GetRootComponent(),Before,Reason));
   Actor->SetActorTransform(FTransform(FRotator(11,27,53),FVector(500,-200,900),FVector(1.5)));
   TestTrue(TEXT("Changing previous world mount leaves reference calibration unchanged"),Project_J::WeaponPresentation::ResolveRigidGripInRoot(
    Skinned[0],Socket->SocketName,Actor->GetRootComponent(),After,Reason) && Before.Equals(After,.001f));
   Socket->BoneName=Copy->GetRefSkeleton().GetBoneName(1);
   TestFalse(TEXT("Moving auxiliary bones cannot define the fixed mount"),Project_J::WeaponPresentation::ResolveRigidGripInRoot(
    Skinned[0],Socket->SocketName,Actor->GetRootComponent(),After,Reason));
  }
  Actor->Destroy();
 }
 auto* ProductionClass=LoadClass<AProject_JWeaponPresentationActor>(nullptr,TEXT("/Game/Character_BPs/Spellblade/BP_Spellblade_Weapon.BP_Spellblade_Weapon_C"));
 if (TestNotNull(TEXT("Saved production weapon BP"),ProductionClass))
 {
  auto* Production=World->SpawnActor<AProject_JWeaponPresentationActor>(ProductionClass);
  if (TestNotNull(TEXT("Production spawn"),Production))
  {
   TestNull(TEXT("Skeletal production does not duplicate the legacy static visual"),Production->GetWeaponMesh()->GetStaticMesh());
   for (bool bDrawn:{false,true,false,true})
   {
    Production->SetPresentationDrawnState(bDrawn);
    const auto Parts=Production->GetVisualMeshes();
    TestEqual(TEXT("Saved BP constructs blade and ornament exactly once"),Parts.Num(),2);
    for (auto* Part:Parts)
    {
     auto* Mesh=Cast<USkeletalMeshComponent>(Part);
     TestTrue(TEXT("Each production part has a persistent shared Skeleton"),Mesh && Mesh->GetSkeletalMeshAsset() && Mesh->GetSkeletalMeshAsset()->GetSkeleton()==Drawn->GetSkeleton());
     if (Mesh) TestEqual(TEXT("Production variants follow the same draw/sheath selection"),Mesh->GetSkeletalMeshAsset()->GetName().EndsWith(TEXT("_in")),!bDrawn);
    }
   }
   Production->Destroy();
  }
  if (FApp::CanEverRender() && Body)
  {
   // Exercise the runtime consumer. Draw and sheath deliberately use the
   // same valid socket after repair, so attachment alone cannot signal a retry.
   auto* Owner = World->SpawnActor<ACharacter>();
   if (TestNotNull(TEXT("Owner for weapon mount regression"), Owner))
   {
    Owner->GetMesh()->SetSkeletalMesh(Body);
    auto* Presentation = NewObject<UProject_JWeaponPresentationComponent>(Owner);
    auto* MountProfile = NewObject<UProject_JWeaponPresentationProfile>(Presentation);
    MountProfile->WeaponActorClass = ProductionClass;
    MountProfile->SheathedSocketName = TEXT("root");
    MountProfile->DrawnSocketName = TEXT("MissingWeaponMountForTest");
    MountProfile->bPreferVisualFollowerSockets = false;
    Presentation->OwnerPresentationProfile = MountProfile;
    Owner->AddInstanceComponent(Presentation);
    Presentation->RegisterComponent();
    Presentation->RefreshPresentation();
    auto* Mounted = Cast<AProject_JWeaponPresentationActor>(Presentation->GetSpawnedWeapon());
    if (TestNotNull(TEXT("Runtime consumer creates the production actor"), Mounted))
    {
     const auto* Root = Mounted->GetRootComponent();
     const auto HasBlade = [Mounted](const USkeletalMesh* Asset)
     {
      return Mounted->GetVisualMeshes().ContainsByPredicate([Asset](const UMeshComponent* Visual)
      {
       const auto* Mesh = Cast<USkeletalMeshComponent>(Visual);
       return Mesh && Mesh->ComponentHasTag(TEXT("Blade")) && Mesh->GetSkeletalMeshAsset() == Asset;
      });
     };
     TestTrue(TEXT("Fixture starts with a sheathed blade on its root socket"),
      Root->GetAttachParent() == Owner->GetMesh() && Root->GetAttachSocketName() == MountProfile->SheathedSocketName && HasBlade(Sheathed));
     AddExpectedMessagePlain(TEXT("Draw failed: no presentation mesh owns source socket 'MissingWeaponMountForTest'"),
      ELogVerbosity::Warning);
     Presentation->AttachWeaponToDrawnSocket();
     TestTrue(TEXT("Invalid draw retains the sheathed blade at its existing mount"),
      Root->GetAttachParent() == Owner->GetMesh() && Root->GetAttachSocketName() == MountProfile->SheathedSocketName && HasBlade(Sheathed));
     MountProfile->DrawnSocketName = MountProfile->SheathedSocketName;
     Presentation->RefreshPresentation();
     TestTrue(TEXT("A successful refresh applies the requested drawn blade without recreating the actor"),
      Presentation->GetSpawnedWeapon() == Mounted && Root->GetAttachParent() == Owner->GetMesh() && HasBlade(Drawn));
    }
   }
  }
 }
 World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
 return !HasAnyErrors();
}
#endif
