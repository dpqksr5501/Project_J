#if WITH_DEV_AUTOMATION_TESTS
#include "Components/Project_JAvatarAppearanceComponent.h"
#include "Components/Project_JEquipmentRuntimeComponent.h"
#include "Components/Project_JModularMeshComponent.h"
#include "Equipment/Project_JEquipmentItemDefinition.h"
#include "System/Project_JVisualAssetSubsystem.h"
#include "Project_JPlayerCharacter.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimInstance.h"
#include "Animation/MorphTarget.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "SkinnedAssetCompiler.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJAppearanceContract,
	"ProjectJ.PlayerLocomotion.Appearance.AuthorityAndPresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJAppearanceContract::RunTest(const FString&)
{
	auto* Class = LoadClass<AProject_JPlayerCharacter>(nullptr,
		TEXT("/Game/Character_BPs/Spellblade/BP_Spellblade.BP_Spellblade_C"));
	if (!TestNotNull(TEXT("Production avatar class"), Class)) return false;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Avatar = World->SpawnActor<AProject_JPlayerCharacter>(Class);
	if (!TestNotNull(TEXT("Production avatar"), Avatar)) return false;
	auto* Runtime = Avatar->FindComponentByClass<UProject_JEquipmentRuntimeComponent>();
	auto* Service = World->GetSubsystem<UProject_JVisualAssetSubsystem>();
	// The runtime resolves the avatar's single authored appearance owner.
	// Registering a second test component would receive no slot callbacks.
	const TInlineComponentArray<UProject_JAvatarAppearanceComponent*> Looks(Avatar);
	if (!TestEqual(TEXT("One authored appearance owner"), Looks.Num(), 1)) return false;
	auto* Look = Looks[0];
	auto* Body = Look->ResolvePart(TEXT("Body"));
	if (!TestNotNull(TEXT("Existing equipment runtime"), Runtime) || !TestNotNull(TEXT("Visual admission"), Service) ||
		!TestNotNull(TEXT("Body slot"), Body)) return false;
	TestTrue(TEXT("Body styling targets the visible animated mesh"), Body == Avatar->GetMesh() && !Body->bHiddenInGame);
	auto* Armor = Body->GetSkeletalMeshAsset();
	if (!TestNotNull(TEXT("Armored production body"), Armor)) return false;
	// Wardrobe swaps require graph-free followers. Keep the production body
	// and its post process intact, and clear the graph only on our private copy.
	auto* Face = DuplicateObject<USkeletalMesh>(Armor, GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), USkeletalMesh::StaticClass(), TEXT("AppearanceSlot")));
	if (!TestNotNull(TEXT("Private modular follower"), Face)) return false;
	USkinnedAsset* Parts[] = {Face};
	FSkinnedAssetCompilingManager::Get().FinishCompilation(Parts);
	Face->SetPostProcessAnimBlueprint(nullptr);
	Face->SetPhysicsAsset(nullptr);
	auto* Hair = NewObject<UProject_JModularMeshComponent>(Avatar);
	Avatar->AddInstanceComponent(Hair);
	Hair->ComponentTags.Add(TEXT("FixtureHead"));
	Hair->SetDisablePostProcessBlueprint(true);
	Hair->SetSkeletalMeshAsset(Face);
	Hair->AttachAndSetLeader(Body);
	Hair->RegisterComponent();
	if (!TestTrue(TEXT("Registered head slot resolves uniquely"), Look->ResolvePart(TEXT("FixtureHead")) == Hair)) return false;
	const int32 Baseline = Service->GetLeaseCount();
	auto& Option = Look->Styles.Add(TEXT("ShortHair"));
	Option.Group = TEXT("Hair");
	auto& Change = Option.Parts.AddDefaulted_GetRef();
	Change.Part = TEXT("FixtureHead");
	Change.Mesh = Armor; // The lease is revoked before this streamable asset can be installed.
	auto& Conflict = Look->Styles.Add(TEXT("LongHair"));
	Conflict.Group = TEXT("Hair");
	FProject_JAppearanceSelection Selection;
	auto& Invalid = Look->Styles.Add(TEXT("ReplaceOwner"));
	Invalid.Group = TEXT("Outfit");
	auto& Replacement = Invalid.Parts.AddDefaulted_GetRef();
	Replacement.Part = TEXT("Body");
	Replacement.Mesh = Face;
	Selection.Styles = {TEXT("ReplaceOwner")};
	TestFalse(TEXT("Reject replacement of the pose owner before replication or streaming"), Look->SetAppearance(Selection));
	Selection.Styles = {TEXT("Unknown")};
	TestFalse(TEXT("No arbitrary IDs"), Look->SetAppearance(Selection));
	Selection.Styles = {TEXT("ShortHair"), TEXT("LongHair")};
	TestFalse(TEXT("One option per group"), Look->SetAppearance(Selection));
	Selection.Styles = {TEXT("ShortHair")};
	TestTrue(TEXT("Approved choice retained before BeginPlay"), Look->SetAppearance(Selection));
	TestEqual(TEXT("Pre-initialization has no lease"), Service->GetLeaseCount(), Baseline);
	Look->bActive = FApp::CanEverRender();
	Look->RefreshAppearance();
	if (!FApp::CanEverRender())
	{
		TestEqual(TEXT("Headless clients do not stream customization"), Service->GetLeaseCount(), Baseline);
		return true;
	}
	TestEqual(TEXT("Async lease"), Service->GetLeaseCount(), Baseline + 1);
	Selection = {};
	TestTrue(TEXT("Revoke before delivery"), Look->SetAppearance(Selection));
	TestEqual(TEXT("Revoke releases lease"), Service->GetLeaseCount(), Baseline);
	TestTrue(TEXT("Original face retained"), Hair->GetSkeletalMeshAsset() == Face);

	// A second asset with real skin weights and a transient binding for testing morph weights.
	// No project Skeleton, material or graphics asset is saved by this test.
	auto* HairAsset = DuplicateObject<USkeletalMesh>(Face, GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), USkeletalMesh::StaticClass(), TEXT("HairTrial")));
	USkinnedAsset* Assets[] = {HairAsset};
	FSkinnedAssetCompilingManager::Get().FinishCompilation(Assets);
	const FName MorphName(TEXT("FixtureJaw"));
	auto* Morph = NewObject<UMorphTarget>(HairAsset, MorphName);
	HairAsset->GetMorphTargets().Add(Morph);
	HairAsset->InitMorphTargets(true);
	if (!TestNotNull(TEXT("Transient shape binding"), HairAsset->FindMorphTarget(MorphName))) return false;
	Look->Styles.FindChecked(TEXT("ShortHair")).Parts[0].Mesh = HairAsset;
	auto& Tint = Look->Tints.Add(TEXT("Iris"));
	Tint.Part = TEXT("FixtureHead");
	// Two independently addressable surfaces exercise region masks without
	// coupling the wardrobe API to the source artist's material names.
	TArray<int32> Slots;
	for (int32 Index = 0; Index < Face->GetMaterials().Num(); ++Index)
	{
		const FSkeletalMaterial& Mat = Face->GetMaterials()[Index];
		if (Mat.MaterialInterface && !Mat.MaterialSlotName.IsNone() && Hair->GetMaterialIndex(Mat.MaterialSlotName) == Index)
			Slots.Add(Index);
	}
	if (!TestTrue(TEXT("Independent tint and coverage slots"), Slots.Num() >= 2)) return false;
	const int32 Slot = Slots[0];
	const int32 HairIndex = Slots[1];
	Tint.MaterialSlot = Face->GetMaterials()[Slot].MaterialSlotName;
	Tint.VectorParameter = TEXT("FixtureIrisTint");
	auto* Eye = NewObject<UMaterial>(GetTransientPackage());
	auto* Param = NewObject<UMaterialExpressionVectorParameter>(Eye);
	Param->ParameterName = Tint.VectorParameter;
	Param->DefaultValue = FLinearColor::White;
	Eye->GetExpressionCollection().AddExpression(Param);
	Eye->GetEditorOnlyData()->BaseColor.Connect(0, Param);
	Eye->UpdateCachedExpressionData();
	Hair->SetMaterial(Slot, Eye);
	auto& Shape = Look->Shapes.Add(TEXT("Jaw"));
	Shape.Morph = MorphName;
	Shape.Maximum = .75f;
	Selection.Styles = {TEXT("ShortHair")};
	Selection.Colors.Add(TEXT("Iris"), FColor::Green);
	Selection.Shapes.Add(TEXT("Jaw"), 255);
	// The transient object cannot be streamed from disk. Drive the same validated
	// commit boundary reached by the last successful visual-service callback.
	Look->bActive = false;
	const FName IrisParameter = Tint.VectorParameter;
	Look->Tints.Add(TEXT("Duplicate"), FProject_JAppearanceTint(Tint));
	Selection.Colors.Add(TEXT("Duplicate"), FColor::Red);
	TestFalse(TEXT("Two channels cannot own the same iris parameter"), Look->SetAppearance(Selection));
	Selection.Colors.Remove(TEXT("Duplicate"));
	TestTrue(TEXT("Authoritative appearance"), Look->SetAppearance(Selection));
	Look->bActive = true;
	Look->Commit(Look->Generation);
	TestTrue(TEXT("Replacement owns the authored head component"), Hair->GetSkeletalMeshAsset() == HairAsset);
	TestTrue(TEXT("Leader unchanged"), Hair->LeaderPoseComponent.Get()==Avatar->GetMesh());
	TestEqual(TEXT("Calibrated morph weight"), Hair->GetMorphTarget(MorphName), .75f);
	FLinearColor Result;
	auto* Instance = Cast<UMaterialInstanceDynamic>(Hair->GetMaterial(Slot));
	TestTrue(TEXT("Only dedicated iris parameter changes"), Instance &&
		Instance->GetVectorParameterValue(FMaterialParameterInfo(IrisParameter),Result) && Result.Equals(FLinearColor::Green));
	TestEqual(TEXT("Replicable shape roundtrip"), Look->GetAppearance().Shapes.FindRef(TEXT("Jaw")), uint8(255));

	auto& Region = Look->Regions.Add(TEXT("HairSurface"));
	Region.Part = TEXT("FixtureHead");
	Region.MaterialSlot = Face->GetMaterials()[HairIndex].MaterialSlotName;
	const int32 HairSlot = Hair->GetMaterialIndex(Region.MaterialSlot);
	auto Add = [&](EProject_JEquipmentSlot ItemSlot)
	{
		auto* Def = NewObject<UProject_JEquipmentItemDefinition>(Runtime);
		Def->EquipmentSlot = ItemSlot;
		Def->EquipmentMesh = Armor;
		Def->CoveredAppearanceRegions.Add(TEXT("HairSurface"));
		Runtime->OnEquipmentEquipped(ItemSlot, Def);
		Runtime->OnEquipmentMeshLoaded(ItemSlot, Def);
		return Def;
	};
	auto* A = Add(EProject_JEquipmentSlot::Head);
	auto* B = Add(EProject_JEquipmentSlot::Accessory);
	TestFalse(TEXT("Registered cosmetics cover the requested hair slot"), Hair->IsMaterialSectionShown(HairSlot, 0));
	TestTrue(TEXT("The eye is not hidden"), Hair->IsMaterialSectionShown(Slot, 0));
	Runtime->OnEquipmentUnequipped(A->EquipmentSlot, A);
	TestFalse(TEXT("The second slot still covers it"), Hair->IsMaterialSectionShown(HairSlot, 0));
	Runtime->OnEquipmentUnequipped(B->EquipmentSlot, B);
	TestTrue(TEXT("Final unequip restores it"), Hair->IsMaterialSectionShown(HairSlot, 0));
	TestEqual(TEXT("Equipment leaves no visual lease"), Service->GetLeaseCount(), Baseline);
	TestTrue(TEXT("Equipment changes reuse the same iris MID"), Hair->GetMaterial(Slot)==Instance);
	Look->DestroyComponent();
	TestTrue(TEXT("Tear-down restores original head"), Hair->GetSkeletalMeshAsset()==Face);
	TestTrue(TEXT("Prior eye material restored"), Hair->GetMaterial(Slot)==Eye);
	TestEqual(TEXT("Morph cleared"), Hair->GetMorphTarget(MorphName), 0.f);
	return true;
}
#endif
