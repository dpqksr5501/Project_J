"""Bake Greatsword combat. Execute via UE Python in an isolated editor, -KitCheck to audit saved assets."""
from pathlib import Path
import math, re, runpy, sys
import unreal as u

HERE=Path(__file__).parent
sys.path.insert(0,str(HERE))
from GreatswordRoutes import ARTS, STARTS, blade_windows, raw, RINGS, AREAS, WAVES, LINES, CLIPS, MAX_ENDPOINT_CM, MAX_RADIUS_CM
import GreatswordBursts as bursts
fx=runpy.run_path(str(HERE/'Bind-SkillEffects.py'))
load,g,put,tag,assets,anim=(fx[k] for k in ('load','prop','assign','tag','assets','anim'))
lib=u.Project_JAssetMigrationLibrary
base='/Game/DataAssetSets/'
root=base+'AttackDefinition/GreatSword/Arts/'
motion='/Game/Anim_Assets/Great_Sword/Animations/Sword/'
visual=base+'Presentation/Greatsword/Arts/'
style=load(base+'CombatStyle/Greatsword/DA_CombatStyle_Greatsword')
mapping=load(base+'Skill_Input_Mapping_Data/GreatSword/DA_Greatsword_Mapping_Data')
template=load(base+'AttackDefinition/GreatSword/DA_Attack_Greatsword_LMB1')
pending={}
check='-KitCheck' in u.SystemLibrary.get_command_line().split()
def edit(asset):
    assert not check
    asset.modify()
    pending[asset.get_path_name()]=asset
    return asset

def copy(src,path):
    if assets.does_asset_exist(path):
        obj=load(path)
        assert assets.get_metadata_tag(obj,'GreatswordDonor')==src.get_path_name(),path
    else:
        obj=assets.duplicate_asset(src.get_path_name(),path)
        assert obj,path
        assets.set_metadata_tag(obj,'GreatswordDonor',src.get_path_name())
    return edit(obj)

def key(t):return str(u.GameplayTagLibrary.get_tag_name(t))
def tags(*items):
    return '(GameplayTags=('+','.join(tag(k).export_text() for k in items)+'))' if items else '(GameplayTags=)'
def parsed(cls,t):
    obj=cls()
    obj.import_text(t)
    return obj

def inputs(commands):
    # Modifiers are physical presses, including Caps, not keyboard lock state.
    direct,chords,rows=[],[],[]
    for keys in STARTS:
        mod,_,button=keys.rpartition('+')
        held={'Shift':'LeftShift','Caps':'CapsLock','':'None'}.get(mod,mod)
        priority={'':0,'W':3,'S':4,'A':5,'D':6,'Shift':8,'Caps':12}[mod]
        t=tag(raw(keys)).export_text()
        rows.append(parsed(u.Project_JCombatCommandDefinition,
            f'(CommandTag={t},OrderedInputSequence=({t}),ResultInputTag={t},RequiredOwnerTags={tags("State.CombatMode")},BlockedOwnerTags={tags("State.Mounted","State.HitReacting","State.Dead")})'))
        if button in ('LMB','RMB'):
            chords.append(parsed(type(g(mapping,'chords')[0]),
                f'(bRequiresLMB={button=="LMB"},bRequiresRMB={button=="RMB"},Priority={priority},RequiredHeldKey={held},InputTag={t})'))
        else:
            a=load('/Game/Input/Actions/IA_'+('Interact' if button=='F' else 'Skill_'+button))
            direct.append(parsed(type(g(mapping,'direct_skill_bindings')[0]),
                f'(InputAction="{a.get_path_name()}",InputTag={t},Priority={priority},RequiredHeldKey={held})'))
            assert g(direct[-1],'input_action')==a
    put(edit(mapping),'direct_skill_bindings',direct)
    put(mapping,'chords',chords)
    put(mapping,'simultaneous_chord_grace_seconds',0.)
    put(commands,'commands',rows)
    source=load(base+'AbilitySets/AS_Greatsword_Base')
    grant=next(e for e in g(source,'granted_ability_entries') if 'Project_JGameplayAbility_Melee' in e.export_text())
    grant=parsed(type(grant),grant.export_text().replace(raw('RMB'),raw('LMB')).replace(
        '(GameplayTags=)',tags(*(raw(k) for k in STARTS if k!='LMB'))))
    put(edit(style),'ability_sets',[])
    put(style,'inline_abilities',[grant])

def drive(m,clip,src):
    api=u.AnimPoseExtensions
    opts=u.AnimPoseEvaluationOptions()
    put(opts,'should_retarget',False)
    put(opts,'extract_root_motion',False)
    put(clip,'enable_root_motion',True)
    put(clip,'force_root_lock',False)
    frames=g(clip,'number_of_sampled_keys')
    length=clip.get_play_length()
    assert length+.001>=m.end,(m.name,m.end,length)
    # Preserve the original sequence, skeleton, socket graph and montage clock.
    # Repose the airborne tornado donors on grounded swings. Lower body and
    # hand motion are sampled independently for the committed jumping chops.
    donor=None
    if m.i==34:
        donor='V'
        recovery=load(motion+'Sword_'+CLIPS['A1'][0])
    elif m.i==64:
        donor='Q1'
        recovery=load(motion+'Sword_'+CLIPS['B1'][0])
    elif m.height:donor='V'
    elif m.clip=='T':donor={9:'B2',23:'A2',35:'C2',54:'A1',65:'B2',83:'A2'}.get(m.i,'H')
    elif m.i==86:donor='B1'
    if donor:
        asset,start,hit,end=CLIPS[donor]
        src=load(motion+'Sword_'+asset)
    steps=abs(m.distance)>=5
    if steps:
        stride=load(motion+'Sword_'+('JumpFront_Seq' if m.height else
            ('Run_Right_Seq' if m.right>0 else 'Run_Left_Seq') if abs(m.right)>abs(m.forward)
            else 'Run_Back_Seq' if m.forward<0 else 'Run_Seq_Loop'))
    legs={'thigh_l','thigh_r','calf_l','calf_r','foot_l','foot_r','ball_l','ball_r'}
    tracks={str(b):[] for b in g(clip,'data_model_interface').get_bone_track_names()
            if donor or str(b) in ('root','pelvis') or (steps and str(b) in legs)}
    def clamp(x):return min(1.,max(0.,x))
    for j in range(frames):
        t=j*length/(frames-1)
        q=t-m.start
        f=clamp((q-m.begin)/(m.stop-m.begin))
        drive=math.sin(math.pi*f)
        if m.i==34:
            # Compress the grounded chop, carry both hands through the push,
            # then meet the destination with the horizontal donor's cutting pose.
            at=.88+.46*clamp(q/bursts.BOOST_LAUNCH)+.23*clamp((q-bursts.BOOST_LAUNCH)/.42)
            blend=clamp((q-m.begin)/.42)
            blend=blend*blend*(3.-2.*blend)
            if blend:
                second=.22+.52*clamp((q-m.begin)/(m.hit-m.begin))+.58*clamp((q-m.hit)/(m.length-m.hit))
                follow=api.get_anim_pose_at_time(recovery,second,opts)
        elif m.i==64:
            # Bite into the ground, let the hilt settle, then lever the full
            # weight back up. Both arms stay on the same two-handed pose.
            if q<.19:at=.78+.229*clamp(q/.19)
            elif q<m.stop:at=1.009+.319*clamp((q-.19)/(m.stop-.19))
            elif q<.778:at=1.328+.046*clamp((q-m.stop)/(.778-m.stop))
            else:
                # Leave Q1 before its overhead reversal. Carry the buried
                # edge straight into the rising B1 finish without a second cut.
                at=1.374-.072*clamp((q-.778)/.144)
            blend=clamp((q-.824)/.263)
            blend=blend*blend*(3.-2.*blend)
            if blend:
                follow=api.get_anim_pose_at_time(recovery,.914+.236*clamp((q-.845)/.714),opts)
        elif m.i==67:
            # Time-warp the two handed cut as one pose, keeping the grip
            # intact. The hip turn peaks while the feet are clear of the floor.
            if q<m.begin:at=.68+.19*clamp(q/m.begin)
            elif f<.42:at=.87+.166*f/.42
            elif f<.72:at=1.036+.11*(f-.42)/.30
            elif q<m.stop:
                u0=(f-.72)/.28
                at=1.146+.051*u0
            elif q<m.impact:
                at=1.197+.143*clamp((q-m.stop)/(m.impact-m.stop))**1.48
            else:
                recover=clamp((q-m.impact)/(m.length-m.impact))
                at=1.34+.79*recover*(1.45-.45*recover)
        elif m.height:
            # Crouch, hoist the sword, suspend its weight and drive it into the landing.
            if q<m.begin:at=.68+.24*clamp(q/m.begin)
            elif f<.32:at=.92+.20*f/.32
            elif f<.83:at=1.12+.08*(f-.32)/.51
            elif q<m.impact:at=1.2+.14*clamp((q-m.begin-.83*(m.stop-m.begin))/(m.impact-m.begin-.83*(m.stop-m.begin)))
            else:at=1.34+.79*clamp((q-m.impact)/(m.length-m.impact))
        elif donor:
            at=start+(hit-start)*clamp(q/m.hit) if q<m.hit else hit+(end-hit)*clamp((q-m.hit)/(m.length-m.hit))
        else:at=t
        sample=api.get_anim_pose_at_time(src,at,opts)
        root=api.get_bone_pose(sample,'root',u.AnimPoseSpaces.WORLD)
        if steps and drive>.001:
            step_time=(.14+.41*f if m.height else (.025+.92*f)*stride.get_play_length())
            if m.i==67:step_time=.126+.415*(f*f*(3.-2.*f))
            lower=api.get_anim_pose_at_time(stride,step_time,opts)
            weight=drive**.72*(.94 if m.height else .76)
        else:weight=0.
        for b,keys in tracks.items():
            tr=api.get_bone_pose(sample,b,u.AnimPoseSpaces.LOCAL)
            if m.i in (34,64) and blend and b!='root':
                other=api.get_bone_pose(follow,b,u.AnimPoseSpaces.LOCAL)
                tr.rotation=u.MathLibrary.quat_slerp(tr.rotation,other.rotation,blend)
                tr.translation=tr.translation+(other.translation-tr.translation)*blend
            if b=='root':
                tr.translation=u.Vector(*m.root(q))
            elif m.i==64 and b=='pelvis':
                # Both donors advance in the pelvis. Remove their drift before
                # applying the attack displacement once at the collision root.
                local=u.MathLibrary.quat_rotate_vector(root.rotation,tr.translation)
                local.y-=max(0.,local.y-9.)*.94
                tr.translation=u.MathLibrary.quat_unrotate_vector(root.rotation,local)
            elif weight and b in legs:
                goal=api.get_bone_pose(lower,b,u.AnimPoseSpaces.LOCAL)
                tr.rotation=u.MathLibrary.quat_slerp(tr.rotation,goal.rotation,weight)
            elif b=='pelvis' and steps:
                lead=drive*(9. if m.height else 13.)
                delta=u.Vector(-m.right,m.forward,0)*(lead/abs(m.distance))
                delta.z=drive*(2. if m.height else 10.)-4*math.sin(2*math.pi*f)
                if m.i==67:
                    wind=drive*drive
                    # Turn the entire body about world up, never the root curve.
                    # Pitch the whole pose into the plunge around mesh-local X
                    # (+Y is travel). Blend back before the planted sword strike.
                    lean=math.sin(math.pi*clamp((f-.62)/.38))**2
                    turn=u.Rotator(yaw=wind*(73.-146.*f),pitch=wind*(11.-21.*f*f),roll=29.*lean).quaternion()
                    local=u.MathLibrary.quat_inversed(root.rotation)*turn*root.rotation
                    tr.rotation=local*tr.rotation
                    delta.z+=wind*5.-7.*max(0.,1.-abs(q-m.begin)/.117)**2
                if weight and not m.height:
                    # Avoid planting a straight running leg under a bent attack stance.
                    h=api.get_bone_pose(sample,b,u.AnimPoseSpaces.WORLD).translation.z-root.translation.z
                    delta.z+=weight*max(0.,83.-h)
                tr.translation=tr.translation+u.MathLibrary.quat_unrotate_vector(root.rotation,delta)
            keys.append(tr)
    ctrl=g(clip,'controller')
    ctrl.open_bracket('Greatsword movement',False)
    try:
        for b,keys in tracks.items():
            assert ctrl.set_bone_track_keys(b,[p.translation for p in keys],
                        [p.rotation for p in keys],[p.scale3d for p in keys],False),(m.name,b)
    finally:ctrl.close_bracket(False)


def bake(m):
    src=load(motion+m.src)
    clip=copy(src,motion+'Arts/AS_GS_'+m.name)
    drive(m,clip,src)
    mont=copy(g(template,'montage'),motion+'Montage/Arts/AM_GS_'+m.name)
    assert lib.build_attack_window(mont,clip,m.start,m.end,.067 if m.height else .095),m.name
    assert abs(mont.get_play_length()-m.length)<.001,(m.name,mont.get_play_length(),m.length)
    return mont

def stroke_data(shapes):
    strokes=[]
    for x,y,ex,ey,r in shapes:
        s=u.Project_JEffectStroke()
        put(s,'start',u.Vector(100*x,100*y,-6))
        put(s,'end',u.Vector(100*ex,100*ey,-6))
        put(s,'radius',r*100.)
        strokes.append(s)
    return strokes

def contact(m,a,mont):
    if not m.contacts:return
    track='EffectContact'
    if track not in map(str,anim.get_animation_notify_track_names(mont)):
        anim.add_animation_notify_track(mont,track)
    for index,(t,shapes,sweep,anchor) in enumerate(m.contacts):
        strokes=stroke_data(shapes)
        n=anim.add_animation_notify_event(mont,track,t,u.Project_JAnimNotify_EffectContact)
        for field,value in dict(attack=a,sample_index=index,actor_space=True,strokes=strokes,
                  keep_release_frame=anchor,sweep_passage=sweep,seed_passage=sweep and not index,
                  require_floor=bool(m.height)).items():put(n,field,value)

def travel_color(c,m):
    distance=abs(m.distance)
    spacing=min(320.,max(78.,distance*9.6))
    # Optical dropout follows actual horizontal speed, never a fixed hit or a gameplay flag.
    # For leaps let the weapon lead at the apex and restore the character before touchdown.
    duration=(m.stop-m.begin)/m.rate
    peak=distance*100/duration*(1.44 if m.height else 1.5)
    threshold=max(1080.,peak*(.93 if m.height else .85 if distance>=14 else .80))
    if m.i==67:
        # Keep the loaded pose legible at the crest. Let the descent trail
        # define the speed rather than hiding the body during the wind-up.
        threshold=peak*1.24
    text=re.sub(r',(?:EchoSpacingCm|VanishSpeedCmPerSec)=[0-9.]+','',c.export_text())
    text=re.sub(r',SurfaceRadiance=[(][^()]*[)]','',text)
    color=u.LinearColor(.36,.002,.008,.97).export_text()
    c.import_text(text[:-1]+f',EchoSpacingCm={spacing},VanishSpeedCmPerSec={threshold},SurfaceRadiance={color})')
    assert abs(g(c,'echo_spacing_cm')-spacing)<.1 and g(c,'vanish_speed_cm_per_sec')>750 and g(c,'surface_radiance').b<.01,c.export_text()


def strike(m):
    i=m.i
    if i in (2,7,10,19,26,37,50,53,57,69,80):return 'Spire'
    if i in (20,24,44,64,66,67,71,75):return 'Crash'
    if i in (21,58,90):return 'Crown'
    if i in (8,9,18,35,43,55,78,85,86):return 'Break'
    if i in RINGS or i in (4,12,36,48,49,51,81):return 'Rupture'
    if i in LINES or i in WAVES:return 'Furrow'
    if i in (3,5,11,34,27,28,31,42,52,54,56,74,77,87):return 'Clash'
    return 'Shear'


def present(m,a,mont):
    w=m.weight
    i=m.i
    gs=bursts.PARTICLES+'/NS_GS_'
    cues=[]
    def emit(c,t,d=.065):
        assert 0<t<mont.get_play_length(),(m.name,t)
        cues.append(c)
        fx['notify'](mont,u.Project_JAnimNotifyState_CombatPresentationCue,t,d,key(g(c,'cue_tag')))
    if i!=3:
        tip=fx['cue'](fx['weapon_trail'],gs+'Trail','WEAPON','WeaponGroundProbe_Tip',looping=True,
            finish_trail=True,floats={'User.Lifetime_Trail':.109+w*.028},colors={'User.Color_':(.94,.0018,.008,.84)})
        t=max(.025,min(m.hit-.17,m.begin if m.distance else m.hit))
        if i==64:t=m.stop-.17
        emit(tip,t,max(.12,max(m.hit,m.stop if m.distance else 0)+(.216 if i==64 else .11)-t))
    if abs(m.distance)>=5:
        travel=fx['cue']('PresentationCue.Combat.Travel',gs+('Flight' if m.height else 'Mantle'),
                         'CHARACTER_MESH',socket='root',location=(0,0,82),yaw=m.yaw,looping=True)
        travel_color(travel,m)
        emit(travel,max(.025,m.begin),m.stop-max(.025,m.begin))
    kind=strike(m)
    offset=(134,0,-63)
    if i in AREAS:offset=(100*AREAS[i][3]+(0 if AREAS[i][1]==360 else 116),0,-61)
    if i in RINGS:offset=(sum(RINGS[i])*50,0,-68)
    if i in (37,80,84):offset=(100*m.contacts[-1][1][0][0],0,-62)
    if i==46:offset=(650,0,41)
    if i==57:offset=(450,490,-63)
    if i==64:offset=(bursts.HEAVE_LENGTH*89.,0,-78)
    if i==67:offset=(95,0,-62)
    if i==65:offset=(0,-430,-57)
    if i==3:offset=(65,0,22)
    if i==72:offset=(95,0,8)
    yaw=180 if (i in (25,32,54,72,88) or m.side>0) else 0
    # Expand the terrain response, keeping the blade and surface cues distinct.
    accent=fx['cue'](fx['accent'],gs+kind,'WORLD',location=offset,yaw=yaw,scale=.36 if i==3 else 1.42 if i==67 else 1.68 if i==64 else 1.17 if w==2 else 1.09 if w else 1.04)
    if i not in (3,46,57,72):
        # Reuse the near-view surface probe and terrain response. This strike
        # supplies its own volume, so no shared vortex is requested.
        radius=322. if i==67 else 370. if i==64 else (110.,183.,268.)[w]
        text=re.sub(r',SurfaceRadiance=[(][^()]*[)]','',accent.export_text())
        text=re.sub(r',(?:EnergyRadiusCm|bSurfaceOnlyRelease)=[^,)]*','',text)
        tint=u.LinearColor(.35,.009,.006,.68).export_text()
        accent.import_text(text[:-1]+f',EnergyRadiusCm={radius},bSurfaceOnlyRelease=True,SurfaceRadiance={tint})')
    t=m.impact
    if i in (13,16,56,60,63):t=m.contacts[0][0]
    if i in (8,9,14,15,35,40,62,65,70,78,86):t=m.stop-.015
    if i==72:t=m.contacts[-1][0]-.02
    emit(accent,m.last if i==64 else t if i!=3 else .055)
    if i==57:
        burst=fx['cue']('PresentationCue.Combat.Discharge',gs+kind,'WORLD',location=(offset[0],-offset[1],offset[2]))
        emit(burst,t)
    elif i!=3:
        # One transfer of weight on the *caster*, before travel or contact.
        # This is separate from the clouds at the destination of the swing.
        plant='Stomp' if w or m.height or abs(m.distance)>7 else 'Plant'
        burst=fx['cue']('PresentationCue.Combat.Discharge',gs+plant,'WORLD',location=(4,0,-78))
        emit(burst,m.stop-.02 if i==64 else max(.03,m.begin-.032) if m.distance else max(.032,m.hit-.18))
    slots=[fx['release'],'PresentationCue.Combat.FollowThrough','PresentationCue.Combat.Greatsword.Reprise']
    strokes=list(bursts.release(m,fronts))
    if i==64:
        bite=fx['cue'](slots[1],gs+'Clash','WORLD',location=(174,21,-88),scale=.76)
        emit(bite,m.stop+.015)
    if m.height and len(strokes)==1 and t-m.stop>.065:
        landing=fx['cue'](slots[1],gs+'Plant','WORLD',location=(7,0,-78))
        emit(landing,m.stop)
    if len(strokes)<3 and (w or m.height) and i not in WAVES and i not in RINGS and i not in (3,57):
        # Reuse the free last stroke only at a single local impact.
        flash=fx['cue'](slots[-1],gs+('HeaveCore' if i==64 else 'FallCore' if i==67 else 'Flash'),'WORLD',
                        location=(172 if i==64 else max(95,offset[0]),offset[1],-28),scale=.51 if i==64 else 1.32 if w==2 else 1.1)
        emit(flash,t-.037*m.rate if i==67 else t)
    for j,(mesh,seconds,start,offset,yaw,scale) in enumerate(strokes):
        tr=u.Transform(location=u.Vector(*offset),rotation=u.Rotator(yaw=yaw),scale=u.Vector(*scale))
        c=parsed(u.Project_JCombatVFXCueDefinition,f'(CueTag={tag(slots[j]).export_text()},WorldBurstMesh="{mesh.get_path_name()}",BurstSeconds={seconds},AttachmentTarget=World,RelativeTransform={tr.export_text()})')
        assert g(c,'world_burst_mesh')==mesh
        emit(c,start)
    return fx['profile'](visual+'DA_AP_GS_'+m.name,cues)

IMPACT='GameplayCue.Greatsword.Impact'
HIT_BP='/Game/GameplayCues/GC_Greatsword_Impact'


def impact_cue(write):
    # Use the existing budgeted gameplay cue and its remote admission path.
    effect=load(bursts.PARTICLES+'/NS_GS_Contact')
    parent=u.load_class(None,'/Script/Project_J.Project_JGameplayCue_BudgetedImpact')
    assert parent
    if write and not assets.does_asset_exist(HIT_BP):
        factory=u.BlueprintFactory()
        factory.set_editor_property('parent_class',parent)
        folder,name=HIT_BP.rsplit('/',1)
        bp=u.AssetToolsHelpers.get_asset_tools().create_asset(name,folder,u.Blueprint,factory)
    else:bp=load(HIT_BP)
    cdo=u.get_default_object(bp.generated_class())
    assert isinstance(cdo,type(u.get_default_object(parent)))
    if write and (g(cdo,'impact_effect')!=effect or key(g(cdo,'gameplay_cue_tag'))!=IMPACT):
        bp.modify()
        cdo.modify()
        put(cdo,'impact_effect',effect)
        put(cdo,'gameplay_cue_tag',tag(IMPACT))
        u.BlueprintEditorLibrary.compile_blueprint(bp)
        assert assets.save_loaded_asset(bp,False)
        cdo=u.get_default_object(bp.generated_class())
    assert g(cdo,'impact_effect')==effect and key(g(cdo,'gameplay_cue_tag'))==IMPACT


def blade_data(m):
    result=[]
    for intent,begin,touch,release,end,depth,off_hand in blade_windows(m):
        result.append(parsed(u.Project_JBladeWindow,
            f'(Intent={intent},Begin={begin},Touch={touch},Release={release},End={end},Depth={depth},OffHand={off_hand})'))
    return result

def blade_profile():
    from WeaponContactHull import bake_profile
    profile=edit(load(base+'Presentation/Greatsword/DA_Greatsword_Presentation'))
    bake_profile(profile,load('/Game/Weapons/Greatsword/Basic/SM_Greatsword_Basic'))

def refresh_blades():
    # Narrow migration. Do not rebuild effects, routes, commands or server notifies.
    blade_profile()
    for m in ARTS:
        a=load(root+'DA_Attack_GS_'+m.name)
        if g(a,'blade_windows') or blade_windows(m):
            put(edit(a),'blade_windows',blade_data(m))
        if m.i==64:
            src=load(motion+m.src)
            drive(m,copy(src,motion+'Arts/AS_GS_'+m.name),src)

def make(m,limits):
    mont=bake(m)
    a=copy(template,root+'DA_Attack_GS_'+m.name)
    for field,value in dict(attack_tag=tag('Attack.Greatsword.Arts.'+m.name),montage=mont,play_rate=m.rate,
        lock_locomotion_during_action=True,contact_limits=limits,use_flying_movement_mode_for_root_motion=bool(m.height),
        impact_cue_tag=tag(IMPACT) if m.contacts else u.GameplayTag(),damage_effect=u.Project_JCombatNodeDamage.static_class(),damage_magnitude=float(m.damage),
        damage_set_by_caller_tag=tag('Data.Combat.HealthDelta'),shared_cooldown_seconds=float(m.cd),
        preserve_entry_heading=m.i in (33,34,71,72,75),frontal_guard_seconds=.55 if m.i==3 else 0.,
        resolve_health_fraction=.04 if m.weight==2 else 0.,
        cooldown_blocked_tags=parsed(u.GameplayTagContainer,tags(m.group) if m.cd else tags())).items():put(a,field,value)
    put(a,'blade_windows',blade_data(m))
    contact(m,a,mont)
    if m.links:
        fx['notify'](mont,u.Project_JAnimNotifyState_ComboWindow,m.open,m.length-m.open-.038)
    profile=present(m,a,mont)
    assert lib.validate_combat_asset(a) and lib.validate_combat_asset(profile),m.name
    return a,profile

def build():
    blade_profile()
    impact_cue(True)
    limits=edit(fx['data'](root+'DA_GS_ContactLimits',u.Project_JContactLimits))
    put(limits,'max_endpoint_cm',float(MAX_ENDPOINT_CM))
    put(limits,'max_radius_cm',float(MAX_RADIUS_CM))
    entries={}
    for m in ARTS:
        u.log('GS_MAKE '+m.name)
        entries[m.name]=make(m,limits)
    bind_arts(entries)

def bind_arts(entries):
    # Rebuild the whole input graph even for a single attack replacement.
    # Explicit entries prevent the retired variant from staying in the catalog.
    assert set(entries)=={m.name for m in ARTS}
    combo=copy(load(base+'Combo/Greatsword/DA_Combo_Greatsword'),base+'Combo/Greatsword/DA_Combo_GS_Arts')
    cps=copy(load(base+'Presentation/Greatsword/DA_CPS_Greatsword_Base'),visual+'DA_CPS_GS_Arts')
    commands=copy(load(base+'CommandSet/Greatsword/DA_CommandSet_Greatsword'),base+'CommandSet/Greatsword/DA_CommandSet_GS_Arts')
    inputs(commands)
    nodes,profiles=[],[]
    for m in ARTS:
        attack,profile=entries[m.name]
        profiles.append(fx['entry'](attack,profile))
        k=tags(raw(m.keys)) if STARTS.get(m.keys)==m.name else tags()
        req=tags('State.Combat.GuardConfirmed') if m.i in (52,53,54,55) else tags()
        blocked=tags('State.Dead','State.HitReacting','State.Mounted')
        node=parsed(u.Project_JComboNode,f'(NodeTag={tag("Combo.Greatsword.Arts."+m.name).export_text()},StartInputTags={k},RequiredOwnerTags={req},BlockedOwnerTags={blocked})')
        lead=.34 if m.i==61 else (.21,.27,.36)[m.weight]
        for field,value in dict(attack_definition=attack,dodge_unlock=m.unlock,buffer_seconds=lead,
                                 buffer_start=max(0.,m.open-lead*m.rate)).items():put(node,field,value)
        links=[]
        for keys,name in m.links.items():
            tr=u.Project_JComboTransition()
            put(tr,'input_tag',tag(raw(keys)))
            put(tr,'target_node_tag',tag('Combo.Greatsword.Arts.'+name))
            if m.i==3:put(tr,'required_owner_tags',parsed(u.GameplayTagContainer,tags('State.Combat.GuardConfirmed')))
            links.append(tr)
        put(node,'transitions',links)
        nodes.append(node)
    put(combo,'nodes',nodes)
    put(combo,'use_timed_transitions',True)
    put(cps,'attack_presentations',profiles)
    put(cps,'prefetch_selected_attack',True)
    put(style,'dodge_echo_color',u.LinearColor(.36,.002,.008,.86))
    for field,value in dict(derive_attack_catalog=True,attack_set=None,combo_definition=combo,command_set=commands,
                              combat_presentation_set=cps).items():put(style,field,value)

def verify():
    impact_cue(False)
    combo=g(style,'combo_definition')
    commands=g(style,'command_set')
    cps=g(style,'combat_presentation_set')
    nodes=g(combo,'nodes')
    echo=g(style,'dodge_echo_color')
    assert echo.a>.01 and echo.r>echo.b
    assert g(cps,'prefetch_selected_attack')
    assert len(nodes)==len(ARTS)==len(g(cps,'attack_presentations'))
    assert g(combo,'use_timed_transitions') and g(style,'derive_attack_catalog')
    for obj in [combo,style,mapping,cps,commands]:assert lib.validate_combat_asset(obj),obj
    assert len(g(commands,'commands'))==len(STARTS)
    chords={key(g(c,'input_tag')):c for c in g(mapping,'chords')}
    for keys in ('Shift+RMB','W+RMB','RMB'):
        assert g(chords[raw(keys)],'requires_rmb'),keys
    assert g(chords[raw('Shift+RMB')],'priority')>g(chords[raw('W+RMB')],'priority')>g(chords[raw('RMB')],'priority')
    grants=g(style,'inline_abilities')
    assert len(grants)==1 and all('"'+raw(k)+'"' in grants[0].export_text() for k in STARTS)
    assert {key(g(x,'input_tag')) for section in ('chords','direct_skill_bindings') for x in g(mapping,section)}=={raw(k) for k in STARTS}
    total=0
    profile=load(base+'Presentation/Greatsword/DA_Greatsword_Presentation')
    assert 2<=len(g(profile,'contact_hull'))<=24 and g(profile,'contact_mesh')==load('/Game/Weapons/Greatsword/Basic/SM_Greatsword_Basic')
    for m,node,entry in zip(ARTS,nodes,g(cps,'attack_presentations')):
        a=g(node,'attack_definition')
        assert [v.export_text() for v in g(a,'blade_windows')]==[v.export_text() for v in blade_data(m)],m.name
        mont=g(a,'montage')
        if m.i==34:
            assert abs(g(node,'buffer_start')-(m.open-.27*m.rate))<.001
            assert abs(g(node,'dodge_unlock')-m.unlock)<.001
        links=g(node,'transitions')
        assert len(links)==len(m.links) and {
            key(g(tr,'input_tag')):key(g(tr,'target_node_tag')) for tr in links
        }=={raw(k):'Combo.Greatsword.Arts.'+v for k,v in m.links.items()},m.name
        assert not m.contacts or key(g(a,'impact_cue_tag'))==IMPACT,m.name
        assert key(g(node,'node_tag'))=='Combo.Greatsword.Arts.'+m.name
        assert key(g(entry,'attack_tag'))==key(g(a,'attack_tag'))=='Attack.Greatsword.Arts.'+m.name
        assert lib.validate_combat_asset(a) and lib.validate_combat_asset(g(entry,'profile')),m.name
        cues=g(g(entry,'profile'),'cues')
        assert len({key(g(c,'cue_tag')) for c in cues})==len(cues)<=8,m.name
        systems=[g(c,'niagara_system').get_name() for c in cues if g(c,'niagara_system')]
        assert systems.count('NS_GS_'+strike(m))==(2 if m.i==57 else 1),m.name
        assert systems.count('NS_GS_FallCore')==int(m.i==67),m.name
        assert systems.count('NS_GS_HeaveCore')==int(m.i==64),m.name
        trails=[n for n in systems if n in ('NS_GS_Flight','NS_GS_Mantle')]
        assert trails==(['NS_GS_Flight' if m.height else 'NS_GS_Mantle'] if abs(m.distance)>=5 else []),m.name
        plants=int(m.i not in (3,57))+int(bool(m.height) and len(bursts.beats(m))==1 and m.impact-m.stop>.065)
        assert sum(n in ('NS_GS_Plant','NS_GS_Stomp') for n in systems)==plants,m.name
        for cue in cues:
            path=cue.export_text()
            effect=g(cue,'niagara_system') or g(cue,'world_burst_mesh')
            folder=bursts.PARTICLES if g(cue,'niagara_system') else bursts.MESHES
            assert effect and effect.get_path_name().rsplit('/',1)[0]==folder,m.name
            assert not any(t in path for t in ('Eclipse','Spellblade','Free_Magic')),m.name
            ground=key(g(cue,'cue_tag'))==fx['accent'] and m.i not in (3,46,57,72)
            assert bool(g(cue,'surface_only_release'))==ground,m.name
            assert (g(cue,'energy_radius_cm')>0)==ground,m.name
            if key(g(cue,'cue_tag'))=='PresentationCue.Combat.Travel':
                assert g(cue,'echo_spacing_cm')>=65 and g(cue,'vanish_speed_cm_per_sec')>=750 and g(cue,'surface_radiance').b<.01, path
        strokes=[c for c in cues if g(c,'world_burst_mesh')]
        labels={label:'SM_GS_'+label for label,_,_ in bursts.beats(m)}
        plan=list(bursts.release(m,labels))
        assert len(strokes)==len(plan),m.name
        for cue,(name,seconds,_,offset,yaw,scale) in zip(strokes,plan):
            mesh=g(cue,'world_burst_mesh')
            expected='M_GS_Wheel' if m.i in WAVES else 'M_GS_Heave' if m.i==64 else 'M_GS_Rim'
            assert mesh.get_name()==name and mesh.get_num_sections(0)==1,m.name
            assert mesh.get_material(0) and mesh.get_material(0).get_path_name()==f'{bursts.MATERIALS}/{expected}.{expected}',name
            if m.i==64:
                assert mesh.get_num_lods()==len(bursts.HEAVE_SCREENS)
                for level in range(mesh.get_num_lods()):
                    assert mesh.get_num_sections(level)==1
                    assert mesh.get_num_triangles(level)==len(bursts.draw(m,'Heave64',level).f)//3
            assert abs(g(cue,'burst_seconds')-seconds)<.0001,m.name
            frame=g(cue,'relative_transform')
            assert (frame.translation-u.Vector(*offset)).length()<.001,m.name
            assert (frame.scale3d-u.Vector(*scale)).length()<.0001,m.name
            # Equivalent quaternions may have opposite signs after saving.
            q=frame.rotation
            dot=q.z*math.sin(math.radians(yaw)*.5)+q.w*math.cos(math.radians(yaw)*.5)
            assert abs(abs(dot)-1)<.0001,m.name
        assert {key(g(r,'input_tag')):key(g(r,'target_node_tag')) for r in g(node,'transitions')}=={
            raw(k):'Combo.Greatsword.Arts.'+v for k,v in m.links.items()}
        events=anim.get_animation_notify_events(mont)
        contacts=[g(e,'notify') for e in events if isinstance(g(e,'notify'),u.Project_JAnimNotify_EffectContact)]
        assert len(contacts)==len(m.contacts),(m.name,len(contacts))
        assert g(a,'use_flying_movement_mode_for_root_motion')==bool(m.height),m.name
        limits=g(a,'contact_limits')
        assert (g(limits,'max_endpoint_cm'),g(limits,'max_radius_cm'))==(MAX_ENDPOINT_CM,MAX_RADIUS_CM)
        for index,(notify,(_,shapes,sweep,anchor)) in enumerate(zip(contacts,m.contacts)):
            assert g(notify,'sample_index')==index and g(notify,'attack')==a,m.name
            assert g(notify,'seed_passage')==bool(sweep and index==0),m.name
            assert (g(notify,'sweep_passage'),g(notify,'keep_release_frame'),g(notify,'require_floor'))==(sweep,anchor,bool(m.height)),m.name
            strokes=g(notify,'strokes')
            assert len(strokes)==len(shapes),m.name
            for stroke,(x,y,ex,ey,r) in zip(strokes,shapes):
                assert (g(stroke,'start')-u.Vector(100*x,100*y,-6)).length()<.01,m.name
                assert (g(stroke,'end')-u.Vector(100*ex,100*ey,-6)).length()<.01,m.name
                assert abs(g(stroke,'radius')-100*r)<.01,m.name
        total+=len(contacts)
        assert bool(fx['events'](mont,u.Project_JAnimNotifyState_ComboWindow))==bool(m.links),m.name
    u.log(f'GS_VERIFIED nodes={len(nodes)} transitions={sum(len(m.links) for m in ARTS)} contacts={total} keys={len(STARTS)}')

if __name__=='__main__':
    refresh='-BladeContactsOnly' in u.SystemLibrary.get_command_line().split()
    if not check and refresh:
        refresh_blades()
    elif not check:
        fronts=bursts.load_fronts()
        build()
    verify()
    if check:
        from CombatEffectPolicy import run as verify_effects
        verify_effects()
    if not check:
        # Publish the style only after all referenced assets have been validated and saved.
        saves={**fx['dirty'],**pending}
        for obj in saves.values():
            if obj not in (style,mapping):assert assets.save_loaded_asset(obj,False),obj
        if not refresh:
            for obj in [mapping,style]:assert assets.save_loaded_asset(obj,False),obj
        u.log('GS_SAVED '+str(len(saves)))
