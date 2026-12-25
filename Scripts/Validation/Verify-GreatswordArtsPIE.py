"""PIE smoke for Greatsword inputs, traversal and server contact. Temporary actors only."""
from pathlib import Path
import os,runpy,sys
import unreal as u
os.environ['PROJECT_J_DIRECTED_MAP']='/Game/ThirdPerson/Lvl_ThirdPerson'
os.environ.setdefault('PROJECT_J_HUNT_PACK_REPORT',str(Path(u.Paths.project_saved_dir()).resolve()/'Logs'/'GS-PIE.json'))
base=runpy.run_path(str(Path(__file__).with_name('Verify-DirectedSkillEffectsPIE.py')))
from PlayerLocomotionRegression import prepare_open_floor
report=base['report']

def run(world, previous, pc):
    now=lambda:u.GameplayStatics.get_time_seconds(world)
    def cmd(s):u.SystemLibrary.execute_console_command(world,s,pc)
    def wait(t):
        end=now()+t
        while now()<end:yield
    def key(k,down):
        k={'Shift':'LeftShift','Caps':'CapsLock','LMB':'LeftMouseButton','RMB':'RightMouseButton'}.get(k,k)
        cmd('Input.'+('+' if down else '-')+'key '+k)
    def tap(keys):
        split=keys.split('+')
        for k in split:
            key(k,True)
            yield
        yield from wait(.05)
        for k in reversed(split):key(k,False)
    cls=u.load_asset('/Game/Character_BPs/GreatSword/BP_Greatsword').generated_class()
    # The PIE PlayerState survives possession. Retire the previous class's equipment
    # before it can request Calista's weapon_stow_r on the Dark Knight body.
    equipment=pc.player_state.get_component_by_class(u.Project_JEquipmentManagerComponent)
    for item in list(equipment.get_all_equipped_items()):
        equipment.unequip_item(item)
    assert not equipment.get_all_equipped_items()
    cmd('summon '+cls.get_path_name())
    pawn,=[p for p in u.GameplayStatics.get_all_actors_of_class(world,cls) if p!=previous]
    pc.possess(pawn)
    previous.set_actor_hidden_in_game(True)
    previous.set_actor_enable_collision(False)
    equipment.equip_item(u.load_asset('/Game/DataAssetSets/Animation_Profiles/Equip/DA_Greatsword_Equip'))
    weapon=pawn.get_component_by_class(u.Project_JWeaponPresentationComponent)
    yield from wait(2.5)
    deadline=now()+14
    while not weapon.get_spawned_weapon() and now()<deadline:yield
    assert weapon.get_spawned_weapon(),'Equipment did not become ready'
    cmd('Project_J.Combat.ComboDebug 1')
    cmd('log LogProjectJEffectContact verbose')
    cmd('log LogProjectJCombatHitValidation veryverbose')
    pc.set_ignore_look_input(True)
    restore=prepare_open_floor(world,pawn)
    pc.set_control_rotation(u.Rotator(yaw=0,pitch=-17))
    anim=pawn.get_mesh().get_anim_instance()
    def name():
        m=anim.get_current_active_montage()
        return m.get_name() if m else ''
    yield from wait(.55)
    if not pawn.is_combat_mode_active():
        base['local_inputs'](world).inject_input_vector_for_action(u.load_asset('/Game/Input/Actions/IA_ToggleCombat'),u.Vector(1,0,0),[],[])
    yield from wait(3.)
    assert pawn.is_combat_mode_active()
    report['mesh']=pawn.get_mesh().get_skeletal_mesh_asset().get_name()
    game=u.get_default_object(u.GameplayStatics)
    dummy=u.load_asset('/Game/ThirdPerson/Training/BP_TrainingDummy').generated_class()
    def target(x,y):
        pos=pawn.get_actor_location()+u.Vector(x,y,-5.)
        tm=u.Transform(location=pos,rotation=u.Rotator(yaw=180))
        obj=game.call_method('BeginDeferredActorSpawnFromClass',(world,dummy,tm,u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
        return game.call_method('FinishSpawningActor',(obj,tm))
    def stats(obj):
        s=obj.get_editor_property('strike_stats')
        return [s.get_editor_property(k) for k in ('hit_count','last_damage')]
    # The probe for the trail is not necessarily the lowest point of the cutting edge.
    floor,=[a for a in u.GameplayStatics.get_all_actors_of_class(world,u.StaticMeshActor) if a.get_actor_label()=='Floor']
    center,extent=floor.get_actor_bounds(True)
    plane=center.z+extent.z
    profile=u.load_asset('/Game/DataAssetSets/Presentation/Greatsword/DA_Greatsword_Presentation')
    hull=profile.get_editor_property('contact_hull')
    assert 2<=len(hull)<=24
    windows={'basic':('G26',1.04,1.18,0.),'dive':('G67',1.30,1.40,0.),
             'jump':('G24',1.28,1.39,0.),'rush':('G08',.78,.96,0.),'heave':('G64',.55,.71,-6.)}
    cases=report['attacks']
    misses=report['misses']=[]
    next_heave=0.
    def test(label,seq,points=(),hold_shift_from=None):
        nonlocal next_heave
        if any(attack=='G64' for _,attack in seq):
            yield from wait(max(0.,next_heave-now()))
        pc.set_control_rotation(u.Rotator(yaw=0,pitch=-21))
        yield from wait(.18)
        targets=[target(*p) for p in points]
        yield from wait(.24)
        pos=pawn.get_actor_location()
        row=cases[label]=dict(played=[],height=0,origin=pos.to_tuple(),meshes=[])
        shots=set()
        def blade_echo():
            return sum(1 for part in u.ObjectIterator(u.StaticMeshComponent) if part.get_world()==world and
                       part.is_visible() and part.component_has_tag('CombatWeaponEcho'))
        def sample():
            current=name()
            if label in windows and current=='AM_GS_'+windows[label][0]:
                _,start,end,_=windows[label]
                t=anim.montage_get_position(anim.get_current_active_montage())
                if start<=t<=end:
                    part,=[c for c in weapon.get_spawned_weapon().get_components_by_class(u.StaticMeshComponent)
                           if c.static_mesh==profile.get_editor_property('contact_mesh')]
                    tm=part.get_world_transform()
                    low=min(u.MathLibrary.transform_location(tm,v).z for v in hull)-plane
                    row.setdefault('edge_height',[]).append([round(t,4),round(low,2)])
            if label=='heave' and current=='AM_GS_G64':
                at=anim.montage_get_position(anim.get_current_active_montage())
                point=weapon.get_weapon_socket_transform('WeaponGroundProbe_Tip')
                tip=u.MathLibrary.inverse_transform_location(pawn.get_actor_transform(),point.translation)
                if .51<=at<=.72 or .81<=at<=1.09:
                    row.setdefault('blade_path',[]).append([round(at,4),round(tip.x,1),round(tip.z,1)])
                times=row.setdefault('first_hit',[None]*len(targets))
                for j,target_actor in enumerate(targets):
                    if times[j] is None and stats(target_actor)[0]:
                        times[j]=round(at,4)
            if targets:
                for comp in u.ObjectIterator(u.NiagaraComponent):
                    if comp.get_world()==world and comp.is_active() and comp.get_asset() and comp.get_asset().get_name()=='NS_GS_Contact':
                        marker=[round(x) for x in comp.get_world_location().to_tuple()]
                        if marker not in row.setdefault('contact_fx',[]):row['contact_fx'].append(marker)
            if label in ('rush','left','right','jump','dive','backstep','boost'):
                row['weapon_echo']=max(row.get('weapon_echo',0),blade_echo())
            if current and current not in row['played']:
                row['played'].append(current)
                row.setdefault('yaw',[]).append([round(pc.get_control_rotation().yaw),round(pawn.get_actor_rotation().yaw)])
            for part in pawn.get_components_by_class(u.StaticMeshComponent):
                mesh=part.static_mesh
                if mesh and part.is_visible() and 'SM_GS_' in mesh.get_name() and mesh.get_name() not in row['meshes']:
                    row['meshes'].append(mesh.get_name())
            capture={'AM_GS_G61':.60,'AM_GS_G71':.46,'AM_GS_G17':1.23,'AM_GS_G08':.69,'AM_GS_G20':1.4}
            if current in capture and current not in shots and '-GSShots' in u.SystemLibrary.get_command_line():
                if anim.montage_get_position(anim.get_current_active_montage())>=capture[current]:
                    shots.add(current)
                    dest=base['output'].with_name('GS-PIE-'+current+'.png')
                    cmd(f'HighResShot 1 filename="{dest.as_posix()}"')
            delta=pawn.get_actor_location()-pos
            row['height']=max(row['height'],round(delta.z))
            if label=='dive' and current=='AM_GS_G67':
                row.setdefault('path',[]).append([round(delta.x,1),round(delta.z,1)])
        for index,(button,expected) in enumerate(seq):
            if label=='wheel' and index==1 and '-GSShots' in u.SystemLibrary.get_command_line():
                until=now()+.755
                while now()<until:
                    sample()
                    yield
                u.GameplayStatics.set_global_time_dilation(world,1.)
            if index:
                m=anim.get_current_active_montage()
                if not m:break
                wins=[e for e in u.AnimationLibrary.get_animation_notify_events(m) if isinstance(e.get_editor_property('notify_state_class'),u.Project_JAnimNotifyState_ComboWindow)]
                if not wins:break
                t=u.AnimationLibrary.get_anim_notify_event_trigger_time(wins[0])-.13
                while name()==m.get_name() and anim.montage_get_position(m)<t:
                    sample()
                    yield
            slow=label=='wheel' and index==0 and '-GSShots' in u.SystemLibrary.get_command_line()
            if slow:u.GameplayStatics.set_global_time_dilation(world,.35)
            if index==hold_shift_from:
                key('Shift',True)
                yield
            if label=='side_chain' and index==0:
                key('A',True)
                yield
                yield from tap('LMB')
            elif label=='wheel' and index==0:
                key('W',True)
                yield
                yield from tap('RMB')
            else:
                yield from tap(button)
                if label=='wheel' and index==1:key('W',False)
            end=now()+.95
            while now()<end and name()!='AM_GS_'+expected:
                sample()
                yield
            sample()
            if name()!='AM_GS_'+expected:
                misses.append((label,button,expected,name()))
                break
            if expected=='G64':next_heave=now()+6.1
        if hold_shift_from is not None:key('Shift',False)
        if label=='wheel':key('W',False)
        if label=='side_chain':key('A',False)
        end=now()+5
        while anim.is_any_montage_playing() and now()<end:
            sample()
            yield
        yield from wait(.24)
        row['delta']=[round(x) for x in (pawn.get_actor_location()-pos).to_tuple()]
        row['hits']=[stats(t) for t in targets]
        # A cast flash cannot satisfy this test. A contact burst must have
        # appeared on each struck dummy and nowhere near an untouched one.
        if targets:
            impacts=row.get('contact_fx',[])
            for dummy,damage in zip(targets,row['hits']):
                p=dummy.get_actor_location()
                seen=any((x-p.x)**2+(y-p.y)**2<90**2 for x,y,_ in impacts)
                assert seen==bool(damage[0]),(label,p,damage,impacts)
            assert all(any((x-p.x)**2+(y-p.y)**2<90**2 for p in
                       [obj.get_actor_location() for obj in targets]) for x,y,_ in impacts),row
        assert not blade_echo() and not pawn.get_mesh().get_overlay_material(),label
        for t in targets:t.destroy_actor()
        u.log('GS_CASE '+label+' '+str(row))
        if len(seq)!=len(row['played']):misses.append(label)
    yield from test('basic',[('LMB','G01'),('LMB','G25'),('LMB','G26')])
    yield from test('first',[('LMB','G01')],[(580,25),(180,700)])
    yield from test('heavy',[('Shift+Q','G17'),('RMB','G27'),('Shift+E','G18'),('Shift+LMB','G19'),('Shift+R','G20'),('Q','G49')])
    yield from test('wheel',[('W+RMB','G61'),('F','G71'),('LMB','G74')],[(3180,570),(3200,1390)])
    # While the leap cooldown is owned, another traversal cannot launch.
    yield from tap('Shift+G')
    yield from wait(.16)
    assert not name().startswith('AM_GS_'),name()
    report['shared_lock']=True
    yield from test('left',[('A+LMB','G14')])
    yield from test('right',[('D+LMB','G14Right')])
    yield from test('side_chain',[('A+LMB','G14'),('LMB','G25')])
    yield from test('shoulder',[('D+F','G05')])
    yield from test('dive',[('Caps+Q','G67')],[(1650,400),(2100,-1490),(3590,0),(2100,1770),(300,0)])
    yield from test('caps',[('Caps+LMB','G70')])
    yield from wait(1.5)
    yield from test('rush',[('Shift+G','G08')],[(1300,180),(2520,225),(3000,550)])
    yield from test('guard',[('Q','G03')])
    yield from test('return',[('W+RMB','G61'),('R','G72')],[(1700,110),(1700,550)])
    yield from test('backstep',[('S+F','G13')])
    # The shoulder advances five metres. Sample behind the plant, inside the
    # travel lane and the exit arc, then outside each forward footprint.
    yield from test('boost',[('F','G05'),('E','G34')],
                    [(-130,60),(1530,125),(3000,250),(1510,485),(3650,0)])
    boost=cases['boost']
    assert [h[0] for h in boost['hits']]==[1,1,1,0,0],boost
    assert abs(boost['delta'][0]-2500)<65 and abs(boost['delta'][1])<15,boost
    assert {'SM_GS_Split34','SM_GS_Exit34'}<=set(boost['meshes']),boost
    yield from test('jump',[('W+R','G24')],[(2800,1010),(2800,1240)])
    yield from test('dive_chain',[('Caps+Q','G67'),('F','G78')])
    # Exercise the actual router, including held Shift across the buffer and
    # the two nodes where a plain RMB must retain its old transition.
    yield from test('heave',[('Shift+RMB','G64')],[(540,90),(1120,-180),(1580,215),(2140,-330),(2740,705),(2740,950),(3240,0)])
    yield from tap('Shift+RMB')
    yield from wait(.18)
    assert not name().startswith('AM_GS_'),name()
    report['heave_lock']=True
    yield from test('plain_follow',[('RMB','G02'),('RMB','G27')])
    yield from test('held_follow',[('LMB','G01'),('RMB','G27')],hold_shift_from=1)
    yield from test('after_rise',[('RMB','G02'),('Shift+RMB','G64'),('E','G83')])
    yield from test('after_horizon',[('Q','G17'),('RMB','G64'),('RMB','G81')],hold_shift_from=0)
    yield from test('after_sunset',[('LMB','G19'),('RMB','G64'),('LMB','G74')],hold_shift_from=0)
    yield from test('after_cross',[('E','G18'),('RMB','G46'),('RMB','G64'),('T','G85')],hold_shift_from=0)
    yield from test('forward_heave',[('W+Shift+RMB','G64')])
    restore()
    pc.set_ignore_look_input(False)
    assert report['mesh']=='SK_DarkKnight'
    assert {'SM_GS_Wheel','SM_GS_Impact71'}<=set(cases['wheel']['meshes'])
    dive=cases['dive']
    assert {'SM_GS_Lift67','SM_GS_Impact67'}<=set(dive['meshes'])
    assert 625<=dive['height']<=680 and abs(dive['delta'][0]-2100)<80 and abs(dive['delta'][2])<10,dive
    assert {'SM_GS_Pass0','SM_GS_Pass1'}<=set(cases['caps']['meshes'])
    assert cases['first']['hits'][0][0]==1 and cases['first']['hits'][1][0]==0
    assert cases['wheel']['height']>=255 and cases['wheel']['hits'][0][0]==1 and cases['wheel']['hits'][1][0]==0
    assert [s[0] for s in cases['rush']['hits']]==[1,1,0] and 3800<cases['rush']['delta'][0]<4200
    assert cases['left']['delta'][1]<-780 and cases['right']['delta'][1]>780
    assert [s[0] for s in dive['hits']]==[1,1,1,0,0],dive
    # Check the capsule as well as the authored root. A drifting apex or a
    # curved plunge can still produce the correct peak and final position.
    path=dive['path']
    assert any(x<570 and z>640 for x,z in path),path
    plunge=[(x,z) for x,z in path if 570<x<2050]
    assert len(plunge)>=2 and all(abs(z-660*(2100-x)/1575)<16 for x,z in plunge),plunge
    for case in ('rush','left','right','jump','dive','backstep','boost'):
        assert 0<cases[case]['weapon_echo']<=2,case
    assert [s[0] for s in cases['return']['hits']]==[2,0] and abs(cases['backstep']['delta'][0]+1000)<80
    assert [s[0] for s in cases['jump']['hits']]==[1,0]
    heave=cases['heave']
    assert 'SM_GS_Heave64' in heave['meshes'] and 'SM_GS_Arc100' not in heave['meshes'],heave
    assert 225<=heave['delta'][0]<=255 and abs(heave['delta'][1])<8,heave
    assert [h[0] for h in heave['hits']]==[1,1,1,1,1,0,0],heave
    for label,(_,_,_,target) in windows.items():
        samples=cases[label].get('edge_height',[])
        assert samples and all(abs(z-target)<3 for _,z in samples),(label,samples)
    path=heave['blade_path']
    assert any(t<=.72 and x>120 for t,x,z in path),path
    assert all(x>60 for t,x,z in path if .81<=t<=1.) and any(z>90 for t,x,z in path if t>=1.),path
    times=heave['first_hit'][:5]
    assert .80<=times[0]<times[1]<times[2]<times[3]<times[4]<=1.29,times
    report['passed']=not misses

base['tick'].__globals__['run']=run
