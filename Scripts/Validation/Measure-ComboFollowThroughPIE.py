"""Review the blade at combo handoff in isolated Spellblade PIE at 60 fps.
-ComboShots adds stills of live buffered attacks. The uninterrupted traces
then play montages directly to measure what a transition would leave out.
Blade speed is a review aid, never a runtime unlock condition.
"""
import json
import os
from pathlib import Path
import runpy
import unreal as u

os.environ['PROJECT_J_DIRECTED_MAP']='/Game/ThirdPerson/Lvl_ThirdPerson'
base=runpy.run_path(str(Path(__file__).with_name('Verify-DirectedSkillEffectsPIE.py')))
from PlayerLocomotionRegression import prepare_open_floor
out=base['output']
report=base['report']
shots='-ComboShots' in u.SystemLibrary.get_command_line().split()
def g(obj,key):return obj.get_editor_property(key)

def run(world,pawn,pc):
    restore=prepare_open_floor(world,pawn)
    def cmd(s):u.SystemLibrary.execute_console_command(world,s,pc)
    def frames(n):
        for _ in range(n):yield
    mesh=pawn.get_mesh()
    anim=mesh.get_anim_instance()
    weapon=pawn.get_component_by_class(u.Project_JWeaponPresentationComponent)
    owner=pawn.get_component_by_class(u.Project_JCombatPresentationComponent)
    graph=u.load_asset('/Game/DataAssetSets/Combo/Spellblade/DA_Combo_Spellblade_Longblade')
    cmd('DisableAllScreenMessages')
    cmd('r.MotionBlurQuality 0')
    pc.set_control_rotation(u.Rotator(pitch=-24,yaw=0))
    if not pawn.is_combat_mode_active():
        base['local_inputs'](world).inject_input_vector_for_action(u.load_asset('/Game/Input/Actions/IA_ToggleCombat'),u.Vector(1,0,0),[],[])
    yield from frames(175)
    assert pawn.is_combat_mode_active() and weapon.get_spawned_weapon()
    now=lambda:u.GameplayStatics.get_time_seconds(world)
    report.update(stills={},traces={})
    if '-ComboFinalBeat' in u.SystemLibrary.get_command_line().split():
        # E3 is already returning the sword when the fourth strike can start.
        # Sample the real queued transition separately from solo playback.
        marks={'Flurry_3':[.51,.83,.89],'Flurry_4':[.035,.12,.2]}
        sent=set()
        report['chain']=[]
        for i in range(310):
            if i in (0,47,101,155):cmd('Input.+key E')
            if i in (4,51,105,159):cmd('Input.-key E')
            m=anim.get_current_active_montage()
            if m:
                name=m.get_name().split('Longblade_')[-1]
                t=anim.montage_get_position(m)
                if name in marks:
                    sent.add(name)
                    tip=weapon.get_weapon_socket_transform('WeaponGroundProbe_Tip')
                    pos=u.MathLibrary.inverse_transform_location(mesh.get_world_transform(),tip.translation)
                    report['chain'].append([name,round(t,5),pos.to_tuple()])
                    if shots and marks[name] and t>=marks[name][0]:
                        path=out.with_name(out.stem+'-'+name+'-'+str(i)+'.png')
                        cmd(f'shot -nosuffix filename="{path.as_posix()}"')
                        report['stills'][path.name]=round(t,4)
                        marks[name].pop(0)
            yield
        restore()
        report['passed']=sent==set(marks) and (not shots or not any(marks.values()))
        return
    if shots:
        for key,first,second,press,marks in [
            ('LeftMouseButton','BasicCut01','BasicCut02',.50,[.39,.55,.665]),
            ('E','Flurry_1','Flurry_2',.78,[.49,.79,.95])]:
            cmd('Input.+key '+key)
            yield from frames(4)
            cmd('Input.-key '+key)
            queued=False
            entered=False
            for i in range(155):
                m=anim.get_current_active_montage()
                if m:
                    name=m.get_name().split('Longblade_')[-1]
                    t=anim.montage_get_position(m)
                    if name==first and t>=press and not queued:
                        cmd('Input.+key '+key)
                        queued=True
                        release=i+3
                    if queued and i==release:cmd('Input.-key '+key)
                    if (name==first and marks and t>=marks[0]) or (name==second and not entered and t>=.055):
                        path=out.with_name(out.stem+'-'+name+'-'+str(i)+'.png')
                        cmd(f'shot -nosuffix filename="{path.as_posix()}"')
                        report['stills'][path.name]=round(t,4)
                        if name==first: marks.pop(0)
                        else: entered=True
                if entered and not anim.is_any_montage_playing():break
                yield
            assert queued and entered and not marks,first
            yield from frames(28)
    for node in g(graph,'nodes'):
        edges=g(node,'transitions')
        if not edges:continue
        a=g(node,'attack_definition')
        name=a.get_name().removeprefix('DA_Attack_Spellblade_Longblade_').removeprefix('DA_Attack_SB_')
        m=g(a,'montage')
        event,=[e for e in u.AnimationLibrary.get_animation_notify_events(m)
                if isinstance(g(e,'notify_state_class'),u.Project_JAnimNotifyState_ComboWindow)]
        open_at=u.AnimationLibrary.get_anim_notify_event_trigger_time(event)+min(g(r,'open_delay') for r in edges)
        speed=g(a,'play_rate')*g(m,'rate_scale')
        owner.begin_attack_presentation(g(a,'attack_tag'))
        assert anim.montage_play(m,g(a,'play_rate'))>0,name
        start=now()
        last=0.
        prev=start
        points=[]
        while now()-start<m.get_play_length()/speed+.1:
            yield
            t=anim.montage_get_position(m)
            if t<=0 and last>0:t=last+(now()-prev)*speed
            last,prev=t,now()
            if t>open_at+.20:break
            if t<open_at-.52:continue
            row=[round(t,5)]
            for s in ('WeaponGroundProbe_Tip','WeaponGrip_R'):
                pose=weapon.get_weapon_socket_transform(s)
                assert pose,(name,s)
                point=u.MathLibrary.inverse_transform_location(mesh.get_world_transform(),pose.translation)
                row.append([round(f,2) for f in point.to_tuple()])
            points.append(row)
        assert points and points[-1][0]>=open_at-.001,name
        report['traces'][name]=dict(open=round(open_at,4),points=points)
        anim.montage_stop(.04,m)
        yield from frames(8)
        if len(report['traces'])%10==0:
            u.log('ART_RESULT blade samples '+str(len(report['traces'])))
            out.write_text(json.dumps(report))
    restore()
    report['passed']=len(report['traces'])==60

base['tick'].__globals__['run']=run
