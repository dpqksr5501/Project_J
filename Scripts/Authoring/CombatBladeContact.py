"""Editor-only bridge from a validated attack's strike windows to its detached art.

All positions are in the target mesh frame. A route may borrow a shader, shape
and timing from some other attack. Its weapon samples must be its own.
"""
import hashlib
import json
import math
from pathlib import Path
from BladeStrokePlacement import fit_core, placement, same_rotation

from BladeArcGuide import contact_guide

STAMP = 'ProjectJ.BladeContact'
WINDOWS = ('PresentationCue.Combat.Accent', 'PresentationCue.Combat.FollowThrough')


def get(obj, field):
    return obj.get_editor_property(field)


def window_index(cue):
    import unreal as u
    tag = str(u.GameplayTagLibrary.get_tag_name(get(cue, 'cue_tag')))
    if tag not in WINDOWS:
        raise ValueError(f'Unexpected sampled-blade cue: {tag}')
    return WINDOWS.index(tag)


def guide_for(attack, index):
    paths = [get(attack, 'melee_trajectory'), *get(attack, 'additional_melee_trajectories')]
    if not 0 <= index < len(paths):
        raise ValueError(f'{attack.get_path_name()}: missing strike {index}')
    path = paths[index]
    if (not get(path, 'enabled') or not get(path, 'use_blade_tip_offset') or
            not get(path, 'source_stamp') or get(path, 'source_montage') != get(attack, 'montage')):
        raise ValueError(f'{attack.get_path_name()}: bake the equipped melee trajectory first')
    keys = [(get(key, 'montage_time'), get(key, 'mesh_position').to_tuple(),
             get(key, 'blade_direction').to_tuple()) for key in get(path, 'keys')]
    try:
        guide = contact_guide(keys, get(path, 'blade_tip_offset').length(),
                              get(path, 'window_start'), get(path, 'window_end'))
    except ValueError as exc:
        raise ValueError(f'{attack.get_path_name()} contact {index}: {exc}') from exc
    # The canonical stamp includes the source segment, skeleton, socket,
    # sample policy and target-space path. Keep the whole package identity.
    signature = (attack.get_path_name(), index, get(path, 'source_stamp'), guide)
    stamp = hashlib.sha256(json.dumps(signature, sort_keys=True, allow_nan=False).encode()).hexdigest()
    return guide, stamp


def released_contacts(attack):
    """Only contact notifies owned by this mesh-space release, never the dash."""
    import unreal as u
    anim = u.AnimationLibrary
    result = {}
    for event in anim.get_animation_notify_events(get(attack,'montage')):
        n = get(event,'notify')
        if not isinstance(n,u.Project_JAnimNotify_EffectContact) or get(n,'attack')!=attack:
            continue
        if not get(n,'floor_probes'):
            continue
        index = get(n,'sample_index')
        if (index in result or get(n,'actor_space') or get(n,'sweep_passage') or
                get(n,'keep_release_frame') or str(get(n,'mesh_socket'))!='None'):
            raise ValueError(f'{attack.get_path_name()}: ambiguous blade contact {index}')
        result[index] = anim.get_anim_notify_event_trigger_time(event), n
    return result


def form_contact(notify, frame, probe_points, reference, painted, bands, sections, tip):
    """Prepare a small server shape from the same placement as the full-size art."""
    import unreal as u
    def transform(p):
        return u.MathLibrary.transform_location(frame,u.Vector(*p))
    local = u.MathLibrary.inverse_transform_location(frame,u.Vector(*tip))
    strokes = []
    for start,end,radius in fit_core(reference,painted,bands,sections,local.to_tuple()):
        stroke = u.Project_JEffectStroke()
        stroke.set_editor_property('start',transform(start))
        stroke.set_editor_property('end',transform(end))
        stroke.set_editor_property('radius',radius)
        strokes.append(stroke)
    probes = [transform(p) for p in probe_points]
    old_strokes = get(notify,'strokes')
    old_probes = get(notify,'floor_probes')
    if len(old_strokes)!=len(strokes) or len(probes)!=3 or len(old_probes)!=3:
        raise ValueError(f'{notify.get_path_name()}: changed contact topology')
    if (any(a.distance(b)>.002 for a,b in zip(old_probes,probes)) or
            any(get(a,key).distance(get(b,key))>.002 for key in ('start','end')
                for a,b in zip(old_strokes,strokes)) or
            any(abs(get(a,'radius')-get(b,'radius'))>.001 for a,b in zip(old_strokes,strokes))):
        return notify, strokes, probes


def calibrate(attacks, fx, *, refresh=None):
    """Check or fit (attack, profile, style source, motif) entries as a batch.

    Preflight everything before editing. The server receives only compact
    contact primitives. Never change the event order, time, sampled passage,
    montage playback, shared mesh, mount or material. The canonical source
    stamp includes notify properties, so refresh it after updating contacts.
    """
    import unreal as u
    apply = refresh is not None
    import ForwardSlashAssets as art
    from EclipseBrush import BREADTH, stroke
    templates = json.loads(Path(__file__).with_name('BladeArcGuides.json').read_text())
    reports, edits, owners = {}, [], set()
    for attack, profile, source, motif in attacks:
        cues = [c.copy() for c in get(profile,'cues')]
        windows = [c for c in cues if get(c,'sampled_blade_length_cm') > 0]
        label = attack.get_name()
        contacts = released_contacts(attack)
        if not windows and not contacts:
            if u.EditorAssetLibrary.get_metadata_tag(profile, STAMP):
                raise ValueError(f'{label}: stale calibration on a profile with no blade')
            continue
        if set(contacts) != set(range(len(windows))):
            raise ValueError(f'{label}: detached cues must match released blade contacts')
        if profile.get_path_name() in owners:
            raise ValueError(f'{label}: a calibrated profile cannot be shared by two attacks')
        owners.add(profile.get_path_name())
        if sorted(window_index(c) for c in windows) != list(range(1+len(get(attack,'additional_melee_trajectories')))):
            raise ValueError(f'{label}: missing or repeated stroke window')
        events = fx['events'](get(attack,'montage'), u.Project_JAnimNotifyState_CombatPresentationCue)
        reports[label] = []
        dirty = False
        signatures, changes = {}, []
        for cue in windows:
            index = window_index(cue)
            guide, stamp = guide_for(attack,index)
            expected, seconds = stroke(source,motif,index)
            mesh = get(cue,'world_burst_mesh')
            if not mesh or mesh.get_name()!=expected or abs(get(cue,'burst_seconds')-seconds) > .001:
                raise ValueError(f'{label}: expected {expected} at {seconds}s, rebuild Eclipse styles')
            observed = [at for at,_,event in events if
                        get(event,'cue_tag').export_text()==get(cue,'cue_tag').export_text()]
            start,length = guide['window']
            if len(observed)!=1 or not start-.001 <= observed[0] <= start+length+.001:
                raise ValueError(f'{label}: missing, repeated or out-of-window reveal {observed}')
            brush = templates[source][index]
            bands = fx['band_counts'].get(source,1)
            shape = fx['stroke_style'](source,index)
            reference = art.cutting_strips(shape,brush,bands)
            vertices = art.cutting_strips(shape,brush,bands,breadth=BREADTH[motif])
            location, axes, degrees = placement(brush,guide,vertices,bands,art.STROKE_SECTIONS)
            rotation = u.MathLibrary.make_rotation_from_axes(*(u.Vector(*axis) for axis in axes))
            fitted = u.Transform(location=u.Vector(*location), rotation=rotation)
            current = get(cue,'relative_transform')
            if math.dist(current.scale3d.to_tuple(),(1.,1.,1.)) > .0001:
                raise ValueError(f'{label}: custom scale requires art review')
            # Compare the applied axes as well as the equivalent quaternion.
            for axis, value in zip(((1,0,0),(0,1,0),(0,0,1)), axes):
                actual = u.MathLibrary.transform_location(fitted,u.Vector(*axis)) - fitted.translation
                if math.dist(actual.to_tuple(),value) > .0001:
                    raise ValueError(f'{label}: contact frame is not rigid')
            moved = (math.dist(current.translation.to_tuple(),location) > .002 or
                     not same_rotation(current.rotation.to_tuple(),fitted.rotation.to_tuple()))
            dirty |= moved
            # RelativeTransform is EditDefaultsOnly. Round-trip just that
            # field on this copy, keeping the rest of the authored cue intact.
            if apply and moved:
                raw = cue.export_text()
                token = 'RelativeTransform='+current.export_text()
                if raw.count(token)!=1:
                    raise ValueError(f'{label}: cannot isolate the authored transform')
                cue.import_text(raw.replace(token,'RelativeTransform='+fitted.export_text(),1))
            when, notify = contacts[index]
            if abs(when-observed[0])>.001:
                raise ValueError(f'{label}: damage and presentation have different release clocks')
            tip = guide['points'][len(guide['points'])//2][:3]
            change = form_contact(notify, get(cue,'relative_transform') if not moved or apply else fitted,
                                  fx['floor_samples'](mesh,vertices), reference, vertices,
                                  bands, art.STROKE_SECTIONS, tip)
            if change:
                changes.append(change)
            signatures[index] = stamp
            delta = (observed[0]-guide['crossing']) / get(attack,'play_rate')
            if abs(delta)>.05:
                raise ValueError(f'{label}: review the motion contact phase ({delta:.3f}s)')
            reports[label].append(dict(mesh=expected, window=index, timing_error_ms=round(delta*1000,2),
                      angle_deg=round(degrees,2), start=guide['points'][0][:3], end=guide['points'][-1][:3]))
        signature = '|'.join(signatures[k] for k in sorted(signatures))
        if changes or dirty or u.EditorAssetLibrary.get_metadata_tag(profile,STAMP)!=signature:
            if not apply:
                raise ValueError(f'{label}: stale contact, run -FitBladeContacts')
            edits.append((attack,profile,cues,changes,signature))

    # In-place notify edits keep the trigger time, display track, sample ID
    # and any neighbouring attack on the same montage intact.
    assets = u.EditorAssetLibrary
    validate = u.Project_JAssetMigrationLibrary.validate_combat_asset
    montages = {}
    for attack,_,_,changes,_ in edits:
        if not changes:
            continue
        montage = get(attack,'montage')
        montages[montage.get_path_name()] = montage
        montage.modify()
        for notify,strokes,probes in changes:
            notify.modify()
            notify.set_editor_property('strokes',strokes)
            notify.set_editor_property('floor_probes',probes)
        if not validate(attack):
            raise ValueError(f'{attack.get_path_name()}: invalid contact bounds')
    for montage in montages.values():
        if not assets.save_loaded_asset(montage,False):
            raise RuntimeError(f'Failed to save {montage.get_path_name()}')
    for attack,profile,cues,_,signature in edits:
        if get(attack,'montage').get_path_name() in montages:
            refresh(attack)
            signature = '|'.join(guide_for(attack,i)[1] for i in range(len(reports[attack.get_name()])))
        profile.modify()
        profile.set_editor_property('cues',cues)
        assets.set_metadata_tag(profile,STAMP,signature)
        if not validate(profile):
            raise ValueError(f'{profile.get_path_name()}: invalid contact profile')
    for _,profile,_,_,_ in edits:
        if not assets.save_loaded_asset(profile,False):
            raise RuntimeError(f'Failed to save {profile.get_path_name()}')
    u.log(f'BLADE_CONTACTS checked={len(reports)} updated={len(edits)} montages={len(montages)}')
    return reports
