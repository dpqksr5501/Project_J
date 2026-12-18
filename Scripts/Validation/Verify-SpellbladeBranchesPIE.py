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
base=runpy.run_path(str(Path(__file__).with_name('Verify-DirectedSkillEffectsPIE.py')))
from PlayerLocomotionRegression import prepare_open_floor
sys.path.insert(0,str(Path(__file__).parents[1]/'Authoring'))
report=base['report']
out=base['output']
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

def run(w,p,pc):
    restore=prepare_open_floor(w,p)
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
    cmd('r.MotionBlurQuality 0')
    pc.set_control_rotation(u.Rotator(pitch=-27,yaw=0))
    if not p.is_combat_mode_active():
        base['local_inputs'](w).inject_input_vector_for_action(u.load_asset('/Game/Input/Actions/IA_ToggleCombat'),u.Vector(1,0,0),[],[])
    yield from pause(124)
    assert p.is_combat_mode_active()
    report.update(branches=[],misses=[])
    for keys,expected in tests:
        observed=[]
        down=[]
        steps=list(zip(keys.split(),expected.split(),strict=True))
        start=p.get_actor_location()
        release=-1
        press=6
        begin=-1
        next_position=None
        captured=set()
        for i in range(285):
            stage=len(observed)
            if next_position is not None and anim.montage_get_position(current)>=next_position:
                press=i
                next_position=None
            if stage<len(steps) and i==press:
                key=steps[stage][0].split('.')
                if len(key)>1 and key[0]!='L':
                    down.append(key[0])
                    edge(key[0],True)
            if stage<len(steps) and i==press+2:
                for k in key[len(down):]:
                    edge(k,True)
                    down.append(k)
                release=i+2
            if down and i==release:
                for k in reversed(down):edge(k,False)
                down.clear()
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
            if len(observed)<len(steps) and i>press+66:break
            yield
        for k in reversed(down):edge(k,False)
        delta=p.get_actor_location()-start
        report['branches'].append(dict(keys=keys,observed=observed,delta=delta.to_tuple()))
        if observed!=expected.split():report['misses'].append((keys,expected,observed))
        u.log('ART_RESULT '+keys+' '+str(observed))
        out.write_text(json.dumps(report,indent=2))
        for _ in range(141):
            if not anim.is_any_montage_playing():break
            yield
        yield from pause(21)
    restore()
    report['passed']=not report['misses']
base['tick'].__globals__['run']=run
