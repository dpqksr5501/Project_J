#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/App.h"
#include "Project_JPlayerCharacter.h"
#include "Combat/Project_JGameplayAbility_Sprint.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "Animation/Project_JHandContact.h"
#include "Animation/Project_JBodyAnimInstance.h"
#include "Engine/SkeletalMesh.h"
#include "BoneControllers/AnimNode_RigidBody.h"
#include "ClothingAsset.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Animation/AnimBlueprint.h"
#include "Components/Project_JModularMeshComponent.h"
#include "Components/Project_JAnimationUpdateCoordinatorComponent.h"
#include "Components/Project_JPlayerInputBindingComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EdGraph/EdGraph.h"
#include "K2Node_CallFunction.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJPlayerMasterHierarchy,
	"ProjectJ.PlayerLocomotion.PlayerMasterHierarchy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJPlayerMasterHierarchy::RunTest(const FString&)
{
	auto* Master = LoadObject<UBlueprint>(nullptr, TEXT("/Game/Character_BPs/BP_Player_Master.BP_Player_Master"));
	auto* Child = LoadObject<UBlueprint>(nullptr, TEXT("/Game/Character_BPs/Spellblade/BP_Spellblade.BP_Spellblade"));
	auto* Anim = LoadObject<UAnimBlueprint>(nullptr, TEXT("/Game/Animation_Logic/ABPs/ABP_Player_Master.ABP_Player_Master"));
	if (!TestNotNull(TEXT("Shared player authoring base"), Master) ||
		!TestNotNull(TEXT("Existing production child identity"), Child) ||
		!TestNotNull(TEXT("Shared animation master"), Anim)) return false;
	TestEqual(TEXT("Master retains the player native contract"), Master->ParentClass.Get(), AProject_JPlayerCharacter::StaticClass());
	TestEqual(TEXT("Spellblade inherits the shared BP"), Child->ParentClass.Get(), Master->GeneratedClass.Get());
	for (auto* BP : {Master, Child})
	{
		TestTrue(TEXT("Saved player BP compiled cleanly"), BP->Status == BS_UpToDate);
		TestEqual(TEXT("No parallel BP state variables"), BP->NewVariables.Num(), 0);
		TArray<UEdGraph*> Graphs; BP->GetAllGraphs(Graphs);
		for (const auto* Graph : Graphs)
			for (const UEdGraphNode* Node : Graph->Nodes)
				TestFalse(TEXT("Modular binding has one native lifecycle owner"), Node->IsA<UK2Node_CallFunction>());
		const auto* Defaults = CastChecked<AProject_JPlayerCharacter>(BP->GeneratedClass->GetDefaultObject());
		ForEachObjectWithOuter(Defaults, [this](UObject* Object)
		{
			if (Object->HasAnyFlags(RF_ArchetypeObject))
				TestTrue(TEXT("Inherited inline archetypes can be referenced by child packages"), Object->HasAnyFlags(RF_Public));
		}, EGetObjectsFlags::IncludeNestedObjects);
		TestEqual(TEXT("One common locomotion graph"), Defaults->GetMesh()->GetAnimClass(), Anim->GeneratedClass.Get());
		TestNotNull(TEXT("Existing animation profile provides movement policy"), Defaults->GetLocomotionProfile());
		TestNull(TEXT("No avatar-local attribute object inherited from test BP"), Defaults->GetAttributeSet());
		const auto* Abilities = FindFProperty<FArrayProperty>(BP->GeneratedClass, TEXT("DefaultAbilities"));
		const auto* AbilityClass = Abilities ? CastField<FClassProperty>(Abilities->Inner) : nullptr;
		if (TestNotNull(TEXT("Avatar defaults provide ability classes for the authoritative ASC"), AbilityClass))
		{
			FScriptArrayHelper Authored(Abilities, Abilities->ContainerPtrToValuePtr<void>(Defaults));
			if (TestEqual(TEXT("Exactly one common avatar default is authored"), Authored.Num(), 1))
			{
				TestEqual(TEXT("Both player avatars supply the same common Sprint grant"),
					Cast<UClass>(AbilityClass->GetObjectPropertyValue(Authored.GetRawPtr(0))),
					UProject_JGameplayAbility_Sprint::StaticClass());
			}
		}
	}
	TestTrue(TEXT("Master owns typed native animation calculations"), Anim->ParentClass->IsChildOf(UProject_JPlayerAnimInstance::StaticClass()));
	TestEqual(TEXT("Master animation has no duplicate BP-owned state"), Anim->NewVariables.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJPlayerMasterAssembly,
	"ProjectJ.PlayerLocomotion.PlayerMasterAssembly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJPlayerMasterAssembly::RunTest(const FString&)
{
	auto* Class = LoadClass<AProject_JPlayerCharacter>(nullptr,
		TEXT("/Game/Character_BPs/Spellblade/BP_Spellblade.BP_Spellblade_C"));
	if (!TestNotNull(TEXT("Production child class"), Class)) return false;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	auto* Avatar = World->SpawnActor<AProject_JPlayerCharacter>(Class);
	if (TestNotNull(TEXT("Inherited avatar constructs"), Avatar))
	{
		TArray<UProject_JModularMeshComponent*> Parts; Avatar->GetComponents(Parts);
		auto* Body = Parts.IsEmpty() ? nullptr : Parts[0]->LeaderPoseComponent.Get();
		TestNotNull(TEXT("Authored modular parts have a pose owner"), Body);
		const bool bDirectBody = Body == Avatar->GetMesh();
		if(bDirectBody)TestEqual(TEXT("Direct equipment and recovery resolve the body's actual post-process controller"),
			Project_J::Animation::FindBodyContactController(Avatar->GetMesh()),Cast<UProject_JBodyAnimInstance>(Avatar->GetMesh()->GetPostProcessInstance()));
		const int32 BodyParts = Body && Body->bHiddenInGame ? 2 : (bDirectBody ? 1 : 0);
		TestEqual(TEXT("Eight clothing parts plus explicitly separated body pieces"), Parts.Num(), 8 + BodyParts);
		TestTrue(TEXT("Pose owner is the source or its one visual body"),
			Body && (bDirectBody || Body->GetAttachParent() == Avatar->GetMesh()));
		// Inspect the production input meshes. The hidden pose owner's predicted
		// LOD does not describe the rendered parts or Nanite's cluster selection.
		TMap<FName, FName> SimulatedBones;
		if (const auto* Controller = Project_J::Animation::FindBodyContactController(Avatar->GetMesh()))
		{
			for (TFieldIterator<FStructProperty> Prop(Controller->GetClass()); Prop; ++Prop)
			{
				if (Prop->Struct != FAnimNode_RigidBody::StaticStruct()) continue;
				const auto* Node = Prop->ContainerPtrToValuePtr<FAnimNode_RigidBody>(Controller);
				const auto* Physics = Node->OverridePhysicsAsset ? Node->OverridePhysicsAsset.Get() : Avatar->GetMesh()->GetPhysicsAsset();
				if (!TestNotNull(TEXT("Body solver has collision data"), Physics)) continue;
				int32 Dynamic = 0;
				for (const auto& Setup : Physics->SkeletalBodySetups)
				{
					if (!Setup || !(Setup->PhysicsType == PhysType_Simulated ||
						(Node->bUseDefaultAsSimulated && Setup->PhysicsType == PhysType_Default))) continue;
					TestFalse(TEXT("One solver owns each simulated bone"), SimulatedBones.Contains(Setup->BoneName));
					SimulatedBones.Add(Setup->BoneName, Physics->GetFName());
					++Dynamic;
				}
				AddInfo(FString::Printf(TEXT("BodyPhysics %s simulated=%d total=%d constraints=%d"),
					*Physics->GetName(), Dynamic, Physics->SkeletalBodySetups.Num(), Physics->ConstraintSetup.Num()));
			}
		}
		for (const auto* Part : Parts)
		{
			TestTrue(TEXT("Clothing uses native authored binding"), Part->bFollowAttachParentPose);
			TestNotNull(TEXT("Clothing retains its mesh"), Part->GetSkeletalMeshAsset());
			TestEqual(TEXT("Clothing follows visual body, not hidden Manny source"),
				static_cast<USceneComponent*>(Part->LeaderPoseComponent.Get()), Part->GetAttachParent());
			TestEqual(TEXT("Parts follow the actual presented body in either skeleton route"), Part->LeaderPoseComponent.Get(), Body);
			// The standalone game world suppresses cloth creation under NullRHI.
			const bool bExpectClothTick = (IsRunningCommandlet() || FApp::CanEverRender()) &&
				Part->GetSkeletalMeshAsset()->HasActiveClothingAssets();
			TestEqual(FString::Printf(TEXT("%s ticks only for renderable independent cloth"), *Part->GetName()),
				Part->IsComponentTickEnabled(), bExpectClothTick);
			TestNull(TEXT("Shared-pose clothing has no duplicate animation instance"), Part->GetAnimInstance());
			TestNull(TEXT("Shared-pose clothing has no duplicate post process"), Part->GetPostProcessInstance());
			auto* Asset = Part->GetSkeletalMeshAsset();
			if (!Asset || !Body) continue;
			TestTrue(Part->GetName() + TEXT(" can use the equipment leader path"),
				UProject_JModularMeshComponent::CanShareLeaderPose(Cast<USkeletalMesh>(Body->GetSkinnedAsset()), Asset));
			const auto* Model = Asset->GetImportedModel();
			if (!TestTrue(TEXT("Imported base LOD available"), Model && !Model->LODModels.IsEmpty())) continue;
			const auto& Base = Model->LODModels[0];
			TSet<int32> Weighted;
			TSet<FName> Solvers;
			int32 ClothVertices = 0;
			for (const auto& Section : Base.Sections)
			{
				if (Section.HasClothingData())
				{
					const auto* Cloth = Cast<UClothingAssetCommon>(Asset->GetClothingAsset(Section.ClothingData.AssetGuid));
					if (TestTrue(TEXT("Surface has simulation data and body collision"), Cloth && Cloth->PhysicsAsset && !Cloth->LodData.IsEmpty()))
					{
						ClothVertices += Cloth->LodData[0].PhysicalMeshData.Vertices.Num();
						AddInfo(FString::Printf(TEXT("SurfacePhysics %s %s bodies=%d vertices=%d"), *Part->GetName(),
							*Cloth->PhysicsAsset->GetName(), Cloth->PhysicsAsset->SkeletalBodySetups.Num(), Cloth->LodData[0].PhysicalMeshData.Vertices.Num()));
					}
				}
				for (const auto& Vertex : Section.SoftVertices)
					for (int32 I = 0; I < UE_ARRAY_COUNT(Vertex.InfluenceBones); ++I)
						if (Vertex.InfluenceWeights[I] && Section.BoneMap.IsValidIndex(Vertex.InfluenceBones[I]))
							Weighted.Add(Section.BoneMap[Vertex.InfluenceBones[I]]);
			}
			const auto& Ref = Asset->GetRefSkeleton();
			for (int32 Bone : Weighted)
				for (int32 Index = Bone; Index != INDEX_NONE; Index = Ref.GetParentIndex(Index))
					if (const FName* Solver = SimulatedBones.Find(Ref.GetBoneName(Index))) Solvers.Add(*Solver);
			AddInfo(FString::Printf(TEXT("BodyPart %s %s bones=%d weighted=%d lods=%d inputTris=%d sections=%d naniteSetting=%d surfaceVerts=%d solvers=%s"),
				*Part->GetName(), *Asset->GetName(), Ref.GetNum(), Weighted.Num(), Model->LODModels.Num(), Base.IndexBuffer.Num()/3,
				Base.Sections.Num(), Asset->GetNaniteSettings().bEnabled, ClothVertices,
				*FString::JoinBy(Solvers, TEXT(","), [](FName Name){ return Name.ToString(); })));
		}
		TArray<UProject_JPlayerInputBindingComponent*> Inputs; Avatar->GetComponents(Inputs);
		TArray<UProject_JAnimationUpdateCoordinatorComponent*> Budgets; Avatar->GetComponents(Budgets);
		TestEqual(TEXT("Inheritance does not duplicate input binding"), Inputs.Num(), 1);
		TestEqual(TEXT("Existing animation budget coordinator remains the sole owner"), Budgets.Num(), 1);
	}
	TWeakObjectPtr<UWorld> ReleasedWorld = World;
	World->DestroyWorld(false);
	GEngine->DestroyWorldContext(World);
	World = nullptr;
	CollectGarbage(RF_NoFlags);
	TestFalse(TEXT("Assembly teardown releases the world through GC, including cloth physics references"), ReleasedWorld.IsValid());
	return true;
}
#endif
