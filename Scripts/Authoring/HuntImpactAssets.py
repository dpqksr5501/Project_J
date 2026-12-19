"""Author the finite Free Magic contact variant for the existing hunt hit event."""
import json
import time
import traceback

import unreal as u


ROOT = "/Game/Effects/ProjectJ/Combat/Shared/Impacts"
IMPACT_SYSTEM = ROOT + "/NS_HuntContact"
SOURCE = "/Game/Free_Magic/VFX_Niagara/NS_Free_Magic_Hit2"
TOOLSET = "NiagaraToolsets.NiagaraToolset_System"
TARGETS = (
    "/Game/NPCs/Hunting/Stickman/BP_Stickman",
    "/Game/NPCs/Hunting/StoneGolem/BP_StoneGolem",
    "/Game/NPCs/FieldBosses/MountainDragon/BP_MountainDragon",
)
ACTIVE_EMITTERS = {"Sparks1", "Smoke", "Flash"}
# Finite contact budgets: particle count, emitter life, particle lifetime range.
BURSTS = {
    "Smoke": (8, .72, .37, .64),
    "Sparks1": (14, .57, .23, .47),
    "Flash": (1, .21, .11, .18),
}
COLORS = {
    "Flash": (.60, .24, .93, .77),
    "Sparks1": (.77, .28, 1.14, .95),
    "Smoke": (.099, .039, .145, .68),
}
SCALES = {
    "Scale_All": .54,
    "Scale_Flash": .62,
    "Scale_Sparks1": .83,
    "Scale_Smoke": .82,
    "Shape_Smoke": .76,
    "Velocity_Smoke": .76,
    "Velocity_Sparks1": .78,
}
assets = u.EditorAssetLibrary


def parameter(name, value):
    if isinstance(value, tuple):
        struct = "/Script/CoreUObject.LinearColor"
        fields = dict(zip("rgba", value))
    else:
        struct = "/Script/Niagara.NiagaraFloat"
        fields = {"value": value}
    ref = {"refPath": struct}
    return dict(name="User."+name, type=dict(classStructOrEnum=ref),
                defaultValue=dict(struct=ref, value=fields))


def contact_scalability():
    name = "NET_HuntContact"
    obj = assets.load_asset(ROOT+"/"+name) if assets.does_asset_exist(ROOT+"/"+name) else None
    if obj is None:
        obj = u.AssetToolsHelpers.get_asset_tools().create_asset(
            name, ROOT, u.NiagaraEffectType, u.NiagaraEffectTypeFactoryNew())
    assert obj, name
    policy = dict(UpdateFrequency="SpawnOnly", CullReaction="Deactivate",
                  SystemScalabilitySettings=dict(settings=[dict(
                      bCullByDistance=True, maxDistance=3600, bCullMaxInstanceCount=True, maxInstances=24)]))
    assert u.ToolsetLibrary.set_object_properties(obj, json.dumps(policy)), obj
    assert assets.save_loaded_asset(obj, True), obj
    return obj


def configure_system(system):
    cls = u.load_class(None, "/Script/"+TOOLSET)
    assert cls, "Enable editor plugin NiagaraToolsets"
    tool = u.get_default_object(cls)
    summary = tool.call_method("GetSystemSummary", (system,))
    for emitter in summary.get_editor_property("emitters"):
        name = str(emitter.get_editor_property("emitter_name"))
        enabled = name in ACTIVE_EMITTERS
        if emitter.get_editor_property("enabled") != enabled:
            ref = u.NiagaraExt_StackItemReference()
            ref.set_editor_property("system", system)
            ref.set_editor_property("emitter_name", name)
            data = u.NiagaraExt_EmitterData()
            data.set_editor_property("property_values", json.dumps(dict(bIsEnabled=enabled)))
            tool.call_method("SetEmitterData", (ref, data))
    summary = tool.call_method("GetSystemSummary", (system,))
    assert {str(e.get_editor_property("emitter_name")) for e in summary.get_editor_property("emitters")
            if e.get_editor_property("enabled")} == ACTIVE_EMITTERS
    effect_type = contact_scalability()
    settings = dict(EffectType=dict(refPath=effect_type.get_path_name()), MaxPoolSize=16, bFixedBounds=True)
    assert u.ToolsetLibrary.set_object_properties(system, json.dumps(settings)), system
    bounds = dict(min=dict(x=-280,y=-280,z=-240), max=dict(x=280,y=280,z=320), isValid=True)
    assert u.ToolsetLibrary.set_object_properties(system, json.dumps(dict(FixedBounds=bounds))), system


def verify_defaults(result, specs):
    by_name = {p["name"]: p["defaultValue"] for p in result["returnValue"]["userVariables"]}
    for spec in specs:
        saved = by_name[spec["name"]]["value"]
        assert all(abs(saved.get(key, 0.)-value) < .0001 for key,value in spec["defaultValue"]["value"].items()), spec


def tune_bursts(system_ref):
    for emitter,(count,duration,shortest,longest) in BURSTS.items():
        parameters = (
            ("EmitterUpdateScript", "EmitterState", "Loop Duration", duration),
            ("EmitterUpdateScript", "SpawnBurst_Instantaneous", "Spawn Count", count),
            ("ParticleSpawnScript", "InitializeParticle", "Lifetime Min", shortest),
            ("ParticleSpawnScript", "InitializeParticle", "Lifetime Max", longest),
        )
        for script,module,name,value in parameters:
            stack_ref = dict(system=system_ref, emitterName=emitter, scriptName="ENiagaraScriptUsage::"+script,
                             moduleName=module, inputNameStack=[name])
            input_path = "/Script/Niagara.NiagaraInt32" if isinstance(value, int) else "/Script/Niagara.NiagaraFloat"
            expected = dict(struct=dict(refPath=input_path), value=dict(value=value))
            query = u.ToolsetRegistry.execute_tool(TOOLSET, "GetStackInputData", json.dumps(dict(stackInputRef=stack_ref)))
            yield query
            actual = json.loads(query.value)["returnValue"]
            assert actual["struct"] == expected["struct"], (stack_ref,actual)
            if abs(actual["value"]["value"]-value) < .0001:
                continue
            body = dict(stackInputRef=stack_ref, inputData=expected)
            change = u.ToolsetRegistry.execute_tool(TOOLSET, "SetStackInputData", json.dumps(body))
            yield change
            saved = json.loads(change.value)["returnValue"]
            assert abs(saved["value"]["value"]-value) < .0001, (stack_ref,saved)


def bind_targets(system):
    for path in TARGETS:
        bp = assets.load_asset(path)
        assert bp, path
        cdo = u.get_default_object(bp.generated_class())
        if cdo.get_editor_property("impact_effect") != system:
            bp.modify()
            cdo.modify()
            cdo.set_editor_property("impact_effect", system)
            u.BlueprintEditorLibrary.compile_blueprint(bp)
            assert u.get_default_object(bp.generated_class()).get_editor_property("impact_effect") == system, path
            assert assets.save_loaded_asset(bp, False), path


def install():
    """Apply the editor toolset calls in order, then publish the verified variant to the NPC blueprints."""
    assert u.ToolsetRegistry.is_toolset_registered(TOOLSET), "Enable editor plugin NiagaraToolsets"
    if not assets.does_asset_exist(IMPACT_SYSTEM):
        assert assets.duplicate_asset(SOURCE, IMPACT_SYSTEM)
    system = assets.load_asset(IMPACT_SYSTEM)
    configure_system(system)
    specs = [parameter("Color_"+name,value) for name,value in COLORS.items()]
    specs.extend(parameter(name,value) for name,value in SCALES.items())
    ref = dict(refPath=system.get_path_name())
    def execute(tool, **payload):
        return u.ToolsetRegistry.execute_tool(TOOLSET, tool, json.dumps(dict(system=ref, **payload)))

    def author():
        source_defaults = execute("GetUserVariables")
        yield source_defaults
        result = json.loads(source_defaults.value)
        try:
            verify_defaults(result, specs)
        except (AssertionError, KeyError):
            yield execute("AddUserVariables", variablesToAdd=specs)
            verified = execute("GetUserVariables")
            yield verified
            verify_defaults(json.loads(verified.value), specs)
        yield from tune_bursts(ref)
        assert assets.save_loaded_asset(system, True), system
        bind_targets(system)
        u.log("HUNT_CONTACT_APPLIED: saved three CPU emitters and verified active Niagara defaults")

    steps = author()
    pending = None
    deadline = time.monotonic()+60.

    def tick(dt):
        nonlocal pending
        try:
            assert time.monotonic() < deadline, "Niagara Toolset did not complete in time"
            if pending is not None:
                if not pending.is_complete:
                    return
                assert not pending.error, pending.error
            pending = next(steps)
            return
        except StopIteration:
            pass
        except Exception:
            u.log_error(traceback.format_exc())
        u.unregister_slate_post_tick_callback(handle)
        u.EditorPythonScripting.set_keep_python_script_alive(False)

    handle = u.register_slate_post_tick_callback(tick)
    u.EditorPythonScripting.set_keep_python_script_alive(True)
