"""Predict a dash on the client. Verify server contact, remote movement and retirement."""
import json
import runpy
from pathlib import Path
import unreal as u
b=runpy.run_path(str(Path(__file__).with_name('Verify-TerrainStrikeNetworkPIE.py')))
report=b['report']
out=b['result']

def run(server,client,host,hpc,body,replica):
    pc=u.GameplayStatics.get_player_controller(client,0)
    pawn=u.GameplayStatics.get_player_pawn(client,0)
    auth,=[p for p in u.GameplayStatics.get_all_actors_of_class(server,u.Project_JPlayerCharacter)
           if p!=host and p.get_controller() is not None]
    now=lambda:u.GameplayStatics.get_time_seconds(server)
    def wait(t):
        end=now()+t
        while now()<end:yield
    def key(k,down):
        u.SystemLibrary.execute_console_command(client,"Input."+("+" if down else "-")+"key "+k,pc)
    from PlayerLocomotionRegression import prepare_open_floor
    restore=prepare_open_floor(server,auth)
    floor=next(a for a in u.GameplayStatics.get_all_actors_of_class(client,u.StaticMeshActor) if a.get_actor_label()=='Floor')
    scale=floor.get_actor_scale3d()
    floor.set_actor_scale3d(u.Vector(1200,1200,scale.z))
    yield from wait(.7)
    origin=auth.get_actor_location()
    rotation=u.Rotator(yaw=0)
    assert host.teleport(origin+u.Vector(230,350,4),rotation)
    pc.set_control_rotation(rotation)
    game=u.get_default_object(u.GameplayStatics)
    def dummy(x,y):
        tm=u.Transform(location=origin+u.Vector(x,y,-12))
        obj=game.call_method("BeginDeferredActorSpawnFromClass",(server,body.get_class(),tm,u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
        return game.call_method("FinishSpawningActor",(obj,tm))
    targets=[dummy(330,90),dummy(770,90),dummy(470,380)]
    if not pawn.is_combat_mode_active():
        b['local_inputs'](client).inject_input_vector_for_action(u.load_asset('/Game/Input/Actions/IA_ToggleCombat'),u.Vector(1,0,0),[],[])
    yield from wait(3.)
    assert pawn.is_combat_mode_active()
    report['start_error']=(auth.get_actor_location()-pawn.get_actor_location()).length()
    key('LeftShift',True)
    yield from wait(.12)
    key('F',True)
    yield from wait(.065)
    key('F',False)
    key('LeftShift',False)
    seen=[set(),set()]
    # Only the client is dashing. Its replica must never create a pose on the host.
    pose_peaks=[0,0]
    phasing=[False,False]
    def has_phase(p):
        material=p.get_mesh().get_overlay_material()
        return bool(material and material.get_base_material().get_name()=='M_CombatTravel')
    end=now()+2.6
    while now()<end:
        if now()>end-1.8:
            poses=[]
        else:
            poses=[m for m in u.ObjectIterator(u.PoseableMeshComponent)
                   if m.component_has_tag('CombatPoseEcho') and m.is_visible()]
        for i,world in enumerate((client,server)):
            pose_peaks[i]=max(pose_peaks[i],sum(m.get_world()==world for m in poses))
        for i,p in enumerate((pawn,auth)):
            phasing[i]|=has_phase(p)
            m=p.get_mesh().get_anim_instance().get_current_active_montage()
            if m:seen[i].add(m.get_name())
        yield
    def hits(actor):return actor.get_editor_property('strike_stats').get_editor_property('hit_count')
    peers=[p for p in u.GameplayStatics.get_all_actors_of_class(client,body.get_class())]
    report.update(montages=[sorted(v) for v in seen],pose_parts_client_host=pose_peaks,phase_client_host=phasing,
                  server=[hits(t) for t in targets],
                  client=[hits(min(peers,key=lambda p:(p.get_actor_location()-t.get_actor_location()).length())) for t in targets],
                  server_cm=(auth.get_actor_location()-origin).to_tuple(),
                  client_cm=(pawn.get_actor_location()-origin).to_tuple(),
                  final_error=(auth.get_actor_location()-pawn.get_actor_location()).length())
    assert all('AM_SB_Eclipse' in side for side in seen)
    assert pose_peaks[1]==0 and pose_peaks[0]<=22,pose_peaks
    assert not phasing[1] and not has_phase(pawn),phasing
    assert report['server']==report['client']==[1,1,0]
    assert report['final_error']<15. and abs(report['server_cm'][0]-2100)<45.
    def seam_count(world):
        return sum(c.get_world()==world and c.is_visible() and c.component_has_tag('CombatSeamMark')
                   for c in u.ObjectIterator(u.DecalComponent))
    # The cast belongs to the client. Only that view gets the optional
    # one-shot particles. Dedicated and headless tests can still check damage.
    rendered='-nullrhi' not in u.SystemLibrary.get_command_line().lower().split()
    def burst_counts():
        active=[c.get_world() for c in u.ObjectIterator(u.NiagaraComponent)
                if c.is_active() and c.get_asset() and c.get_asset().get_name()=='NS_SeamBreak']
        return [active.count(client),active.count(server)]
    def detonate(label):
        observe=rendered and label in ('reactivation','spent','expired')
        if observe:
            assert burst_counts()==[0,0],label
            peak=[0,0]
            sample=now()
        key('RightMouseButton',True)
        yield from wait(.08)
        key('RightMouseButton',False)
        end=now()+1.65
        found=False
        while now()<end:
            montage=auth.get_mesh().get_anim_instance().get_current_active_montage()
            found |= bool(montage and montage.get_name().endswith('_RightAttack'))
            if observe and now()>=sample:
                peak=list(map(max,peak,burst_counts()))
                sample=now()+.06
            yield
        assert found,label
        if observe:
            report.setdefault('seam_bursts_client_host',{})[label]=peak
            assert peak==[int(label=='reactivation'),0] and burst_counts()==[0,0],(label,peak)
        report[label]={'server':[hits(t) for t in targets],
                       'client':[hits(min(peers,key=lambda p:(p.get_actor_location()-t.get_actor_location()).length())) for t in targets]}
        out.write_text(json.dumps(report,indent=2))
    report['seams_before']=[seam_count(w) for w in (client,server)]
    # At most five short ground projections for a local 21m dash. Remote viewers
    # can cull the effect or spend at most two projections.
    assert report['seams_before'][0]==5 and report['seams_before'][1]<=2,report
    yield from detonate('reactivation')
    assert report['reactivation']['server']==report['reactivation']['client']==[2,2,0],report
    yield from detonate('spent')
    assert report['spent']==report['reactivation']
    assert not seam_count(client)
    def dash(button,case):
        start=auth.get_actor_location()
        key('LeftShift',True)
        yield from wait(.11)
        key(button,True)
        yield from wait(.06)
        key(button,False)
        key('LeftShift',False)
        yield from wait(2.55)
        assert not has_phase(pawn) and not has_phase(auth),case
        report[case]=dict(server=(auth.get_actor_location()-start).to_tuple(),
                          client=(pawn.get_actor_location()-start).to_tuple(),
                          error=(auth.get_actor_location()-pawn.get_actor_location()).length())
        assert report[case]['error']<15., report[case]
        return report[case]['server'][0]
    # Keep the two physical capsules apart. The dummy body still intersects
    # the seam's 96 cm half width, without deflecting the free-distance run.
    origin=auth.get_actor_location()
    across=[dummy(x,96) for x in (310,1580,3100)]
    assert abs((yield from dash('G','horizon'))-3400)<45.
    report['horizon_contacts']=[hits(t) for t in across]
    assert report['horizon_contacts']==[1,1,1],report
    assert seam_count(client)>0
    # Enter after the blade passed, while the seam is live. Only an
    # erroneous post-expiry detonation can damage this fourth body.
    expired=dummy(1910,92)
    yield from wait(2.)
    assert not seam_count(client)
    yield from detonate('expired')
    report['expired_hits']=hits(expired)
    assert not report['expired_hits']
    assert [hits(t) for t in across]==report['horizon_contacts']
    if '-CheckReplacement' in u.SystemLibrary.get_command_line().split():
        # A second writer must retire a previous long passage, including its
        # damage. Retreat before the explosion so the sword cannot reach either.
        origin=auth.get_actor_location()
        retired=dummy(205,90)
        assert abs((yield from dash('F','original'))-2100)<45.
        assert hits(retired)==1 and seam_count(client)==5
        origin=auth.get_actor_location()
        cross=dummy(153,204)
        key('F',True)
        yield from wait(.075)
        key('F',False)
        yield from wait(1.08)
        assert seam_count(client)==2 and hits(cross)==0
        key('S',True)
        yield from wait(.097)
        key('R',True)
        yield from wait(.09)
        key('R',False)
        key('S',False)
        yield from wait(2.1)
        report['replacement']=dict(retired=hits(retired),cross=hits(cross),marks=seam_count(client),
            retreat=(auth.get_actor_location()-origin).x)
        assert -1680 < report['replacement']['retreat'] < -1520
        assert hits(retired)==1 and hits(cross)==1 and seam_count(client)==0
    origin=auth.get_actor_location()
    for world in (server,client):
        tm=u.Transform(location=origin+u.Vector(510,0,12),scale=u.Vector(.5,9,5))
        wall=game.call_method("BeginDeferredActorSpawnFromClass",(world,u.StaticMeshActor.static_class(),tm,u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
        wall.static_mesh_component.set_mobility(u.ComponentMobility.MOVABLE)
        wall.static_mesh_component.set_static_mesh(u.load_asset('/Engine/BasicShapes/Cube'))
        wall.static_mesh_component.set_collision_profile_name('BlockAll')
        game.call_method("FinishSpawningActor",(wall,tm))
    behind=dummy(640,0)
    yield from wait(.4)
    assert 385 < (yield from dash('F','wall')) < 485
    report['behind_wall']=hits(behind)
    assert report['behind_wall']==0
    def check_wall():
        begin=auth.get_actor_location()
        end=behind.get_actor_location()
        hit=u.SystemLibrary.line_trace_single(server,begin,end,u.TraceTypeQuery.TRACE_TYPE_QUERY1,False,
                                             [auth,behind],u.DrawDebugTrace.NONE,True)
        report.setdefault('cover',[]).append(dict(visible_wall=bool(hit and hit.to_tuple()[0]),
            source=(begin-origin).to_tuple(),target=(end-origin).to_tuple(),hits=hits(behind),
            lines=seam_count(server)))
    check_wall()
    yield from detonate('covered')
    check_wall()
    # Exercise the same physical slash again with no remaining seam.
    yield from detonate('covered_plain')
    check_wall()
    assert all(s['visible_wall'] for s in report['cover'])
    assert hits(behind)==0
    restore()
    floor.set_actor_scale3d(scale)
    report['passed']=True
b['tick'].__globals__['run']=run
