"""Read-only Spellblade source and package audit.

Run with Python for a file-only check, or with Unreal Python after a clean
editor restart to include dependencies, referencers and motion source tags.
Add -VerifyBakedKeys to compare all installed local keys to Saved/CalistaTracks.
The optional Saved/CalistaAuditBefore.json maps project paths to pre-migration
SHA-256 hashes. The report establishes technical provenance checks only.
"""

import hashlib
import json
import re
from pathlib import Path

try:
    import unreal
except ModuleNotFoundError:
    unreal = None


ROOT = (Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())).resolve()
        if unreal else Path(__file__).resolve().parents[2])
SAVED = ROOT / 'Saved'
MOTION_TAG = 'ProjectJMotionSource'
# Static additive poses are authored against the project rig. Validate their
# real editor model, separately from the external performance track catalog.
PROJECT_POSES = {
    '/Game/Animation_Logic/BSs/Spellblade/Longblade/AS_Spellblade_ReadyPosture':
        ('ReadyPosture', 'Project J / M_Neutral_Stand_Idle_Loop'),
}
ANIMATIONS = 'Content/Anim_Assets/Spellblade'
BODY = '/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader'
VENDOR = '/Game/IdaFaber/'
AREAS = (
    ANIMATIONS, 'Content/Characters/Spellblade', 'Content/Weapons/Spellblade',
    'Content/Animation_Logic/ABPs/Spellblade', 'Content/Animation_Logic/BSs/Spellblade',
    'Content/Character_BPs/Spellblade', 'Content/GAs/Spellblade',
    'Content/DataAssetSets/Animation_Profiles/WeaponProfiles/Spellblade',
    'Content/DataAssetSets/AttackDefinition/Spellblade',
    'Content/DataAssetSets/Presentation/Spellblade', 'Content/DataAssetSets/CombatStyle/Spellblade',
    'Content/DataAssetSets/Combo/Spellblade', 'Content/DataAssetSets/Skill_Input_Mapping_Data/Spellblade',
    'SourceArt/Characters/Spellblade', 'SourceArt/Weapons/Spellblade', 'SourceArt/Weapons/Calista',
)
EXTRA = (
    'Content/DataAssetSets/Animation_Profiles/AnimProfiles/DA_Spellblade_AnimProfile.uasset',
    'Content/DataAssetSets/Animation_Profiles/Equip/DA_Spellblade_Equip.uasset',
    'Content/Tests/Cloth/PA_Spellblade_Cloak_ReducedBodyCollision.uasset',
    'Content/Tests/Cloth/SK_Spellblade_Cloak_NoBodyCollision.uasset',
    'Content/Tests/Cloth/SK_Spellblade_Cloak_PhysicsProxy.uasset',
    'Content/Tests/Cloth/SK_Spellblade_Cloak_ReducedBodyCollision.uasset',
    'Content/Tests/Physics/PA_Spellblade_Hair_CollisionTrial.uasset',
    'Content/Tests/PoseOwners/SK_HeadLOD.uasset',
    'Content/Animation_Logic/ABPs/Spellblade/RTG_Spellblade_Manny.uasset',
    'Content/DataAssetSets/Presentation/Spellblade/DA_HGP_Spellblade.uasset',
    'Content/DataAssetSets/AttackDefinition/GreatSword/DA_Attack_Greatsword_LMB1_Canonical.uasset',
    'Content/DataAssetSets/Editor/LOD/DA_MeshLOD_Default.uasset',
    'Content/Developers/LODReview/L_MeshLODReview.umap',
)
# Existing project-authored gameplay data, montages, contact rigs and VFX
# may legitimately be unchanged. Compare only the superseded source payloads.
SUPERSEDED = (
    'SourceArt/Characters/Spellblade/', 'SourceArt/Weapons/Spellblade/',
    'Content/Characters/Spellblade/Meshes/', 'Content/Characters/Spellblade/Ch_',
    'Content/Characters/Spellblade/Clothes/', 'Content/Characters/Spellblade/Spellblade_Woman',
    'Content/Weapons/Spellblade/', 'Content/Tests/',
)
MARKERS = (
    'pdw_', 'spellblade_woman', 'rtg_spellblade_legacyto',
    '/game/characters/spellblade/clothes/', '/game/characters/spellblade/ch_texture/',
    '/game/characters/spellblade/ch_mt/', 'sk_spellblade_cloak.fbx', 'sk_spellblade_head.fbx',
    'bip01-l-forearm', 'bip01-r-hand', 'phy_anchor_hair_', 'phy_cloth_hair_',
)
NEEDLES = {tag: (tag.encode('ascii'), tag.encode('utf-16-le')) for tag in MARKERS}


def package(path):
    if path.startswith('Content/') and path.endswith(('.uasset', '.umap')):
        return '/Game/' + path[len('Content/'):].rsplit('.', 1)[0]
    return None


def inventory():
    files = {name for name in EXTRA if (ROOT / name).is_file()}
    equip = ROOT / 'Content/DataAssetSets/Animation_Profiles/Equip'
    files.update(f.relative_to(ROOT).as_posix() for f in equip.glob('DA_Calista_*.uasset'))
    for area in AREAS:
        for file in (ROOT / area).rglob('*'):
            if file.is_file() and (area.startswith('SourceArt/') or file.suffix in ('.uasset', '.umap')):
                files.add(file.relative_to(ROOT).as_posix())
    return files


def inspect_redirects(errors):
    # Core redirects live in config and are invisible to registry referencers.
    name = 'Config/DefaultEngine.ini'
    count = 0
    for number, line in enumerate((ROOT / name).read_text(encoding='utf-8-sig').splitlines(), 1):
        if not line.lstrip().startswith(('+ObjectRedirects=', '+PackageRedirects=', '+ClassRedirects=')):
            continue
        match = re.search(r'\bNewName\s*=\s*"(/Game/[^."]+)', line)
        if not match or '/spellblade/' not in match[1].casefold():
            continue
        count += 1
        target = ROOT / 'Content' / match[1].removeprefix('/Game/')
        if not any(target.with_suffix(ext).is_file() for ext in ('.uasset', '.umap')):
            errors.append([f'{name}:{number}', 'unresolved redirect', match[1]])
    return count


def inspect_files(files, before, errors):
    sequences = []
    for name in sorted(files):
        sequence = name.startswith(ANIMATIONS + '/') and Path(name).name.startswith('AS_')
        if sequence:
            sequences.append(package(name))
        by_hash = (sequence or name.startswith(SUPERSEDED)) and name in before
        digest = hashlib.sha256() if by_hash else None
        # Binary Unreal names/import metadata may be ANSI or UTF-16. Keep a
        # short overlap so even a split path in a large texture is detected.
        hits = {tag for tag in MARKERS if tag in name.lower()}
        with (ROOT / name).open('rb') as source:
            first = source.read(160)
            if not first or first.startswith(b'version https://git-lfs.github.com/spec/v1'):
                errors.append([name, 'empty file or Git LFS pointer'])
                continue
            source.seek(0)
            tail = b''
            while block := source.read(1024 * 1024):
                if digest:
                    digest.update(block)
                block = tail + block.lower()
                hits.update(tag for tag, (ascii_tag, wide_tag) in NEEDLES.items()
                            if ascii_tag in block or wide_tag in block)
                tail = block[-128:]
        if hits:
            errors.append([name, 'legacy marker', sorted(hits)])
        if digest and digest.hexdigest() == before[name]:
            errors.append([name, 'unchanged legacy payload'])
    if not sequences:
        errors.append([ANIMATIONS, 'no motion sequences found'])
    return sequences


def inspect_body(registry, options, errors):
    # Follow only the purchased dependencies reachable from this mesh. A
    # future second outfit by the same artist may share this namespace.
    pending, seen = [BODY], set()
    while pending:
        name = pending.pop()
        if name in seen:
            continue
        seen.add(name)
        if not registry.get_assets_by_package_name(name):
            errors.append([name, 'missing body dependency'])
            continue
        for key in registry.get_dependencies(name, options) or ():
            key = str(key)
            if key.startswith(VENDOR):
                pending.append(key)
    if len(seen) == 1:
        errors.append([BODY, 'no Calista material dependencies'])
    for source in sorted(seen):
        if source.startswith(VENDOR + 'Meshes/'):
            errors.append([source, 'runtime still uses an authoring source mesh or skeleton'])
    body = unreal.load_asset(BODY)
    if not body:
        errors.append([BODY, 'missing body'])
        return []
    for job in ('Spellblade', 'Greatsword'):
        # Both the job and the unchanged network comparison must be mountable.
        item = unreal.load_asset('/Game/DataAssetSets/Animation_Profiles/Equip/DA_' + job + '_Equip')
        profile = item.get_editor_property('weapon_presentation_profile') if item else None
        if not profile:
            errors.append([job, 'missing weapon profile'])
            continue
        for field in ('drawn_socket_name', 'sheathed_socket_name'):
            name = str(profile.get_editor_property(field))
            if not body.find_socket(name):
                errors.append([BODY, job, 'missing weapon socket', name])
    return sorted(seen - {BODY})


def inspect_registry(current, prior, sequences, errors):
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.wait_for_completion()
    options = unreal.AssetRegistryDependencyOptions(
        include_hard_package_references=True, include_soft_package_references=True,
        include_searchable_names=False, include_hard_management_references=True,
        include_soft_management_references=True)
    # Ask about removed names as well. Querying only surviving assets misses
    # external referencers such as LOD review maps and other classes.
    for missing in sorted(prior - current):
        refs = sorted(str(x) for x in registry.get_referencers(missing, options) or ())
        if refs:
            errors.append([missing, 'removed package still referenced', refs])
    sources = {}
    library = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
    dependencies = inspect_body(registry, options, errors)
    catalog_file = ROOT / 'Docs/Animation/Authoring/Data/SpellbladeCombatKit/MotionProvenance.json'
    catalog = json.loads(catalog_file.read_text(encoding='utf-8-sig'))
    if set(catalog) != set(sequences):
        errors.append(['MotionProvenance', 'sequence mismatch', sorted(set(catalog) ^ set(sequences))])
    for key in sorted(current):
        data = registry.get_assets_by_package_name(key)
        if not data:
            errors.append([key, 'not registered'])
            continue
        for item in data:
            if str(item.asset_class_path.asset_name) == 'AnimSequence':
                asset = item.get_asset()
                value = str(library.get_metadata_tag(asset, MOTION_TAG) or '').strip() if asset else ''
                if not value or value.casefold() in ('none', 'unknown') or any(x in value.lower() for x in MARKERS):
                    errors.append([key, 'missing or invalid ' + MOTION_TAG])
                else:
                    sources[key] = value
                    digest = str(library.get_metadata_tag(asset, 'ProjectJMotionBake') or '')
                    role = str(library.get_metadata_tag(asset, 'ProjectJMotionRole') or '').strip()
                    if not re.fullmatch('[0-9a-f]{64}', digest) or not role:
                        errors.append([key, 'incomplete motion bake provenance'])
                    if key in PROJECT_POSES:
                        fingerprint = unreal.Project_JPlayerLocomotionLibrary.get_animation_motion_fingerprint(asset)
                        if (role, value) != PROJECT_POSES[key] or digest != fingerprint.lower():
                            errors.append([key, 'generated posture source, role or local transforms differ'])
                    else:
                        entry = catalog.get(key, {})
                        names = [entry[k].rsplit('/', 1)[-1] for k in ('source', 'overlay') if k in entry]
                        if (digest != entry.get('sha256') or role != entry.get('role') or not names or
                                value != 'Combat Master Bundle (UE5) / ' + ' + '.join(names)):
                            errors.append([key, 'source, role or bake stamp does not match MotionProvenance'])
                    if library.get_metadata_tag(asset, 'ProjectJ.SpellbladeAttackArmRefit'):
                        errors.append([key, 'obsolete arm refit metadata'])
        for dependency in registry.get_dependencies(key, options) or ():
            target = str(dependency)
            if target.startswith('/Game/') and target not in current and not registry.get_assets_by_package_name(target):
                errors.append([key, 'unresolved dependency', target])
    for missing in sorted(set(sequences).union(PROJECT_POSES) - sources.keys()):
        if not any(problem[0] == missing for problem in errors):
            errors.append([missing, 'expected an AnimSequence with source metadata'])
    return sources, dependencies


def rotation_chord(a, b):
    """UE rotations q and -q are identical."""
    import math
    distance = math.dist(a, b)
    return distance if distance <= 1. else math.dist(a, tuple(-x for x in b))


def round_trip_reason(q, actual, reference, euler_round_trip):
    """Account for UE's representation only when we can reproduce the result."""
    # Animation pose evaluation can keep the exact reference when the local
    # rotation is TQuat::Equals to it (componentwise UE_KINDA_SMALL_NUMBER).
    if rotation_chord(actual, reference) < 1.e-7 and any(
            all(abs(x-sign*y) <= .0001 for x,y in zip(q, reference)) for sign in (1., -1.)):
        return 'reference'
    # The sequencer controller stores Euler keys. Only recognize the actual
    # TQuat::Rotator singularity branch and require the predicted quaternion.
    x, y, z, w = q
    if abs(z*x - w*y) > .4999995 and rotation_chord(actual, euler_round_trip(q)) < 2.e-6:
        return 'euler'
    return None


def inspect_baked_keys(sequences, errors):
    """Opt-in readback of the editor model. The normal audit needs no local bake."""
    import math
    from struct import Struct

    root = SAVED / 'CalistaTracks'
    index = json.loads((root / 'index.json').read_text(encoding='utf-8'))
    names = index['names']
    if set(index['clips']) != set(sequences) or not names or len(set(names)) != len(names):
        errors.append(['CalistaTracks', 'stale sequence index or invalid bone list'])
        return {}
    stale = sorted({p.stem for p in root.glob('*.bin')} - {Path(p).name for p in sequences})
    if stale:
        errors.append(['CalistaTracks', 'unindexed motion track files', stale])
    api = unreal.AnimPoseExtensions
    local = unreal.AnimPoseSpaces.LOCAL
    opts = unreal.AnimPoseEvaluationOptions()
    opts.set_editor_property('should_retarget', False)
    opts.set_editor_property('extract_root_motion', False)
    opts.set_editor_property('incorporate_root_motion_into_pose', True)
    opts.set_editor_property('evaluate_curves', False)
    key = Struct('<7f')
    def round_trip(q):
        return unreal.Quat(*q).rotator().quaternion().to_tuple()

    inspected = frames = 0
    explained = dict(reference=0, euler=0)
    max_distance = max_chord = 0.
    for path in sorted(sequences):
        sequence = unreal.load_asset(path)
        if not sequence or sequence.get_path_name().split('.')[0] != path:
            errors.append([path, 'missing or redirected sequence'])
            continue
        model = sequence.get_editor_property('data_model_interface')
        count = model.get_number_of_frames() + 1
        binary = root / (sequence.get_name() + '.bin')
        data = binary.read_bytes() if binary.exists() else b''
        if (set(map(str, model.get_bone_track_names())) != set(names)
                or len(data) != key.size * count * len(names)
                or hashlib.sha256(data).hexdigest() != unreal.EditorAssetLibrary.get_metadata_tag(sequence, 'ProjectJMotionBake')):
            errors.append([path, 'bone list, frame count or baked data differs'])
            continue
        mismatch = None
        for frame in range(count):
            pose = api.get_anim_pose_at_frame(sequence, frame, opts)
            for i, bone in enumerate(names):
                expected = key.unpack_from(data, (i*count+frame)*key.size)
                t = api.get_bone_pose(pose, bone, local)
                distance = math.dist(expected[:3], t.translation.to_tuple())
                rotation = t.rotation.to_tuple()
                chord = rotation_chord(expected[3:], rotation)
                match = chord < .0001
                if not match:
                    reference = api.get_ref_bone_pose(pose, bone, local).rotation.to_tuple()
                    reason = round_trip_reason(expected[3:], rotation, reference, round_trip)
                    if reason:
                        explained[reason] += 1
                        match = True
                if not (distance < .01 and match and
                        math.dist(t.scale3d.to_tuple(), (1., 1., 1.)) < .0001):
                    mismatch = [path, 'model differs from bake', frame, bone, distance, chord]
                    break
                max_distance = max(max_distance, distance)
                max_chord = max(max_chord, chord)
            if mismatch:
                errors.append(mismatch)
                break
        if not mismatch:
            frames += count
            inspected += 1
    return dict(verifiedSequences=inspected, verifiedFrames=frames, verifiedTransforms=frames*len(names),
                maxPositionErrorCm=max_distance, maxRotationChord=max_chord,
                maxRotationDegrees=math.degrees(4.*math.asin(.5*max_chord)),
                explainedRotations=explained)


def main():
    baseline = SAVED / 'CalistaAuditBefore.json'
    before = json.loads(baseline.read_text(encoding='utf-8-sig')) if baseline.exists() else {}
    files = inventory()
    errors = []
    redirects = inspect_redirects(errors)
    sequences = inspect_files(files, before, errors)
    current = {package(p) for p in files} - {None}
    for missing in sorted(PROJECT_POSES.keys() - current):
        errors.append([missing, 'missing project-authored posture'])
    # Historical snapshots can include unrelated classes' backups from the
    # same profiles directory. Apply the same scope to both inventories.
    prior = {package(p) for p in set(before).union(EXTRA)
             if p in EXTRA or any(p.startswith(folder+'/') for folder in AREAS)} - {None}
    sources, dependencies = inspect_registry(current, prior, sequences, errors) if unreal else ({}, [])
    verified = {}
    if unreal and '-VerifyBakedKeys' in unreal.SystemLibrary.get_command_line().split():
        verified = inspect_baked_keys(sequences, errors)
    summary = dict(**verified, files=len(files), redirects=redirects, sequences=len(sequences),
                   generatedPoses=len(current.intersection(PROJECT_POSES)), sourceTags=len(sources),
                   vendorDependencies=len(dependencies) if unreal else None,
                   baselineFiles=len(before), registryChecked=bool(unreal), errors=len(errors))
    SAVED.mkdir(exist_ok=True)
    output = SAVED / ('CalistaAuditAfter.json' if unreal else 'CalistaAuditFiles.json')
    output.write_text(json.dumps(dict(summary=summary, errors=errors, sources=sources, dependencies=dependencies),
                                 ensure_ascii=False, indent=2), encoding='utf-8')
    print('Spellblade source audit', summary, output)
    if errors:
        raise RuntimeError(f'{len(errors)} source audit issues, see {output.name}')


if __name__ == '__main__':
    main()
