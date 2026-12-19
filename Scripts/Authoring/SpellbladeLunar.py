"""Bake variants without donor melee notifies. Only authored stations deal damage."""
import math
import re
import unreal as u
from LunarGeometry import FRONTS, DASH, SAVE, USE, samples
from SpellbladeRoutes import stride, discharge
import CombatMotionDetails
import LunarBursts

LIMITS='/Game/DataAssetSets/AttackDefinition/Spellblade/Arts/DA_SB_LunarLimits'
def author(m,a,mont,clip,fx,profile_path,particle_path,travel,burst):
    g,put,tag=fx['prop'],fx['assign'],fx['tag']
    lib=u.Project_JAssetMigrationLibrary
    n=m.name
    # Rebuild even on re-bake so the donor cannot reintroduce sweep, ground or combo events.
    assert lib.rebind_attack_variant(a,mont,clip),n
    anim=fx['anim']
    for track in anim.get_animation_notify_track_names(mont):
        anim.remove_animation_notify_events_by_track(mont,track)
    assert not anim.get_animation_notify_events(mont),n
    for meta in anim.get_meta_data(mont):
        if isinstance(meta,u.Project_JMontageLocomotionHandoff):
            put(meta,'recovery_start',max(m.window,g(meta,'recovery_start')))
            put(meta,'recovery_blend_time',min(g(meta,'recovery_blend_time'),mont.get_play_length()-g(meta,'recovery_start')-.03))
    limits=fx['data'](LIMITS,u.Project_JContactLimits)
    if g(limits,'max_endpoint_cm')!=1800. or g(limits,'max_radius_cm')!=230.:
        limits.modify()
        put(limits,'max_endpoint_cm',1800.)
        put(limits,'max_radius_cm',230.)
        assert fx['assets'].save_loaded_asset(limits,False)
    origin,forward=SAVE.get(n,('None',0.))
    using,cost=USE.get(n,('None',0))
    assert not g(a,'additional_melee_trajectories')
    for field,value in dict(montage=mont,melee_trajectory=u.Project_JMeleeTrajectory(),ground_strike=u.Project_JGroundStrikeSpec(),
            lock_locomotion_during_action=True,contact_limits=limits,save_origin=origin,origin_forward_cm=forward,
            use_origin=using,origin_cost=cost,aim_from_origin=n=='Refract',recall_to_owner=n=='Recall',
            return_distance_cm=900. if n=='Reverse' else 0.,preserve_entry_heading=n in ('RearArc','Traverse'),
            frontal_guard_seconds=.25 if n=='Ward' else 0.).items():
        put(a,field,value)
    track='LunarContact'
    if track not in map(str,anim.get_animation_notify_track_names(mont)):
        anim.add_animation_notify_track(mont,track)
    stations=list(samples(m))
    for index,(t,shapes) in enumerate(stations):
        notify=anim.add_animation_notify_event(mont,track,t,u.Project_JAnimNotify_EffectContact)
        strokes=[]
        for x,y,ex,ey,r in shapes:
            stroke=u.Project_JEffectStroke()
            put(stroke,'start',u.Vector(x,y,-12))
            put(stroke,'end',u.Vector(ex,ey,-12))
            put(stroke,'radius',float(r))
            strokes.append(stroke)
        # Index zero writes the seam. Moving attacks finish the seam at their destination.
        sample=(index+1)%len(stations) if n in DASH else index
        for field,value in dict(attack=a,sample_index=sample,actor_space=True,strokes=strokes,
                sweep_passage=n in DASH or n=='Ward',seed_passage=n=='Ward',
                keep_release_frame=n not in DASH and n!='Ward').items():
            put(notify,field,value)
    fx['notify'](mont,u.Project_JAnimNotifyState_ComboWindow,m.window,.21)
    cues=[]
    def emit(c,t,d=.065):
        cues.append(c)
        cue_tag=str(u.GameplayTagLibrary.get_tag_name(g(c,'cue_tag')))
        fx['notify'](mont,u.Project_JAnimNotifyState_CombatPresentationCue,t,d,cue_tag)
    start,x,duration=FRONTS[n]
    if n!='Ward':
        emit(fx['ribbon'](),max(.04,start-.105),.32)
    if n in DASH:
        emit(fx['cue'](travel,particle_path+'Wake','CHARACTER_MESH',socket='root',
                       location=(0,0,82),looping=True),m.start,m.stop-m.start)
        arrival=next(i/120 for i in range(math.ceil(m.stop*120)+1) if stride(m,i/120)[0]>=.952)
    else:
        arrival=start+duration*.42
    flash=fx['cue'](burst,particle_path+discharge(m),'WORLD',
            location=(x,250 if n=='Gate' else 0,-39),scale=.73 if n=='Ward' else 1.45)
    anchored=n in USE and n!='Reverse'
    if anchored:
        flash.import_text(flash.export_text().replace('bUseContactFrame=False','bUseContactFrame=True'))
        assert g(flash,'use_contact_frame')
    emit(flash,arrival)
    mesh=LunarBursts.build('Fork' if n=='ForkL' else n)
    c=u.Project_JCombatVFXCueDefinition()
    c.import_text(f'(CueTag={tag(fx["accent"]).export_text()},WorldBurstMesh="{mesh.get_path_name()}",'
                  f'BurstSeconds={duration/m.rate},AttachmentTarget=World,bUseContactFrame={anchored})')
    assert g(c,'world_burst_mesh')==mesh
    emit(c,start)
    if n in ('Void','Rupture','Collapse','Gate','Crescent','Fork','ForkL'):
        # A second actual ground release instead of cloning the full screen effect.
        x2,y2={'Gate':(x,-250),'Crescent':(1580,0),'Fork':(0,0),'ForkL':(0,0)}.get(n,(-x,0))
        c=fx['cue']('PresentationCue.Combat.Release',particle_path+'Shear','WORLD',
                    location=(x2,y2,-47),scale=1.32)
        c.import_text(re.sub('EnergyRadiusCm=[0-9.]+','EnergyRadiusCm=244.',c.export_text()).replace('bUseContactFrame=False',f'bUseContactFrame={anchored}'))
        emit(c,.448 if n.startswith('Fork') else start+duration*(.67 if n=='Crescent' else .41))
    CombatMotionDetails.bind(n,cues)
    return a,fx['profile'](profile_path,cues)

def verify_lunar(m,a,p,fx):
    g=fx['prop']
    assert not g(g(a,'melee_trajectory'),'enabled')
    events=fx['anim'].get_animation_notify_events(g(a,'montage'))
    contacts=[g(e,'notify') for e in events if isinstance(g(e,'notify'),u.Project_JAnimNotify_EffectContact)]
    assert len(contacts)==len(list(samples(m)))<=8,m.name
    assert not any(isinstance(g(e,'notify_state_class'),u.Project_JAnimNotifyState_MeleeHit) for e in events),m.name
    for i,(contact,(_,shapes)) in enumerate(zip(contacts,samples(m))):
        expected=(i+1)%len(contacts) if m.name in DASH else i
        assert g(contact,'sample_index')==expected and g(contact,'attack')==a,m.name
        assert g(contact,'seed_passage')==(m.name=='Ward')
        assert len(g(contact,'strokes'))==len(shapes)
        for stroke,(x,y,ex,ey,r) in zip(g(contact,'strokes'),shapes):
            assert (g(stroke,'start')-u.Vector(x,y,-12)).length()<.01,m.name
            assert (g(stroke,'end')-u.Vector(ex,ey,-12)).length()<.01,m.name
            assert abs(g(stroke,'radius')-r)<.01,m.name
    assert str(g(a,'save_origin'))==SAVE.get(m.name,('None',0))[0],m.name
    assert str(g(a,'use_origin'))==USE.get(m.name,('None',0))[0],m.name
    assert g(a,'frontal_guard_seconds')==(.25 if m.name=='Ward' else 0.)
    assert g(a,'origin_cost')==USE.get(m.name,('',0))[1]
    accent,=[c for c in g(p,'cues') if g(c,'world_burst_mesh')]
    assert g(accent,'use_contact_frame')==(m.name in USE and m.name!='Reverse')
