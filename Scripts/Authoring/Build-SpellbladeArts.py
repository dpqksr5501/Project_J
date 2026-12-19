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
from SpellbladeRoutes import MOVES, LINKS, stride, passage_times, discharge, leg_fold
from SpellbladeRoutes import EXITS, PASS_THROUGH, seam_action, input_timing, transition_delay, dodge_unlock
from SpellbladeRoutes import LUNAR_NAMES, translation, wants_travel
expansion_only = '-LunarOnly' in u.SystemLibrary.get_command_line().split()
selected = [m for m in MOVES if not expansion_only or m.name in LUNAR_NAMES]
from BladeArcGuide import cross, delta
fx = runpy.run_path(str(HERE/'Bind-SkillEffects.py'))
load, g, put, tag, assets, anim = (fx[k] for k in ('load','prop','assign','tag','assets','anim'))
lib = u.Project_JAssetMigrationLibrary
style = load('/Game/DataAssetSets/CombatStyle/Spellblade/DA_CombatStyle_Spellblade_Longblade')
combo = g(style, 'combo_definition')
commands = g(style, 'command_set')
cps = g(style, 'combat_presentation_set')
mapping = load('/Game/DataAssetSets/Skill_Input_Mapping_Data/Spellblade/DA_Spellblade_Mapping_Data')
base = '/Game/DataAssetSets/AttackDefinition/Spellblade/Longblade/DA_Attack_Spellblade_Longblade_'
attacks = '/Game/DataAssetSets/AttackDefinition/Spellblade/Arts/DA_Attack_SB_'
motions = '/Game/Anim_Assets/Spellblade/Animations/Sword/Longblade/Sequences/DirectBody/Arts/AS_SB_'
montages = '/Game/Anim_Assets/Spellblade/Animations/Sword/Montage/Longblade/Arts/AM_SB_'
profiles = '/Game/DataAssetSets/Presentation/Spellblade/Arts/DA_AP_SB_'
particle_path = '/Game/Effects/ProjectJ/Combat/Spellblade/Eclipse/NS_Eclipse'
travel = 'PresentationCue.Combat.Travel'
burst = 'PresentationCue.Combat.Discharge'
names = {m.name for m in MOVES}
new_inputs = {'InputTag.Skill.'+m.keys for m in MOVES if m.keys and m.keys!='V'}
new_commands = {'Command.Spellblade.'+m.name for m in MOVES if m.keys}
air, mounted, sprint = 'State.Movement.InAir','State.Mounted','State.Movement.Sprinting'
mesh = load('/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader')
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
    cmds = [r for r in g(commands,'commands') if key(g(r,'command_tag')) not in new_commands]
    backward=load('/Game/Input/Actions/IA_MoveIntent_Backward')
    back=parsed(type(mods[0]),f'(InputAction="{backward.get_path_name()}",ModifierTag={tag("InputTag.Modifier.Backward").export_text()})')
    assert g(back,'input_action')==backward
    mods.append(back)
    for m in MOVES:
        if not m.keys: continue
        mod,_,button = m.keys.partition('.')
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
            # Physical order is sampled at press, not on key release. Caps commands win.
            priority = {'W':3,'S':4,'A':5,'D':6,'Shift':8,'ShiftLeft':9,'Caps':12}[mod]
            held = {'Shift':'LeftShift','ShiftLeft':'A','Caps':'CapsLock'}.get(mod,mod)
            modifiers=tags('InputTag.Modifier.Shift') if mod=='ShiftLeft' else tags()
            row = parsed(type(direct[0]), f'(InputAction="{action.get_path_name()}",InputTag={raw},Priority={priority},RequiredHeldKey={held},RequiredModifierTags={modifiers})')
            assert g(row,'input_action')==action
            direct.append(row)
    for row in direct:
        if key(g(row,'input_tag')).startswith('InputTag.Skill.Caps.'):
            row.import_text(re.sub(r'Priority=\d+','Priority=12',row.export_text()))
    rows(mapping,'direct_skill_bindings',direct)
    rows(mapping,'modifier_bindings',mods)
    rows(mapping,'chords',chords)
    rows(commands,'commands',cmds)
    grants = list(g(style,'inline_abilities'))
    grant, = [r for r in grants if 'Command.Spellblade.Primary' in r.export_text()]
    existing = g(grant,'additional_input_tags')
    values = re.findall('TagName="([^"]+)"',existing.export_text())
    grant.import_text(grant.export_text().replace(existing.export_text(),tags(*dict.fromkeys(values+sorted(new_commands)))))
    assert new_commands.issubset(set(re.findall('TagName="([^"]+)"',grant.export_text())))
    rows(style,'inline_abilities',grants)

def fold_leg(tracks,pose,move,time,side):
    # Work in the original knee plane. Keep authored segment lengths and ankle
    # orientation. A straight or already tucked leg needs no extra flexion.
    api = u.AnimPoseExtensions
    bones=['thigh_'+side,'calf_'+side,'foot_'+side]
    local=[api.get_bone_pose(pose,b,u.AnimPoseSpaces.LOCAL) for b in bones]
    amount=leg_fold(move,time,side)
    if amount>.01:
        hip,thigh,calf,foot=[api.get_bone_pose(pose,b,u.AnimPoseSpaces.WORLD) for b in ['pelvis',*bones]]
        a,b,c=[p.translation.to_tuple() for p in (thigh,calf,foot)]
        axis=cross(delta(b,a),delta(c,b))
        norm=math.hypot(*axis)
        span=math.dist(a,c)
        length=math.dist(a,b)+math.dist(b,c)
        amount*=max(0.,min(1.,(span/length-.68)*5.,norm/(length*length*.055)))
        if amount>.01:
            def rotate(q,degrees):
                half=math.radians(degrees)*.5
                xyz=[x*math.sin(half)/norm for x in axis]
                v=[q.x,q.y,q.z]
                w=math.cos(half)
                return u.Quat(*[x*q.w+y*w+z for x,y,z in zip(xyz,v,cross(xyz,v))],
                              w*q.w-sum(x*y for x,y in zip(xyz,v)))
            thigh.rotation=rotate(thigh.rotation,-amount*.46)
            calf.rotation=rotate(calf.rotation,amount*.54)
            for tr,child,parent in zip(local,[thigh,calf,foot],[hip,thigh,calf]):
                rotation=u.MathLibrary.make_relative_transform(child,parent).rotation
                assert abs(math.hypot(*rotation.to_tuple())-1.)<.0001,(move.name,time,side)
                alignment=abs(sum(x*y for x,y in zip(rotation.to_tuple(),tr.rotation.to_tuple())))
                assert alignment>=math.cos(math.radians(amount+.2)*.5),(move.name,time,side,alignment)
                tr.rotation=rotation
    for bone,tr in zip(bones,local):tracks.setdefault(bone,[]).append(tr)


def root_curve(move,clip,donor):
    api = u.AnimPoseExtensions
    opts = u.AnimPoseEvaluationOptions()
    put(opts,'optional_skeletal_mesh',mesh)
    put(opts,'should_retarget',False)
    put(opts,'extract_root_motion',False)
    n = g(clip,'number_of_sampled_keys')
    end = clip.get_play_length()
    assert move.stop <= end and n > 2 and not g(clip,'force_root_lock'),move.name
    put(clip,'enable_root_motion',True)
    times = [i*end/(n-1) for i in range(n)]
    assert donor != clip and g(donor,'number_of_sampled_keys')==n
    poses,hips,positions=[],[],[]
    legs={}
    distance=math.hypot(move.forward,move.right)
    for t in times:
        sample=api.get_anim_pose_at_time(donor,t,opts)
        root=api.get_bone_pose(sample,'root',u.AnimPoseSpaces.WORLD)
        poses.append(root)
        if distance>=300 and move.source!='SprintAttack':
            _,lift,lead=stride(move,t)
            shift=u.Vector(-move.right*lead/distance,move.forward*lead/distance,lift)
            hip=api.get_bone_pose(sample,'pelvis',u.AnimPoseSpaces.LOCAL)
            hips.append(hip)
            positions.append(hip.translation+u.MathLibrary.quat_unrotate_vector(root.rotation,shift))
            for side in ('l','r'):fold_leg(legs,sample,move,t,side)
    def offset(t,pose):
        a = stride(move,t)[0]
        # Leader component is yaw -90. Root Y points forward, negative X right.
        forward,lateral=translation(move,a)
        return u.Vector(-lateral,forward,pose.translation.z)
    ctrl = g(clip,'controller')
    ctrl.open_bracket('Bake authored combat travel',False)
    try:
        assert ctrl.set_bone_track_keys('root',[offset(t,p) for t,p in zip(times,poses)],
                [p.rotation for p in poses],[p.scale3d for p in poses],False)
        if hips:
            assert ctrl.set_bone_track_keys('pelvis',positions,[p.rotation for p in hips],
                                            [p.scale3d for p in hips],False)
        for bone,keys in legs.items():
            assert len(keys)==n and ctrl.set_bone_track_keys(bone,[k.translation for k in keys],
                    [k.rotation for k in keys],[k.scale3d for k in keys],False),bone
    finally:
        ctrl.close_bracket(False)

def segments(mont):
    slot, = g(mont,'slot_anim_tracks')
    return g(g(slot,'anim_track'),'anim_segments')

def source_key(n):
    return g(n,'attack_definition').get_name().removeprefix('DA_Attack_Spellblade_Longblade_').removeprefix('DA_Attack_SB_')

def profile_map():
    return {key(g(r,'attack_tag')):g(r,'profile') for r in g(cps,'attack_presentations')}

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
    assert len(prior)==1 and g(prior[0],'sample_index')==0
    shape=u.Project_JEffectStroke()
    put(shape,'start',u.Vector(-96,0,-8))
    put(shape,'end',u.Vector(105,0,-8))
    put(shape,'radius',90.)
    for index,t in enumerate(passage_times(move),1):
        n=anim.add_animation_notify_event(mont,track,t,cls)
        for field,value in [('attack',attack),('sample_index',index),('actor_space',True),
                            ('sweep_passage',True),('strokes',[shape])]:
            put(n,field,value)

def movement_flare(mont,start,duration):
    track=fx['track']
    retained=[]
    for e in anim.get_animation_notify_events_for_track(mont,track):
        t=anim.get_anim_notify_event_trigger_time(e)
        d=anim.get_anim_notify_event_duration(e)
        state=g(e,'notify_state_class')
        assert state
        if isinstance(state,u.Project_JAnimNotifyState_CombatPresentationCue) and key(g(state,'cue_tag'))==burst:
            if abs(t-start)<.002 and abs(d-duration)<.002:
                return
            continue
        retained.append((t,d,state))
    anim.remove_animation_notify_events_by_track(mont,track)
    for t,d,state in retained:
        anim.add_animation_notify_state_event_object(mont,t,d,state,track)
    fx['notify'](mont,u.Project_JAnimNotifyState_CombatPresentationCue,start,duration,burst)

def make_variant(m,source_profiles):
    donor = load(base+m.source)
    original = g(donor,'montage')
    clips = {g(s,'anim_reference') for s in segments(original)}
    src, = clips
    clip = copy_asset(src,motions+m.name)
    mont = copy_asset(original,montages+m.name)
    attack = copy_asset(donor,attacks+m.name)
    put(attack,'attack_tag',tag('Attack.Spellblade.'+m.name))
    put(attack,'seam_action',getattr(u.Project_JCombatSeam,seam_action(m.name)))
    put(attack,'play_rate',m.rate)
    put(attack,'face_move_input',False)
    put(attack,'use_locomotion_facing',False)
    root_curve(m,clip,src)
    if m.name in LUNAR_NAMES:
        from SpellbladeLunar import author
        return author(m,attack,mont,clip,fx,profiles+m.name,particle_path,travel,burst)
    assert lib.rebind_attack_variant(attack,mont,clip), m.name
    passage_contacts(m,attack,mont)
    put(attack,'node_cost_effect',g(donor,'node_cost_effect'))
    if m.keys == 'Shift.G':
        cost=assets.load_blueprint_class('/Game/DataAssetSets/AttackDefinition/Spellblade/GroundPulse/GE_GroundPulse_Cost')
        assert cost
        put(attack,'node_cost_effect',cost)
    window_cls = u.Project_JAnimNotifyState_ComboWindow
    # The raw donor may already have the new late exit on a clean re-bake.
    # Never inherit an extra transition window in a variant.
    if 'BladeExit' in map(str,anim.get_animation_notify_track_names(mont)):
        anim.remove_animation_notify_events_by_track(mont,'BladeExit')
    if m.window:
        assert m.window < mont.get_play_length()-.09
        fx['notify'](mont,window_cls,m.window,.21)
    if LINKS.get(m.name):
        assert fx['events'](mont,window_cls), m.name
    src_profile=source_profiles[key(g(donor,'attack_tag'))]
    cues=[c.copy() for c in g(src_profile,'cues')]
    if m.name=='Nightfall':
        # Share the animation and contact, never inherit the standalone T
        # crown and wind-up when regenerating the longer-range Shift+T.
        cues=[fx['directed_accent'](m.source)]
    if wants_travel(m):
        yaw=math.degrees(math.atan2(m.right,m.forward))
        cues.append(fx['cue'](travel,particle_path+'Wake','CHARACTER_MESH',socket='root',
                              location=(0,0,82),yaw=yaw,looping=True))
        fx['notify'](mont,u.Project_JAnimNotifyState_CombatPresentationCue,m.start,m.stop-m.start,travel)
        arrival=next(i/120 for i in range(math.ceil(m.stop*120)+1) if stride(m,i/120)[0]>=.952)
    else:
        arrival=m.start+.44*(m.stop-m.start)
    cues.append(fx['cue'](burst,particle_path+discharge(m),'WORLD',location=(54,0,-17)))
    movement_flare(mont,arrival,.06)
    import CombatMotionDetails
    CombatMotionDetails.bind(m.name,cues)
    profile = fx['profile'](profiles+m.name,cues)
    if m.name=='Nightfall':
        # Resolved ground placement is shared by authority and visual.
        spec=g(attack,'ground_strike')
        put(spec,'range_cm',735.)
        put(attack,'ground_strike',spec)
        for cue in cues:
            if key(g(cue,'cue_tag'))==fx['accent']:
                cue.import_text(re.sub(r'GroundRangeCm=[\d.]+','GroundRangeCm=735.0',cue.export_text()))
                assert g(cue,'ground_range_cm')==735.
        rows(profile,'cues',cues)
    return attack,profile

def original_actions(nodes):
    for name,node in nodes.items():
        attack=g(node,'attack_definition')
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

def wire_graph():
    put(edit(style),'dodge_echo_color',u.LinearColor(.18,.014,.42,.78))
    rebuilding={m.name for m in selected}
    original=[n for n in g(combo,'nodes') if source_key(n) not in rebuilding]
    nodes={source_key(n):n for n in original}
    assert len(nodes)==len(original)
    table=[x for x in g(cps,'attack_presentations') if key(g(x,'attack_tag')).split('.')[-1] not in rebuilding]
    src_profiles=profile_map()
    if not expansion_only: original_actions(nodes)
    for m in selected:
        u.log('ART_BUILD '+m.name)
        attack,profile=make_variant(m,src_profiles)
        table.append(fx['entry'](attack,profile))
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
            edges[k]=row
        put(node,'transitions',list(edges.values()))
    timing(nodes,True)
    rows(cps,'attack_presentations',table)
    # The kit exceeds the initial warm set. Reserve only the selected attack on the owner.
    if not g(cps,'prefetch_selected_attack'):
        put(edit(cps),'prefetch_selected_attack',True)
    wire_inputs()

def verify(write=False):
    if not write:
        import CombatMotionDetails
    echo=g(style,'dodge_echo_color')
    assert echo.a>.01 and echo.b>echo.r
    table=profile_map()
    assert g(cps,'prefetch_selected_attack')
    nodes={source_key(n):n for n in g(combo,'nodes')}
    assert names.issubset(nodes) and g(style,'derive_attack_catalog')
    assert len(nodes)==len(g(combo,'nodes'))==len(table)==len(g(cps,'attack_presentations'))
    cmd_map={key(g(r,'command_tag')):r for r in g(commands,'commands')}
    bindings=[key(g(r,'input_tag')) for field in ('chords','direct_skill_bindings') for r in g(mapping,field)]
    grants=next(row for row in g(style,'inline_abilities') if 'Command.Spellblade.Primary' in row.export_text())
    for m in MOVES:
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
    for name,n in nodes.items():
        a=g(n,'attack_definition')
        assert g(a,'seam_action')==getattr(u.Project_JCombatSeam,seam_action(name)),name
        if name in EXITS:
            (t,d,_),=fx['events'](g(a,'montage'),u.Project_JAnimNotifyState_ComboWindow)
            assert abs(t-EXITS[name][0])<.002 and abs(d-EXITS[name][1])<.002,name
        if name not in names and (name in EXITS or seam_action(name)!='NONE'):
            assert lib.validate_combat_asset(a),name
        p=table[key(g(a,'attack_tag'))]
        if not write:
            assert p==load(profiles+name), name
            CombatMotionDetails.bind(name,g(p,'cues'),verify=True)
            observed={key(g(event,'cue_tag')) for _,_,event in fx['events'](g(a,'montage'),u.Project_JAnimNotifyState_CombatPresentationCue)}
            declared={key(g(c,'cue_tag')) for c in g(p,'cues')}
            # Some donor montages deliberately suppress optional weapon trails
            # (e.g. AirHeavy). Check both directions for owned movement/cast cues.
            owned={travel,burst}
            assert (observed & owned)==(declared & owned),(name,observed,declared)
            if name in names:
                move=next(m for m in MOVES if m.name==name)
                expected={burst:particle_path+discharge(move)}
                if wants_travel(move):
                    expected[travel]=particle_path+'Wake'
                systems={key(g(c,'cue_tag')):g(c,'niagara_system') for c in g(p,'cues')
                         if key(g(c,'cue_tag')) in owned}
                assert systems=={k:load(path) for k,path in expected.items()},name
                events=fx['events'](g(a,'montage'),u.Project_JAnimNotifyState_CombatPresentationCue)
                assert sum(key(g(c,'cue_tag')) in owned for _,_,c in events)==len(expected),name
                if travel in expected:
                    when,=[t for t,_,c in events if key(g(c,'cue_tag'))==burst]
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
        if m.name in PASS_THROUGH:
            passages=[g(e,'notify') for e in anim.get_animation_notify_events_for_track(mont,'BladePassage')]
            expected=list(passage_times(m))
            assert sorted(g(n,'sample_index') for n in passages)==list(range(1,len(expected)+1)),m.name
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
        if g(g(a,'melee_trajectory'),'enabled') and (not write or m in selected):
            result=json.loads(lib.bake_canonical_melee_trajectory(a,mesh,write,write))
            if not result['preflight_success'] or (write and not result['executed']):
                lib.validate_combat_asset(a)
                raise RuntimeError((m.name,result.get('reason')))
            assert result['source_stamp']==g(g(a,'melee_trajectory'),'source_stamp'),m.name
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
        for item in last:
            if item.get_path_name() in pending:
                assert assets.save_loaded_asset(item,False),item
    result=dict(moves=report,nodes=len(nodes),edges=sum(len(g(n,'transitions')) for n in nodes.values()),write=write,
                timing=timing(nodes,False))
    Path(os.environ['PROJECT_J_HUNT_PACK_REPORT']).write_text(json.dumps(result,indent=2))
    u.log(f"ART_RESULT {len(nodes)} nodes, {result['edges']} transitions")

if __name__=='__main__':
    args=u.SystemLibrary.get_command_line().split()
    only='-TimingOnly' in args and '-KitCheck' not in args
    write=not only and '-KitCheck' not in args
    if only:
        timing({source_key(n):n for n in g(combo,'nodes')},True)
    if write: wire_graph()
    verify(write)
    if '-KitCheck' in args:
        from CombatEffectPolicy import run as verify_effects
        verify_effects()
    if only and combo.get_path_name() in pending:
        assert assets.save_loaded_asset(combo,False)
        u.log('ART_RESULT saved combo timing')
