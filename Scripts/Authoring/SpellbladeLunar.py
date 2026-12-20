"""Bake variants without donor melee notifies. Only authored stations deal damage."""
import math
import re
import unreal as u
from BladeMotionWindow import authored_window
from LunarGeometry import DASH, SAVE, USE, SEED_ONLY, RADIAL, release, samples, sweeps
from SpellbladeRoutes import STEPS, stride, discharge, EXITS
import CombatMotionDetails
import LunarBursts

LIMITS='/Game/DataAssetSets/AttackDefinition/Spellblade/Arts/DA_SB_LunarLimits'

def fit_trail(move, montage, cues, fx, *, verify=False):
    """Own only the sword ribbon. A dash, release or contact has its own clock."""
    get = fx['prop']
    tag = fx['weapon_trail']
    marker = fx['tag'](tag).export_text()
    def tagged(obj):
        return get(obj,'cue_tag').export_text() == marker
    matching = [c for c in cues if tagged(c)]
    assert all(get(c,'niagara_system') == fx['load'](fx['trail']) for c in matching), move.name
    window = authored_window(move)
    if window:
        start, end = window
        assert end <= montage.get_play_length() + .0001, move.name
    if verify:
        events = fx['events'](montage, u.Project_JAnimNotifyState_CombatPresentationCue)
        stored = [(t,t+d) for t,d,state in events if tagged(state)]
        assert len(stored) == len(matching) == int(bool(window)), move.name
        if window:
            assert all(abs(x-y)<.002 for x,y in zip(stored[0],window)), (move.name,stored,window)
        return False
    fx['sweep_window'](montage, start if window else None, tag, end-start if window else 0.)
    if len(matching) == int(bool(window)):
        return False
    cues[:] = [c for c in cues if not tagged(c)]
    if window:
        cues.insert(0,fx['ribbon']())
    return True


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
            use_origin=using,origin_cost=cost,chain_token_only=bool(cost and n!="Reverse"),
            aim_from_origin=False,recall_to_owner=False,
            return_distance_cm=1200. if n=='Reverse' else 0.,preserve_entry_heading=False,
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
                sweep_passage=sweeps(m,sample),seed_passage=n in SEED_ONLY,
                require_floor=sample==0 and n in ('GroundGush','Hammer','Downstroke'),
                keep_release_frame=False).items():
            put(notify,field,value)
    if m.window:fx['notify'](mont,u.Project_JAnimNotifyState_ComboWindow,m.window,EXITS.get(n,(0.,.21))[1])
    cues=[]
    def emit(c,t,d=.065):
        cues.append(c)
        cue_tag=str(u.GameplayTagLibrary.get_tag_name(g(c,'cue_tag')))
        fx['notify'](mont,u.Project_JAnimNotifyState_CombatPresentationCue,t,d,cue_tag)
    start=release(m)
    fit_trail(m,mont,cues,fx)
    if n in DASH:
        yaw=math.degrees(math.atan2(m.right,m.forward))
        emit(fx['cue'](travel,particle_path+'Wake','CHARACTER_MESH',socket='root',
                       location=(0,0,82),yaw=yaw,looping=True),m.start,m.stop-m.start)
        arrival=next(i/120 for i in range(math.ceil(m.stop*120)+1) if stride(m,i/120)[0]>=.952)
    else:
        arrival=start+.064
    # Steps leave a wake but no attack flash or damaging release.
    if n not in STEPS:
        power=.62 if n=='Ward' else 1.3 if n in RADIAL else 1.
        from EclipseImpact import GROUND
        if n in GROUND:
            from SpellbladeCataclysm import ground_cue
            emit(ground_cue(fx,n,burst),m.stop)
        else:
            emit(fx['cue'](burst,particle_path+discharge(m),'WORLD',
                          location=(0,0,-48),scale=power),arrival)
        mesh=LunarBursts.build(m)
        duration=.24 if n=='Ward' else .48 if n in RADIAL else .32
        c=u.Project_JCombatVFXCueDefinition()
        c.import_text(f'(CueTag={tag(fx["accent"]).export_text()},WorldBurstMesh="{mesh.get_path_name()}",'
                      f'BurstSeconds={duration},AttachmentTarget=World)')
        emit(c,start)
        if n in RADIAL or n in ('Crescent','Fork','Sundering','Gate','Traverse'):
            # Follow the caster instead of spawning a second burst at a guessed endpoint.
            emit(fx['cue']('PresentationCue.Combat.Release',particle_path+'Surge','WORLD',
                          location=(15,0,-60),scale=1.22),max(m.start,start-.07))
    CombatMotionDetails.bind(n,cues)
    return a,fx['profile'](profile_path,cues)

def verify_lunar(m,a,p,fx):
    g=fx['prop']
    fit_trail(m,g(a,'montage'),g(p,'cues'),fx,verify=True)
    assert not g(g(a,'melee_trajectory'),'enabled')
    events=fx['anim'].get_animation_notify_events(g(a,'montage'))
    contacts=[g(e,'notify') for e in events if isinstance(g(e,'notify'),u.Project_JAnimNotify_EffectContact)]
    assert len(contacts)==len(list(samples(m)))<=8,m.name
    assert not any(isinstance(g(e,'notify_state_class'),u.Project_JAnimNotifyState_MeleeHit) for e in events),m.name
    for i,(contact,(_,shapes)) in enumerate(zip(contacts,samples(m))):
        expected=(i+1)%len(contacts) if m.name in DASH else i
        assert g(contact,'sample_index')==expected and g(contact,'attack')==a,m.name
        assert g(contact,'sweep_passage')==sweeps(m,expected)
        assert g(contact,'seed_passage')==(m.name in SEED_ONLY)
        assert len(g(contact,'strokes'))==len(shapes)
        for stroke,(x,y,ex,ey,r) in zip(g(contact,'strokes'),shapes):
            assert (g(stroke,'start')-u.Vector(x,y,-12)).length()<.01,m.name
            assert (g(stroke,'end')-u.Vector(ex,ey,-12)).length()<.01,m.name
            assert abs(g(stroke,'radius')-r)<.01,m.name
    assert str(g(a,'save_origin'))==SAVE.get(m.name,('None',0))[0],m.name
    assert str(g(a,'use_origin'))==USE.get(m.name,('None',0))[0],m.name
    assert g(a,'frontal_guard_seconds')==(.25 if m.name=='Ward' else 0.)
    assert g(a,'origin_cost')==USE.get(m.name,('',0))[1]
    assert g(a,'chain_token_only')==(m.name in USE and m.name!='Reverse'),m.name
    accents=[c for c in g(p,'cues') if g(c,'world_burst_mesh')]
    assert len(accents)==int(m.name not in STEPS)
    assert not any(g(c,'use_contact_frame') for c in accents)
    if accents and not authored_window(m):
        assert g(accents[0],'world_burst_mesh') == LunarBursts.build(m,verify=True),m.name
