"""Physical presses on actual Flurry montages. Standalone at fixed 30/60/120,
or -ComboNet for a real-time listen server with optional -ComboLag= and -ComboLoss=.
Run only in an isolated, disposable editor process (packet simulation CVars).
"""
import json
import os
from pathlib import Path
import runpy
import unreal as u

args=u.SystemLibrary.get_command_line().split()
network='-ComboNet' in args
def option(name):
    return int(next((v.split('=')[1] for v in args if v.startswith('-'+name+'=')),'0'))

os.environ['PROJECT_J_DIRECTED_MAP']='/Game/ThirdPerson/Lvl_ThirdPerson'
base=runpy.run_path(str(Path(__file__).with_name('Verify-TerrainStrikeNetworkPIE.py' if network else 'Verify-DirectedSkillEffectsPIE.py')))
from PlayerLocomotionRegression import prepare_open_floor
out=base['result' if network else 'output']
report=base['report']

def run(*params):
    if network:
        server,w,host,_,_,_=params
        pc=u.GameplayStatics.get_player_controller(w,0)
        pawn=u.GameplayStatics.get_player_pawn(w,0)
        auth,=[p for p in u.GameplayStatics.get_all_actors_of_class(server,u.Project_JPlayerCharacter)
               if p!=host and p.get_controller() is not None]
    else:
        w,pawn,pc=params
        server,auth=w,pawn
    restore=prepare_open_floor(server,auth)
    if network:
        floor=next(a for a in u.GameplayStatics.get_all_actors_of_class(w,u.StaticMeshActor)
                   if a.get_actor_label()=='Floor')
        scale=floor.get_actor_scale3d()
        floor.set_actor_scale3d(u.Vector(max(scale.x,1200.),max(scale.y,1200.),scale.z))
    def cmd(s):u.SystemLibrary.execute_console_command(w,s,pc)
    now=lambda:u.GameplayStatics.get_time_seconds(w)
    def wait(seconds):
        end=now()+seconds
        while now()<end: yield
    anims=[p.get_mesh().get_anim_instance() for p in ([pawn,auth] if network else [pawn])]
    cmd('Project_J.Combat.ComboDebug 1')
    cmd('DisableAllScreenMessages')
    yield from wait(.7)
    if not pawn.is_combat_mode_active():
        base['local_inputs'](w).inject_input_vector_for_action(u.load_asset('/Game/Input/Actions/IA_ToggleCombat'),u.Vector(1,0,0),[],[])
    expiry=now()+6.
    while now()<expiry and (not pawn.is_combat_mode_active() or not auth.is_combat_mode_active()
                            or any(a.is_any_montage_playing() for a in anims)):
        yield
    yield from wait(.36)
    assert pawn.is_combat_mode_active() and auth.is_combat_mode_active()
    lag,loss=option('ComboLag'),option('ComboLoss')
    if network:
        for world in (w,server):
            for k,v in [('PktLag',lag),('PktLoss',loss)]:
                u.SystemLibrary.execute_console_command(world,f'NetEmulation.{k} {v}')
        yield from wait(.7)
    report.update(cases={},misses=[],lag=lag,loss=loss)
    # Source montage transition positions / default play rates. Keep these
    # independent of the runtime queue so a too-early cancel still fails.
    earliest=(1.002/1.21,.842/1.22,.910/1.18)
    full=['Flurry_1','Flurry_2','Flurry_3','Flurry_4']
    def play(label,taps,expected,hold=.025):
        seen=[[] for _ in anims]
        stamps=[[] for _ in anims]
        down={}
        t0=now()
        i=0
        def edge(k,state):
            cmd('Input.'+('+' if state else '-')+'key '+k)
        while now()-t0<9.:
            elapsed=now()-t0
            for key,expiry in list(down.items()):
                if elapsed>=expiry:
                    edge(key,False)
                    del down[key]
            if i<len(taps) and elapsed+.0001>=taps[i][0]:
                key=taps[i][1]
                if key not in down:
                    edge(key,True)
                    down[key]=elapsed+hold
                    i+=1
            for j,anim in enumerate(anims):
                m=anim.get_current_active_montage()
                if not m:continue
                title=m.get_name().split('Longblade_')[-1].removeprefix('AM_SB_')
                if not seen[j] or seen[j][-1]!=title:
                    seen[j].append(title)
                    stamps[j].append(round(elapsed,4))
            if i==len(taps) and not down and elapsed>taps[-1][0]+.45 and not any(a.is_any_montage_playing() for a in anims):
                break
            yield
        for k in down:edge(k,False)
        ok=i==len(taps) and not down and all(row==expected for row in seen)
        if not network:
            for j,lower in enumerate(earliest):
                if len(seen[0])>j+1 and seen[0][:j+2]==full[:j+2]:
                    ok &= stamps[0][j+1]-stamps[0][j]>=lower-report['frame']-.002
        if not ok:report['misses'].append(label)
        report['cases'][label]=dict(pressed=i,nodes=seen,seconds=stamps,ok=ok)
        out.write_text(json.dumps(report,indent=2))
        u.log('ART_RESULT '+label+' '+str((seen,stamps,ok)))
        yield from wait(.48)
    report['frame']=u.GameplayStatics.get_world_delta_seconds(w)
    def repeat(*times):return [(t,'E') for t in times]
    yield from play('too_early',repeat(0,.16,.26),full[:1])
    yield from play('one_slot',repeat(0,.55,.62,.695,.76),full[:2])
    yield from play('branch',repeat(0,.56)+[(.70,'RightMouseButton')],['Flurry_1','Revolve'])
    yield from play('deliberate',repeat(0,.64,1.34,2.145),full)
    if not network:
        yield from play('held',repeat(0),full[:1],1.5)
        yield from play('late',repeat(0,.99),full[:1])
        yield from play('invalid_keeps_slot',repeat(0,.56)+[(.70,'T')],full[:2])
        yield from play('buffer_to_direct',repeat(0,.866),full[:2])
    def dodge(at):
        return [(at-.095,'W'),(at-.055,'LeftShift'),(at,'RightMouseButton')]
    yield from play('dodge_clears_slot',repeat(0,.54)+dodge(.70),['Flurry_1','MovementDash'],.17)
    yield from play('committed_cast',[(0,'T')]+dodge(.855),['Finisher'],.17)
    yield from play('heavy_before_contact',[(0,'R')]+dodge(.75),['ChargeRelease'],.17)
    yield from play('heavy_after_contact',[(0,'R')]+dodge(1.065),['ChargeRelease','MovementDash'],.17)
    for hz in ([10] if network else [5,10,20]):
        if not network and report['frame']*hz>.505: continue
        yield from play('mash'+str(hz),repeat(*(i/hz for i in range(int(3.1*hz)))),full,.015)
    if network:floor.set_actor_scale3d(scale)
    restore()
    report['passed']=not report['misses']

base['tick'].__globals__['run']=run
