#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Project_JPlayerCharacter.h"
#include "Combat/Project_JGameplayAbility_Sprint.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "Animation/Project_JHandContact.h"
#include "Animation/Project_JBodyAnimInstance.h"
#include "Engine/SkeletalMesh.h"
#include "BoneControllers/AnimNode_RigidBody.h"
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
		auto* Body = Avatar->GetMesh();
		TestEqual(TEXT("Integrated costume does not spawn duplicate followers"), Parts.Num(), 0);
		TestTrue(TEXT("The visible body owns the pose"), Body->GetVisibleFlag() && !Body->bHiddenInGame &&
			!Body->LeaderPoseComponent.IsValid());
		const auto* Contact = Project_J::Animation::FindBodyContactController(Body);
		TestNotNull(TEXT("Visual arm and blade correction controller"), Contact);
		TestTrue(TEXT("Equipment and recovery resolve the body's post-process controller"),
			Contact == Cast<UProject_JBodyAnimInstance>(Body->GetPostProcessInstance()));
		int32 SolverCount = 0;
		TMap<FName, FName> SimulatedBones;
		if (const auto* Controller = Contact)
		{
			for (TFieldIterator<FStructProperty> Prop(Controller->GetClass()); Prop; ++Prop)
			{
				if (Prop->Struct != FAnimNode_RigidBody::StaticStruct()) continue;
				++SolverCount;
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
				TestTrue(TEXT("Each accessory solver owns a weighted chain"), Dynamic > 0);
				AddInfo(FString::Printf(TEXT("BodyPhysics %s simulated=%d total=%d constraints=%d"),
					*Physics->GetName(), Dynamic, Physics->SkeletalBodySetups.Num(), Physics->ConstraintSetup.Num()));
			}
		}
		TestEqual(TEXT("Hair and mantle use separate quality-controlled solvers"), SolverCount, 2);
		if (const USkeletalMesh* Mesh = Body->GetSkeletalMeshAsset())
		{
			TestFalse(TEXT("No second surface solver on the mantle"), Mesh->HasActiveClothingAssets());
			TestEqual(TEXT("Four authored detail levels"), Mesh->GetLODNum(), 4);
			const auto* Model = Mesh->GetImportedModel();
			if (TestTrue(TEXT("Imported base LOD available"), Model && !Model->LODModels.IsEmpty()))
			{
				const FSkeletalMeshLODModel& Base = Model->LODModels[0];
				const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
				TSet<int32> Weighted;
				for (const auto& Section : Base.Sections)
				{
					// Coincident UV seams and backfaces are legitimate. An identical
					// oriented index triple in the same section draws twice.
					TSet<FIntVector> Faces;
					for (uint32 T = 0; T < Section.NumTriangles; ++T)
					{
						const uint32* V = Base.IndexBuffer.GetData() + Section.BaseIndex + T * 3;
						int32 A = V[1] < V[0] ? 1 : 0;
						if (V[2] < V[A]) A = 2;
						Faces.Add(FIntVector(int32(V[A]), int32(V[(A+1)%3]), int32(V[(A+2)%3])));
					}
					TestEqual(TEXT("No repeated triangles in a costume section"), Faces.Num(), int32(Section.NumTriangles));
					for (const auto& Vertex : Section.SoftVertices)
						for (int32 I = 0; I < UE_ARRAY_COUNT(Vertex.InfluenceBones); ++I)
							if (Vertex.InfluenceWeights[I] && Section.BoneMap.IsValidIndex(Vertex.InfluenceBones[I]))
								Weighted.Add(Section.BoneMap[Vertex.InfluenceBones[I]]);
				}
				TSet<FName> Solvers;
				for (int32 Bone : Weighted)
					for (int32 Index = Bone; Index != INDEX_NONE; Index = Ref.GetParentIndex(Index))
						if (const FName* Solver = SimulatedBones.Find(Ref.GetBoneName(Index)))
							Solvers.Add(*Solver);
				TestEqual(TEXT("Both solvers deform the actual costume"), Solvers.Num(), SolverCount);
				for (const FName Required : { FName("PalmGrip_R"), FName("PalmGrip_L"), FName("weapon_stow_r"),
					FName("WeaponSource_Longblade") })
					TestTrue(Required.ToString() + TEXT(" exists on the pose owner"), Body->DoesSocketExist(Required));
			}
		}
		else AddError(TEXT("Missing integrated costume mesh"));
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
