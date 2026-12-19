"""Exercise the new branches with fresh, physical key edges in a fixed 30fps PIE world.
-BranchShots captures a handful of representative contact poses, never a recording.
"""
from pathlib import Path
import json
import os
import runpy
import sys
import unreal as u

os.environ['PROJECT_J_DIRECTED_MAP']='/Game/ThirdPerson/Lvl_ThirdPerson'
args=u.SystemLibrary.get_command_line().split()
network='-ComboNet' in args
base=runpy.run_path(str(Path(__file__).with_name('Verify-TerrainStrikeNetworkPIE.py' if network else 'Verify-DirectedSkillEffectsPIE.py')))
from PlayerLocomotionRegression import prepare_open_floor
sys.path.insert(0,str(Path(__file__).parents[1]/'Authoring'))
report=base['report']
out=base['result' if network else 'output']
tests=[
 ('L L L F','BasicCut01 BasicCut02 BasicCut03Ground Overtake'),
 ('L L L B','BasicCut01 BasicCut02 BasicCut03Ground Backlash'),
 ('B L','RightAttack Slipcut'),
 ('B Q','RightAttack Mirror'),
 ('F L','Kick Skewer'),
 ('F B','Kick KickMoon'),
 ('Q L E','QuickSkill QuickFollow Undertow'),
 ('Q L B','QuickSkill QuickFollow Scatter'),
 ('G F','ShortDash Breakout'),
 ('E B','Flurry_1 Revolve'),
 ('E E F','Flurry_1 Flurry_2 Vault'),
 ('E E E B','Flurry_1 Flurry_2 Flurry_3 FinalEdge'),
 ('L.B F','ChordLunge Needle'),
 ('CapsLock.E B','Bash1 Split'),
 ('CapsLock.Q F','Twin1 Gyre'),
 ('W.E E','StarRun StarFall'),
 ('D.R B','HaloR Corona'),
 ('A.E E E LeftShift.R','WeaveL Flurry_2 Flurry_3 Rift'),
 ('W.R B','SkyDivide RightAttack'),
 ('L L R T','BasicCut01 BasicCut02 ChargeRelease Finisher'),
]
shots={'WeaveL':.24,'StarRun':.92,'StarFall':.54,'SkyDivide':.64,'Corona':.77,
       'Overtake':.54,'KickMoon':.53,'Vault':.5,'Gyre':.55,'Revolve':.57}

if '-Lunar' in args:
    tests=[
        ('V B','Crescent Recall'),
        ('V Q LeftShift.G G L','Crescent Refract Horizon RearArc BasicCut01'),
        ('LeftShift.V Q LeftShift.F F B','Fork Reverse Eclipse Afterstep Reprise'),
        ('LeftShift.A.V G','ForkL RearArc'),
        ('CapsLock.R E L','Gate Traverse Converge'),
        ('CapsLock.R L E','Gate Converge Traverse'),
        ('CapsLock.G B LeftShift.Q T','Void Collapse Orbit Finisher'),
        ('CapsLock.G R','Void Rupture'),
        ('S.G B','Ward WakeWave'),
        ('V LeftShift.F V E E R','Crescent Eclipse Recall Flurry_1 Flurry_2 ChargeRelease'),
        ('LeftShift.F B','Eclipse Reprise'),('G','ShortDash'),('CapsLock.V','GroundGush'),
        ('S.G L','Ward !'),('CapsLock.R L E L','Gate Converge Traverse !'),
        ('LeftShift.F V','Eclipse !'),
    ]
    shots={'Crescent':.62,'Recall':.51,'Refract':.5,'Fork':.54,'ForkL':.54,'Gate':.69,
           'Traverse':.5,'Converge':.51,'Void':.78,'Collapse':.43,'Rupture':.78,
           'RearArc':.46,'WakeWave':.53,'Ward':.14,'Reverse':.43}
    if '-LunarWaves' in args:
        tests=[tests[i] for i in (8,0,1,9)]
        shots={'Crescent':.52,'Recall':.44,'Refract':.47,'WakeWave':.47}
    if '-RepeatLunar' in args:
        tests=tests*3

def run(*params):
    if network:
        server,w,host,_,body,_=params
        pc=u.GameplayStatics.get_player_controller(w,0)
        p=u.GameplayStatics.get_player_pawn(w,0)
        auth,=[a for a in u.GameplayStatics.get_all_actors_of_class(server,u.Project_JPlayerCharacter)
               if a!=host and a.get_controller() is not None]
        floor=next(a for a in u.GameplayStatics.get_all_actors_of_class(w,u.StaticMeshActor)
                   if a.get_actor_label()=='Floor')
        floor.set_actor_scale3d(u.Vector(1200.,1200.,floor.get_actor_scale3d().z))
    else:
        w,p,pc=params
        server,auth=w,p
    restore=prepare_open_floor(server,auth)
    authority=auth.get_mesh().get_anim_instance()
    anim=p.get_mesh().get_anim_instance()
    def cmd(s):u.SystemLibrary.execute_console_command(w,s,pc)
    def edge(k,on):
        key={'L':'LeftMouseButton','B':'RightMouseButton'}.get(k,k)
        cmd('Input.'+('+' if on else '-')+'key '+key)
    def pause(n):
        for _ in range(n):yield
    def name():
        m=anim.get_current_active_montage()
        return m.get_name() if m else ''
    cmd('DisableAllScreenMessages')
    if '-BranchShots' in args:
        cmd('r.ScreenPercentage 100')
    cmd('r.MotionBlurQuality 0')
    if network:yield from pause(45)
    pc.set_control_rotation(u.Rotator(pitch=-27,yaw=0))
    if not p.is_combat_mode_active():
        base['local_inputs'](w).inject_input_vector_for_action(u.load_asset('/Game/Input/Actions/IA_ToggleCombat'),u.Vector(1,0,0),[],[])
    yield from pause(124)
    assert p.is_combat_mode_active()
    if '-Lunar' in args and '-nullrhi' not in args:
        weapon=p.get_component_by_class(u.Project_JWeaponPresentationComponent)
        deadline=u.GameplayStatics.get_time_seconds(w)+45.
        while not weapon.get_weapon_socket_transform('WeaponGroundProbe_Tip'):
            assert u.GameplayStatics.get_time_seconds(w)<deadline,'Weapon socket unavailable'
            yield
        yield from pause(45)
        pc.set_control_rotation(u.Rotator(pitch=-34,yaw=0))
    report.update(branches=[],misses=[])
    cmd('Project_J.Combat.ComboDebug 1')
    if '-BranchShots' in args:cmd('ProjectJ.Combat.Presentation.Debug 1')
    captured=set()
    for keys,expected in tests:
        observed=[]
        accepted=[]
        rejected=[]
        presses=[]
        down=[]
        steps=list(zip(keys.split(),expected.split(),strict=True))
        start=p.get_actor_location()
        release=-1
        press=6
        begin=-1
        next_position=None
        for i in range(820 if network else 285):
            stage=len(observed)
            if next_position is not None and anim.montage_get_position(current)>=next_position:
                press=i
                next_position=None
            if stage<len(steps) and i==press:
                key=steps[stage][0].split('.')
                if len(key)>1 and key[0]!='L':
                    for k in key[:-1]:
                        down.append(k)
                        edge(k,True)
            if stage<len(steps) and i==press+2:
                source=anim.get_current_active_montage()
                presses.append((steps[stage][0],name(),round(anim.montage_get_position(source),4) if source else 0.))
                for k in key[len(down):]:
                    edge(k,True)
                    down.append(k)
                release=i+2
            if down and i==release:
                for k in reversed(down):edge(k,False)
                down.clear()
            playing=authority.get_current_active_montage()
            if playing and (not accepted or accepted[-1]!=playing.get_name()):
                accepted.append(playing.get_name())
            if stage<len(steps) and steps[stage][1]=='!' and name() and not name().endswith('_'+observed[-1]):
                rejected.append(name())
            if stage<len(steps) and name().endswith('_'+steps[stage][1]):
                observed.append(steps[stage][1])
                begin=i
                if len(observed)<len(steps):
                    current=anim.get_current_active_montage()
                    window,=[e for e in u.AnimationLibrary.get_animation_notify_events(current)
                        if isinstance(e.get_editor_property('notify_state_class'),u.Project_JAnimNotifyState_ComboWindow)]
                    # Leave two ticks to press the chord and one for input routing.
                    next_position=u.AnimationLibrary.get_anim_notify_event_trigger_time(window)-.21
                    press=i+60
            if observed and '-BranchShots' in u.SystemLibrary.get_command_line().split():
                last=observed[-1]
                if last in shots and last not in captured and i-begin==round(30*shots[last]):
                    cmd(f'shot -nosuffix filename="{out.with_name(out.stem+"-"+last+".png").as_posix()}"')
                    captured.add(last)
            if observed and i>begin+4 and not anim.is_any_montage_playing():break
            if len(observed)<len(steps) and i>press+(215 if network else 66):break
            yield
        for k in reversed(down):edge(k,False)
        delta=p.get_actor_location()-start
        report['branches'].append(dict(keys=keys,observed=observed,authority=accepted,delta=delta.to_tuple(),presses=presses))
        targets=expected.split()
        if targets[-1]=='!':targets.pop()
        if observed!=targets or rejected or len(accepted)!=len(targets) or any(
                not a.endswith('_'+b) for a,b in zip(accepted,targets)):
            report['misses'].append((keys,expected,observed,accepted))
        u.log('ART_RESULT '+keys+' '+str(observed))
        out.write_text(json.dumps(report,indent=2))
        for _ in range(141):
            if not anim.is_any_montage_playing():break
            yield
        yield from pause(21)
    if network and '-Lunar' in args:
        game=u.get_default_object(u.GameplayStatics)
        report['footprints']=[]
        for keys,expected,placements in [
                ('V','Crescent',[(430,0,1),(1460,80,1),(680,760,0)]),
                ('CapsLock.R','Gate',[(640,0,0),(640,250,1),(640,-250,1)]),
                ('CapsLock.G','Void',[(185,0,0),(650,0,1),(-830,0,1),(0,1300,0)])]:
            bodies=[]
            origin=auth.get_actor_location()
            for x,y,count in placements:
                tm=u.Transform(location=origin+u.Vector(x,y,-12))
                obj=game.call_method('BeginDeferredActorSpawnFromClass',(server,body.get_class(),tm,u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
                bodies.append(game.call_method('FinishSpawningActor',(obj,tm)))
            yield from pause(15)
            for k in keys.split('.'):
                edge(k,True)
                yield from pause(3)
            for k in reversed(keys.split('.')):edge(k,False)
            end=u.GameplayStatics.get_time_seconds(server)+2.2
            while u.GameplayStatics.get_time_seconds(server)<end:yield
            hits=[base['hp'](a)[1] for a in bodies]
            report['footprints'].append((expected,hits))
            if hits!=[v[2] for v in placements]:report['misses'].append((expected,'contacts',hits))
            for obj in bodies:obj.destroy_actor()
    restore()
    report['passed']=not report['misses']
base['tick'].__globals__['run']=run
