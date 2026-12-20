"""Capture only the current animation contracts. No pose extraction or asset writes."""
import json
from pathlib import Path
import sys
import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
try:
    import SpellbladePackages as packages
finally:
    sys.path.pop(0)


def package(asset):
    return asset.get_path_name().split('.', 1)[0]


def describe(asset):
    anim = u.AnimationLibrary
    data = dict(length=asset.get_play_length(), sk=package(asset.get_skeleton()),
                frames=None, root=None, lock=None, nt=[])
    if isinstance(asset, u.AnimSequence):
        data.update(frames=asset.get_editor_property('number_of_sampled_keys'),
                    root=asset.get_editor_property('enable_root_motion'),
                    lock=asset.get_editor_property('force_root_lock'))
    else:
        for name in ('blend_in','blend_out'):
            blend = asset.get_editor_property(name)
            data[name] = dict(seconds=blend.get_editor_property('blend_time'),
                              curve=str(blend.get_editor_property('blend_option')))
        data['segments'] = []
        for slot in asset.get_editor_property('slot_anim_tracks'):
            for segment in slot.get_editor_property('anim_track').get_editor_property('anim_segments'):
                data['segments'].append([
                    str(slot.get_editor_property('slot_name')),
                    package(segment.get_editor_property('anim_reference')),
                    *[segment.get_editor_property(k) for k in
                      ('start_pos', 'anim_start_time', 'anim_end_time', 'anim_play_rate', 'looping_count')]
                ])
    for event in anim.get_animation_notify_events(asset):
        obj = event.get_editor_property('notify_state_class') or event.get_editor_property('notify')
        data['nt'].append([str(event.get_editor_property('notify_name')),
                           round(anim.get_anim_notify_event_trigger_time(event), 5),
                           round(anim.get_anim_notify_event_duration(event), 5),
                           obj.get_class().get_name() if obj else ''])
    return data


def skeleton_reference(sequence):
    # Compatible playback maps between *skeletons*. The fitted mesh and
    # bundle donor may use different local bases even for the same bones.
    api = u.AnimPoseExtensions
    pose = api.get_reference_pose(sequence.get_skeleton())
    result = {}
    for bone in api.get_bone_names(pose):
        if str(bone).startswith('VB '):
            continue
        t = api.get_bone_pose(pose,bone,u.AnimPoseSpaces.LOCAL)
        chain = u.AnimationLibrary.find_bone_path_to_root(sequence,bone)
        if not chain or chain[0]!=bone:
            raise ValueError(f'No reference chain for {bone} on {sequence.get_path_name()}')
        parent = str(chain[1]) if len(chain)>1 else None
        result[str(bone)] = [parent,[*t.translation.to_tuple(),*t.rotation.to_tuple()]]
    return result


def combo_graph(items):
    """Read the attack rate and the actual opening of every directed branch."""
    def get(obj, field):
        return obj.get_editor_property(field)
    style = u.load_asset(packages.STYLE)
    combo = get(style, 'combo_definition')
    nodes = list(get(combo, 'nodes'))
    if not nodes or not get(combo, 'use_timed_transitions'):
        raise ValueError('The current combat style has no timed combo graph')
    def tag(node, field):
        return str(u.GameplayTagLibrary.get_tag_name(get(node, field)))
    def montage(node):
        return get(get(node, 'attack_definition'), 'montage')
    by_tag = {tag(node, 'node_tag'):package(montage(node)) for node in nodes}
    graph = {}
    for node in nodes:
        asset = montage(node)
        name = package(asset)
        rate = get(get(node, 'attack_definition'), 'play_rate') * get(asset, 'rate_scale')
        if name in graph or rate <= 0.:
            raise ValueError(f'Cannot resolve a unique positive playback rate for {name}')
        edges = list(get(node, 'transitions'))
        starts = get(node, 'start_input_tags').export_text()
        entry = graph[name] = dict(rate=rate, starter='TagName=' in starts, edges=[])
        if edges:
            (window,) = [(t, d) for _, t, d, kind in items[name]['nt'] if kind.endswith('_ComboWindow')]
            start, duration = window
            for edge in edges:
                target = by_tag[tag(edge, 'target_node_tag')]
                at = start + get(edge, 'open_delay')
                if not start <= at < start + duration:
                    raise ValueError(f'Invalid transition range for {name} to {target}')
                entry['edges'].append((target, at, start + duration))
            entry['edges'].sort()
    return dict(sorted(graph.items()))


def run():
    registry = u.AssetRegistryHelpers.get_asset_registry()
    registry.wait_for_completion()
    items, skeletons = {}, {}
    # Other weapons, poses and artist studies are not longblade bake targets.
    for folder, kind in ((packages.SEQUENCES, 'AnimSequence'), (packages.MONTAGES, 'AnimMontage')):
        for spec in registry.get_assets_by_path(folder, recursive=True):
            if str(spec.asset_class_path.asset_name) != kind:
                continue
            asset = spec.get_asset()
            assert asset and package(asset) == str(spec.package_name), spec
            entry = items[package(asset)] = describe(asset)
            if entry['frames'] and entry['sk'] not in skeletons:
                skeletons[entry['sk']] = skeleton_reference(asset)
    sequences = packages.check_contract(items)
    # This is the fitted bind pose in the current project, including the
    # two interaction markers. Rebuilds never need the disposable stage.
    mesh = u.load_asset(packages.BODY_MESH)
    modifier = u.SkeletonModifier()
    assert modifier.set_skeletal_mesh(mesh)
    ref = {}
    for bone in modifier.get_all_bone_names():
        t = modifier.get_bone_transform(bone, False)
        ref[str(bone)] = [str(modifier.get_parent_name(bone)), [*t.translation.to_tuple(), *t.rotation.to_tuple()]]
    dest = Path(u.Paths.project_saved_dir()).resolve()
    study = {'items':dict(sorted(items.items())), 'combo':combo_graph(items)}
    for name, record in [('CalistaStudy', study), ('CalistaFitted', {'ref':ref,'skeletons':skeletons})]:
        (dest / (name+'.json')).write_text(json.dumps(record, indent=1), encoding='utf-8')
    u.log(f'CALISTA_CONTRACT {len(sequences)} sequences / {len(items)-len(sequences)} montages / {len(ref)} bones')


run()
