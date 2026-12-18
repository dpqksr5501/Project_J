"""Fixed 30 fps Play-In-Editor regression. Run with -benchmark -fps=30 -UseFixedTimeStep."""
from pathlib import Path
import json
import os
import runpy
import unreal as u

os.environ['PROJECT_J_DIRECTED_MAP']='/Game/ThirdPerson/Lvl_ThirdPerson'
base=runpy.run_path(str(Path(__file__).with_name('Verify-DirectedSkillEffectsPIE.py')))
from PlayerLocomotionRegression import prepare_open_floor
report=base['report']
out=base['output']
frames=out.with_suffix('')
frames.mkdir(exist_ok=False)


def run(world,pawn,pc):
    restore=prepare_open_floor(world,pawn)
    floor=next(a for a in u.GameplayStatics.get_all_actors_of_class(world,u.StaticMeshActor)
               if a.get_actor_label()=='Floor')
    anim=pawn.get_mesh().get_anim_instance()
    def cmd(s):
        u.SystemLibrary.execute_console_command(world,s,pc)
    def wait(n):
        for _ in range(n):yield
    def visible(cls):
        return [m for m in u.ObjectIterator(cls) if m.get_world()==world and m.is_visible()]
    def imprints():
        return [d for d in visible(u.DecalComponent) if d.get_decal_material()
                and d.get_decal_material().get_base_material().get_name()=='M_CombatSurface']
    def read():
        ghosts=[m for m in visible(u.PoseableMeshComponent) if m.component_has_tag('CombatPoseEcho')]
        vols=[m for m in visible(u.StaticMeshComponent) if m.component_has_tag('CombatVolume') and m.static_mesh]
        return ghosts,vols
    for setting in ('DisableAllScreenMessages','r.MotionBlurQuality 0','r.ScreenPercentage 100','t.MaxFPS 0','r.SetRes 1280x720w'):
        cmd(setting)
    arm=pawn.get_component_by_class(u.SpringArmComponent)
    def framing(mode):
        report.setdefault('camera_cm',{})[mode]=round(arm.target_arm_length,2)
        if '-DetailShots' in u.SystemLibrary.get_command_line().split():
            target=frames/(mode+'.png')
            cmd(f'shot -nosuffix filename="{target.as_posix()}"')
    pc.set_control_rotation(u.Rotator(pitch=-21,yaw=0))
    yield from wait(66)
    framing('walk')
    yield
    if not pawn.is_combat_mode_active():
        base['local_inputs'](world).inject_input_vector_for_action(u.load_asset('/Game/Input/Actions/IA_ToggleCombat'),u.Vector(1,0,0),[],[])
    yield from wait(116)
    assert pawn.is_combat_mode_active()
    framing('fight')
    yield from wait(4)
    pc.set_control_rotation(u.Rotator(pitch=-19,yaw=0))
    report['detail']={}
    switches=('SurfaceDetail','PoseEcho','EnergyDetail','TravelPhase')
    def phase_count():
        return sum(1 for part in visible(u.SkeletalMeshComponent)
                   if part.get_overlay_material() and part.get_overlay_material().get_base_material().get_name()=='M_CombatTravel')
    materials={k:u.new_object(u.PhysicalMaterial,outer=floor,name=k) for k in ('Stone','Dirt','Snow')}
    for label,surface,mod,key,action in (
            ('side','Stone','A','F','FlankL'),('rush','Dirt','LeftShift','F','Eclipse'),
            ('turn','Snow','LeftShift','Q','Orbit'),('long','Stone','LeftShift','G','Horizon'),
            ('burst','Dirt','LeftShift','T','Nightfall'),('off','Stone','D','F','FlankR')):
        for cvar in switches:
            cmd('ProjectJ.Combat.'+cvar+(' 0' if label=='off' else ' 1'))
        floor.static_mesh_component.set_phys_material_override(materials[surface])
        yield from wait(18)
        start=pawn.get_actor_location()
        poses={}
        volumes=set()
        log=report['detail'][label]=dict(peak=0,meshes=[],moves=False,seen=False,decal=0,volumes=[],phase=0,marks=0)
        for i in range(148):
            if i==9:cmd('Input.+key '+mod)
            if i==11:cmd('Input.+key '+key)
            if i==13:
                cmd('Input.-key '+key)
                cmd('Input.-key '+mod)
            mont=anim.get_current_active_montage()
            if mont and mont.get_name().endswith('_'+action):log['seen']=True
            inspect=(12<=i<=43 if label!='burst' else 50<=i<=88)
            if inspect:
                marks=[d for d in visible(u.DecalComponent) if d.component_has_tag('CombatSeamMark')]
                if marks:
                    assert all(-125 < (d.get_world_location()-start).z < -60 for d in marks)
                    log['marks']=max(log['marks'],len(marks))
                log['phase']=max(log['phase'],phase_count())
                ghosts,vols=read()
                volumes.update(m.static_mesh.get_name() for m in vols)
                if len(ghosts)>log['peak']:
                    log['peak']=len(ghosts)
                    log['meshes']=[m.get_skinned_asset().get_name() for m in ghosts]
                for body in ghosts:
                    assert not body.is_component_tick_enabled() and not body.get_editor_property('replicates')
                    if body.get_skinned_asset()==pawn.get_mesh().get_skinned_asset():
                        point=body.get_world_location()
                        prev=poses.get(body.get_name())
                        if prev and (prev-point).length()<.1 and (point-pawn.get_actor_location()).length()>100:
                            log['moves']=True
                        poses[body.get_name()]=point
                decals=imprints()
                log['decal']=max(log['decal'],len(decals))
                if decals:
                    pigment=decals[0].get_decal_material().get_vector_parameter_value('Pigment')
                    log['color']=[round(v,2) for v in pigment.to_tuple()[:3]]
                if '-DetailShots' in u.SystemLibrary.get_command_line().split() and i%2==0:
                    target=frames/f'{label}_{i:04}.png'
                    cmd(f'shot -nosuffix filename="{target.as_posix()}"')
            yield
            if i>45 and log['seen'] and not anim.is_any_montage_playing():break
        log['volumes']=sorted(volumes)
        log['delta']=list((pawn.get_actor_location()-start).to_tuple())
        # The unspent seam can outlive both the movement montage and wisps.
        yield from wait(113 if label in ('side','rush','turn','long') else 43)
        log['left']=list(map(len,read()))
        assert not any(d.component_has_tag('CombatSeamMark') for d in visible(u.DecalComponent)),label
        log['phase_after']=phase_count()
        out.write_text(json.dumps(report,indent=2))
        u.log('ART_RESULT '+label+' '+str((log['peak'],log['volumes'],log['left'],log.get('color'))))
    floor.static_mesh_component.set_phys_material_override(None)
    for cvar in switches:cmd('ProjectJ.Combat.'+cvar+' 1')
    restore()
    for label,log in report['detail'].items():
        assert log['seen'] and log['left']==[0,0] and log['peak']<=22,label
        assert log['marks']=={'side':2,'rush':4,'turn':2,'long':5,'burst':0,'off':0}[label],label
        assert log['phase_after']==0 and log['phase']<=12,label
        assert bool(log['phase'])==(label not in ('off','burst')),label
        if label=='off':
            assert not log['peak'] and not log['volumes'] and not log['decal'],label
            continue
        if label!='burst':
            assert log['moves'] and log['peak']>=5,label
            assert 'SK_Spellblade_longblade' in log['meshes'],label
        assert 'SM_CombatScatter' in log['volumes'] and log['decal'],label
        if label in ('rush','turn','long','burst'):
            assert 'SM_CombatVortex' in log['volumes'],label
    assert [report['detail'][k]['color'][0] for k in ('side','rush','turn')]==[.26,.31,.65]
    report['passed']=True


base['tick'].__globals__['run']=run
