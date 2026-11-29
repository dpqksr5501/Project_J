"""Read actual Project J assets using the editor tools needed for the 5.9 upgrade."""
import unreal


def tool_default(class_path):
    tool_class = unreal.load_class(None, class_path)
    assert tool_class, class_path
    return unreal.get_default_object(tool_class)


enabled = set(unreal.PluginBlueprintLibrary.get_enabled_plugin_names())
required = {
    "ModelContextProtocol", "GraphDsl", "BlueprintToolsets", "KnowledgeBaseToolset",
    "GeometryToolset", "ModularTestRunnerEditor", "WorldStreamingInsights",
    "NetworkPredictionInsights", "NavMeshToolset", "PerfToolset", "RewindDebuggerToolset",
    "UAFChooser", "UAFPoseSearch", "UAFMass", "UAFDefaultNotifies", "MassCharacters",
    "RelativeIKOp", "PCGBiomeCore", "SmartObjects", "GameplayStateTree",
}
assert required <= enabled, sorted(required - enabled)
tool_default("/Script/UAFMass.MassUAFTrait")
tool_default("/Script/MassCharactersRuntime.MassCharacterVisualizationTrait")
assert unreal.load_asset("/PCGBiomeCore/BiomeCore")
assert unreal.load_asset("/Game/Animation_Logic/PoseSearch/PSD_Player_IdleBranches")
assert unreal.new_object(unreal.SmartObjectDefinition)
assert unreal.new_object(unreal.StateTree)
retargeter = unreal.new_object(unreal.IKRetargeter)
controller = unreal.IKRetargeterController.get_controller(retargeter)
assert controller.add_retarget_op("/Script/IKRig.IKRetargetRunIKRigOp") >= 0
before = controller.get_num_retarget_ops()
for op in ("ProximityIK", "PelvisVolume", "LimbTwist"):
    assert controller.add_retarget_op(f"/Script/{op}Op.IKRetarget{op}Op") >= 0, op
assert controller.get_num_retarget_ops() == before + 3
if "ProjectJPreviewTools" in enabled:
    preview_plugins = {"MassCharacters", "AnimGenOffline", "UAFAnimGen", "Kimodo"}
    assert preview_plugins <= enabled, sorted(preview_plugins - enabled)
    tool_default("/Script/MassCharactersRuntime.MassCharacterInterpolationTrait")
    tool_default("/Script/AnimGenOffline.AnimGenOfflineBatchImportSettings")
    tool_default("/Script/AnimGen.AnimGenController")
    assert unreal.load_object(None, "/Script/UAFAnimGen.UAFAnimGenControllerNodeDesc")
    tool_default("/Script/Kimodo.KimodoPoseGenerator")
    unreal.log("ProjectJ character preview loaded UAF AnimGen and Kimodo")

knowledge = tool_default("/Script/KnowledgeBaseToolset.KnowledgeBaseTools")
hits = knowledge.call_method("QueryKnowledgeBase", args=("ProjectJ", "", [], 3))
assert hits, "ProjectJ knowledge base contains no indexed documents"

graph = tool_default("/Script/BlueprintToolsets.BlueprintDslToolset")
game_mode = "/Game/ThirdPerson/Blueprints/BP_Project_JGameMode.BP_Project_JGameMode"
result = graph.call_method("Read", args=(game_mode, "", False))
assert result.dsl and result.revision, "GameMode graph has no DSL or revision"

ground = unreal.load_asset("/Game/Animation_Logic/Chooser/CHT_ProjectJ_Ground")
rows = unreal.ChooserTableEditorLibrary.get_num_rows(ground)
assert rows > 0, "Ground movement Chooser is empty"
unreal.log(f"ProjectJ editor tools passed: {len(hits)} documents, "
           f"{len(result.dsl)} DSL characters, {rows} ground Chooser rows")
