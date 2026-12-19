"""Lunar attack footprints in actor centimetres, source montage seconds."""
import math
from SpellbladeRoutes import passage_times

# First release, payload centre and source duration of the drawn front.
FRONTS = {
    'Crescent':(.38,1380, .52), 'Recall':(.30,810,.47), 'Refract':(.32,1070,.41),
    'Gate':(.38,705,.69), 'Converge':(.39,665,.38), 'Traverse':(.26,0,.56),
    'Void':(.49,700,.54), 'Rupture':(.53,1050,.51), 'Collapse':(.29,285,.48),
    'RearArc':(.35,-285,.39), 'WakeWave':(.37,740,.43), 'Ward':(.04,72,.31),
    'Riposte':(.28,145,.42), 'Reverse':(.27,125,.41),
    'Fork':(.34,84,.48), 'ForkL':(.34,84,.48),
}
SAVE={'Crescent':('Moon',1600.),'Gate':('Pair',0.),'Void':('Halo',0.),
      'Fork':('Bend',1100.),'ForkL':('Bend',1100.)}
USE={'Recall':('Moon',1),'Refract':('Moon',1),'Converge':('Pair',1),
     'Traverse':('Pair',2),'Collapse':('Halo',1),'Rupture':('Halo',1),'Reverse':('Bend',1)}
DASH={'Traverse','Reverse','Fork','ForkL','Riposte'}
RINGS={'Void':(400,1000),'Collapse':(0,585),'Rupture':(820,1410)}

def rim(r,width,start=0.,span=math.tau):
    count=16 if span==math.tau else 9
    points=[(r*math.cos(start+span*i/count),r*math.sin(start+span*i/count)) for i in range(count+1)]
    return [(*a,*b,width) for a,b in zip(points,points[1:])]

def samples(m):
    n=m.name
    if n in DASH:
        for t in passage_times(m):
            yield t,[(-103,0,118,0,123)]
        yield m.stop,[(0,-162,110,162,141)]
    elif n=='Ward':
        # Seed only. No attack volume on a failed parry.
        yield .28,[(0,0,1,0,1)]
    elif n in RINGS:
        lo,hi=RINGS[n]
        mid=(lo+hi)/2
        t=FRONTS[n][0]
        for i,frac in enumerate((.25,.75)):
            if n=='Collapse':frac=1.-frac
            yield t+.10+i*.16,rim(lo+frac*(hi-lo),(hi-lo)*.25)
    elif n=='RearArc':
        yield .48,rim(276,218,math.pi*.5,math.pi)
    elif n=='Gate':
        yield .51,[(96,y,1210,y,109) for y in (-250,250)]
    elif n=='Converge':
        yield .57,[(0,y,1240,-y,135) for y in (-250,250)]
    else:
        length,width={'Crescent':(1600,375),'Recall':(1000,285),'Refract':(1220,313),'WakeWave':(940,260)}[n]
        start,_,life=FRONTS[n]
        for i in range(5):
            x=length*(i+1)/5
            # Overlapping curved stations, one shared target ledger per attack.
            yield start+life*(.10+.14*i),[(x-115,-width,x,0,174),(x,0,x-115,width,174)]
