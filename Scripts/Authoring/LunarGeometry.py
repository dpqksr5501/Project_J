"""Body-relative paths in cm. Sweep only the displacement Mover actually accepted."""
import math
from SpellbladeMobility import MOTION
from SpellbladeRoutes import MOVES, LUNAR_NAMES, STEPS, passage_times, stride

SAVE={'Crescent':('Moon',0.),'Gate':('Pair',0.),'Void':('Halo',0.),
      'Fork':('Bend',1400.)}
USE={'Recall':('Moon',1),'Converge':('Pair',1),'Traverse':('Pair',2),
     'Collapse':('Halo',1),'Rupture':('Halo',1),'Reverse':('Bend',1)}
SEED_ONLY=STEPS | {'Ward'}
DASH={m.name for m in MOVES if m.name in LUNAR_NAMES and math.hypot(m.forward,m.right)>=300}
# The radius controls the playable outer edge, not the decorative sparks.
RADIAL={'Void':685,'BlackSun':585,'Collapse':520,'Zenith':760,'Spiral':425,'Rupture':610,'GroundGush':690,'Hammer':478,'Downstroke':374,'Still':430}
WIDTH={'Crescent':385,'Recall':320,'Refract':219,'Sundering':445,'DrawL':270,'DrawR':270,
       'Traverse':264,'Fork':265,'Gate':344,'HollowThrust':126,'Riposte':188,
       'FallingStar':275,'RearArc':338,'ThirdFlash':196,'WakeWave':260,'Emerge':175,
       'Dawn':336,'Fade':312,'RailL':287,'RailR':287,'FootL':178,'FootR':178,
       'RakeL':212,'RakeR':212,'Vacate':247,'NeedleRain':149,'Stitch':202,
       'Skip':247,'BreakL':307,'BreakR':307,'Fold':266,'WindL':330,'WindR':330,
       'Chase':336,'Crossing':320,'Flashpoint':307,'LongNight':386,'Wake':314,
       'GroundGush':326,'ChordLunge':157,'QuickFollow':249,'Pierce':163,'Skewer':151}

def sweeps(move, index):
    # A finisher must not sweep its area radius back down the last leg.
    return move.name in SEED_ONLY or (MOTION[move.name].passage and index != 0)

def release(m):
    if m.name in SEED_ONLY:return m.start+.027
    if m.name not in DASH:return m.stop-.105
    # Origin is sampled during movement, not at the planned end of a dash.
    # Let the arc unfurl around the arriving body, not behind the camera.
    # Cap the remaining displacement when the world-space mesh is detached.
    # A percentage alone left several metres of air on lateral 22 m cuts.
    fraction=1.-min(.105,78./MOTION[m.name].cm)
    return next(i/120 for i in range(math.ceil(m.stop*120)+1) if stride(m,i/120)[0]>=fraction)

def samples(m):
    n=m.name
    if n in SEED_ONLY:
        yield m.stop,[(0,0,1,0,1)]
        return
    if MOTION[n].passage:
        width=WIDTH.get(n,181)
        # Orient the cross section perpendicular to the real movement,
        # including lateral attacks that keep looking at the boss.
        def point(y):
            return (y,0,y,1,radius) if m.right else (0,y,1,y,radius)
        if width<=210:
            radius=width
            shape=[point(0)]
        else:
            radius=max(115,math.ceil(width/3))
            reach=width-radius
            shape=[point(y) for y in (-reach,0,reach)]
        for t in passage_times(m,include_end=True):
            yield min(t,m.stop-.012),shape
    if n in RADIAL:
        radius=RADIAL[n]-145
        strokes=[(0,0,radius*math.cos(i*math.pi/8),radius*math.sin(i*math.pi/8),145) for i in range(16)]
    elif n in ('Converge','Crossing','Stitch'):
        strokes=[(-120,-340,475,340,125),(-120,340,475,-340,125)]
    else:
        w=WIDTH.get(n,240)
        strokes=[(0,110-w,105,w-110,124)]
        if MOTION[n].shape=='관통':strokes=[(-25,0,265,0,min(124,w))]
    yield m.stop,strokes
