"""Run with Unreal Python in the licensed Combat Master Bundle source project.

PROJECT_J_MOTION_EXPORT points to an absolute local Saved/CalistaMotionSources
directory. Intermediate tracks stay there. No packages are modified or saved.
The output stores [key][bone][tx,ty,tz,qx,qy,qz,qw] as little-endian float32.
"""
import json
import math
import os
from pathlib import Path
import struct
import sys
import tempfile

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
try:
    from CalistaMotionPlan import CLIPS, IDLE_POSES, path
finally:
    sys.path.pop(0)


_API = u.AnimPoseExtensions
_LOCAL = u.AnimPoseSpaces.LOCAL
_TRANSFORM = struct.Struct('<7f')


def _values(pose, bone):
    local = _API.get_bone_pose(pose, bone, _LOCAL)
    return (*local.translation.to_tuple(), *local.rotation.to_tuple())


def _hierarchy(sequence, skeleton):
    ref = _API.get_reference_pose(skeleton)
    names, parents, bind = [], [], []
    # Virtual bones depend on a project's IK setup and have no raw bone tracks.
    for bone in _API.get_bone_names(ref):
        name = str(bone)
        if name.startswith('VB '):
            continue
        chain = [str(b) for b in u.AnimationLibrary.find_bone_path_to_root(sequence, bone)]
        if not chain or chain[0] != name or chain[-1] != 'root':
            raise ValueError(f'{name} has no root in {skeleton.get_path_name()}: {chain}')
        parent = chain[1] if len(chain) > 1 else None
        if parent is not None and parent not in names:
            raise ValueError(f'Unexpected parent order for {name}: {parent}')
        names.append(name)
        parents.append(parent)
        bind.append(_values(ref, bone))
    if not names or names[0] != 'root' or len(set(names)) != len(names):
        raise ValueError(f'Invalid reference hierarchy for {skeleton.get_path_name()}')
    return dict(names=names, parents=parents, ref=bind)


def _export(stem, package, destination, options, skeletons):
    # Only the plan's owned UE5 bundle clips are accepted. Never load a
    # similarly named animation from the game or a fallback skeleton.
    if not package.startswith('/Game/CombatMasterBundle/Animations/') or package.rsplit('/', 1)[-1] != stem:
        raise ValueError(f'Unexpected source for {stem}: {package}')
    sequence = u.load_asset(package)
    if not isinstance(sequence, u.AnimSequence) or sequence.get_path_name().split('.')[0] != package:
        raise ValueError(f'Missing source sequence: {package}')
    skeleton = sequence.get_skeleton()
    key = skeleton.get_path_name()
    if key not in skeletons:
        skeletons[key] = _hierarchy(sequence, skeleton)
    hierarchy = skeletons[key]
    names = hierarchy['names']
    duration = sequence.get_play_length()
    keys = sequence.get_editor_property('data_model_interface').get_number_of_frames() + 1
    if keys < 2 or not math.isfinite(duration) or duration <= 0:
        raise ValueError(f'Invalid motion length for {stem}: {duration} / {keys}')
    data = bytearray(keys * len(names) * _TRANSFORM.size)
    offset = 0
    for i in range(keys):
        t = duration * (i / (keys - 1))
        pose = _API.get_anim_pose_at_time(sequence, t, options)
        if i == 0:
            missing = set(names).difference(map(str, _API.get_bone_names(pose)))
            if missing:
                raise ValueError(f'{stem} missing bones: {sorted(missing)}')
        for name in names:
            values = _values(pose, name)
            if not all(map(math.isfinite, values)) or abs(sum(x*x for x in values[3:]) - 1.) > .002:
                raise ValueError(f'Bad transform in {stem}, key {i}, bone {name}: {values}')
            _TRANSFORM.pack_into(data, offset, *values)
            offset += _TRANSFORM.size
    (destination / (stem + '.bin')).write_bytes(data)
    return dict(**hierarchy, duration=duration, keys=keys, source=package)


def main():
    target = Path(os.environ['PROJECT_J_MOTION_EXPORT'])
    if not target.is_absolute():
        raise ValueError('PROJECT_J_MOTION_EXPORT must be an absolute path')
    sources = {clip.name: path(clip) for clip in CLIPS.values()}
    sources.update({clip.name: path(clip) for clip, _ in IDLE_POSES.values()})
    options = u.AnimPoseEvaluationOptions()
    options.set_editor_property('should_retarget', False)
    options.set_editor_property('extract_root_motion', False)
    options.set_editor_property('incorporate_root_motion_into_pose', True)
    options.set_editor_property('evaluate_curves', False)
    index, skeletons = {}, {}
    target.mkdir(parents=True, exist_ok=True)
    # A failed source read must not overwrite a previously complete export.
    with tempfile.TemporaryDirectory(dir=target) as scratch:
        staging = Path(scratch)
        for stem, package in sorted(sources.items()):
            index[stem] = _export(stem, package, staging, options, skeletons)
            u.log(f'CALISTA_MOTION_SOURCE {len(index)}/{len(sources)} {stem} keys={index[stem]["keys"]}')
        (staging / 'index.json').write_text(json.dumps(index, allow_nan=False), encoding='utf-8')
        for stem in index:
            (staging / (stem + '.bin')).replace(target / (stem + '.bin'))
        (staging / 'index.json').replace(target / 'index.json')
    u.log(f'CALISTA_MOTION_EXPORT_DONE {len(index)} sequences, {len(skeletons)} skeletons')


main()
