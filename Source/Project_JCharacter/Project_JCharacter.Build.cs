using UnrealBuildTool;

public class Project_JCharacter : ModuleRules
{
	public Project_JCharacter(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Generates Iris replication fragments for this module's FFastArraySerializer types.
		SetupIrisSupport(Target, true);

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"GameplayAbilities",
			"GameplayTags",
			"GameplayTasks",
			"AIModule",
			"NavigationSystem",
			"Niagara",
			"PoseSearch",
			"Chooser",
			"BlendStack",
			"MotionTrajectory",
			"Mover",
			"NetworkPrediction",
			"AnimationCore",
			"AnimationBudgetAllocator",
			"AnimGraphRuntime",
			"IKRig",
			"AnimationWarpingRuntime",
			"Project_JCore",
			"Project_JGAS",
			"Project_JMount",
			"SignificanceManager",
			"NetCore",
			"MassCore",
			"MassEntity",
			"MassSpawner",
			"ModelViewViewModel"
		});
		PrivateDependencyModuleNames.AddRange(new string[] {
            "RenderCore",
            "RHI",
			"PhysicsCore",
			"GeometryCore",
			"GeometryFramework",
			"ChaosCloth",
			"ClothingSystemRuntimeCommon",
			"ClothingSystemRuntimeInterface",
			"InputCore",
			"EnhancedInput",
			"MassCommon"
		});

		bool bBuildAmbientCrowd = Target.Type == TargetType.Editor || Target.Type == TargetType.Game || Target.Type == TargetType.Client;
		PrivateDefinitions.Add("PROJECT_J_WITH_AMBIENT_MASS=" + (bBuildAmbientCrowd ? "1" : "0"));
		if (bBuildAmbientCrowd)
		{
			PrivateDependencyModuleNames.AddRange(new[] { "MassCharactersRuntime", "MassRepresentation", "UAF", "UAFAnimGraph" });
		}
		PublicDefinitions.Add("PROJECT_J_WITH_UAF_LOCOMOTION=" + (bBuildAmbientCrowd ? "1" : "0"));

		if (Target.bBuildEditor)
		{
			PublicDependencyModuleNames.Add("DataValidation");
			PrivateDependencyModuleNames.AddRange(new[] { "MassCharacterTrajectory", "UAFMass", "AssetRegistry", "TraceLog" });
		}
	}
}
