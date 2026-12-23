"""Rendered, physical input regression. Use a fresh standalone PIE process.
Add -CheckAttackEntries to -NoKitShots -UseFixedTimeStep -FPS=60 for continuity diagnostics.
"""
import math
import os
import runpy
import json
import sys
from pathlib import Path
import unreal as u

os.environ['PROJECT_J_DIRECTED_MAP']='/Game/ThirdPerson/Lvl_ThirdPerson'
base=runpy.run_path(str(Path(__file__).with_name('Verify-DirectedSkillEffectsPIE.py')))
from PlayerLocomotionRegression import prepare_open_floor
sys.path.insert(0,str(Path(__file__).parents[1]/'Authoring'))
from SpellbladeRoutes import MOVES, LUNAR_NAMES
report=base['report']
out=base['output']

def run(world,pawn,pc):
    restore=prepare_open_floor(world,pawn)
    anim=pawn.get_mesh().get_anim_instance()
    now=lambda:u.GameplayStatics.get_time_seconds(world)
    def cmd(s):u.SystemLibrary.execute_console_command(world,s,pc)
    def wait(seconds):
        end=now()+seconds
        while now()<end: yield
    def edge(button,down):
        k={'Shift':'LeftShift','LMB':'LeftMouseButton','RMB':'RightMouseButton'}.get(button,button)
        cmd('Input.'+('+' if down else '-')+'key '+k)
    def snap(name):
        if '-NoKitShots' in u.SystemLibrary.get_command_line().split(): return
        dest=out.with_name(out.stem+'-'+name+'.png')
        cmd(f'shot -nosuffix filename="{dest.as_posix()}"')
    def name():
        mont=anim.get_current_active_montage()
        return mont.get_name() if mont else ''
    def tap(key):
        edge(key,True)
        yield from wait(.05)
        edge(key,False)
    def prepare_followup():
        deadline=now()+1.5
        while not anim.get_current_active_montage() and now()<deadline:
            yield
        current=anim.get_current_active_montage()
        assert current,'No attack before follow-up input'
        window,=[e for e in u.AnimationLibrary.get_animation_notify_events(current)
            if isinstance(e.get_editor_property('notify_state_class'),u.Project_JAnimNotifyState_ComboWindow)]
        pos=u.AnimationLibrary.get_anim_notify_event_trigger_time(window)-.16
        deadline=now()+6.
        while anim.montage_get_position(current)<pos:
            assert anim.get_current_active_montage()==current and now()<deadline,current.get_name()
            yield
    def rest():
        end=now()+6.
        # GAS retains heavy finishers through blend out, after the active
        # montage query already returns None.
        while anim.is_any_montage_playing() and now()<end: yield
        assert not anim.is_any_montage_playing(), name()
        yield from wait(.15)
    def until(suffix):
        end=now()+1.5
        while not name().endswith('_'+suffix) and now()<end:yield
        return name().endswith('_'+suffix)
    def observe(m):
        # Check the visible payload in addition to the animation. Allow a
        # later release on a heavy strike and on a cold Niagara system.
        prefix='SM_Eclipse_'+m.source+'_0_'+m.motif
        system='NS_EclipseRuin' if m.name=='Nightfall' else None
        def near_release(f):
            # An earlier impact can still be simulating elsewhere in this PIE world.
            # Select the current forward strike on the flat test floor.
            heading=pawn.get_actor_forward_vector()
            distance=735.
            delta=f.get_world_location()-(pawn.get_actor_location()+heading*distance)
            return delta.x*delta.x+delta.y*delta.y<150.*150.
        # An attached system can be active yet reject every fast step. Check
        # its dynamic bounds during travel, before the independent break burst.
        verify_wake=m.name in ('Eclipse','Orbit','Horizon')
        wake_extent=0.
        end=now()+3.
        while now()<end and name().endswith('_'+m.name):
            if verify_wake and wake_extent<32.:
                for f in pawn.get_mesh().get_children_components(True):
                    if (isinstance(f,u.NiagaraComponent) and f.is_active() and f.get_asset()
                            and f.get_asset().get_name()=='NS_EclipseWake'):
                        wake_extent=max(wake_extent,u.SystemLibrary.get_component_bounds(f)[1].length())
            if system:
                found=any(f.get_world()==world and f.is_active() and f.get_asset()
                          and f.get_asset().get_name()==system and near_release(f)
                          for f in u.ObjectIterator(u.NiagaraComponent))
            else:
                found=any(f.is_visible() and f.static_mesh and f.static_mesh.get_name()==prefix
                          for f in pawn.get_components_by_class(u.StaticMeshComponent))
            if found:
                if verify_wake:
                    report.setdefault('wake_extent_cm',{})[m.name]=round(wake_extent,1)
                    if wake_extent<32.:
                        report['misses'].append(m.name+' empty movement wake')
                report.setdefault('visible',{})[m.name]=system or prefix
                if '-NoKitShots' not in u.SystemLibrary.get_command_line().split():
                    yield from wait(.16 if system else .085)
                    snap(m.name)
                return
            yield from wait(.025)
        report['misses'].append(m.name+' effect')
    cmd('DisableAllScreenMessages')
    cmd('Project_J.Combat.ComboDebug 1')
    cmd('r.MotionBlurQuality 0')
    pc.set_control_rotation(u.Rotator(pitch=-25,yaw=0))
    if not pawn.is_combat_mode_active():
        base['local_inputs'](world).inject_input_vector_for_action(u.load_asset('/Game/Input/Actions/IA_ToggleCombat'),u.Vector(1,0,0),[],[])
    yield from wait(3.)
    assert pawn.is_combat_mode_active()
    report['chain']=[]
    report['misses']=[]
    for index,(suffix,delay) in enumerate([('BasicCut01',.61),('BasicCut02',.69),('BasicCut03Ground',.52)]):
        if index==0: yield from tap('LMB')
        if not (yield from until(suffix)):
            report['misses'].append(suffix)
            break
        report['chain'].append(name())
        if index<2:
            began=now()
            yield from prepare_followup()
            yield from tap('LMB')
            delay-=(now()-began)*1.05
        yield from wait(delay/1.05)
        snap('Light'+str(index+1))
    yield from rest()
    for m in MOVES:
        # Body cuts, steps and their asymmetric chords run in Verify-SpellbladeBranchesPIE -Lunar.
        if not m.keys or m.name in LUNAR_NAMES:continue
        mod,button=m.keys.split('.')
        edge(mod,True)
        yield from wait(.055)
        start=pawn.get_actor_location()
        u.log('ART_KEY '+m.name)
        yield from tap(button)
        edge(mod,False)
        yield from wait(.115)
        first=name()
        matched=first.endswith('_'+m.name)
        if not matched:
            report['misses'].append(m.name)
        if matched:
            yield from observe(m)
        yield from rest()
        delta=pawn.get_actor_location()-start
        if matched and (abs(delta.x-m.forward)>25. or abs(delta.y-m.right)>25.):
            report['misses'].append(m.name+' displacement')
        report['attacks'][m.name]=dict(keys=m.keys,montage=first,x=round(delta.x,1),y=round(delta.y,1))
        out.write_text(json.dumps(report,indent=2))
    for first,button,second in [('F','LMB','Sweep'),('F','RMB','Reprise'),('F','F','Afterstep'),('Q','LMB','Turning')]:
        edge('Shift',True)
        yield from wait(.055)
        yield from tap(first)
        edge('Shift',False)
        yield from prepare_followup()
        yield from tap(button)
        if not (yield from until(second)):
            report['misses'].append(second)
        else:
            report['chain'].append(second)
            yield from observe(next(m for m in MOVES if m.name==second))
        yield from rest()
    yield from tap('F')
    if not (yield from until('Kick')): report['misses'].append('Kick')
    yield from rest()
    if '-NoKitShots' in u.SystemLibrary.get_command_line().split():
        # Exercise cross-family routing by fresh key edges, releasing
        # modifiers so follow-ups resolve to their ordinary commands.
        for entries in (
            [('LMB','BasicCut01'),('Shift.F','Eclipse'),('LMB','Sweep'),('E','Flurry_1')],
            [('Shift.F','Eclipse'),('F','Afterstep'),('RMB','Reprise')],
            [('Shift.Q','Orbit'),('LMB','Turning'),('LMB','BasicCut01')],
        ):
            observed=[]
            for chord,suffix in entries:
                if observed:yield from prepare_followup()
                keys=chord.split('.')
                if len(keys)==2:
                    edge(keys[0],True)
                    yield from wait(.05)
                yield from tap(keys[-1])
                if len(keys)==2:edge(keys[0],False)
                if not (yield from until(suffix)):
                    report['misses'].append([observed,suffix])
                    break
                observed.append(suffix)
            report.setdefault('routes',[]).append(observed)
            yield from rest()
        for key,suffix in [('Z','Focus'),('X','Mend'),('C','Haste')]:
            yield from tap(key)
            if not (yield from until(suffix)):
                report['misses'].append(suffix)
            yield from wait(.22)
            effects=[f for f in u.ObjectIterator(u.NiagaraComponent)
                     if f.get_world()==world and f.is_active() and f.get_asset()
                     and f.get_asset().get_name()=='NS_Free_Magic_Hit1' and f.get_attach_parent()
                     and f.get_attach_parent().get_owner()==pawn]
            report['buffs'][suffix]=[str(f.get_attach_socket_name()) for f in effects]
            if report['buffs'][suffix]!=['hand_l' if key=='X' else 'hand_r']:
                report['misses'].append(suffix+' cast')
            yield from rest()
    restore()
    report['passed']=not report['misses']

def check_entries(world, pawn, pc):
    """Observe the final mesh, including body IK. Keep diagnostics out of frame-time runs."""
    mesh = pawn.get_mesh()
    anim = mesh.get_anim_instance()
    joints = ['pelvis', 'spine_03', 'spine_05', 'head', 'upperarm_l', 'upperarm_r',
              'lowerarm_l', 'lowerarm_r', 'hand_l', 'hand_r', 'index_01_l', 'index_01_r']
    assert all(mesh.does_socket_exist(bone) for bone in joints)
    entries = report['entries'] = []
    previous, last = None, ''
    for frame, tick in enumerate(run(world, pawn, pc)):
        montage = anim.get_current_active_montage()
        name = montage.get_name() if montage else ''
        if name and name != last:
            entries.append(dict(montage=name, start=frame, samples=[]))
        pose = [mesh.get_socket_transform(b, u.RelativeTransformSpace.RTS_PARENT_BONE_SPACE)
                .rotation.to_tuple() for b in joints]
        assert all(math.isfinite(x) for q in pose for x in q)
        if previous and entries and frame - entries[-1]['start'] < 8:
            def step(a, b):
                dot = abs(sum(x*y for x, y in zip(a, b)))
                return round(math.degrees(2 * math.acos(min(1., dot))), 3)
            entries[-1]['samples'].append({b: step(x, y) for b, x, y in zip(joints, previous, pose)})
        previous, last = pose, name
        yield tick
    # Fast strokes may be intentional. Report candidates without changing skill acceptance.
    assert entries and all(len(row['samples']) >= 2 for row in entries)
    report['entry_peak_degrees'] = max(max(frame.values()) for row in entries for frame in row['samples'][:2])


base['tick'].__globals__['run'] = (check_entries if '-CheckAttackEntries' in u.SystemLibrary.get_command_line().split()
                                   else run)
