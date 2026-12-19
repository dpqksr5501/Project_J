"""Run after authoring player sets. Read-only unless -ApplyCombatFX is explicit."""
import json
import unreal as u

ROOT='/Game/Effects/ProjectJ/Combat/'
TYPE=ROOT+'Shared/Scalability/NET_CombatSupport'
assets=u.EditorAssetLibrary
get=lambda obj,key:obj.get_editor_property(key)


def support_type(apply):
    # One pool for disposable detail independent of class, attack or material.
    budget=dict(bCullByDistance=True,maxDistance=5500,bCullMaxInstanceCount=True,maxInstances=96)
    policy=dict(UpdateFrequency='SpawnOnly',CullReaction='Deactivate',bAllowCullingForLocalPlayers=False,
                SystemScalabilitySettings=dict(settings=[budget]))
    obj=assets.load_asset(TYPE) if assets.does_asset_exist(TYPE) else None
    if apply:
        if not obj:
            path,name=TYPE.rsplit('/',1)
            obj=u.AssetToolsHelpers.get_asset_tools().create_asset(
                name,path,u.NiagaraEffectType,u.NiagaraEffectTypeFactoryNew())
        assert obj and isinstance(obj,u.NiagaraEffectType)
        value=json.dumps(policy,sort_keys=True)
        if assets.get_metadata_tag(obj,'ProjectJ.SupportPolicy')!=value:
            assert u.ToolsetLibrary.set_object_properties(obj,value)
            assets.set_metadata_tag(obj,'ProjectJ.SupportPolicy',value)
            assert assets.save_loaded_asset(obj,True)
    assert obj,TYPE
    assert not get(obj,'allow_culling_for_local_players')
    assert get(obj,'update_frequency')==u.NiagaraScalabilityUpdateFrequency.SPAWN_ONLY
    assert get(obj,'cull_reaction')==u.NiagaraCullReaction.DEACTIVATE
    setting,=get(get(obj,'system_scalability_settings'),'settings')
    assert get(setting,'cull_by_distance') and get(setting,'max_distance')==budget['maxDistance']
    assert get(setting,'cull_max_instance_count') and get(setting,'max_instances')==budget['maxInstances']
    return obj


def inventory():
    registry=u.AssetRegistryHelpers.get_asset_registry()
    registry.wait_for_completion()
    klass=u.TopLevelAssetPath('/Script/Project_JCharacter','Project_JCombatPresentationSet')
    meshes,optional,protected=set(),set(),set()
    counts={}
    for entry in registry.get_assets_by_class(klass,True):
        player=str(entry.package_name).startswith('/Game/DataAssetSets/Presentation/')
        presentation=entry.get_asset()
        entries=get(presentation,'attack_presentations')
        if player:counts[str(entry.package_name)]=len(entries)
        for attack in entries:
            profile=get(attack,'profile')
            if not profile:continue
            cues=get(profile,'cues')
            bursts={get(c,'world_burst_mesh') for c in cues if get(c,'world_burst_mesh')}
            if player:meshes.update(bursts)
            for cue in cues:
                system=get(cue,'niagara_system')
                if not system:continue
                # A single critical consumer protects the entire system, even across sets.
                detail=(player and bursts and system.get_path_name().startswith(ROOT)
                        and not get(cue,'looping') and get(cue,'use_remote_spawn_budget')
                        and not get(cue,'ground_range_cm') and not get(cue,'sound'))
                (optional if detail else protected).add(system)
    assert counts and meshes and optional,counts
    return counts,meshes,optional-protected,protected


def run(apply=False):
    counts,meshes,optional,protected=inventory()
    heavy=0
    for m in meshes:
        if m.get_num_triangles(0)<300:continue
        heavy+=1
        assert m.get_num_lods()>=3 and not m.is_lod_screen_size_auto_computed(),m
        a,b,c=[m.get_num_triangles(i) for i in range(3)]
        assert a>b>c>0 and all(m.get_num_sections(i)==1 for i in range(3)),m
    effect=support_type(apply)
    # Do not replace authored trail, warning or third-party policies.
    for system in protected:
        assert get(system,'effect_type')!=effect,('shared with critical cue',system)
    changed=bound=0
    for system in sorted(optional,key=lambda s:s.get_path_name()):
        if not get(system,'effect_type') and apply:
            assert u.ToolsetLibrary.set_object_properties(system,json.dumps(
                dict(EffectType=dict(refPath=effect.get_path_name())))),system
            assert assets.save_loaded_asset(system,True),system
            changed+=1
        assert get(system,'effect_type'),system
        bound+=int(get(system,'effect_type')==effect)
    u.log(f'COMBAT_FX sets={len(counts)} attacks={sum(counts.values())} meshes={len(meshes)} '
          f'lod={heavy} protected={len(protected)} support={bound} changed={changed}')


if __name__=='__main__':
    run(u.SystemLibrary.parse_param(u.SystemLibrary.get_command_line(),'ApplyCombatFX'))
