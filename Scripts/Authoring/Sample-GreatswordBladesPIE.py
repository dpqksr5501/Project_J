"""Capture actor-relative Greatsword tip and grip samples for GreatswordBladePaths.py."""
from pathlib import Path
import os,runpy,sys
import unreal as u
os.environ['PROJECT_J_DIRECTED_MAP']='/Game/ThirdPerson/Lvl_ThirdPerson'
here=Path(__file__).resolve().parent
os.environ['PROJECT_J_HUNT_PACK_REPORT']=(here.parents[1]/'Saved/Logs/GreatswordBladeCapture.json').as_posix()
base=runpy.run_path(str(here.parent/'Validation/Verify-DirectedSkillEffectsPIE.py'))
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
    cmd('summon '+cls.get_path_name())
    pawn,=[p for p in u.GameplayStatics.get_all_actors_of_class(world,cls) if p!=previous]
    pc.possess(pawn)
    previous.set_actor_hidden_in_game(True)
    previous.set_actor_enable_collision(False)
    pc.player_state.get_component_by_class(u.Project_JEquipmentManagerComponent).equip_item(
        u.load_asset('/Game/DataAssetSets/Animation_Profiles/Equip/DA_Greatsword_Equip'))
    weapon=pawn.get_component_by_class(u.Project_JWeaponPresentationComponent)
    yield from wait(2.5)
    deadline=now()+14
    while not weapon.get_spawned_weapon() and now()<deadline:yield
    assert weapon.get_spawned_weapon(),'Equipment did not become ready'
    cmd('DisableAllScreenMessages')
    cmd('ProjectJ.Combat.PoseEcho')
    cmd('ProjectJ.Combat.TravelPhase')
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
    report['attacks']={}
    import time
    sys.path.insert(0,str(Path(__file__).resolve().parent))
    from GreatswordRoutes import ARTS
    arts={m.i:m for m in ARTS if m.side<=0}
    for extra,m in enumerate([x for x in ARTS if x.side>0],91):arts[extra]=m
    done=set()
    seqs=[[8,32,34],[1,25,26],[2,28,86],[3,52,31],[4,29,30],[5,33,35,37],[61,71,74,85],[6,41],[7,56,57],[10,40,45,46,48],[11,44],[12,38,39],[9,36],[13,43],[14,42],[15,65,73,79,89],[16,63,81,82,84],[17,27],[18,47],[19],[20,50],[21],[22],[23],[24,75],[61,72],[62,77,80],[64,83,88],[66],[67],[68,76],[69],[70,78,90],[3,53],[3,54],[3,55],[7,51],[3],[7,56,58],[18,20,49],[7,56,59],[68,87],[7,56,60]]
    seqs.extend([i] for i,m in arts.items() if m.side>0)
    report['misses']=[]
    entry=pawn.get_actor_location()
    begin=time.monotonic()
    G=base['tick'].__globals__
    local=u.AbilitySystemLibrary
    guard=u.GameplayTagContainer()
    guard.import_text('(GameplayTags=((TagName="State.Combat.GuardConfirmed")))')
    clocks={}
    def read(i):
        t=anim.montage_get_position(anim.get_current_active_montage())
        if i in done:return t
        m=arts[i]
        row=report['attacks'].setdefault(i,dict(samples=[]))
        frame=pawn.get_actor_transform()
        coords=[]
        for k in ("WeaponGroundProbe_Tip","WeaponGrip_R"):
            point=weapon.get_weapon_socket_transform(k)
            if not point:raise Exception("socket "+k)
            v=u.MathLibrary.inverse_transform_location(frame,point.translation)
            coords.extend(round(q,2) for q in v.to_tuple())
        row['samples'].append([round(t,5)]+coords)
        if t>=(m.contacts[-1][0] if m.contacts else .12):row['captured']=True
        return t
    def series(seq):
        if time.monotonic()-begin>630:raise Exception("audit time bound")
        G["started"]=time.monotonic()
        for i in seq:
            if arts[i].cd:yield from wait(max(0.,clocks.get(arts[i].group,0)-now()))
        pawn.teleport(entry,u.Rotator(yaw=0))
        pc.set_control_rotation(u.Rotator(yaw=0,pitch=-21))
        yield from wait(.48)
        prev=None
        for i in seq:
            m=arts[i]
            if prev:
                a=arts[prev]
                while name()=='AM_GS_'+a.name:
                    t=read(prev)
                    if t>=a.open-.118*a.rate:break
                    yield
                if prev==3:
                    try:report['guard']=local.add_loose_gameplay_tags(pawn,guard,False)
                    except Exception as e:report['guard']=str(e)
            yield from tap(m.keys)
            end=now()+.86
            while now()<end and name()!='AM_GS_'+m.name:
                if prev and name()=='AM_GS_'+arts[prev].name:read(prev)
                yield
            if prev and report['attacks'].get(prev,{}).get('captured'):done.add(prev)
            if prev==3:
                try:local.remove_loose_gameplay_tags(pawn,guard,False)
                except:pass
            if name()!='AM_GS_'+m.name:
                report['misses'].append([seq,i,name()])
                prev=None
                break
            if m.cd:clocks[m.group]=now()+m.cd+.08
            read(i)
            prev=i
        end=now()+5.
        while anim.is_any_montage_playing() and now()<end:
            if prev and name()=='AM_GS_'+arts[prev].name:read(prev)
            yield
        if prev and report['attacks'].get(prev,{}).get('captured'):done.add(prev)
        u.GameplayStatics.set_global_time_dilation(world,1.)
        yield from wait(.22)
        u.log('Blade capture '+str(seq)+' DONE '+str(len(done))+' MISS '+str(report['misses'][-2:]))
    seqs.sort(key=lambda s:0 if any(i in s for i in (9,24,1,14,90)) else 1)
    yield from wait(.4)
    for seq in seqs:
        if not set(seq).issubset(done):yield from series(seq)
    for i in sorted(set(arts)-done):
        if i in done:continue
        route=min([s[:s.index(i)+1] for s in seqs if i in s],key=len)
        yield from series(route)
    restore()
    pc.set_ignore_look_input(False)
    report['passed']=done==set(arts)
base['tick'].__globals__['run']=run
