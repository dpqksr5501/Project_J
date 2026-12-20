"""Damage, stop points and repeated turns in a two-player spellblade run.

Use real inputs and authoritative training targets in the disposable PIE map.
x/y are centimetres from the start of this case. A threefold dummy is a large
blocking capsule, not an assertion about any particular boss or its AI.
"""
import unreal as u


# Keys, expected montages, lane, (x, y, scale, total hits) per body.
# The two deep targets are on LongNight's stored mark and well outside
# Still's 430 cm radius. Only the optional mark detonation may re-hit them.
CORNER=[(740,5,1,1),(1905,-985,1,1),(3010,-2016,1,1),(4035,-1980,1,1),(2855,-990,1,0)]
CASES = [
    ('V A.F LeftShift.G', 'Crescent BreakL LongNight', 'turn', CORNER),
    ('V Q Q', 'Crescent Refract ThirdFlash', 'packs',
     [(630,25,1,1),(1230,-53,1,1),(2570,-22,1,1),(2920,43,1,1),
      (4140,15,1,1),(4520,-64,1,1),(2580,845,1,0)]),
    ('V', 'Crescent', 'large',
     [(375,24,1,1),(825,-33,1,1),(1510,0,3,1),(2320,10,1,0)]),
    ('V', 'Crescent', 'end', [(1900,0,1,1)]),
    ('W.F', 'Pierce', 'approach', [(770,0,1,1),(1455,0,1,0)]),
    ('E A.G L D.G E', 'Flurry_1 FootL BasicCut01 FootR Flurry_1', 'boss',
     [(269,-198,3,None),(90,732,1,0)]),
    ('CapsLock.V F R R', 'GroundGush Wake Hammer Still', 'fracture',
     [(537,45,1,1),(1270,-24,1,1),(1880,-404,1,1),(1100,960,1,0)]),
    ('V A.F LeftShift.G R', 'Crescent BreakL LongNight Still', 'corner',
     [(x,y,s,count+int(j in (2,3))) for j,(x,y,s,count) in enumerate(CORNER)]),
]


def hits(target):
    return target.get_editor_property('strike_stats').get_editor_property('hit_count')


def peer(target, client):
    replicas=u.GameplayStatics.get_all_actors_of_class(client,target.get_class())
    return next((p for p in replicas if (p.get_actor_location()-target.get_actor_location()).length()<2.),None)


class Lane:
    def __init__(self,case,server,client,authority,template):
        self.name,self.points=case[2:]
        self.client=client
        self.server=server
        self.origin=authority.get_actor_location()
        game=u.get_default_object(u.GameplayStatics)
        self.targets=[]
        self.events=[]
        self.counts=[0]*len(self.points)
        self.min_gap=1.e6
        for x,y,scale,_ in self.points:
            pos=self.origin+u.Vector(x,y,86.*scale-98.)
            tm=u.Transform(location=pos,scale=u.Vector(scale,scale,scale))
            t=game.call_method('BeginDeferredActorSpawnFromClass',(
                server,template.get_class(),tm,u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
            self.targets.append(game.call_method('FinishSpawningActor',(t,tm)))

    def ready(self):
        for t,(_,_,scale,_) in zip(self.targets,self.points):
            remote=peer(t,self.client)
            if not remote:return False
            for obj in (remote,t):
                r=obj.get_component_by_class(u.CapsuleComponent).get_scaled_capsule_radius()
                assert abs(r-42.*scale)<.1,(self.name,scale,r)
        return True

    def sample(self,authority,montage):
        here=authority.get_actor_location()-self.origin
        for j,(t,(x,y,scale,_)) in enumerate(zip(self.targets,self.points)):
            if scale>1:
                radius=authority.get_component_by_class(u.CapsuleComponent).get_scaled_capsule_radius()
                self.min_gap=min(self.min_gap,((here.x-x)**2+(here.y-y)**2)**.5-42.*scale-radius)
            count=hits(t)
            if count!=self.counts[j]:
                self.events.append((j,count,montage,round(here.x),round(here.y)))
                self.counts[j]=count

    def finish(self,report,row):
        remote=[hits(p) if (p:=peer(t,self.client)) else -1 for t in self.targets]
        report.setdefault('lanes',{})[self.name]=dict(local=remote,server=self.counts,
            events=self.events,gap_cm=self.min_gap if self.min_gap<1.e5 else None)
        for t in self.targets:t.destroy_actor()
        def fail(*reason):report['misses'].append((self.name,*reason))
        if remote!=self.counts:fail('replication',self.counts,remote)
        if self.min_gap< -3.:fail('overlap',self.min_gap)
        for j,(_,_,_,expected) in enumerate(self.points):
            if expected is not None and expected!=self.counts[j]:fail('body',j,expected,self.counts[j])
        for delta in (row['delta'],row['server_delta']):
            if self.name in ('large','end','approach'):
                stops={'large':(1300,1365),'end':(1780,1830),'approach':(655,705)}
                low,high=stops[self.name]
                if not low<=delta[0]<=high or abs(delta[1])>15.:fail('blocking',delta)
        if self.name in ('turn','corner'):
            for j in (2,3):
                events=[e[2] for e in self.events if e[0]==j]
                expected=['AM_SB_LongNight']+(['AM_SB_Still'] if self.name=='corner' else [])
                if events!=expected:fail('mark',j,events)
        if self.name=='boss':
            for node in ('FootL','FootR'):
                if not any(e[0]==0 and e[2].endswith('_'+node) for e in self.events):fail('side attack',node)

