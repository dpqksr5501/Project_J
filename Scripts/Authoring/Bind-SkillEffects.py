"""Author the equipped melee styles, support spells and the two MainWorld hunting mobs.

Run in an isolated Project_J editor with -run=pythonscript. SkillAccent and
BladeAir are recipe-owned tracks. Light03 and Bash4 also realign their existing
melee and ribbon states to the forward swing before canonical trajectory baking.
"""
import json
import math
import sys
from pathlib import Path

import unreal as u

sys.path.insert(0,str(Path(__file__).parent))
import ForwardSlashAssets as arcs
import SkillGlintAssets as skill_art


assets = u.EditorAssetLibrary
anim = u.AnimationLibrary
root = "/Game/DataAssetSets/Presentation"
skill_effects = root + "/SkillEffects"
combat_effects = "/Game/Effects/ProjectJ/Combat"
trails = combat_effects + "/Shared/Trails/"
magic = "/Game/Free_Magic/VFX_Niagara/NS_Free_Magic_"
distortion = "/Game/SlashTrail_SoftTofu/Niagara/Distortion_Only/NS_SlashTrail_Distortion_Only_Loop"
trail = trails + "NS_CombatTrail"
track = "SkillAccent"
accent = "PresentationCue.Combat.Accent"
weapon_trail = "PresentationCue.Combat.Trail"
release = "PresentationCue.Combat.Release"
violet = (.62, .06, 1.24)
dirty = {}


def prop(obj, key):
    return obj.get_editor_property(key)


def assign(obj, key, value):
    obj.set_editor_property(key, value)


def load(path):
    obj = assets.load_asset(path)
    assert obj, path
    return obj


def changed(obj):
    obj.modify()
    dirty[obj.get_path_name()] = obj


def tag(name):
    value = u.GameplayTag()
    value.import_text(f'(TagName="{name}")')
    assert str(u.GameplayTagLibrary.get_tag_name(value)) == name
    return value


def data(path, cls):
    if assets.does_asset_exist(path):
        return load(path)
    folder, name = path.rsplit("/", 1)
    factory = u.DataAssetFactory()
    assign(factory, "data_asset_class", cls)
    obj = u.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, cls, factory)
    assert obj, path
    changed(obj)
    return obj


def array(obj, key, values):
    if [x.export_text() for x in prop(obj, key)] != [x.export_text() for x in values]:
        changed(obj)
        assign(obj, key, values)


def cue(name, system, attachment, socket="", location=(0, 0, 0), scale=1., colors=None,
        looping=False, floats=None, finish_trail=False, placement="None", ground_range=0.,
        ground_path=0., pitch=0., yaw=0.):
    c = u.Project_JCombatVFXCueDefinition()
    target = {"WEAPON":"Weapon","WORLD":"World","CHARACTER_MESH":"CharacterMesh"}[attachment]
    transform = u.Transform(location=u.Vector(*location), rotation=u.Rotator(pitch=pitch,yaw=yaw), scale=u.Vector(scale,scale,scale))
    palette = ",".join(f'("{k}",{u.LinearColor(*v).export_text()})' for k,v in (colors or {}).items())
    scalars = ",".join(f'("{key}",{value})' for key,value in (floats or {}).items())
    c.import_text(f'(CueTag={tag(name).export_text()},NiagaraSystem="{load(system).get_path_name()}",'
                  f'AttachmentTarget={target},AttachSocketName="{socket or "None"}",'
                  f'GroundPlacement={placement},GroundRangeCm={ground_range},GroundPathLengthCm={ground_path},'
                  f'RelativeTransform={transform.export_text()},bLooping={looping},bFinishTrailInPlace={finish_trail},'
                  f'ColorOverrides=({palette}),FloatOverrides=({scalars}))')
    assert prop(c,"niagara_system") == load(system) and len(prop(c,"color_overrides")) == len(colors or {})
    return c


def bind_ribbon_material():
    # This material adds a separate emissive edge to ParticleColor.
    source = "/Game/SlashTrail_SoftTofu/Material/SlashTrail/Instances/MI_SlashTrail_Distort_"
    path = trails + "MI_WeaponTrailViolet"
    mi = load(path) if assets.does_asset_exist(path) else assets.duplicate_asset(source, path)
    edit = u.MaterialEditingLibrary
    target = u.LinearColor(.18, .014, .42, 1.)
    current = edit.get_material_instance_vector_parameter_value(mi, "emissive color")
    if max(abs(a-b) for a,b in zip(current.to_tuple(),target.to_tuple())) > .0001:
        changed(mi)
        assert edit.set_material_instance_vector_parameter_value(mi, "emissive color", target)
        edit.update_material_instance(mi)
    system = load(trail)
    renderer, = [obj for obj in u.ObjectIterator(u.NiagaraRibbonRendererProperties)
                 if obj.get_path_name().startswith(system.get_path_name()+":")]
    if prop(renderer, "material") != mi:
        changed(system)
        renderer.modify()
        assign(renderer, "material", mi)


def ribbon(name=weapon_trail):
    # End tracking with the swing. Existing points age independently of the next pose.
    return cue(name, trail, "WEAPON", "WeaponGroundProbe_Tip", looping=True,
               finish_trail=True, floats={"User.Lifetime_Trail": .085},
               colors={"User.Color_": (.26, .036, .52, .62)})


# Measured from the project Niagara systems at their equipped component scales.
# Radius, seconds to the outer edge and the unscaled radius of the bright front (cm).
radial_bursts = {"Area2": (315., .52, 660.), "Area1": (320., .52, 735.),
                 "Attack1": (165., .42, 182.)}


# Body contact uses sparks, smoke and the central flash. Disable optional
# swirls on this cue only; the same Niagara system also serves other roles.
CONTACT_SHAPING = {
    "Hit1": {"Scale_Spiral1": 0.},
    "Attack2": {"Scale_Circle": 0., "Scale_Spiral1": 0., "Scale_Spiral2": 0.},
}


def effect(kind, attach="WORLD", socket="", offset=(0, 0, 0), scale=.65,
           placement="None", ground_range=0., ground_path=0., pitch=0.):
    channels = {
        "Attack_Line": ("Mesh1", "Mesh2", "Trace", "Sparks1", "Smoke"),
        "Hit1": ("Flash", "Spiral1", "Sparks1", "Smoke"),
        "Area1": ("Mesh1", "Mesh2", "Smoke", "Sparks1", "Trace", "Wave"),
        "Area2": ("Ray", "Smoke", "Sparks1", "Sparks2", "Spiral1", "Trace", "Wave"),
        "Attack1": ("Mesh1", "Mesh2", "Ray", "Smoke", "Sparks1", "Spiral1", "Trace"),
        "Attack2": ("Circle", "Ray", "Smoke", "Sparks1", "Spiral1", "Spiral2"),
    }[kind]
    colors = {}
    for channel in channels:
        key = "User.Color_" + channel
        if channel == "Smoke":
            colors[key] = (.045, .009, .065, .38)
        else:
            energy = .66 if channel.startswith("Mesh") else .76 if channel.startswith("Sparks") else 1.
            colors[key] = tuple(v*energy for v in violet) + (1.,)
    shaping = {
        "Attack1": {"Shape_Mesh1": .58, "Shape_Mesh2": .73, "Scale_Mesh1": .82,
                    "Shape_Smoke": .73, "Scale_Smoke": 1.18, "Velocity_Mesh2": .48},
        "Area1": {"Shape_Mesh1": .71, "Shape_Mesh2": .80, "Scale_Mesh1": .88,
                  "Shape_Smoke": .85, "Scale_Smoke": 1.16},
        "Attack_Line": {"Scale_Smoke": 1.16, "Velocity_Sparks1": .82},
        **CONTACT_SHAPING,
    }.get(kind, {})
    if kind in radial_bursts:
        radius,_,reference = radial_bursts[kind]
        shaping["Scale_All"] = radius/reference
    return cue(accent, skill_art.system_path(kind), attach, socket, offset, scale * 2., colors,
               floats={"User."+key: value for key,value in shaping.items()},
               placement=placement, ground_range=ground_range, ground_path=ground_path, pitch=pitch)


def profile(path, cues):
    obj = data(path, u.Project_JAttackPresentationProfile)
    array(obj, "cues", cues)
    return obj


def events(montage, cls):
    result = []
    for ev in anim.get_animation_notify_events(montage):
        n = prop(ev, "notify_state_class")
        if isinstance(n, cls):
            result.append((anim.get_anim_notify_event_trigger_time(ev), anim.get_anim_notify_event_duration(ev), n))
    return result


def notify(montage, cls, start, duration, cue_name=None, melee_template=None):
    for t, d, n in events(montage, cls):
        if abs(t-start) < .002 and (not cue_name or prop(n, "cue_tag").export_text() == tag(cue_name).export_text()):
            return
    changed(montage)
    if track not in map(str, anim.get_animation_notify_track_names(montage)):
        anim.add_animation_notify_track(montage, track)
    n = anim.add_animation_notify_state_event(montage, track, start, min(duration, montage.get_play_length()-start), cls)
    assert n, montage
    if cue_name:
        assign(n, "cue_tag", tag(cue_name))
    if melee_template:
        for key in ("socket_name", "hit_event_tag"):
            assign(n, key, prop(melee_template, key))


def entry(attack, presentation):
    e = u.Project_JCombatAttackPresentationEntry()
    e.import_text(f'(AttackTag={prop(attack,"attack_tag").export_text()},Profile="{presentation.get_path_name()}")')
    assert prop(e,"profile") == presentation
    return e


def sweep_window(montage, start, cue_name, duration=.12, *, lane=track):
    """Set one authored visual state, or retire it with start=None.

    SkillAccent may also carry the melee and combo windows. Reattach each
    neighbour's original object at its original time, including one-shots.
    """
    cls = u.Project_JAnimNotifyState_CombatPresentationCue
    marker = tag(cue_name).export_text()
    if start is not None:
        duration = min(montage.get_play_length()-start, duration)
        assert start >= 0. and duration > 0., (montage, start, duration)
    retained, existing = [], []
    if str(lane) in map(str, anim.get_animation_notify_track_names(montage)):
        for ev in anim.get_animation_notify_events_for_track(montage, lane):
            t = anim.get_anim_notify_event_trigger_time(ev)
            d = anim.get_anim_notify_event_duration(ev)
            state = prop(ev, "notify_state_class")
            if isinstance(state, cls) and prop(state, "cue_tag").export_text() == marker:
                existing.append((t, d, state))
            else:
                shot = prop(ev, "notify")
                assert state or shot, (montage, lane, t)
                retained.append((t, d, state, shot))
    if existing:
        if (start is not None and len(existing) == 1 and abs(existing[0][0]-start) < .002
                and abs(existing[0][1]-duration) < .002):
            return
        changed(montage)
        anim.remove_animation_notify_events_by_track(montage, lane)
        if start is not None:
            retained.append((start, duration, existing[0][2], None))
        for t, d, state, shot in retained:
            if state:
                anim.add_animation_notify_state_event_object(montage, t, d, state, lane)
            else:
                anim.add_animation_notify_event_object(montage, t, shot, lane)
    elif start is not None:
        assert str(lane) == track
        notify(montage, cls, start, duration, cue_name)


def fit_arrival(move, attack, cues, *, verify=False):
    """Retain the original melee state and authored lane. Move only ribbon onset."""
    from BladeMotionWindow import arriving_stroke
    path = prop(attack, "melee_trajectory")
    if not prop(path, "enabled") or prop(attack, "additional_melee_trajectories"):
        return
    end = prop(path, "window_end")
    start = arriving_stroke(move, prop(path, "window_start"), end)
    if start is None:
        return
    montage = prop(attack, "montage")
    systems = {prop(c, "cue_tag").export_text() for c in cues if prop(c, "niagara_system") == load(trail)}
    cls = u.Project_JAnimNotifyState_CombatPresentationCue
    tagged = [(t,d,prop(state,"cue_tag")) for t,d,state in events(montage, cls)]
    impact, = [t for t,d,k in tagged if k.export_text()==tag(accent).export_text()]
    candidates = [(t,d,k) for t,d,k in tagged if k.export_text() in systems]
    assert len(candidates) == 1, (move.name, candidates)
    (at, duration, marker), = candidates
    assert start <= impact and abs(at+duration-end)<.002, (move.name,start,impact,at+duration,end)
    if verify:
        assert abs(at-start)<.002, (move.name,at,start)
        return
    lane, = [lane for lane in anim.get_animation_notify_track_names(montage)
             for e in anim.get_animation_notify_events_for_track(montage,lane)
             if isinstance(state := prop(e,"notify_state_class"),cls)
             and prop(state,"cue_tag").export_text()==marker.export_text()]
    sweep_window(montage, start, str(u.GameplayTagLibrary.get_tag_name(marker)), end-start, lane=lane)


def remove_generated_accent(montage):
    if track not in map(str, anim.get_animation_notify_track_names(montage)):
        return
    owned = anim.get_animation_notify_events_for_track(montage, track)
    old = [e for e in owned if isinstance(prop(e,"notify_state_class"), u.Project_JAnimNotifyState_CombatPresentationCue)]
    if not old:
        return
    retained = [e for e in owned if not isinstance(prop(e,"notify_state_class"), u.Project_JAnimNotifyState_CombatPresentationCue)]
    assert all(prop(e,"notify_state_class") or prop(e,"notify") for e in retained), montage
    changed(montage)
    anim.remove_animation_notify_events_by_track(montage, track)
    for e in retained:
        start = anim.get_animation_notify_event_trigger_time(e)
        if state := prop(e,"notify_state_class"):
            anim.add_animation_notify_state_event_object(montage, start, anim.get_anim_notify_event_duration(e), state, track)
        else:
            anim.add_animation_notify_event_object(montage, start, prop(e,"notify"), track)


def bind_buff_cue():
    target = combat_effects + "/Spellblade/Buffs/NS_SpellbladeBuffSlash"
    if not assets.does_asset_exist(target):
        assert assets.duplicate_asset(magic+"Slash", target)
    follow = load(target)
    assert u.Project_JAssetMigrationLibrary.configure_local_space_niagara(follow), follow
    if any(package.get_name()==target for package in u.EditorLoadingAndSavingUtils.get_dirty_content_packages()):
        dirty[follow.get_path_name()] = follow

    folder, name = "/Game/GameplayCues", "GC_Spellblade_BuffTrail"
    if not assets.does_asset_exist(folder+"/"+name):
        factory = u.BlueprintFactory()
        assign(factory,"parent_class",u.Project_JSpellbladeBuffCue)
        assert u.AssetToolsHelpers.get_asset_tools().create_asset(name,folder,u.Blueprint,factory)
    bp = load(folder+"/"+name)
    cdo = u.get_default_object(bp.generated_class())
    expected_tag = tag("GameplayCue.Spellblade.BuffTrail")
    if prop(cdo,"buff_effect") != follow or prop(cdo,"gameplay_cue_tag").export_text() != expected_tag.export_text():
        changed(bp)
        cdo.modify()
        assign(cdo,"buff_effect",follow)
        assign(cdo,"gameplay_cue_tag",expected_tag)
        u.BlueprintEditorLibrary.compile_blueprint(bp)
    cdo = u.get_default_object(bp.generated_class())
    assert prop(cdo,"buff_effect")==follow and prop(cdo,"gameplay_cue_tag").export_text()==expected_tag.export_text()


def adapt_emissive_materials():
    # The Fab demo uses low light levels. Preserve unlit details across the MainWorld
    # daylight exposure and darker levels without multiplying every particle color on the CPU.
    editor = u.MaterialEditingLibrary
    emissive = u.MaterialProperty.MP_EMISSIVE_COLOR
    for kind in ("Slash","Sparks","Star","Flash","Plane","Ray","Spiral","Trace"):
        mat = load("/Game/Free_Magic/Materials/M_Free_Magic_"+kind)
        while isinstance(mat,u.MaterialInstanceConstant):
            mat = prop(mat,"parent")
        assert isinstance(mat,u.Material) and mat.get_path_name().startswith("/Game/Free_Magic/Materials/"), kind
        source = editor.get_material_property_input_node(mat,emissive)
        if not source or isinstance(source,u.MaterialExpressionEyeAdaptationInverse):
            continue
        output = editor.get_material_property_input_node_output_name(mat,emissive)
        changed(mat)
        x,y = editor.get_material_expression_node_position(source)
        exposure = editor.create_material_expression(mat,u.MaterialExpressionEyeAdaptationInverse,x+200,y)
        pin = editor.get_material_expression_input_names(exposure)[0]
        assert editor.connect_material_expressions(source,output,exposure,pin), kind
        assert editor.connect_material_property(exposure,"",emissive), kind
        editor.recompile_material(mat)


def recolor_free_magic_shards():
    # Stone2 inherits this material. Remove baked copper/ice color in both
    # so the common attack palette also covers the Niagara mesh renderers.
    mat = load("/Game/Free_Magic/Materials/M_Free_Magic_Stone1")
    editor = u.MaterialEditingLibrary
    marker = "Project J violet shard"
    for material_property, tint in (
        (u.MaterialProperty.MP_BASE_COLOR, (.40, .14, .64)),
        (u.MaterialProperty.MP_EMISSIVE_COLOR, (.38, .065, .75)),
    ):
        source = editor.get_material_property_input_node(mat, material_property)
        if source is None or prop(source,"desc") == marker:
            continue
        output = editor.get_material_property_input_node_output_name(mat, material_property)
        x,y = editor.get_material_expression_node_position(source)
        changed(mat)
        desaturate = editor.create_material_expression(mat,u.MaterialExpressionDesaturation,x+200,y)
        amount = editor.create_material_expression(mat,u.MaterialExpressionConstant,x+100,y+165)
        assign(amount,"r",1.)
        color = editor.create_material_expression(mat,u.MaterialExpressionConstant3Vector,x+200,y+165)
        assign(color,"constant",u.LinearColor(*tint,1.))
        multiply = editor.create_material_expression(mat,u.MaterialExpressionMultiply,x+420,y)
        assign(multiply,"desc",marker)
        inputs = editor.get_material_expression_input_names(desaturate)
        assert editor.connect_material_expressions(source,output,desaturate,inputs[0])
        assert editor.connect_material_expressions(amount,"",desaturate,inputs[1])
        assert editor.connect_material_expressions(desaturate,"",multiply,"A")
        assert editor.connect_material_expressions(color,"",multiply,"B")
        assert editor.connect_material_property(multiply,"",material_property)
    if mat.get_path_name() in dirty:
        editor.recompile_material(mat)


# Stroke weight, band count and base duration. Keep legacy mesh paths stable.
cuts = {
    "Light01": "Dawn", "Light02": "Moon",
    "Light03": "Sun", "AirLight": "Dawn",
    "Bash1": "Dawn", "Bash2": "Moon",
    "Bash3": "Dawn", "Bash4": "Ember",
    "ChargeRelease": "Ember", "Finisher": "Sun",
    "Flurry_1": "Dawn", "Flurry_2": "Moon",
    "Flurry_3": "Dawn", "Flurry_4": "Sun",
    "QuickSkill": "Moon", "QuickFollow": "Dawn",
    "RightAttack": "Ember", "Twin1": "Moon",
    "Twin2": "Sun", "SprintAttack": "Dawn",
    "DownCut": "Sun",
    "LMB1": "Dawn", "LMB2": "Moon",
    "LMBRMB": "Sun", "LR2": "Ember",
    "Q1": "Moon", "Q2": "Sun",
    "R": "Ember", "RMB1": "Moon",
    "RMB2": "Sun", "T": "Ember",
}
non_arc_cuts = {"AirLight", "QuickFollow", "Finisher"}
band_counts = {"ChargeRelease": 3, "R": 3, "Bash2": 2, "Bash3": 3, "Bash4": 4}
progressive_cuts = {"QuickSkill", "Q1", "Q2"}

# Share material and sound across a combo without reusing its blade path.
# Flurry intentionally alternates colors on its closely spaced double cuts.
families = {
    "Sun": ("Light01","Light02","Light03","AirLight","SprintAttack","LMB1","LMB2"),
    "Moon": ("QuickSkill","QuickFollow","Twin1","Twin2","Q1","Q2"),
    "Ember": ("Bash1","Bash2","Bash3","Bash4","RMB1","RMB2"),
}
palette_by_cut = {name:palette for palette,names in families.items() for name in names}
assert set(palette_by_cut)<=set(cuts) and len(palette_by_cut)==sum(map(len,families.values()))


def align_hit(montage,name):
    # These two old windows sampled only the backswing. Retain the notify objects
    # and rebake authority from the forward pass on the source sequence.
    if name not in ("Light03","Bash4"):
        return
    for lane in anim.get_animation_notify_track_names(montage):
        rows=[]
        moved=False
        for e in anim.get_animation_notify_events_for_track(montage,lane):
            n=prop(e,"notify_state_class")
            t=anim.get_anim_notify_event_trigger_time(e)
            d=anim.get_anim_notify_event_duration(e)
            if isinstance(n,u.Project_JAnimNotifyState_MeleeHit):
                start,end=(.43,.56) if name=="Light03" else (.49,.63)
            elif (isinstance(n,u.Project_JAnimNotifyState_CombatPresentationCue)
                  and prop(n,"cue_tag").export_text()==tag(weapon_trail).export_text()):
                start,end=(.40,.59) if name=="Light03" else (.44,.66)
            else:
                start,end=t,t+d
            moved |= abs(start-t)>.002 or abs(end-t-d)>.002
            rows.append((start,end-start,n))
        if moved:
            assert all(n for _,_,n in rows),lane
            changed(montage)
            anim.remove_animation_notify_events_by_track(montage,lane)
            for t,d,n in rows:
                anim.add_animation_notify_state_event_object(montage,t,d,n,lane)


def retire_generated_swing_audio(montage):
    audio_track = "BladeAir"
    if audio_track in map(str,anim.get_animation_notify_track_names(montage)):
        old = anim.get_animation_notify_events_for_track(montage,audio_track)
        assert all(isinstance(prop(e,"notify"),u.AnimNotify_PlaySound) for e in old)
        if old:
            changed(montage)
            anim.remove_animation_notify_events_by_track(montage,audio_track)


def stroke_name(name,window):
    base=cuts[name] if name in ("Light01","Light02","Light03","RightAttack") else name
    return "SM_Arc"+base+("_B" if window else "")


def stroke_style(name, window):
    if window:
        return "Moon" if name == "Flurry_1" else "Dawn"
    return cuts[name]


def rebuild_detached_arcs():
    guides = json.loads(Path(__file__).with_name("BladeArcGuides.json").read_text(encoding="utf-8"))
    arcs.build()
    count = 0
    for name in cuts:
        if name in non_arc_cuts or name == "Twin2":
            continue
        for index, guide in enumerate(guides[name]):
            asset = stroke_name(name, index)
            prior = arcs.existing(asset, arcs.folder+"/Meshes")
            assert prior, (name, asset)
            path = prior.get_path_name()
            style = stroke_style(name, index)
            palette = palette_by_cut.get(name, style)
            mesh = arcs.geometry(asset, style, guide, palette, bands=band_counts.get(name, 1),
                                 progressive=name in progressive_cuts)
            assert mesh.get_path_name() == path and mesh.get_material(0) == load(arcs.folder+"/MI_Arc"+palette)
            count += 1
    u.log(f"RESULT: verified {count} detached crescent meshes at existing asset paths")


def bind_air_heavy():
    path = "/Game/DataAssetSets/AttackDefinition/Spellblade/Longblade/DA_Attack_Spellblade_Longblade_AirHeavy"
    montage = prop(load(path),"montage")
    assert montage
    payload = load(skill_effects+"/SkillBursts/DA_AP_AirHeavy")
    cues = list(prop(payload,"cues"))
    index, = [i for i,c in enumerate(cues) if prop(c,"cue_tag").export_text() == tag(accent).export_text()]
    placement = prop(cues[index],"ground_placement")
    if placement != u.Project_JCombatGroundPlacement.LOCKED_CAMERA_CENTER:
        serialized = cues[index].export_text()
        updated = serialized.replace("GroundPlacement=CameraCenter","GroundPlacement=LockedCameraCenter")
        assert updated != serialized, serialized
        replacement = u.Project_JCombatVFXCueDefinition()
        replacement.import_text(updated)
        assert prop(replacement,"ground_placement") == u.Project_JCombatGroundPlacement.LOCKED_CAMERA_CENTER
        cues[index] = replacement
    array(payload,"cues",cues)

    # The visible arm opening accelerates at .51-.53s in the active montage.
    # The existing .12s cue starts the Area1 buildup and keeps its hit timing.
    lift_mark = .515
    assert montage.get_play_length() > lift_mark
    metas = [m for m in anim.get_meta_data(montage) if isinstance(m,u.Project_JMontageAirLift)]
    assert len(metas)<=1
    if metas:
        lift = metas[0]
    else:
        changed(montage)
        lift = u.new_object(u.Project_JMontageAirLift,outer=montage)
        anim.add_meta_data_object(montage,lift)
    if abs(prop(lift,"lift_time")-lift_mark)>.0001 or prop(lift,"extra_height_cm")!=13.:
        changed(montage)
        lift.modify()
        assign(lift,"lift_time",lift_mark)
        assign(lift,"extra_height_cm",13.)
    for asset in (montage,payload):
        if dirty.pop(asset.get_path_name(),None):
            assert assets.save_loaded_asset(asset,False), asset
    u.log(f"RESULT: AirHeavy ground lock and 13 cm lift at {lift_mark:.3f}s")


# The pack's Slash system authors its own circular strokes. Only damage needs per-beat notifies.
twin_beats = (.235, .342, .457, .585)
twin_forward_cm = 78.
twin_size = 1.35
twin_radius_cm = round(170. * twin_size, 1)


def twin_profile(montage, slashes):
    pulse_track = "StrikePulses"
    tracks = list(map(str, anim.get_animation_notify_track_names(montage)))
    prior = anim.get_animation_notify_events_for_track(montage, pulse_track) if pulse_track in tracks else []
    assert all(isinstance(prop(e, "notify"), u.Project_JAnimNotify_StrikePulse) for e in prior)
    old = sorted((prop(prop(e, "notify"), "pulse_index"), round(anim.get_anim_notify_event_trigger_time(e), 3)) for e in prior)
    if old != list(enumerate(twin_beats)):
        changed(montage)
        if pulse_track in tracks:
            anim.remove_animation_notify_events_by_track(montage, pulse_track)
        else:
            anim.add_animation_notify_track(montage, pulse_track)
        for i, time in enumerate(twin_beats):
            pulse = anim.add_animation_notify_event(montage, pulse_track, time, u.Project_JAnimNotify_StrikePulse)
            assign(pulse, "pulse_index", i)

    # Preserve the first-pulse pressure front sharing this presentation track.
    sweep_window(montage, .035, accent, .65)
    colors = {"User.Color_Smoke": (.035,.007,.062,.42), "User.Color_Spiral1": (.54,.058,1.04,1.),
              "User.Color_Sparks1": (.47,.07,.87,.78), "User.Color_Sparks2": (.27,.024,.54,.68)}
    vortex = cue(accent, magic+"Slash", "WORLD", location=(twin_forward_cm,0,0), looping=True,
                 colors=colors, floats={"User.Scale_All": .82 * twin_size})
    return profile(slashes+"Cut_Twin2", [ribbon(), ribbon(release), vortex])


def slash_profile(name,montage,melee,slashes,guides):
    if name == "Twin2":
        return twin_profile(montage,slashes)
    assert 1<=len(melee)<=2, name
    cues=[ribbon(),ribbon(release)]
    for i,(t,d,_) in enumerate(sorted(melee)):
        kind=stroke_style(name,i)
        key="PresentationCue.Combat.FollowThrough" if i else accent
        guide=guides[i]
        assert all(abs(x-y)<.002 for x,y in zip(guide["window"],(t,d))), ("Resample",name,i)
        palette=palette_by_cut.get(name,kind)
        mesh=arcs.geometry(stroke_name(name,i),kind,guide,palette,bands=band_counts.get(name, 1),
                           progressive=name in progressive_cuts)
        assert mesh.get_material(0)==load(arcs.folder+"/MI_Arc"+palette), name
        pivot=guide["points"][len(guide["points"])//2][3:]
        transform=u.Transform(location=u.Vector(*pivot))
        burst=u.Project_JCombatVFXCueDefinition()
        burst.import_text(f'(CueTag={tag(key).export_text()},WorldBurstMesh="{mesh.get_path_name()}",'
                          f'SampledBladeLengthCm={guide["length"]},BladeBaseSocket="WeaponGrip_R",'
                          f'AttachSocketName="WeaponGroundProbe_Tip",BurstSeconds={arcs.duration(kind)},'
                          f'AttachmentTarget=World,RelativeTransform={transform.export_text()})')
        assert prop(burst,"world_burst_mesh")==mesh and prop(burst,"sampled_blade_length_cm")>0
        cues.append(burst)
        start=max(t,guide["onset"])
        sweep_window(montage,start,key)
    retire_generated_swing_audio(montage)
    for k in cues[2:]:
        hits=[t for t,d,n in events(montage,u.Project_JAnimNotifyState_CombatPresentationCue)
              if prop(n,"cue_tag").export_text()==prop(k,"cue_tag").export_text()]
        assert len(hits)==1 and any(t-.001<=hits[0]<=t+d for t,d,_ in melee), (name,hits)
    return profile(slashes+("Sweep" if name=="Light03" else "Cut_"+name),cues)


def kick_accent():
    return effect("Hit1", "CHARACTER_MESH", "foot_r", scale=.23)


elbow_release = .407


def elbow_accent():
    # Native Attack2 emits along local +X. Preserve that axis at the elbow strike.
    path = skill_art.system_path("Attack2")
    system = load(path)
    assert u.Project_JAssetMigrationLibrary.configure_local_space_niagara(system)
    if any(pkg.get_name()==path for pkg in u.EditorLoadingAndSavingUtils.get_dirty_content_packages()):
        assert assets.save_loaded_asset(system,False)
    return effect("Attack2", offset=(110, 0, -4), scale=.23)


def directed_accent(name):
    if name == "AirLight":
        return effect("Attack1", scale=.55, placement="CameraCenter", ground_range=550)
    if name == "AirHeavy":
        return effect("Area1", scale=.62, placement="LockedCameraCenter", ground_range=550)
    if name in ("QuickFollow","Thrust"):
        return effect("Attack_Line", scale=.46, placement="Forward", ground_range=65, ground_path=420.)
    if name == "GroundStrike":
        return effect("Area1", scale=.62, placement="Forward", ground_range=100)
    if name == "Finisher":
        return effect("Area2",scale=.55,placement="Forward",ground_range=500)
    if name == "Kick":
        return kick_accent()
    if name == "Elbow":
        return elbow_accent()
    raise ValueError(name)


def refresh_accents(names):
    for name in names:
        replacement = directed_accent(name)
        payload = load(skill_effects + "/SkillBursts/DA_AP_" + name)
        cues = list(prop(payload, "cues"))
        index, = [i for i, cue in enumerate(cues) if prop(cue, "cue_tag").export_text() == tag(accent).export_text()]
        cues[index] = replacement
        array(payload, "cues", cues)
        if dirty.pop(payload.get_path_name(), None):
            assert assets.save_loaded_asset(payload, False), payload


def refresh_skill_details():
    skill_art.build()
    for path in assets.list_assets(skill_effects + "/SkillBursts", recursive=False):
        payload = load(path)
        fields = list(prop(payload, "cues"))
        for index, cue_definition in enumerate(fields):
            system = prop(cue_definition, "niagara_system")
            if not system or not system.get_path_name().startswith(magic):
                continue
            kind = system.get_name().removeprefix("NS_Free_Magic_")
            target = load(skill_art.system_path(kind))
            source_text = cue_definition.export_text()
            assert source_text.count(system.get_path_name()) == 1
            replacement = u.Project_JCombatVFXCueDefinition()
            replacement.import_text(source_text.replace(system.get_path_name(), target.get_path_name()))
            assert prop(replacement, "niagara_system") == target
            fields[index] = replacement
        array(payload, "cues", fields)
        if dirty.pop(payload.get_path_name(), None):
            assert assets.save_loaded_asset(payload, False), payload
    bp = load("/Game/GameplayCues/GC_Spellblade_GroundPulse")
    cdo = u.get_default_object(bp.generated_class())
    target = load(skill_art.system_path("Area2"))
    if prop(cdo, "impact_effect") != target:
        bp.modify()
        cdo.modify()
        assign(cdo, "impact_effect", target)
        u.BlueprintEditorLibrary.compile_blueprint(bp)
        assert prop(u.get_default_object(bp.generated_class()), "impact_effect") == target
        assert assets.save_loaded_asset(bp, False), bp
    rebuild_detached_arcs()


def configure_combo_attacks():
    prefix="/Game/DataAssetSets/AttackDefinition/Spellblade/Longblade/DA_Attack_Spellblade_Longblade_"
    for name in ("Focus","Mend","Haste"):
        attack=load(prefix+name)
        if not prop(attack,"allow_jump_during_action"):
            changed(attack)
            assign(attack,"allow_jump_during_action",True)
    twin=load(prefix+"Twin2")
    if (abs(prop(twin,"pulse_radius_cm")-twin_radius_cm)>.01 or prop(twin,"pulse_forward_offset_cm")!=twin_forward_cm
            or prop(twin,"damage_effect")!=u.Project_JGameplayEffect_TwinCut.static_class()):
        changed(twin)
        assign(twin,"pulse_radius_cm",twin_radius_cm)
        assign(twin,"pulse_forward_offset_cm",twin_forward_cm)
        assign(twin,"damage_effect",u.Project_JGameplayEffect_TwinCut.static_class())
    # The native pulse is now the sole damage source for this montage.
    trajectory=prop(twin,"melee_trajectory")
    if prop(trajectory,"enabled"):
        changed(twin)
        assign(twin,"melee_trajectory",type(trajectory)())
        assert not prop(twin,"additional_melee_trajectories")
    return twin, prop(load(prefix+"ShortDash"),"montage")


def bind_combo_polish():
    bind_ribbon_material()
    twin, elbow_montage = configure_combo_attacks()
    profile(skill_effects+"/SkillBursts/DA_AP_Elbow",[elbow_accent()])
    sweep_window(elbow_montage, elbow_release, accent)
    twin_profile(prop(twin,"montage"),skill_effects+"/WeaponSlashes/DA_AP_")


def bind():
    bind_ribbon_material()
    configure_combo_attacks()
    guides=json.loads(Path(__file__).with_name('BladeArcGuides.json').read_text(encoding='utf-8'))
    assert set(guides)==set(cuts)
    arcs.build()
    adapt_emissive_materials()
    recolor_free_magic_shards()
    bind_buff_cue()
    long = root + "/Spellblade/Longblade/"
    great = root + "/Greatsword/"
    slashes = skill_effects + "/WeaponSlashes/DA_AP_"
    bursts = skill_effects + "/SkillBursts/DA_AP_"
    buff_casts = skill_effects + "/BuffCasts/DA_AP_"
    sword = profile(long + "DA_AP_Spellblade_Longblade_SwordCues", [ribbon(), ribbon(release)])
    great_sword = profile(great + "DA_AP_Greatsword", [ribbon()])
    thrust = profile(bursts+"Thrust", [ribbon(), directed_accent("Thrust")])
    ground = profile(bursts+"GroundStrike", [ribbon(), directed_accent("GroundStrike")])
    elbow = profile(bursts+"Elbow", [elbow_accent()])
    special = {
        "AirLight": (profile(bursts+"AirLight", [directed_accent("AirLight")]), 28.),
        "AirHeavy": (profile(bursts+"AirHeavy", [directed_accent("AirHeavy")]), 18.),
        "QuickFollow": (profile(bursts+"QuickFollow", [ribbon(), directed_accent("QuickFollow")]), 28.),
        "Finisher": (profile(bursts+"Finisher", [directed_accent("Finisher")]), 42.),
        "Kick": (profile(bursts+"Kick", [kick_accent()]), 0.),
    }
    support = {k:profile(buff_casts+k,[]) for k in ("Mend","Haste","Focus")}
    definition = "/Game/DataAssetSets/AttackDefinition/"
    base = load(definition+"GreatSword/DA_Attack_Greatsword_LMB1")
    template = events(prop(base, "montage"), u.Project_JAnimNotifyState_MeleeHit)[0][2]
    mesh = load("/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader")
    bake = u.Project_JAssetMigrationLibrary.bake_canonical_melee_trajectory
    report = []
    for style, folder, cps, basic in (
        ("Spellblade", definition+"Spellblade/Longblade", long+"DA_CPS_Spellblade_Longblade", sword),
        ("Greatsword", definition+"GreatSword", great+"DA_CPS_Greatsword_Base", great_sword)):
        mapping = {}
        for path in sorted(assets.list_assets(folder)):
            attack = load(path)
            if not isinstance(attack, u.Project_JAttackDefinition) or attack.get_name().endswith("_Canonical"):
                continue
            name = attack.get_name().replace("DA_Attack_Spellblade_Longblade_","").replace("DA_Attack_Greatsword_","")
            montage = prop(attack, "montage")
            selected = basic
            reach = 28.
            if name in support:
                selected, reach = support[name], 0.
                remove_generated_accent(montage)
            elif name in special:
                selected, reach = special[name]
            elif name == "ShortDash":
                selected, reach = elbow, 0.
            elif name in ("GroundGush","AirHeavy","DownCut"):
                selected, reach = ground, 18.
            elif name in ("ChordLunge","SprintAttack","LR1"):
                selected, reach = thrust, 35.
            elif name in ("Light03","Finisher","ChargeRelease","Bash4","Twin2","Flurry_4","Q2","R","T","RMB2","LR2"):
                reach = 42.
            align_hit(montage,name)
            melee = events(montage, u.Project_JAnimNotifyState_MeleeHit)
            if not melee and style == "Greatsword":
                # The existing weapon motion trail marks this montage's authored swing.
                t, d, _ = events(montage, u.Project_JAnimNotifyState_CombatPresentationCue)[0]
                notify(montage, u.Project_JAnimNotifyState_MeleeHit, t, d, melee_template=template)
                melee = events(montage, u.Project_JAnimNotifyState_MeleeHit)
            if name in cuts and name not in special:
                selected=slash_profile(name,montage,melee,slashes,guides[name])
            elif name not in support and selected != basic:
                t = melee[0][0] if melee else montage.get_play_length() * .65
                if name in special:
                    retire_generated_swing_audio(montage)
                    if name in guides:
                        t = max(t,guides[name][0]["onset"])
                sweep_window(montage, elbow_release if name == "ShortDash" else t, accent)
            spec = prop(attack,"hit_spec")
            # Measured in BP_Greatsword_Basic actor space at the drawn source socket.
            great_tip = u.Vector(18.5, -145., 0.)
            configure_tip = style == "Greatsword" and (not prop(spec,"use_canonical_blade_tip_offset") or
                prop(spec,"canonical_blade_tip_offset") != great_tip)
            if prop(spec, "slash_reach_cm") != reach or configure_tip:
                changed(attack)
                if configure_tip:
                    assign(spec, "use_canonical_blade_tip_offset", True)
                    assign(spec, "canonical_blade_tip_offset", great_tip)
                assign(spec, "slash_reach_cm", reach)
                assign(attack, "hit_spec", spec)
            if prop(prop(attack,"melee_trajectory"),"enabled"):
                # The baker samples clean, saved source packages and owns its atomic output save.
                for source in (montage, attack):
                    if dirty.pop(source.get_path_name(), None):
                        assert assets.save_loaded_asset(source, False), source
                result = json.loads(bake(attack, mesh, True, True))
                assert result["executed"], (name,result.get("reason"))
            item = entry(attack, selected)
            mapping[prop(attack,"attack_tag").export_text()] = item
            report.append((name,selected.get_name(),reach,len(melee)))
        collection = load(cps)
        old = list(prop(collection,"attack_presentations"))
        for i,e in enumerate(old):
            key = prop(e,"attack_tag").export_text()
            if key in mapping:
                old[i] = mapping.pop(key)
        # Prewarming is ordered and bounded. Admit short LMB bursts before the
        # larger spell graphs. Stable sorting keeps same-tag precedence intact.
        entries=old+list(mapping.values())
        priority={"DA_AP_Cut_Light01":0,"DA_AP_Cut_LMB1":0,"DA_AP_Cut_Light02":1,
                  "DA_AP_Cut_LMB2":1,"DA_AP_Sweep":2,"DA_AP_Cut_RightAttack":3}
        order={}
        for e in entries:
            obj=prop(e,"profile")
            order.setdefault(prop(e,"attack_tag").export_text(),priority.get(obj.get_name() if obj else "",4))
        entries.sort(key=lambda e:order[prop(e,"attack_tag").export_text()])
        array(collection,"attack_presentations",entries)

    # The alternate/test styles share authored source montages. Keep each one's own reference mesh.
    for fixture in ("GreatSword/DA_Attack_Greatsword_LMB1_Canonical","NPC/DA_Attack_NPC_PrototypeCleave_Canonical"):
        attack = load(definition + fixture)
        source = prop(attack,"montage")
        if dirty.pop(source.get_path_name(),None):
            assert assets.save_loaded_asset(source,False), source
        source_mesh = prop(prop(attack,"melee_trajectory"),"source_mesh")
        result = json.loads(bake(attack, source_mesh, True, True))
        assert result["executed"], (fixture,result.get("reason"))

    hunt_trail = trails + "NS_HuntSwing"
    if not assets.does_asset_exist(hunt_trail):
        assert assets.duplicate_asset(distortion, hunt_trail)
    system = load(hunt_trail)
    budget = load(trails + "NET_CombatTrail")
    if prop(system,"effect_type") != budget:
        changed(system)
        assign(system,"effect_type",budget)
    for name, socket, offset, scale in (("Stickman","hand_r",(0,0,0),.34),("StoneGolem","weapon_rSocket",(0,46,0),.53)):
        folder = "/Game/NPCs/Hunting/"+name+"/"
        attack = load(folder+"DA_"+name+"_Attack")
        montage = prop(attack,"montage")
        t,d,_ = events(montage,u.Project_JAnimNotifyState_MeleeHit)[0]
        notify(montage,u.Project_JAnimNotifyState_CombatPresentationCue,t,d,weapon_trail)
        visual = profile(folder+"DA_"+name+"_Swing", [cue(weapon_trail,hunt_trail,"CHARACTER_MESH",socket,offset,scale,looping=True)])
        mapping = data(folder+"DA_"+name+"_Presentation",u.Project_JCombatPresentationSet)
        array(mapping,"attack_presentations",[entry(attack,visual)])
        bp = load(folder+"BP_"+name)
        cdo = u.get_default_object(bp.generated_class())
        if prop(cdo,"attack_presentation_set") != mapping:
            changed(bp)
            cdo.modify()
            assign(cdo,"attack_presentation_set",mapping)
        report.append((name,visual.get_name(),0,1))
    bp = load("/Game/GameplayCues/GC_Spellblade_GroundPulse")
    cdo = u.get_default_object(bp.generated_class())
    burst = load(skill_art.system_path("Area2"))
    if prop(cdo,"impact_effect") != burst or abs(prop(cdo,"effect_scale")-ground_pulse_scale()) > .001:
        changed(bp)
        cdo.modify()
        assign(cdo,"impact_effect",burst)
        assign(cdo,"effect_scale",ground_pulse_scale())
    report.append(("GroundPulse",burst.get_name(),0,1))
    bind_air_heavy()
    for obj in dirty.values():
        assert assets.save_loaded_asset(obj,False), obj
    dest=Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir()))/"Validation"/"SkillVFX"
    dest.mkdir(parents=True,exist_ok=True)
    bind_ground_strikes()
    bind_effect_contacts()
    (dest/"applied.json").write_text(json.dumps(report,indent=2))
    u.log(f"RESULT: {len(report)} skill and enemy attack bindings, {len(dirty)} changed packages")


def floor_samples(mesh, vertices):
    for j, socket_name in enumerate(("ArcFloorStart","ArcFloorMiddle","ArcFloorEnd")):
        socket = mesh.find_socket(socket_name)
        if not socket:
            raise ValueError(f'{mesh.get_path_name()}: missing {socket_name}')
        point = prop(socket,"relative_location").to_tuple()
        # Reject drift in imported axes, pivot or the released mesh recipe.
        within = [pos for uv,_,pos in vertices if min(2,int(uv*3))==j]
        if min(math.dist(point,v) for v in within) >= .2:
            raise ValueError(f'{mesh.get_path_name()}: stale {socket_name} at {point}')
        yield point


def crescent_contact(name, index, guide, visual):
    from BladeStrokePlacement import stroke_capsules
    mesh = prop(visual,"world_burst_mesh")
    assert mesh.get_name() == stroke_name(name,index), (mesh,name,index)
    bands = band_counts.get(name,1)
    sections = arcs.STROKE_SECTIONS
    vertices = arcs.cutting_strips(stroke_style(name,index),guide,bands)
    pivot = prop(visual,"relative_transform").translation
    def local(p):
        return (pivot + u.Vector(*p)).to_tuple()
    probes = [local(point) for point in floor_samples(mesh,vertices)]
    strokes = []
    stride = (sections+1)*3
    for band in range(bands):
        side = vertices[band*stride:(band+1)*stride]
        for start,end,radius in stroke_capsules(side,sections):
            strokes.append((local(start),local(end),radius))
    return strokes,probes


def bind_effect_contacts():
    guides = json.loads(Path(__file__).with_name("BladeArcGuides.json").read_text(encoding="utf-8"))
    lane = "EffectContact"
    cls = u.Project_JAnimNotify_EffectContact
    by_montage = {}
    coverage = {}
    trajectories = []
    for folder,prefix,collection in (
        ("Spellblade/Longblade","Spellblade_Longblade","Spellblade/Longblade/DA_CPS_Spellblade_Longblade"),
        ("GreatSword","Greatsword","Greatsword/DA_CPS_Greatsword_Base")):
        rows = prop(load(root+"/"+collection),"attack_presentations")
        for path in sorted(assets.list_assets("/Game/DataAssetSets/AttackDefinition/"+folder)):
            attack = load(path)
            if not isinstance(attack,u.Project_JAttackDefinition) or attack.get_name().endswith("_Canonical"):
                continue
            name = attack.get_name().removeprefix("DA_Attack_"+prefix+"_")
            montage = prop(attack,"montage")
            mapping = next(r for r in rows if prop(r,"attack_tag").export_text()==prop(attack,"attack_tag").export_text())
            if prop(prop(attack,"melee_trajectory"),"enabled"):
                trajectories.append(attack)
            states = events(montage,u.Project_JAnimNotifyState_CombatPresentationCue)
            desired = by_montage.setdefault(montage,[])
            def station(t, strokes, probes=(), socket="None", actor=False, fixed=False):
                i = sum(row[0]==attack for row in desired)
                assert i<8 and 0<=t<montage.get_play_length(), (name,t)
                shapes = []
                for a,b,r in strokes:
                    stroke = u.Project_JEffectStroke()
                    assign(stroke,"start",u.Vector(*a))
                    assign(stroke,"end",u.Vector(*b))
                    assign(stroke,"radius",r)
                    shapes.append(stroke)
                desired.append((attack,i,t,shapes,[u.Vector(*v) for v in probes],socket,actor,fixed))
            types = []
            for visual in prop(prop(mapping,"profile"),"cues"):
                visual_tag = prop(visual,"cue_tag").export_text()
                mesh = prop(visual,"world_burst_mesh")
                if mesh and prop(visual,"sampled_blade_length_cm")>0:
                    t, = [t for t,_,n in states if prop(n,"cue_tag").export_text()==visual_tag]
                    idx = int(visual_tag==tag("PresentationCue.Combat.FollowThrough").export_text())
                    strokes,probes = crescent_contact(name,idx,guides[name][idx],visual)
                    station(t,strokes,probes)
                    types.append("crescent")
                elif visual_tag == tag(accent).export_text():
                    t, = [t for t,_,n in states if prop(n,"cue_tag").export_text()==visual_tag]
                    if name=="ShortDash":
                        # Bright attack core of Attack2 travelling along its released +X axis.
                        origin = prop(visual,"relative_transform").translation
                        for delay,x1,x2,r in ((0.,-42.,42.,43.),(.14,32.,145.,41.)):
                            station(t+delay,[((origin.x+x1,origin.y,origin.z),(origin.x+x2,origin.y,origin.z),r)],actor=True,fixed=True)
                        types.append("elbow plume")
                    elif name=="Kick":
                        # The local-space impact stays on the moving foot through extension.
                        for delay in (0.,.18):
                            station(t+delay,[((-5.,0.,0.),(5.,0.,0.),45.)],socket=str(prop(visual,"attach_socket_name")))
                        types.append("kick impact")
                    elif prop(attack,"pulse_radius_cm")>0:
                        types.append("strike pulses")
                    else:
                        assert prop(visual,"ground_placement")!=u.Project_JCombatGroundPlacement.NONE, (name,visual.export_text())
                        assert prop(prop(attack,"ground_strike"),"placement")==prop(visual,"ground_placement"),name
                        types.append("ground strike")
            coverage[prefix+"/"+name] = types or ["support" if name in ("Focus","Mend","Haste") else "weapon"]
    def signature(row):
        a,i,t,shapes,probes,socket,actor,fixed=row
        return (a.get_path_name(),i,round(t,3),[s.export_text() for s in shapes],
                [v.export_text() for v in probes],str(socket),actor,fixed)
    updated = 0
    for montage,desired in by_montage.items():
        exists = lane in map(str,anim.get_animation_notify_track_names(montage))
        prior = []
        for ev in anim.get_animation_notify_events_for_track(montage,lane) if exists else ():
            n=prop(ev,"notify")
            assert isinstance(n,cls),montage
            prior.append((prop(n,"attack"),prop(n,"sample_index"),anim.get_anim_notify_event_trigger_time(ev),
                          prop(n,"strokes"),prop(n,"floor_probes"),prop(n,"mesh_socket"),prop(n,"actor_space"),prop(n,"keep_release_frame")))
        if sorted(map(signature,prior))==sorted(map(signature,desired)): continue
        montage.modify()
        if exists: anim.remove_animation_notify_events_by_track(montage,lane)
        elif desired: anim.add_animation_notify_track(montage,lane)
        for attack,index,t,strokes,probes,socket,actor,fixed in desired:
            n=anim.add_animation_notify_event(montage,lane,t,cls)
            for key,value in (("attack",attack),("sample_index",index),("strokes",strokes),("floor_probes",probes),
                              ("mesh_socket",socket),("actor_space",actor),("keep_release_frame",fixed)):
                assign(n,key,value)
        assert assets.save_loaded_asset(montage,False),montage
        updated += 1
    # Inserting a release can shift a later melee window index. The baker leaves
    # identical paths untouched and checks shared fixture montages against their own meshes.
    for fixture in ("GreatSword/DA_Attack_Greatsword_LMB1_Canonical","NPC/DA_Attack_NPC_PrototypeCleave_Canonical"):
        attack = load("/Game/DataAssetSets/AttackDefinition/"+fixture)
        if prop(attack,"montage") in by_montage:
            trajectories.append(attack)
    rebaked = []
    for attack in trajectories:
        mesh = prop(prop(attack,"melee_trajectory"),"source_mesh")
        result = json.loads(u.Project_JAssetMigrationLibrary.bake_canonical_melee_trajectory(attack,mesh,True,True))
        assert result["executed"], (attack,result.get("reason"))
        if not result.get("unchanged"): rebaked.append(attack.get_name())
    u.log(f"RESULT: checked {len(trajectories)} canonical paths, rebaked {rebaked}")
    output = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir()))/"Validation"/"EffectContact"
    output.mkdir(exist_ok=True,parents=True)
    (output/"Coverage.json").write_text(json.dumps(coverage,indent=2))
    u.log(f"RESULT: {len(coverage)} equipped nodes inspected, {updated} contact montages updated")


def ground_pulse_scale():
    # The delayed standalone pulse renders the same Area2 at its public warning radius.
    ability=load("/Game/DataAssetSets/AttackDefinition/Spellblade/GroundPulse/GA_Spellblade_GroundPulse")
    radius=prop(u.get_default_object(ability.generated_class()),"radius_cm")
    return radius * 1.1 / radial_bursts["Area2"][2]


def bind_ground_strikes():
    # Author the gameplay release on the very frame of the selected accent. The
    # server only reads the attack and this notify, even with cosmetics disabled.
    layouts = (
        ("Spellblade/Longblade", "Spellblade_Longblade", "Spellblade/Longblade/DA_CPS_Spellblade_Longblade",
         {"QuickFollow": 74., "ChordLunge": 74., "AirLight": "Attack1", "AirHeavy": "Area1",
          "Finisher": "Area2", "GroundGush": "Area1"}),
        ("GreatSword", "Greatsword", "Greatsword/DA_CPS_Greatsword_Base", {"LR1": 74.}),
    )
    for folder, prefix, collection, radii in layouts:
        profiles = prop(load(root + "/" + collection), "attack_presentations")
        for name, layout in radii.items():
            radius,spread = radial_bursts[layout][:2] if isinstance(layout,str) else (layout,0.)
            attack = load(f"/Game/DataAssetSets/AttackDefinition/{folder}/DA_Attack_{prefix}_{name}")
            mapping = next(row for row in profiles if prop(row,"attack_tag").export_text() == prop(attack,"attack_tag").export_text())
            visual, = [v for v in prop(prop(mapping,"profile"),"cues") if prop(v,"cue_tag").export_text() == tag(accent).export_text()]
            strike = u.Project_JGroundStrikeSpec()
            placement = {u.Project_JCombatGroundPlacement.FORWARD:"Forward",
                         u.Project_JCombatGroundPlacement.CAMERA_CENTER:"CameraCenter",
                         u.Project_JCombatGroundPlacement.LOCKED_CAMERA_CENTER:"LockedCameraCenter"}[prop(visual,"ground_placement")]
            reach = prop(visual,"ground_range_cm")
            length = prop(visual,"ground_path_length_cm")
            strike.import_text(f"(Placement={placement},RangeCm={reach},PathLengthCm={length},RadiusCm={radius},SpreadSeconds={spread})")
            assert prop(strike,"placement") == prop(visual,"ground_placement") and prop(strike,"radius_cm")==radius
            montage = prop(attack,"montage")
            release_time, = [t for t,_,n in events(montage,u.Project_JAnimNotifyState_CombatPresentationCue)
                             if prop(n,"cue_tag").export_text() == tag(accent).export_text()]
            track_name = "GroundStrike"
            old = [ev for ev in anim.get_animation_notify_events(montage)
                   if isinstance(prop(ev,"notify"),u.Project_JAnimNotify_GroundStrike)]
            if len(old) != 1 or abs(anim.get_anim_notify_event_trigger_time(old[0])-release_time) > .002:
                montage.modify()
                if track_name in map(str,anim.get_animation_notify_track_names(montage)):
                    previous = anim.get_animation_notify_events_for_track(montage,track_name)
                    assert all(isinstance(prop(e,"notify"),u.Project_JAnimNotify_GroundStrike) for e in previous), montage
                    anim.remove_animation_notify_track(montage,track_name)
                anim.add_animation_notify_track(montage,track_name)
                assert anim.add_animation_notify_event(montage,track_name,release_time,u.Project_JAnimNotify_GroundStrike)
                assert assets.save_loaded_asset(montage,False)
            if prop(attack,"ground_strike").export_text() != strike.export_text():
                attack.modify()
                assign(attack,"ground_strike",strike)
                assert assets.save_loaded_asset(attack,False)
            u.log(f"Ground strike {name}: {release_time:.3f}s {strike.export_text()}")


if __name__ == "__main__":
    command = u.SystemLibrary.get_command_line().split()
    if "-ProjectJBindEffectContacts" in command:
        refresh_accents(("AirLight","AirHeavy","GroundStrike","Finisher"))
        bind_ground_strikes()
        bp = load("/Game/GameplayCues/GC_Spellblade_GroundPulse")
        cdo = u.get_default_object(bp.generated_class())
        if abs(prop(cdo,"effect_scale")-ground_pulse_scale())>.001:
            changed(bp)
            cdo.modify()
            assign(cdo,"effect_scale",ground_pulse_scale())
        bind_combo_polish()
        for obj in dirty.values():
            assert assets.save_loaded_asset(obj,False), obj
        bind_effect_contacts()
    elif "-ProjectJBuildComboPolish" in command:
        rebuild_detached_arcs()
        bind_combo_polish()
        for obj in dirty.values():
            assert assets.save_loaded_asset(obj,False), obj
        bind_effect_contacts()
        u.log("RESULT: combo polish saved")
    elif "-ProjectJBindComboEffects" in command:
        bind_combo_polish()
        for obj in dirty.values():
            assert assets.save_loaded_asset(obj,False), obj
        u.log("RESULT: original Slash and weapon ribbon bound")
    elif "-ProjectJBuildTerrainSkills" in command:
        bind_ground_strikes()
        arcs.material()
        skill_art.build()
    elif "-ProjectJBindAirHeavy" in command:
        bind_air_heavy()
    elif "-ProjectJInstallContactImpact" in command:
        import HuntImpactAssets as impact
        impact.install()
    elif "-ProjectJRefreshBladeDetails" in command:
        import BladeWakeAssets as wake
        rebuild_detached_arcs()
        wake.retire()
        skill_art.build()
        import GroundLineMaterials as ground_line
        ground_line.install()
        refresh_accents(("AirLight","AirHeavy","QuickFollow","Thrust","GroundStrike","Elbow"))
    elif "-ProjectJFitGroundLines" in command:
        import GroundLineMaterials as ground_line
        ground_line.install()
        refresh_accents(("QuickFollow","Thrust","GroundStrike","Elbow"))
    elif "-ProjectJInstallSkillDetails" in command:
        refresh_skill_details()
    elif "-ProjectJRefreshMeleeAccents" in command:
        rebuild_detached_arcs()
        refresh_accents(("Kick","Elbow"))
    elif "-ProjectJRebuildDetachedArcs" in command:
        rebuild_detached_arcs()
    else:
        bind()
