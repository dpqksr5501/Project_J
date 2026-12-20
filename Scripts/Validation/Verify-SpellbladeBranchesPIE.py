"""Exercise the new branches with fresh, physical key edges in PIE.
-BranchShots captures a handful of representative contact poses, never a recording.
-Cardinal -CardinalRecovery samples the final rendered stance on the flat fixture.
-Cardinal -CardinalTransfer moves at the first grounded return.
-Cardinal -CardinalTrail checks attached sword emitters through body strikes and combo exits.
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
    classic=tests
    tests=[
        ('V B','Crescent Recall'),
        ('V Q LeftShift.G G L','Crescent Refract Horizon RearArc BasicCut01'),
        ('LeftShift.V Q LeftShift.F F B','Fork Reverse Eclipse Afterstep Reprise'),
        ('LeftShift.A.V F','DrawL HollowThrust'),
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
    tests.extend([
        ('V Q Q','Crescent Refract ThirdFlash'),
        ('W.G L','MistIn Emerge'),('S.V B','MistOut CrossBack'),
        ('A.V F','DrawL HollowThrust'),('D.V B','DrawR CrossBack'),
        ('W.V Q','Sundering Sidewind'),('W.V F R','Sundering FallingStar Zenith'),
        ('A.G Q','HookL Spiral'),('D.G G','HookR !'),
        ('CapsLock.F L','BlackSun Spiral'),
        ('A.Q D.F L','VeilL FlankR BasicCut02'),
        ('D.Q B','VeilR CrossBack'),
        ('LeftShift.G LeftShift.F L E LeftShift.R T','Horizon Eclipse Sweep Flurry_1 Rift Finisher'),
        ('CapsLock.R E L CapsLock.G R LeftShift.T','Gate Traverse Converge Void Rupture Nightfall'),
    ])
    shots={'Crescent':.37,'Recall':.33,'Refract':.35,'Fork':.51,'Gate':.47,
           'Traverse':.53,'Converge':.42,'Void':.49,'Collapse':.42,'Rupture':.56,
           'RearArc':.29,'WakeWave':.38,'Ward':.14,'Reverse':.28,'ThirdFlash':.34,
           'DrawL':.37,'DrawR':.37,'Sundering':.42,'BlackSun':.53,'Spiral':.39,
           'FallingStar':.35,'Zenith':.58,'VeilL':.20,'HookL':.38,'MistIn':.2,
           'Eclipse':.43,'Rift':.72,'Finisher':.92,'Nightfall':1.63}
    if '-WithClassic' in args:
        tests+=classic
    if '-LunarWaves' in args:
        tests=[tests[i] for i in (8,0,1,9)]
        shots={'Crescent':.28,'Recall':.31,'Refract':.27,'WakeWave':.36}
    if '-RepeatLunar' in args:
        tests=tests*3

# Keep resource-heavy strings in separate runs. Every case uses real press
# and release edges on a fresh ground plane, never direct ability activation.
cardinal='-Cardinal' in args
if cardinal:
    tests=[
        ('LeftShift.W.F LeftShift.D.F LeftShift.S.F LeftShift.A.F L','Dawn RailR Fade RailL BasicCut01'),
        ('E A.G L D.G E','Flurry_1 FootL BasicCut01 FootR Flurry_1'),
        ('V Q Q','Crescent Refract ThirdFlash'),
        ('W.V Q','Sundering Sidewind'),
        ('CapsLock.V F R R','GroundGush Wake Hammer Still'),
        ('E A.E Q R F R R','Flurry_1 RakeL Crossing Downstroke Wake Hammer Still'),
        ('LeftShift.D.Q V Q Q','ShadeR Crescent Refract ThirdFlash'),
        ('LeftShift.V Q','Fork Reverse'),
        ('LeftShift.A.V F','DrawL HollowThrust'),
        ('LeftShift.D.V B','DrawR CrossBack'),
        ('V A.F LeftShift.G R','Crescent BreakL LongNight Still'),
        ('V D.F B S.R W.V R','Crescent BreakR Fold ScatterStep Chase Downstroke'),
        ('E W.E E T','Flurry_1 StarRun StarFall Finisher'),
        ('E E W.E E E','Flurry_1 Flurry_2 NeedleRain Flurry_3 Flurry_4'),
        ('LeftShift.F B','Eclipse Reprise'),
        ('E W.Q L A.G B','Flurry_1 Glide Quiet FootL RightAttack'),
        ('E D.E F L','Flurry_1 RakeR Sheath Quiet'),
        ('E S.E W.V S.V','Flurry_1 Vacate Chase Moonset'),
        ('E LeftShift.E V Q','Flurry_1 Skip Refract ThirdFlash'),
        ('LeftShift.A.Q D.R E','ShadeL WindR Flurry_1'),
        ('LeftShift.D.Q A.R S.R L','ShadeR WindL ScatterStep BasicCut01'),
        ('S.G W.V','Ward !'),
        ('A.G','HookL'),('D.G','HookR'),
        ('LeftShift.G','Horizon'),
        ('W.LeftShift.L','SprintAttack'),
        ('LeftShift.L','Flash'),
        ('LeftShift.T','Nightfall'),
    ]
    if '-CardinalAxis' in args:
        tests=[
            ('LeftShift.W.A.F','Dawn'),('LeftShift.D.S.F','Fade'),
            ('W.A.V','Sundering'),('S.D.V','MistOut'),
            ('W.S.V','!'),('A.D.Q','!'),('LeftShift.A.D.F','!'),
            ('LeftShift.W.D.F','Dawn'),('LeftShift.W.S.A.F','RailL'),
            ('W~A.F','FlankL'),('D~W.F','Pierce'),('S~D.Q','VeilR'),
            ('LeftShift.W.F R','Dawn Stitch'),
            ('A.V R','DrawL Stitch'),('D.V R','DrawR Stitch'),
            ('V A.F LeftShift.G R','Crescent BreakL LongNight Still'),
            ('CapsLock.R E L','Gate Traverse Converge'),
            ('V LeftShift.F V E E R','Crescent Eclipse Recall Flurry_1 Flurry_2 ChargeRelease'),
        ]
    if '-CardinalCamera' in args:
        # Initial yaw, yaw immediately after each local attack starts and
        # final displacement in world centimetres, measured on both peers.
        camera_cases=[
            ('LeftShift.W.F R','Dawn Stitch',0.,[90.,-45.],(2400.,1100.)),
            ('LeftShift.A.F B','RailL Fold',90.,[-90.,0.],(400.,0.)),
            ('LeftShift.V Q','Fork Reverse',-90.,[0.,180.],(0.,-1400.)),
            ('V A.F LeftShift.G','Crescent BreakL LongNight',0.,[90.,90.,-90.],(1900.,1200.)),
            ('A.V R','DrawL Stitch',135.,[45.,135.],(1979.899,1979.899)),
        ]
        tests=[row[:2] for row in camera_cases]
    if '-CardinalSpend' in args:
        tests=[('V A.F LeftShift.G R','Crescent BreakL LongNight Still'),
               ('V D.F LeftShift.G R','Crescent BreakR LongNight Still')]*3+[tests[0],('LeftShift.W.F','!'),('LeftShift.G','!'),('L','BasicCut01')]
    if '-CardinalLimits' in args:
        tests=[
          ('LeftShift.W.F LeftShift.D.F LeftShift.S.F LeftShift.A.F LeftShift.S.F','Dawn RailR Fade RailL !'),
          ('LeftShift.W.F Q LeftShift.G','Dawn Crossing !'),
          ('LeftShift.A.F B L','RailL Fold BasicCut01'),
          ('LeftShift.D.F B L','RailR Fold BasicCut01'),
          ('A.V','DrawL'),('D.V','DrawR'),
          ('LeftShift.S.F W.V R','Fade Chase Downstroke'),
          ('V LeftShift.G','Crescent !'),
        ]
    if '-BranchStudy' in args:
        tests=[tests[j] for j in (0,1,2,4,10,14,24,25,26,27)]+[('T','Finisher'),('CapsLock.V','GroundGush')]
        if '-ImpactStudy' in args:
            tests=[tests[3],tests[-2],tests[-3],tests[-1]]
    shots={'Crescent':.38,'Refract':.36,'ThirdFlash':.37,'Fork':.56,'Reverse':.42,
      'ShadeR':.20,'Sidewind':.40,'Dawn':.525,'Fade':.415,'RailL':.40,'RailR':.39,
      'FootL':.41,'GroundGush':.63,'Hammer':.61,'Wake':.57,'Still':.50,
      'Downstroke':.47,'Crossing':.40,'RakeL':.39,'LongNight':.56,
      'Sundering':.43,'DrawR':.40,'Eclipse':.53,'Horizon':.63,'Finisher':2.04,'Nightfall':1.80,
      'SprintAttack':.64,'WindL':.39,'NeedleRain':.47,'Stitch':.46}
    if '-FrontStudy' in args:
        tests=[
            ('LeftShift.G','Horizon'),('W.F','Pierce'),('W.E','StarRun'),('W.R','SkyDivide'),
            ('W.V F','Sundering FallingStar'),('V A.F LeftShift.G R','Crescent BreakL LongNight Still'),
            ('E E W.E E E','Flurry_1 Flurry_2 NeedleRain Flurry_3 Flurry_4'),
            ('T','Finisher'),('L.B','ChordLunge'),('W.LeftShift.L','SprintAttack'),
            ('CapsLock.V F R R','GroundGush Wake Hammer Still'),('LeftShift.F','Eclipse'),
        ]
        shots={'Horizon':.675,'Pierce':.59,'StarRun':.70,'SkyDivide':.75,'Sundering':.47,
            'FallingStar':.51,'LongNight':.61,'NeedleRain':.50,'Finisher':2.04,
            'ChordLunge':.54,'SprintAttack':.64,'GroundGush':.63,'Wake':.61,'Hammer':.62,'Eclipse':.53}
    if '-SideStudy' in args:
        # Include both stationary and travelling openers. Capture the last
        # short step to catch a sweep being reused on boss footwork.
        tests=[
            ('LeftShift.W.F LeftShift.D.F LeftShift.S.F LeftShift.A.F L','Dawn RailR Fade RailL BasicCut01'),
            ('A.F','FlankL'),('D.F','FlankR'),('A.G','HookL'),('D.G','HookR'),
            ('A.V','DrawL'),('D.V','DrawR'),('E A.E E','Flurry_1 RakeL Flurry_3'),
            ('E D.E F L','Flurry_1 RakeR Sheath Quiet'),('V A.F LeftShift.G R','Crescent BreakL LongNight Still'),
            ('V D.F B S.R W.V R','Crescent BreakR Fold ScatterStep Chase Downstroke'),
            ('S.Q','Reflux'),('S.F','Sever'),('V B','Crescent Recall'),
            ('A.E','WeaveL'),('S.R','Dusk'),('E A.G L D.G E','Flurry_1 FootL BasicCut01 FootR Flurry_1')]
        shots={'RailR':.42,'Fade':.42,'RailL':.42,'FlankL':.40,'FlankR':.42,
               'DrawL':.39,'DrawR':.39,'RakeL':.408,'RakeR':.41,
               'BreakL':.385,'BreakR':.39,'Reflux':.50,'Sever':.57,'Recall':.38,
               'WeaveL':.755,'Dusk':.58,'FootL':.415,'FootR':.415,'HookL':.528}
contacts='-CardinalContact' in args
if contacts:
    assert network and cardinal
    import SpellbladeContact
    tests=[c[:2] for c in SpellbladeContact.CASES]
recovery='-CardinalRecovery' in args
transfer='-CardinalTransfer' in args
trails='-CardinalTrail' in args
if trails:
    assert cardinal and not (network or recovery or transfer) and '-UseFixedTimeStep' in args and '-nullrhi' not in args
    import SpellbladeTrail
    tests=[case[:2] for case in SpellbladeTrail.CASES]
if recovery or transfer:
    assert not (recovery and transfer)
    assert cardinal and not network and '-UseFixedTimeStep' in args and '-BranchTerrain' not in args
    import SpellbladeRecovery
    tests=SpellbladeRecovery.CASES if recovery else [c[:2] for c in SpellbladeRecovery.TRANSFERS]
review='-BranchTerrain' in args and not network
if review:
    from SpellbladePreviewSurface import make_surfaces
    terrain=make_surfaces()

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
    # Intro duration is measured in game seconds. 124 frames can expire
    # inside the draw montage on a 60/120 Hz run.
    until=u.GameplayStatics.get_time_seconds(w)+7.
    while not p.is_combat_mode_active() or name():
        assert u.GameplayStatics.get_time_seconds(w)<until,('Combat draw failed',name())
        yield
    if ('-Lunar' in args or cardinal) and '-nullrhi' not in args:
        weapon=p.get_component_by_class(u.Project_JWeaponPresentationComponent)
        deadline=u.GameplayStatics.get_time_seconds(w)+45.
        while not weapon.get_weapon_socket_transform('WeaponGroundProbe_Tip'):
            assert u.GameplayStatics.get_time_seconds(w)<deadline,'Weapon socket unavailable'
            yield
        yield from pause(45)
        pc.set_control_rotation(u.Rotator(pitch=-34,yaw=0))
    report.update(branches=[],misses=[])
    cmd('Project_J.Combat.ComboDebug 1')
    # Only affect the disposable two-world PIE session after the login and
    # weapon draw. Verify emulation by comparing first montage timestamps.
    if network:
        for opt,command,maximum in (('ComboLag','PktLag',250),('ComboLoss','PktLoss',10)):
            value=next((int(s.split('=')[1]) for s in args if s.startswith('-'+opt+'=')),0)
            assert 0<=value<=maximum
            if value:
                report[command]=value
                for world in (w,server):
                    u.SystemLibrary.execute_console_command(world,f'NetEmulation.{command} {value}')
        if report.get('PktLag') or report.get('PktLoss'):yield from pause(48)
    if '-BranchShots' in args:
        cmd('ProjectJ.Combat.Presentation.Debug 1')
        # The first offscreen frame can still be the launch map. Prime the
        # viewport before registering the first transient attack pose.
        report['cameras']={}
        yield from pause(15)
    if '-CardinalTempo' in args or '-CardinalInterrupt' in args:
        import SpellbladeTempo
        try:
            check=SpellbladeTempo.interrupt if '-CardinalInterrupt' in args else SpellbladeTempo.run
            yield from check(p,auth,edge,report,out)
        finally:restore()
        return
    captured=set()
    step=next((int(a.split('=')[1]) for a in args if a.lower().startswith('-fps=')),30)
    ticks=lambda seconds:max(1,round(seconds*step))
    # Camera presentation is sampled separately from the input/authority log.
    # Capture on both sides of the contact, even if the next cut starts.
    pending=[]
    if review:
        floor=next(a for a in u.GameplayStatics.get_all_actors_of_class(w,u.StaticMeshActor) if a.get_actor_label()=='Floor')
        mats={k:u.new_object(u.PhysicalMaterial,outer=floor,name=k) for k in terrain}
    mana=u.get_default_object(u.load_asset('/Game/DataAssetSets/AttackDefinition/Spellblade/GroundPulse/GE_GroundPulse_Cost').generated_class()).get_editor_property('modifiers')[0].get_editor_property('attribute')
    def resource():return round(u.AbilitySystemLibrary.get_float_attribute(auth,mana)[0],1)
    trail_tags=SpellbladeTrail.trail_tags() if trails else None
    for index,(keys,expected) in enumerate(tests):
        if review:
            key=('Grass','Stone','Dirt')[index%3]
            floor.static_mesh_component.set_phys_material_override(mats[key])
            floor.static_mesh_component.set_material(0,terrain[key])
            pc.set_control_rotation(u.Rotator(pitch=-26,yaw=0))
            yield from pause(18)
        if '-CardinalCamera' in args:
            _,_,yaw,turns,endpoint=camera_cases[index]
            pc.set_control_rotation(u.Rotator(pitch=-27,yaw=yaw))
            yield from pause(24)
        if contacts:
            lane=SpellbladeContact.Lane(SpellbladeContact.CASES[index],server,w,auth,body)
            for _ in range(260):
                if lane.ready():break
                yield
            assert lane.ready(),(keys,'replicated targets not ready')
            yield from pause(8)
        before=resource()
        start_auth=auth.get_actor_location()
        trace=[]
        observed=[]
        accepted=[]
        rejected=[]
        presses=[]
        down=[]
        steps=list(zip(keys.split(),expected.split(),strict=True))
        trail=SpellbladeTrail.Probe(p,index,step,trail_tags) if trails else None
        probe=None
        if recovery:probe=SpellbladeRecovery.Probe(p,steps[-1][1],step)
        if transfer:probe=SpellbladeRecovery.MovementProbe(p,step,edge,*SpellbladeRecovery.TRANSFERS[index][2:])
        start=p.get_actor_location()
        release=-1
        press=6
        begin=-1
        next_position=None
        pending.clear()
        for i in range(820 if network else ticks(9.5)):
            stage=len(observed)
            if next_position is not None and anim.montage_get_position(current)>=next_position:
                press=i
                next_position=None
            if stage<len(steps) and i==press:
                # A tilde separates a held direction from a more recent one.
                chord=steps[stage][0].split('~')
                key=chord[-1].split('.')
                if len(chord)==2:
                    down.append(chord[0])
                    edge(chord[0],True)
                if len(chord)==1 and len(key)>1 and key[0]!='L':
                    for k in key[:-1]:
                        down.append(k)
                        edge(k,True)
            if stage<len(steps) and i==press+(ticks(1.06) if steps[stage][0]=='W.LeftShift.L' else ticks(.067)):
                source=anim.get_current_active_montage()
                presses.append((steps[stage][0],name(),round(anim.montage_get_position(source),4) if source else 0.))
                for k in (key if len(chord)>1 else key[len(down):]):
                    edge(k,True)
                    down.append(k)
                release=i+ticks(.067)
            if down and i==release:
                for k in reversed(down):edge(k,False)
                down.clear()
            playing=authority.get_current_active_montage()
            if contacts:lane.sample(auth,playing.get_name() if playing else '')
            if playing and (not accepted or accepted[-1]!=playing.get_name()):
                accepted.append(playing.get_name())
            if stage<len(steps) and steps[stage][1]=='!' and name() and (not observed or not name().endswith('_'+observed[-1])):
                rejected.append(name())
            if stage<len(steps) and name().endswith('_'+steps[stage][1]):
                observed.append(steps[stage][1])
                if '-CardinalCamera' in args:
                    pc.set_control_rotation(u.Rotator(pitch=-27,yaw=turns[stage]))
                trace.append((steps[stage][1],i,(p.get_actor_location()-start).to_tuple(),(auth.get_actor_location()-start_auth).to_tuple(),resource()))
                begin=i
                if '-BranchShots' in args and observed[-1] in shots:
                    last=observed[-1]
                    t=shots[last]
                    if last not in captured:
                        captured.add(last)
                        pending.append((i+ticks(t),last))
                        if '-BranchStudy' in args:
                            for j,delay in enumerate((t*.5,t-.075,t+.084,t+.165)):
                                pending.append((i+ticks(delay),last+'-p'+str(j+1)))
                            if last in ('Finisher','Nightfall'):
                                for phase,delay in enumerate((.19,.44,.66,.78,.89,1.20,1.32,1.53)):
                                    pending.append((i+ticks(t*delay),last+'-cast'+str(phase)))
                if len(observed)<len(steps):
                    current=anim.get_current_active_montage()
                    window,=[e for e in u.AnimationLibrary.get_animation_notify_events(current)
                        if isinstance(e.get_editor_property('notify_state_class'),u.Project_JAnimNotifyState_ComboWindow)]
                    # Leave two ticks to press the chord and one for input routing.
                    next_position=u.AnimationLibrary.get_anim_notify_event_trigger_time(window)-.21
                    press=i+ticks(2.)
            for when,label in pending:
                if i==when:
                    camera=u.GameplayStatics.get_player_camera_manager(w,0)
                    pos=camera.get_camera_location()
                    report['cameras'][label]=[pos.to_tuple(),p.get_actor_location().to_tuple()]
                    cmd(f'shot -nosuffix filename="{out.with_name(out.stem+"-"+label+".png").as_posix()}"')
            if trail:trail.sample(observed)
            if probe and len(observed)==len(steps):probe.sample()
            if observed and i>begin+4 and not anim.is_any_montage_playing():break
            if len(observed)<len(steps) and i>press+(215 if network else ticks(2.2)):break
            yield
        for k in reversed(down):edge(k,False)
        if contacts:
            yield from pause(34)
            lane.sample(auth,'')
        delta=p.get_actor_location()-start
        report['branches'].append(dict(keys=keys,observed=observed,authority=accepted,delta=delta.to_tuple(),server_delta=(auth.get_actor_location()-start_auth).to_tuple(),presses=presses,trace=trace,mana=(before,resource())))
        if contacts:lane.finish(report,report['branches'][-1])
        if trail:
            for _ in range(ticks(.16)):
                yield
                trail.sample(observed)
            trail.finish(report['branches'][-1],report['misses'])
        if probe:
            for _ in range(ticks(2.1)):
                yield
                probe.sample()
            probe.finish(report['branches'][-1],report['misses'])
        targets=expected.split()
        if targets[-1]=='!':targets.pop()
        if observed!=targets or rejected or len(accepted)!=len(targets) or any(
                not a.endswith('_'+b) for a,b in zip(accepted,targets)):
            report['misses'].append((keys,expected,observed,accepted))
        if cardinal:
            from SpellbladeMobility import MOTION,CARDINAL_DASH
            # A rejected press must not spend MP. An admitted one pays only
            # once even if authoritative resource state beats prediction.
            costs=sum(t in CARDINAL_DASH or (t in MOTION and MOTION[t].cm>=3000) for t in targets)
            if costs or '-CardinalSpend' in args:
                if abs(before-resource()-costs*10.)>.1:
                    report['misses'].append((keys,'mana',before,resource(),costs))
            # Only assert displacement on flat routes ending on a measured
            # authored axis. A basic melee follow-up has its own root step.
            flat={'V Q Q':(4900.,0.),'LeftShift.V Q':(1400.,0.),'A.V':(0.,-1700.),'D.V':(0.,1700.),
                  'LeftShift.W.F LeftShift.D.F LeftShift.S.F LeftShift.A.F LeftShift.S.F':(700.,0.)}
            if keys=='LeftShift.G' and targets:flat[keys]=(3400.,0.)
            if '-CardinalCamera' in args:flat[keys]=endpoint
            if (not contacts or lane.name=='packs') and keys in flat and any(abs(actual-want)>35. for field in ('delta','server_delta')
                    for actual,want in zip(report['branches'][-1][field],flat[keys])):
                report['misses'].append((keys,'travel',delta.to_tuple(),flat[keys]))
            if keys=='E A.G L D.G E' and abs(delta.y)>18.:
                report['misses'].append((keys,'footwork',delta.y))
        u.log('ART_RESULT '+keys+' '+str(observed))
        out.write_text(json.dumps(report,indent=2))
        for _ in range(ticks(4.7)):
            if not anim.is_any_montage_playing():break
            yield
        yield from pause(ticks(.7))
    if network and '-Lunar' in args:
        game=u.get_default_object(u.GameplayStatics)
        report['footprints']=[]
        for keys,expected,placements in [
                ('V','Crescent',[(430,0,1),(1180,80,1),(680,760,0)]),
                ('CapsLock.R','Gate',[(640,0,1),(640,250,1),(640,-550,0)]),
                ('CapsLock.G','Void',[(80,580,0),(1400,425,1),(-830,0,0),(0,1300,0)]),
                ('W.G','MistIn',[(440,95,0),(800,150,0)])]:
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
            displacement=(auth.get_actor_location()-origin).to_tuple()
            report['footprints'].append((expected,hits,displacement))
            if expected=='Crescent' and abs(displacement[0]-1900)>65:
                report['misses'].append(('crossing',displacement))
            if hits!=[v[2] for v in placements]:report['misses'].append((expected,'contacts',hits))
            for obj in bodies:obj.destroy_actor()
    restore()
    report['passed']=not report['misses'] and len(report['branches'])==len(tests)
if network:base['tick'].__globals__['run_timeout']=100.+len(tests)*5.
base['tick'].__globals__['run']=run
