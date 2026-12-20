"""Author the movement branch in an isolated Project_J editor. Use -KitCheck for read-only validation."""
import json
import math
import os
import re
from pathlib import Path
import runpy
import sys
import unreal as u

HERE = Path(__file__).parent
sys.path.insert(0, str(HERE))
import SpellbladePackages as packages
from SpellbladeRoutes import MOVES, LINKS, stride, passage_times, discharge
from SpellbladeMobility import MOTION, CARDINAL_DASH, RIGHT_ANGLE
from SpellbladeRoutes import RECAST_NAMES, EXITS, PASS_THROUGH, seam_action, input_timing, transition_delay, dodge_unlock
from SpellbladeRoutes import LUNAR_NAMES, translation, wants_travel, CROSSINGS, STEPS
expansion_only = '-LunarOnly' in u.SystemLibrary.get_command_line().split()
selected = [m for m in MOVES if not expansion_only or m.name in LUNAR_NAMES]
fx = runpy.run_path(str(HERE/'Bind-SkillEffects.py'))
trajectory = runpy.run_path(str(HERE.parent/'Editor/Bake-SpellbladeMeleeTrajectories.py'))
contact = runpy.run_path(str(HERE/'CalistaTraceSockets.py'))
blade_tip = contact['blade_tip']()
load, g, put, tag, assets, anim = (fx[k] for k in ('load','prop','assign','tag','assets','anim'))
lib = u.Project_JAssetMigrationLibrary
style = load(packages.STYLE)
combo = g(style, 'combo_definition')
commands = g(style, 'command_set')
cps = g(style, 'combat_presentation_set')
mapping = load(packages.MAPPING)
base = packages.LONG_ATTACK
attacks = packages.ART_ATTACK
motions = packages.ART_SEQUENCE
montages = packages.ART_MONTAGE
profiles = packages.ART_PROFILE
particle_path = '/Game/Effects/ProjectJ/Combat/Spellblade/Eclipse/NS_Eclipse'
travel = 'PresentationCue.Combat.Travel'
burst = 'PresentationCue.Combat.Discharge'
names = {m.name for m in MOVES}
retired_command='Command.Spellblade.ForkL'
new_inputs = {'InputTag.Skill.'+m.keys for m in MOVES if m.keys and m.keys!='V'} | {'InputTag.Skill.ShiftLeft.V'}
new_commands = {'Command.Spellblade.'+m.name for m in MOVES if m.keys}
air, mounted, sprint = 'State.Movement.InAir','State.Mounted','State.Movement.Sprinting'
mesh = load(packages.BODY_MESH)
pending = {}
def key(t):
    return str(u.GameplayTagLibrary.get_tag_name(t))

def tags(*values):
    return '(GameplayTags=('+','.join(tag(x).export_text() for x in values)+'))' if values else '(GameplayTags=)'

def parsed(cls, text):
    obj = cls()
    obj.import_text(text)
    return obj

def edit(obj):
    obj.modify()
    pending[obj.get_path_name()] = obj
    return obj

def copy_asset(src,path):
    if assets.does_asset_exist(path):
        obj = load(path)
        assert assets.get_metadata_tag(obj,'SpellbladeDonor') == src.get_path_name(), path
    else:
        obj = assets.duplicate_asset(src.get_path_name(),path)
        assert obj, path
        assets.set_metadata_tag(obj,'SpellbladeDonor',src.get_path_name())
    return edit(obj)

def rows(obj,field,values):
    if [x.export_text() for x in g(obj,field)] != [x.export_text() for x in values]:
        put(edit(obj),field,values)

def wire_inputs():
    direct = [r for r in g(mapping,'direct_skill_bindings') if key(g(r,'input_tag')) not in new_inputs]
    chords = [r for r in g(mapping,'chords') if key(g(r,'input_tag')) not in new_inputs]
    mods = [r for r in g(mapping,'modifier_bindings') if key(g(r,'modifier_tag')) != 'InputTag.Modifier.Backward']
    cmds = [r for r in g(commands,'commands') if key(g(r,'command_tag')) not in new_commands | {retired_command}]
    backward=load('/Game/Input/Actions/IA_MoveIntent_Backward')
    back=parsed(type(mods[0]),f'(InputAction="{backward.get_path_name()}",ModifierTag={tag("InputTag.Modifier.Backward").export_text()})')
    assert g(back,'input_action')==backward
    mods.append(back)
    for m in MOVES:
        if not m.keys: continue
        *prefix,button=m.keys.split('.')
        mod=prefix[0] if prefix else None
        raw = tag('InputTag.Skill.'+m.keys).export_text()
        command = tag('Command.Spellblade.'+m.name).export_text()
        blocked = [air,mounted]
        if m.keys == 'Shift.LMB':
            blocked.append(sprint)
        cond = tags('State.CombatMode')
        cmds.append(parsed(type(cmds[0]), f'(CommandTag={command},OrderedInputSequence=({raw}),ResultInputTag={command},RequiredOwnerTags={cond},BlockedOwnerTags={tags(*blocked)})'))
        if m.keys=='V':
            # The existing airborne command owns this same physical binding.
            continue
        if button in ('LMB','RMB'):
            hold = tags('InputTag.Modifier.'+('Shift' if mod=='Shift' else 'Backward'))
            chords.append(parsed(type(chords[0]),f'(bRequiresLMB={button=="LMB"},bRequiresRMB={button=="RMB"},Priority=18,InputTag={raw},RequiredStyleCommand={command},RequiredModifierTags={hold})'))
        else:
            action = load('/Game/Input/Actions/IA_'+('Interact' if button=='F' else 'Skill_'+button))
            # Physical modifiers and direction come from the same press. With
            # Shift held, lateral V keeps the horizontal draw and F gains four cuts.
            axis=prefix[-1]
            direction={'W':'Forward','S':'Backward','A':'Left','D':'Right'}.get(axis,'Neutral')
            priority={'W':3,'S':4,'A':5,'D':6,'Shift':8,'Caps':18}[mod]
            if button=='V' and axis in ('A','D'):priority+=4
            if len(prefix)>1:priority=9+'WSAD'.index(axis)
            held={'Shift':'LeftShift','Caps':'CapsLock'}.get(mod,'None')
            row = parsed(type(direct[0]), f'(InputAction="{action.get_path_name()}",InputTag={raw},Priority={priority},RequiredHeldKey={held},Direction={direction})')
            assert g(row,'input_action')==action and g(row,'direction')==getattr(u.Project_JSkillDirection,direction.upper()),m.name
            direct.append(row)
    for row in direct:
        if key(g(row,'input_tag')).startswith('InputTag.Skill.Caps.'):
            row.import_text(re.sub(r'Priority=\d+','Priority=18',row.export_text()))
    # With Shift held the mouse buttons are independent (dash or attack).
    # Never wait for an unmodified chord and lose sprint on a subsequent key-up.
    for row in chords:
        if g(row,'requires_lmb') and g(row,'requires_rmb'):
            blocked=re.findall('TagName="([^"]+)"',g(row,'blocked_modifier_tags').export_text())
            put(row,'blocked_modifier_tags',parsed(u.GameplayTagContainer,tags(*dict.fromkeys([*blocked,'InputTag.Modifier.Shift']))))
    rows(mapping,'direct_skill_bindings',direct)
    rows(mapping,'modifier_bindings',mods)
    rows(mapping,'chords',chords)
    rows(commands,'commands',cmds)
    grants = list(g(style,'inline_abilities'))
    grant, = [r for r in grants if 'Command.Spellblade.Primary' in r.export_text()]
    existing = g(grant,'additional_input_tags')
    values = re.findall('TagName="([^"]+)"',existing.export_text())
    grant.import_text(grant.export_text().replace(existing.export_text(),tags(*dict.fromkeys([v for v in values if v!=retired_command]+sorted(new_commands)))))
    assert new_commands.issubset(set(re.findall('TagName="([^"]+)"',grant.export_text())))
    rows(style,'inline_abilities',grants)

def validate_motion(move,clip):
    # Root, pelvis, feet and the weapon hand share a fitted motion. Replaying
    # the old donor's leg adjustment on top would invalidate both the pose
    # and the sampled hit trajectory. Only the motion baker owns the tracks.
    if (assets.get_metadata_tag(clip,'ProjectJMotionRole') != move.name
            or not assets.get_metadata_tag(clip,'ProjectJMotionBake')):
        raise RuntimeError(f'{move.name}: bake and install the fitted motion before rebuilding the kit')
    assert g(clip,'enable_root_motion') and not g(clip,'force_root_lock'), move.name
    end = clip.get_play_length()
    n = g(clip,'number_of_sampled_keys')
    assert move.stop <= end and n > 2, (move.name,end,n)
    opts = u.AnimPoseEvaluationOptions()
    put(opts,'optional_skeletal_mesh',mesh)
    put(opts,'should_retarget',False)
    put(opts,'extract_root_motion',False)
    api = u.AnimPoseExtensions
    for frame in range(n):
        at = frame * end / (n-1)
        forward,lateral = translation(move,stride(move,at)[0])
        pose = api.get_anim_pose_at_frame(clip,frame,opts)
        root = api.get_bone_pose(pose,'root',u.AnimPoseSpaces.LOCAL)
        if math.dist(root.translation.to_tuple(),(-lateral,forward,0.)) > .05:
            raise RuntimeError(f'{move.name}: stale travel at frame {frame}. Rebuild the fitted motion.')


def segments(mont):
    slot, = g(mont,'slot_anim_tracks')
    return g(g(slot,'anim_track'),'anim_segments')

def motion_packages(attack,profile):
    # Gameplay roles are not unique asset names. Keep the mounted package
    # paths, including separate recovery sequences, in the existing kit report.
    def package(asset):
        return asset.get_path_name().split('.',1)[0]

    montage=g(attack,'montage')
    clips=(package(g(s,'anim_reference')) for track in g(montage,'slot_anim_tracks')
           for s in g(g(track,'anim_track'),'anim_segments'))
    return dict(attack=package(attack),profile=package(profile),montage=package(montage),
                sequences=list(dict.fromkeys(clips)))

def source_key(n):
    return g(n,'attack_definition').get_name().removeprefix('DA_Attack_Spellblade_Longblade_').removeprefix('DA_Attack_SB_')

def profile_map():
    return {key(g(r,'attack_tag')):g(r,'profile') for r in g(cps,'attack_presentations')}

def ordered_presentations(nodes, entries):
    """Restore recast attacks to their authored position in the bounded warm set."""
    order = [key(g(g(n, 'attack_definition'), 'attack_tag')) for n in nodes]
    by_tag = {key(g(row, 'attack_tag')): row for row in entries}
    # Do not silently change first-match precedence or discard an override.
    if len(set(order)) != len(order) or len(entries) != len(by_tag) or set(order) != by_tag.keys():
        raise ValueError('Expected exactly one presentation per combo attack')
    return [by_tag[tag_name] for tag_name in order]

def passage_contacts(move,attack,mont):
    """Sweep between successive authority positions. Stop with the pawn at walls."""
    if move.name not in PASS_THROUGH:
        return
    track='BladePassage'
    cls=u.Project_JAnimNotify_EffectContact
    if track in map(str,anim.get_animation_notify_track_names(mont)):
        assert all(isinstance(g(e,'notify'),cls) and g(g(e,'notify'),'attack')==attack
                   for e in anim.get_animation_notify_events_for_track(mont,track))
        anim.remove_animation_notify_events_by_track(mont,track)
    else:
        anim.add_animation_notify_track(mont,track)
    prior=[g(e,'notify') for e in anim.get_animation_notify_events(mont) if isinstance(g(e,'notify'),cls)]
    assert 1<=len(prior)<=2 and sorted(g(n,"sample_index") for n in prior)==list(range(len(prior))),move.name
    shape=u.Project_JEffectStroke()
    put(shape,'start',u.Vector(-96,0,-8))
    put(shape,'end',u.Vector(105,0,-8))
    put(shape,'radius',90.)
    times=list(passage_times(move,len(prior),include_end=True))
    if seam_action(move.name)=='PASSAGE':
        put(attack,'seam_sample',len(prior)+len(times)-1)
    for index,t in enumerate(times,len(prior)):
        n=anim.add_animation_notify_event(mont,track,t,cls)
        for field,value in [('attack',attack),('sample_index',index),('actor_space',True),
                            ('sweep_passage',True),('strokes',[shape])]:
            put(n,field,value)

def make_variant(m,source_profiles):
    donor = load(base+m.source)
    original = g(donor,'montage')
    clips = {g(s,'anim_reference') for s in segments(original)}
    src, = clips
    clip = load(motions+m.name)
    assert assets.get_metadata_tag(clip,'SpellbladeDonor') == src.get_path_name(), m.name
    mont = copy_asset(original,montages+m.name)
    attack = copy_asset(donor,attacks+m.name)
    put(attack,'attack_tag',tag('Attack.Spellblade.'+m.name))
    put(attack,'seam_action',getattr(u.Project_JCombatSeam,seam_action(m.name)))
    put(attack,'play_rate',m.rate)
    put(attack,'face_move_input',False)
    put(attack,'use_locomotion_facing',False)
    data=MOTION[m.name]
    moving=data.cm>=300
    frame={'직전 후':'PREVIOUS_FACING','직전 좌':'PREVIOUS_FACING','직전 우':'PREVIOUS_FACING',
           '기준 후':'SAVED_FACING','횡단 반대':'OPPOSITE_TRAVEL'}.get(data.axis,'CAMERA')
    if m.name=='Reverse':frame='SAVED_FACING'
    chain=m.name in CARDINAL_DASH
    long_cut=data.cm>=3000
    for field,value in dict(passage_end_cm=u.Vector2D(*(data.offset if m.name in CROSSINGS else (0,0))),
           passage_corner_cm=u.Vector2D(),seam_sample=0,
           travel_cm=u.Vector2D(*(data.offset if moving else (0,0))),travel_end_position=m.stop if moving else 0.,
           travel_frame=getattr(u.Project_JTravelFrame,frame),require_right_angle=m.name in RIGHT_ANGLE,
           travel_group='CardinalCut' if chain else 'None',max_consecutive_travel=4 if chain else 0,
           shared_cooldown_seconds=1.65 if long_cut else 0.,
           cooldown_blocked_tags=parsed(u.GameplayTagContainer,tags('Cooldown.Spellblade.LongPassage')) if long_cut else g(donor,'cooldown_blocked_tags'),
           node_cost_effect=g(donor,'node_cost_effect')).items():
        put(attack,field,value)
    if moving:
        put(attack,'lock_locomotion_during_action',True)
        put(attack,'use_flying_movement_mode_for_root_motion',False)
    if long_cut or chain:
        cost=assets.load_blueprint_class('/Game/DataAssetSets/AttackDefinition/Spellblade/GroundPulse/GE_GroundPulse_Cost')
        assert cost
        put(attack,'node_cost_effect',cost)
    if m.name in LUNAR_NAMES:
        from SpellbladeLunar import author
        return author(m,attack,mont,clip,fx,profiles+m.name,particle_path,travel,burst)
    assert lib.rebind_attack_variant(attack,mont,clip), m.name
    passage_contacts(m,attack,mont)
    window_cls = u.Project_JAnimNotifyState_ComboWindow
    # The raw donor may already have the new late exit on a clean re-bake.
    # Never inherit an extra transition window in a variant.
    if m.name not in RECAST_NAMES and 'BladeExit' in map(str,anim.get_animation_notify_track_names(mont)):
        anim.remove_animation_notify_events_by_track(mont,'BladeExit')
    if m.window:
        assert m.window < mont.get_play_length()-.09
        fx['notify'](mont,window_cls,m.window,.21)
    if LINKS.get(m.name):
        assert fx['events'](mont,window_cls), m.name
    src_profile=source_profiles[key(g(donor,'attack_tag'))]
    cues=[c.copy() for c in g(src_profile,'cues') if key(g(c,'cue_tag')) not in (travel,burst)]
    if m.name=='Nightfall':
        # Share the animation and contact, never inherit the standalone T
        # crown and wind-up when regenerating the longer-range Shift+T.
        from SpellbladeCataclysm import ground_cue
        cues=[ground_cue(fx,m.name,fx['accent'])]
        charge_notify(mont)
    if wants_travel(m):
        yaw=math.degrees(math.atan2(m.right,m.forward))
        cues.append(fx['cue'](travel,particle_path+'Wake','CHARACTER_MESH',socket='root',
                              location=(0,0,82),yaw=yaw,looping=True))
        fx['notify'](mont,u.Project_JAnimNotifyState_CombatPresentationCue,m.start,m.stop-m.start,travel)
        arrival=next(i/120 for i in range(math.ceil(m.stop*120)+1) if stride(m,i/120)[0]>=.952)
    else:
        arrival=m.start+.44*(m.stop-m.start)
    cues.append(fx['cue'](burst,particle_path+discharge(m),'WORLD',location=(54,0,-17)))
    fx['sweep_window'](mont,arrival,burst,.06)
    import CombatMotionDetails
    CombatMotionDetails.bind(m.name,cues)
    profile = fx['profile'](profiles+m.name,cues)
    if m.name=='Nightfall':
        # Resolved ground placement is shared by authority and visual.
        spec=g(attack,'ground_strike')
        put(spec,'range_cm',735.)
        put(attack,'ground_strike',spec)
    return attack,profile

def original_actions(nodes):
    from SpellbladeRoutes import BASE_RATES
    for name,node in nodes.items():
        attack=g(node,'attack_definition')
        if name in BASE_RATES and abs(g(attack,'play_rate')-BASE_RATES[name])>.001:
            put(edit(attack),'play_rate',BASE_RATES[name])
        role=getattr(u.Project_JCombatSeam,seam_action(name))
        if g(attack,'seam_action')!=role:
            put(edit(attack),'seam_action',role)
        if name in EXITS:
            mont=g(attack,'montage')
            start,length=EXITS[name]
            cls=u.Project_JAnimNotifyState_ComboWindow
            windows=fx['events'](mont,cls)
            if not windows:
                edit(mont)
                if 'BladeExit' not in map(str,anim.get_animation_notify_track_names(mont)):
                    anim.add_animation_notify_track(mont,'BladeExit')
                assert anim.add_animation_notify_state_event(mont,'BladeExit',start,length,cls)
            else:
                assert len(windows)==1 and abs(windows[0][0]-start)<.002,name
        if name in EXITS or role!=u.Project_JCombatSeam.NONE:
            assert lib.validate_combat_asset(attack), name

def timing(nodes, write):
    # Only edit the combo graph. Preserve authored montage windows and handoff data.
    by_tag={key(g(n,'node_tag')):name for name,n in nodes.items()}
    report={}
    def value(obj, field, expected):
        if write:
            put(obj,field,expected)
        else:
            assert abs(g(obj,field)-expected)<.0002,(name,field,g(obj,field),expected)
    for name,node in nodes.items():
        a=g(node,'attack_definition')
        m=g(a,'montage')
        edges=list(g(node,'transitions'))
        windows=fx['events'](m,u.Project_JAnimNotifyState_ComboWindow)
        assert len(windows)==int(bool(edges)),(name,windows)
        value(node,'allow_input_buffer',bool(edges))
        end=0.
        for event in anim.get_animation_notify_events(m):
            state=g(event,'notify_state_class')
            notify=g(event,'notify')
            if isinstance(state,u.Project_JAnimNotifyState_MeleeHit) or isinstance(notify,(
                    u.Project_JAnimNotify_EffectContact,u.Project_JAnimNotify_GroundStrike,u.Project_JAnimNotify_StrikePulse)):
                end=max(end,anim.get_anim_notify_event_trigger_time(event)+anim.get_anim_notify_event_duration(event))
        dodge=dodge_unlock(name,end)
        value(node,'dodge_unlock',dodge)
        if not edges:
            report[name]=dict(terminal=True,dodge=dodge)
            continue
        (start,duration,_),=windows
        rate=g(a,'play_rate')*g(m,'rate_scale')
        assert rate>0 and end>0 and start+duration<=m.get_play_length()+.002,name
        floor,lead=input_timing(name,start,rate)
        value(node,'buffer_start',floor)
        value(node,'buffer_seconds',lead)
        row=report[name]=dict(contact=end,window=start,close=start+duration,rate=rate,lead=lead,floor=floor,dodge=dodge,edges={})
        for edge in edges:
            target=by_tag[key(g(edge,'target_node_tag'))]
            delay=transition_delay(target,start,duration,end)
            value(edge,'open_delay',delay)
            row['edges'][key(g(edge,'input_tag'))]=dict(target=target,open=start+delay,
                earliest=max(floor,start+delay-lead*rate))
        if write:
            put(node,'transitions',edges)
    if write:
        if not g(combo,'use_timed_transitions'):
            put(edit(combo),'use_timed_transitions',True)
        rows(combo,'nodes',list(nodes.values()))
    assert g(combo,'use_timed_transitions')
    return report

def charge_notify(mont,verify=False):
    from SpellbladeCataclysm import GATHER
    cls=u.Project_JAnimNotifyState_CombatPresentationCue
    if not verify:fx['sweep_window'](mont,.19,GATHER,1.742)
    rows=[(t,d) for t,d,c in fx['events'](mont,cls) if key(g(c,'cue_tag'))==GATHER]
    assert len(rows)==1 and abs(rows[0][0]-.19)<.002 and abs(rows[0][1]-1.742)<.002,mont

def build_particles():
    from EclipseImpact import GROUND
    from EclipseRelease import PROFILES
    required={'Gather','Wake','Break','Surge','Shear','Cut'} | {i.shape for i in GROUND.values()} | set(PROFILES)
    if not all(assets.does_asset_exist(particle_path+shape) for shape in required) or '-RebuildCut' in u.SystemLibrary.get_command_line().split():
        import SpellbladeParticles, SpellbladeCataclysm
        from CombatMotionDetails import wake,ground_response
        wake()
        ground_response()
        SpellbladeParticles.build()
        SpellbladeCataclysm.build()

def refresh_visuals():
    # Material and mesh iteration must not regenerate montages, contacts or
    # graph ordering. Validate the unchanged cues against the owned profile.
    import CombatMotionDetails, LunarBursts
    build_particles()
    for m in MOVES:
        if m.name in LUNAR_NAMES and m.name not in STEPS:
            LunarBursts.build(m)
    for name in MOTION:
        profile=load(profiles+name)
        cues=[c.copy() for c in g(profile,'cues')]
        if CombatMotionDetails.bind(name,cues):
            put(edit(profile),'cues',cues)
            assert lib.validate_combat_asset(profile)
            assert assets.save_loaded_asset(profile,False)

def wire_graph():
    build_particles()
    put(edit(style),'dodge_echo_color',u.LinearColor(.18,.014,.42,.78))
    # Preserve identity, ordering, original starts and non-generated edges of
    # the seven re-authored base nodes, including the sprint-before-light priority.
    rebuilding={m.name for m in selected} | {'ForkL'}
    original=[n for n in g(combo,'nodes') if source_key(n) not in rebuilding-RECAST_NAMES]
    nodes={source_key(n):n for n in original}
    assert len(nodes)==len(original)
    table=[x for x in g(cps,'attack_presentations') if key(g(x,'attack_tag')).split('.')[-1] not in rebuilding]
    src_profiles=profile_map()
    import CombatMotionDetails
    charge_notify(g(g(nodes['Finisher'],'attack_definition'),'montage'))
    for name in ('AirHeavy','Finisher'):
        original_profile=load(profiles+name)
        cues=[c.copy() for c in g(original_profile,'cues')]
        if CombatMotionDetails.bind(name,cues):
            fx['profile'](profiles+name,cues)
    for node in original:
        put(node,'transitions',[edge for edge in g(node,'transitions') if key(g(edge,'input_tag'))!=retired_command])
    if not expansion_only:original_actions({name:n for name,n in nodes.items() if name not in RECAST_NAMES})
    for m in selected:
        u.log('ART_BUILD '+m.name)
        attack,profile=make_variant(m,src_profiles)
        table.append(fx['entry'](attack,profile))
        if m.name in RECAST_NAMES:
            node=nodes[m.name]
            assert key(g(g(node,'attack_definition'),'attack_tag'))==key(g(attack,'attack_tag')),m.name
            put(node,'attack_definition',attack)
            continue
        start = tags('Command.Spellblade.'+m.name) if m.keys else tags()
        node = parsed(type(original[0]),f'(NodeTag={tag("Combo.Spellblade."+m.name).export_text()},StartInputTags={start},BlockedOwnerTags={tags(air,mounted,"State.HitReacting","State.Dead")})')
        put(node,'attack_definition',attack)
        if m.name=='Riposte':
            put(node,'required_owner_tags',parsed(u.GameplayTagContainer,tags('State.Combat.GuardConfirmed')))
        nodes[m.name]=node
    for name,links in LINKS.items():
        node=nodes[name]
        edges={key(g(r,'input_tag')):r for r in g(node,'transitions')}
        assert fx['events'](g(g(node,'attack_definition'),'montage'),u.Project_JAnimNotifyState_ComboWindow),name
        for command,target in links.items():
            k = 'Command.Spellblade.'+command
            dest = g(nodes[target],'node_tag')
            if k in edges:
                assert key(g(edges[k],'target_node_tag'))==key(dest),(name,k)
                continue
            row=u.Project_JComboTransition()
            put(row,'input_tag',tag(k))
            put(row,'target_node_tag',dest)
            put(row,'blocked_owner_tags',g(nodes[target],'blocked_owner_tags'))
            # The guard token expires on leaving Ward. Riposte already
            # proved that guard and must not demand a second block.
            if name=='Ward' and target=='Flashpoint':
                put(row,'required_owner_tags',parsed(u.GameplayTagContainer,tags('State.Combat.GuardConfirmed')))
            edges[k]=row
        put(node,'transitions',list(edges.values()))
    timing(nodes,True)
    rows(cps,'attack_presentations',ordered_presentations(nodes.values(),table))
    # The kit exceeds the initial warm set. Reserve only the selected attack on the owner.
    if not g(cps,'prefetch_selected_attack'):
        put(edit(cps),'prefetch_selected_attack',True)
    wire_inputs()

def check_path(attack, write=False, refresh=False):
    label = attack.get_name()
    spec = g(attack, 'hit_spec')
    if g(spec, 'use_canonical_blade_tip_offset'):
        assert blade_tip.distance(g(spec, 'canonical_blade_tip_offset')) <= .001, (label, 'stale tip offset')
    montage = g(attack, 'montage')
    windows = fx['events'](montage, u.Project_JAnimNotifyState_MeleeHit) if montage else []
    enabled = g(g(attack, 'melee_trajectory'), 'enabled')
    assert enabled == bool(windows), (label, 'missing or unexpected trajectory', len(windows))
    if not enabled:
        assert not g(attack, 'additional_melee_trajectories'), (label, 'orphaned additional window')
        return
    bake = lib.bake_canonical_melee_trajectory
    result = json.loads(bake(attack, mesh, write, write))
    if not result['preflight_success'] or (write and not result['executed']):
        raise RuntimeError((label, result.get('reason')))
    expected = trajectory['stamps'](result)
    assert len(expected) == len(windows), (label, 'incomplete melee window set')
    if refresh and expected != trajectory['saved_stamps'](attack):
        u.log('CARD_REBAKE ' + label)
        result = json.loads(bake(attack, mesh, True, True))
        assert result['executed'] and result['saved'], (label, result.get('reason'))
    assert expected == trajectory['saved_stamps'](attack), (label, 'stale melee window')


def check_base_paths(refresh=False):
    # BASE_RATES is a tuning subset. It excludes air attacks and authoring
    # donors that can be copied by new branches. Check every stored window.
    from SpellbladeRoutes import BASE_RATES
    prefix = base.rsplit('/', 1)[-1]
    sources = {a.get_name().removeprefix(prefix): a for a in contact['longblade_sources']()}
    assert set(BASE_RATES) <= sources.keys()
    for name, attack in sources.items():
        if name in BASE_RATES:
            assert abs(g(attack, 'play_rate') - BASE_RATES[name]) < .001, name
        check_path(attack, refresh=refresh)


def verify(write=False):
    if not write:
        import CombatMotionDetails
    echo=g(style,'dodge_echo_color')
    assert echo.a>.01 and echo.b>echo.r
    table=profile_map()
    assert g(cps,'prefetch_selected_attack')
    nodes={source_key(n):n for n in g(combo,'nodes')}
    assert set(nodes)==set(MOTION) and g(style,'derive_attack_catalog'),set(nodes)^set(MOTION)
    assert sum(len(g(n,'transitions')) for n in nodes.values())==877
    assert sum('TagName=' in g(n,'start_input_tags').export_text() for n in nodes.values())==62
    assert len(nodes)==len(g(combo,'nodes'))==len(table)==len(g(cps,'attack_presentations'))
    ordered = ordered_presentations(nodes.values(), g(cps, 'attack_presentations'))
    assert [key(g(row, 'attack_tag')) for row in ordered] == list(table), 'Stale presentation prefetch order'
    cmd_map={key(g(r,'command_tag')):r for r in g(commands,'commands')}
    bindings=[key(g(r,'input_tag')) for field in ('chords','direct_skill_bindings') for r in g(mapping,field)]
    grants=next(row for row in g(style,'inline_abilities') if 'Command.Spellblade.Primary' in row.export_text())
    assert retired_command not in cmd_map and retired_command not in grants.export_text()
    assert 'InputTag.Skill.ShiftLeft.V' not in bindings
    for m in MOVES:
        if m.name in RECAST_NAMES:continue
        starts=g(nodes[m.name],'start_input_tags').export_text()
        if not m.keys:
            assert 'TagName=' not in starts,m.name
            continue
        cmd='Command.Spellblade.'+m.name
        raw='InputTag.Skill.'+m.keys
        assert bindings.count(raw)==1 and key(g(cmd_map[cmd],'result_input_tag'))==cmd,m.name
        assert [key(v) for v in g(cmd_map[cmd],'ordered_input_sequence')]==[raw],m.name
        assert tag(cmd).export_text() in starts and tag(cmd).export_text() in grants.export_text(),m.name
    for name,links in LINKS.items():
        edges={key(g(r,'input_tag')):key(g(r,'target_node_tag')) for r in g(nodes[name],'transitions')}
        for command,target in links.items():
            assert edges['Command.Spellblade.'+command]==key(g(nodes[target],'node_tag')),(name,command)
            if name=='Ward' and target=='Flashpoint':
                edge,=[r for r in g(nodes[name],'transitions') if key(g(r,'input_tag'))=='Command.Spellblade.'+command]
                assert 'State.Combat.GuardConfirmed' in g(edge,'required_owner_tags').export_text()
    owner_paths={}
    for name,n in nodes.items():
        a=g(n,'attack_definition')
        assert g(a,'seam_action')==getattr(u.Project_JCombatSeam,seam_action(name)),name
        if name in RECAST_NAMES:
            u.log(f'CARD_NODE {name} {a.get_name()} {g(a,"montage").get_name()} {len(g(n,"transitions"))}')
            assert a==load(attacks+name),name
        if name in EXITS:
            (t,d,_),=fx['events'](g(a,'montage'),u.Project_JAnimNotifyState_ComboWindow)
            assert abs(t-EXITS[name][0])<.002 and abs(d-EXITS[name][1])<.002,(name,t,d,EXITS[name])
        if name not in names and (name in EXITS or seam_action(name)!='NONE'):
            assert lib.validate_combat_asset(a),name
        p=table[key(g(a,'attack_tag'))]
        owner_paths[name]=motion_packages(a,p)
        if not write:
            assert p==load(profiles+name), name
            CombatMotionDetails.bind(name,g(p,'cues'),verify=True)
            if '-KitCheck' in args:
                import LunarBursts
                LunarBursts.impact(name,a,g(p,'cues'),fx,verify=True)
            if name in ('Finisher','Nightfall'):charge_notify(g(a,'montage'),True)
            observed={key(g(event,'cue_tag')) for _,_,event in fx['events'](g(a,'montage'),u.Project_JAnimNotifyState_CombatPresentationCue)}
            declared={key(g(c,'cue_tag')) for c in g(p,'cues')}
            if not MOTION[name].uses_blade:
                assert fx['weapon_trail'] not in observed | declared, name
                assert not any(g(c,'sampled_blade_length_cm') or
                               g(c,'niagara_system') == load(fx['trail']) for c in g(p,'cues')), name
            # Some donor montages deliberately suppress optional weapon trails
            # (e.g. AirHeavy). Check both directions for owned movement/cast cues.
            owned={travel,burst}
            assert (observed & owned)==(declared & owned),(name,observed,declared)
            if name in names:
                move=next(m for m in MOVES if m.name==name)
                expected={} if name in STEPS else {burst:particle_path+discharge(move)}
                if wants_travel(move):
                    expected[travel]=particle_path+'Wake'
                systems={key(g(c,'cue_tag')):g(c,'niagara_system') for c in g(p,'cues')
                         if key(g(c,'cue_tag')) in owned}
                assert systems=={k:load(path) for k,path in expected.items()},name
                events=fx['events'](g(a,'montage'),u.Project_JAnimNotifyState_CombatPresentationCue)
                assert sum(key(g(c,'cue_tag')) in owned for _,_,c in events)==len(expected),name
                if travel in expected and burst in expected:
                    when,=[t for t,_,c in events if key(g(c,'cue_tag'))==burst]
                    from EclipseImpact import GROUND
                    if move.name in GROUND and move.name in LUNAR_NAMES:
                        assert abs(when-move.stop)<.002,name
                    else:
                        assert abs(stride(move,when)[0]-.952)<.04,name
            if name in ('Focus','Mend','Haste'):
                assert burst in observed,name
        assert lib.validate_combat_asset(p),name
    report={}
    for m in selected:
        if write:
            a=g(nodes[m.name],'attack_definition')
            for asset in (load(motions+m.name),g(a,'montage'),a):
                assert assets.save_loaded_asset(asset,False),asset
    for m in MOVES:
        n=nodes[m.name]
        a=g(n,'attack_definition')
        mont=g(a,'montage')
        assert all(g(s,'anim_reference')==load(motions+m.name) for s in segments(mont))
        assert key(g(a,'attack_tag'))=='Attack.Spellblade.'+m.name
        expected_end=translation(m,1.) if m.name in CROSSINGS else (0.,0.)
        assert math.dist(g(a,'passage_end_cm').to_tuple(),expected_end)<.01,m.name
        assert len(g(n,'transitions'))>0 or m.window==0.,m.name
        data=MOTION[m.name]
        length=data.cm if data.cm>=300 else 0
        assert math.dist(g(a,'travel_cm').to_tuple(),data.offset if length else (0.,0.))<.01,m.name
        assert abs(g(a,'travel_end_position')-(m.stop if length else 0.))<.001,m.name
        assert g(a,'max_consecutive_travel')==(4 if m.name in CARDINAL_DASH else 0),m.name
        assert g(a,'require_right_angle')==(m.name in RIGHT_ANGLE),m.name
        assert bool(g(a,'shared_cooldown_seconds'))==(data.cm>=3000),m.name
        if data.cm>=3000 or m.name in CARDINAL_DASH:assert g(a,'node_cost_effect'),m.name
        if m.name in PASS_THROUGH:
            passages=[g(e,'notify') for e in anim.get_animation_notify_events_for_track(mont,'BladePassage')]
            count=sum(
                isinstance(g(event,'notify'),u.Project_JAnimNotify_EffectContact) for event in anim.get_animation_notify_events(mont))
            prior=count-len(passages)
            expected=list(passage_times(m,prior,include_end=True))
            assert prior>0 and count<=8 and sorted(g(n,'sample_index') for n in passages)==list(range(prior,prior+len(expected))),m.name
            assert all(g(n,'sweep_passage') for n in passages),m.name
        p=table[key(g(a,'attack_tag'))]
        if not write:
            wakes=[c for c in g(p,'cues') if key(g(c,'cue_tag'))==travel]
            assert len(wakes)==int(wants_travel(m)),m.name
            if wakes:
                assert g(wakes[0],'echo_spacing_cm')>=65 and g(wakes[0],'surface_radiance').a>.01,m.name
        if m.name in LUNAR_NAMES:
            from SpellbladeLunar import verify_lunar
            verify_lunar(m,a,p,fx)
        elif '-KitCheck' in args:
            fx['fit_arrival'](m,a,g(p,'cues'),verify=True)
        if not write or m in selected:
            check_path(a, write=write, refresh=not write and '-RefreshTrajectories' in args)
        assert lib.validate_combat_asset(a),m.name
        report[m.name]=dict(input=m.keys,montage=mont.get_name(),next=len(g(n,'transitions')))
    for item in (mapping,commands,combo,cps,style):
        assert lib.validate_combat_asset(item),item
    if write:
        pending.update(fx['dirty'])
        # Save primary consumers only after all new variants and edges validate.
        last=[mapping,commands,cps,combo,style]
        for item in pending.values():
            if isinstance(item,u.Project_JAttackPresentationProfile) or (
                    isinstance(item,(u.Project_JAttackDefinition,u.AnimMontage)) and '/Arts/' not in item.get_path_name()):
                assert assets.save_loaded_asset(item,False),item
        if not expansion_only:check_base_paths(True)
        for item in last:
            if item.get_path_name() in pending:
                assert assets.save_loaded_asset(item,False),item
    contacts = {}
    # A full graph rebuild still has the donor's brush here. Eclipse installs
    # the per-variant mesh and duration in the next authoring step. Fitting
    # against the temporary donor profile can produce false mismatches and
    # place the server contact on a style that is about to be replaced.
    if write:
        u.log('ART_RESULT Next: restore Eclipse styles, run -FitBladeContacts and then -KitCheck')
    if '-FitBladeContacts' in args or '-KitCheck' in args:
        from CombatBladeContact import calibrate
        from EclipseBrush import style_for
        variants = {m.name:m for m in MOVES}
        def entries():
            for name,node in nodes.items():
                attack = g(node,'attack_definition')
                profile = table[key(g(attack,'attack_tag'))]
                yield attack, profile, *style_for(name, variants.get(name))
        def refresh(attack):
            check_path(attack,refresh=True)
        contacts = calibrate(entries(),fx,refresh=refresh if '-FitBladeContacts' in args else None)
    result=dict(moves=report,nodes=len(nodes),edges=sum(len(g(n,'transitions')) for n in nodes.values()),write=write,
                timing=timing(nodes,False),packages=owner_paths,blade_contacts=contacts)
    Path(os.environ['PROJECT_J_HUNT_PACK_REPORT']).write_text(json.dumps(result,indent=2))
    u.log(f"ART_RESULT {len(nodes)} nodes, {result['edges']} transitions")

if __name__=='__main__':
    args=u.SystemLibrary.get_command_line().split()
    only='-TimingOnly' in args and '-KitCheck' not in args
    look='-VisualPass' in args
    assert '-KitCheck' not in args or not {'-RefreshTrajectories','-RebakeBase','-VisualPass','-FitBladeContacts'}.intersection(args)
    assert not look or not only
    write=not only and not look and not {'-KitCheck','-RebakeBase','-RefreshTrajectories','-FitBladeContacts'}.intersection(args)
    for move in selected:
        validate_motion(move,load(motions+move.name))
    if not write:check_base_paths('-RebakeBase' in args)
    if only:
        timing({source_key(n):n for n in g(combo,'nodes')},True)
    if look:refresh_visuals()
    if write: wire_graph()
    verify(write)
    if '-KitCheck' in args:
        runpy.run_path(str(HERE/'Refine-SpellbladeRootMotion.py'),run_name='__main__')
        from CombatEffectPolicy import run as verify_effects
        verify_effects()
    if write or look:
        from CombatEffectPolicy import run as apply_effects
        apply_effects(True)
    if only and combo.get_path_name() in pending:
        assert assets.save_loaded_asset(combo,False)
        u.log('ART_RESULT saved combo timing')
