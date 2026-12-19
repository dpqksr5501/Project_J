"""Authored Spellblade graph delta. All lengths in cm, all timing in montage source seconds.
No engine imports. Runtime consumes cooked CombatStyle assets, never this table.
"""
from dataclasses import dataclass
import math

@dataclass(frozen=True)
class Move:
    name: str
    source: str
    keys: str
    forward: int
    right: int
    start: float
    stop: float
    rate: float
    window: float = 0
    bend: int = 0
    motif: str = 'edge'


# Seconds on each donor. The fourth value is the peak pelvis offset in cm.
# SprintAttack already leaves the ground. Phantom has two separate impulses.
STRIDES = {
    'SprintAttack': ((.265, .607, 1., 0.),),
    'Light01': ((.125, .418, 1., 12.),),
    'Light02': ((.10, .405, 1., 11.),),
    'Light03': ((.108, .406, 1., 13.),),
    'Flurry_1': ((.075, .365, .58, 11.), (.64, .90, .42, 9.)),
    'QuickSkill': ((.096, .383, 1., 14.),),
    'QuickFollow': ((.124, .435, 1., 10.),),
    'RightAttack': ((.19, .534, 1., 11.),),
    'ChordLunge': ((.238, .554, 1., 10.),),
}


def wants_travel(move):
    # Short retreats still displace the body. Leave planted counter steps and
    # ordinary casting recoil alone. This must not select the long root curve.
    return math.hypot(move.forward,move.right)>=300 or move.forward<=-180


def stride(move, t):
    """Normalized distance and a mesh-only weight shift along the authored path."""
    def ease(start, stop):
        x = min(1., max(0., (t-start)/(stop-start)))
        return x*x*(3.-2.*x)

    path = ease(move.start, move.stop)
    if math.hypot(move.forward, move.right) < 300:
        return path, 0., 0.
    burst = lift = lead = 0.
    for start, stop, share, height in STRIDES[move.source]:
        assert move.start <= start < stop <= move.stop
        burst += share * ease(start, stop)
        # Anticipate the first long step, settle after braking. Keep the
        # original poses and root Z at both ends of the motion window.
        phase = ease(max(move.start,start-.054), min(move.stop,stop+.066))
        pulse = 4.*phase*(1.-phase)
        lift += height * pulse
        lead += height * pulse * (1.-2.*phase) * 1.5
    return .04*path + .96*burst, lift, lead


def discharge(move):
    # The broad rupture is reserved for long gap closers. Ranged ground
    # effects keep their own destination and receive only a short launch.
    if move.source=='SprintAttack':
        return 'Break'
    if move.motif in ('orbit','cross') or move.source=='RightAttack':
        return 'Shear'
    return 'Surge'


def leg_fold(move, t, side):
    """Extra knee flexion, in degrees, during unsupported travel only."""
    if math.hypot(move.forward,move.right)<300 or move.source=='SprintAttack':
        return 0.
    # The leading leg opens for landing before the trailing heel comes down.
    lead = (side=='l') == (move.right<0 if move.right else move.forward>0)
    for start,stop,_,_ in STRIDES[move.source]:
        if start<t<stop:
            p=(t-start)/(stop-start)
            skew=p*(1.-p)*(.42 if lead else -.42)
            return (21. if lead else 26.)*math.sin(math.pi*(p+skew))**2
    return 0.


def passage_times(move):
    # Sample in distance space so the overlap follows even a short speed peak.
    count=min(7,math.ceil(math.hypot(move.forward,move.right)/215.))
    for index in range(count):
        fraction=(index+.5)/count
        low, high = move.start, move.stop
        for _ in range(18):
            middle = (low+high)*.5
            if stride(move, middle)[0] < fraction:
                low = middle
            else:
                high = middle
        yield (low+high)*.5

# Ground attacks preserve the source notify-to-contact contract. Camera forward
# is captured by the normal melee entry. No target snapping or position writes.
MOVES = (
    Move('Eclipse',   'SprintAttack','Shift.F', 1500, 0, .17,.84,1.20,.89,0,'cross'),
    Move('Orbit',     'Light03',     'Shift.Q',  825, 0, .08,.56,1.12,.67,135,'orbit'),
    Move('Phantom',   'Flurry_1',    'Shift.E',  1120, 0, .04,.93,1.12,0,180,'cross'),
    Move('Rift',      'ChargeRelease','Shift.R', 170, 0, .40,.78,1.06,.98,0,'rift'),
    Move('Nightfall', 'Finisher',    'Shift.T',  115, 0,1.29,1.88,1.14,0,0,'star'),
    Move('Horizon',   'SprintAttack','Shift.G', 2850, 0, .08,.71,1.06,.91,0,'rift'),
    Move('Flash',     'QuickSkill',  'Shift.LMB',725, 0, .05,.47,1.23,0,0,'edge'),
    Move('Pierce',    'ChordLunge',  'W.F',      850, 0, .22,.67,1.20),
    Move('Sever',     'RightAttack', 'S.F',     -760, 0, .11,.61,1.16,.72,0,'rift'),
    Move('FlankL',    'Light01',     'A.F',      125,-720,.10,.57,1.18,0,-65,'cross'),
    Move('FlankR',    'Light02',     'D.F',      125, 720,.08,.64,1.18,0,65,'cross'),
    Move('Pursuit',   'QuickSkill',  'W.Q',      1075, 0, .07,.47,1.13),
    Move('Reflux',    'QuickFollow', 'S.Q',     -710, 0, .08,.51,1.14,.66),
    Move('VeilL',     'QuickSkill',  'A.Q',       25,-485,.06,.44,1.17,0,90),
    Move('VeilR',     'QuickSkill',  'D.Q',       25, 485,.06,.44,1.17,0,-90),
    Move('HalfMoon',  'Light03',     'S.RMB',   -475, 0, .07,.49,1.06,.71,0,'orbit'),
    # Branch-only moves have no idle binding. A finite second dash costs a
    # separate press. It cannot loop into itself via the same held button.
    Move('Sweep',     'Light03',     '',         105, 0, .10,.53,1.09,.73,0,'orbit'),
    Move('Reprise',   'ChargeRelease','',       -265, 0, .18,.65,1.14,.99,0,'rift'),
    Move('Afterstep', 'SprintAttack','',         1250, 0, .14,.78,1.26,.91,0,'cross'),
    Move('Turning',   'RightAttack', '',         280, 0, .10,.56,1.16,.77,95,'orbit'),
    # Directional attacks. Width, approach, strike time and exit are independent.
    Move('StarRun',   'SprintAttack','W.E',    1500,   0,.14,.78,1.12,.91,0,'edge'),
    Move('Ebb',       'RightAttack', 'S.E',    -800,   0,.12,.62,1.12,.76,0,'cross'),
    Move('WeaveL',    'Flurry_1',    'A.E',     325,-690,.04,.93,1.09,0,185,'cross'),
    Move('WeaveR',    'Flurry_1',    'D.E',     325, 690,.04,.93,1.09,0,-185,'cross'),
    Move('SkyDivide', 'SprintAttack','W.R',    1875,   0,.12,.76,1.02,.96,0,'rift'),
    Move('Dusk',      'Light03',     'S.R',    -985,   0,.08,.54,1.03,.81,0,'orbit'),
    Move('HaloL',     'Light02',     'A.R',     270,-890,.07,.61,1.05,0,-142,'orbit'),
    Move('HaloR',     'Light02',     'D.R',     270, 890,.07,.61,1.05,0,142,'orbit'),
    # Chained only. Each entry below has an authored incoming command.
    Move('Overtake',  'SprintAttack','',       1260,   0,.15,.79,1.18,.90,0,'cross'),
    Move('Backlash',  'RightAttack', '',       -560,   0,.12,.60,1.14,.78,0,'cross'),
    Move('Slipcut',   'QuickSkill',  '',        410, 215,.06,.45,1.16,0,-148,'cross'),
    Move('Mirror',    'Light01',     '',        155,-640,.09,.55,1.10,0,116,'rift'),
    Move('Skewer',    'ChordLunge',  '',        710,   0,.19,.64,1.18),
    Move('KickMoon',  'Light03',     '',       -370,  85,.08,.51,1.11,.73,0,'orbit'),
    Move('Undertow',  'Flurry_1',    '',        940,   0,.04,.93,1.12,0,-215,'orbit'),
    Move('Scatter',   'Light02',     '',       -240, 505,.07,.52,1.14,0,88,'rift'),
    Move('Breakout',  'Light03',     '',        650,   0,.08,.51,1.11,.74,125,'cross'),
    Move('Revolve',   'RightAttack', '',        145, 570,.13,.59,1.14,.76,-96,'orbit'),
    Move('Vault',     'Light01',     '',        730,   0,.09,.53,1.15,0,155,'edge'),
    Move('FinalEdge', 'ChargeRelease','',      -198,   0,.28,.74,1.09,0,0,'rift'),
    Move('Needle',    'QuickSkill',  '',        795,   0,.06,.47,1.21,0,0,'rift'),
    Move('Split',     'Light02',     '',        360,-430,.07,.56,1.09,0,-134,'cross'),
    Move('Gyre',      'Light03',     '',        850,   0,.08,.51,1.1,.74,-177,'orbit'),
    Move('StarFall',  'RightAttack', '',        585,   0,.12,.62,1.12,.8,0,'rift'),
    Move('Corona',    'ChargeRelease','',       142,   0,.38,.79,1.05,0,0,'orbit'),
)

# ForkL is the left root track of Fork, never an additional unlock.
LUNAR = (
    Move('Crescent','Light03','V',0,0,.10,.55,1.09,.89,0,'orbit'),
    Move('Fork','SprintAttack','Shift.V',1736,636,.12,.78,1.09,.89,0,'cross'),
    Move('ForkL','SprintAttack','ShiftLeft.V',1736,-636,.12,.78,1.09,.89,0,'cross'),
    Move('Ward','QuickSkill','S.G',-120,0,.02,.24,1.14,.50),
    Move('Gate','RightAttack','Caps.R',0,0,.12,.60,1.08,.78,0,'rift'),
    Move('Void','ChargeRelease','Caps.G',0,0,.35,.74,1.03,.99,0,'orbit'),
    Move('Recall','Light02','',0,0,.09,.48,1.18,.79,0,'cross'),
    Move('Refract','QuickSkill','',0,0,.06,.44,1.12,.74,0,'rift'),
    Move('Reverse','QuickFollow','',900,0,.08,.51,1.13,.70),
    Move('RearArc','Light03','',0,0,.08,.54,1.14,.68,0,'orbit'),
    Move('Riposte','QuickSkill','',540,0,.06,.45,1.30,.68),
    Move('WakeWave','RightAttack','',-85,0,.14,.61,1.15,.77,0,'rift'),
    Move('Converge','Light01','',0,0,.10,.57,1.13,.76,0,'cross'),
    Move('Traverse','SprintAttack','',1200,0,.15,.78,1.19,.89,0,'cross'),
    Move('Collapse','Light03','',0,0,.11,.54,1.12,.76,0,'orbit'),
    Move('Rupture','ChargeRelease','',0,0,.35,.75,1.06,1.02,0,'rift'),
)
MOVES += LUNAR
LUNAR_NAMES = {move.name for move in LUNAR}

def translation(move,a):
    if move.name in ('Fork','ForkL'):
        leg=max(0.,(a-.55)/.45)
        return min(1100.,2000*a)+636*leg, move.right*leg
    return move.forward*a, move.right*a + move.bend*math.sin(math.pi*a)

# A donor window is kept if one already exists. Every edge is a fresh input,
# never a timer. Existing light/quick/bash chains keep their original priorities.
LINKS = {
    'Light01': {'Eclipse':'Eclipse', 'Flurry':'Flurry_1', 'Orbit':'Orbit'},
    'Light02': {'Eclipse':'Eclipse', 'Secondary':'RightAttack', 'Phantom':'Phantom'},
    'QuickSkill': {'Kick':'Pierce','Pierce':'Pierce','Eclipse':'Eclipse'},
    'ShortDash': {'Quick':'QuickSkill','Pursuit':'Pursuit','Eclipse':'Eclipse'},
    'Flurry_1': {'Orbit':'Orbit','Eclipse':'Eclipse'},
    'Flurry_2': {'Orbit':'Orbit','Sever':'Sever','Release':'ChargeRelease'},
    'Flurry_3': {'Orbit':'Orbit','Rift':'Rift'},
    'Bash2': {'Eclipse':'Eclipse'}, 'Bash3': {'Rift':'Rift'},
    'Twin1': {'Orbit':'Orbit'}, 'ChordLunge': {'Eclipse':'Eclipse'},
    'Eclipse': {'Primary':'Sweep','Secondary':'Reprise','Kick':'Afterstep',
                'Eclipse':'Afterstep','Pierce':'Afterstep','Flurry':'Flurry_1','Orbit':'Orbit'},
    'Afterstep': {'Primary':'Sweep','Secondary':'Reprise','Quick':'QuickSkill'},
    'Orbit': {'Primary':'Turning','Flurry':'Flurry_1','Finisher':'Finisher'},
    'Turning': {'Primary':'Light01','Release':'ChargeRelease'},
    'Phantom': {'Flurry':'Flurry_2','Primary':'Flurry_2','Release':'ChargeRelease','Sever':'Sever'},
    'Rift': {'Finisher':'Finisher','Primary':'Light01'},
    'Horizon': {'Primary':'Sweep','Flurry':'Flurry_1','Eclipse':'Eclipse','Quick':'QuickSkill'},
    'Pierce': {'Release':'ChargeRelease','Primary':'Light01','Orbit':'Orbit'},
    'Sever': {'Horizon':'Horizon','Quick':'QuickSkill'},
    'Reflux': {'Eclipse':'Eclipse','Release':'ChargeRelease'},
    'HalfMoon': {'Quick':'QuickSkill','Eclipse':'Eclipse'},
    'Sweep': {'Flurry':'Flurry_1','Secondary':'RightAttack','Quick':'QuickSkill'},
    'Reprise': {'Release':'ChargeRelease'},
}
for name in ('Flash','Pursuit','VeilL','VeilR'):
    LINKS[name] = {'QuickFollow':'QuickFollow','Primary':'QuickFollow','Kick':'Pierce',
                   'Pierce':'Pierce','Eclipse':'Eclipse'}
for name in ('FlankL','FlankR'):
    LINKS[name] = {'Primary':'Light02','Quick':'QuickSkill','Secondary':'Turning'}
# Late exits on formerly terminal originals. Damage and trail events finish first.
EXITS={'Light03':(.74,.20),'RightAttack':(.81,.18),'Kick':(.40,.22),
       'QuickFollow':(.71,.18),'SprintAttack':(.95,.18),'ChargeRelease':(1.08,.18)}
# Gameplay seconds of anticipation. Keep double strikes playable on their
# second beat, short kicks deliberate and heavy exits more committed.
BUFFER_LEAD = {
    'Kick': .20, 'ShortDash': .25, 'Light01': .30, 'Light02': .30, 'Light03': .31,
    'Flurry_1': .36, 'Flurry_2': .34, 'Flurry_3': .34,
    'Bash1': .32, 'Bash2': .27, 'Bash3': .27, 'Twin1': .31,
    'ChargeRelease': .29, 'RightAttack': .32, 'SprintAttack': .34,
    'QuickSkill': .28, 'QuickFollow': .30, 'ChordLunge': .30,
}
_MOVE_BY_NAME = {m.name:m for m in MOVES}

def dodge_unlock(name,last_contact):
    """Committed casts and heavy releases. Ordinary actions retain free dodge."""
    if name in ('Finisher','Nightfall'):
        return -1.
    move = _MOVE_BY_NAME.get(name)
    source = move.source if move else name
    if source in ('ChargeRelease','Flurry_4','Bash4','Twin2','GroundGush'):
        return round(last_contact+.05,4)
    return 0.

def input_timing(name, start, rate):
    """Authored lower bound in source seconds plus a game-time look-ahead."""
    move = _MOVE_BY_NAME.get(name)
    lead = BUFFER_LEAD[move.source if move else name]
    if move and math.hypot(move.forward,move.right) >= 1000:
        lead = max(lead, .35)
    # At increased speed, still require the windup to be visible. The live
    # instance rate determines the later of this floor and the real-time gate.
    return round(max(.08, start - lead * rate * 1.35), 4), lead

def transition_delay(target, start, duration, last_contact):
    """Delay the exit inside its own notify. Never cut the final damage sample."""
    move = _MOVE_BY_NAME.get(target)
    if target in ('Finisher', 'ChargeRelease', 'Rift', 'FinalEdge', 'Corona', 'Nightfall','Void','Rupture'):
        settle = .045
    elif move and move.forward >= 900:
        settle = .024
    else:
        settle = 0.
    # Leave 90ms of source time on narrow windows. Compress only the
    # optional anticipation of the destination, never the contact guard.
    delay = round(max(0., min(settle, duration - .090), last_contact + .012 - start), 4)
    if duration - delay < .0899:
        raise ValueError(f'{target} needs a later or longer transition window')
    return delay

# Only long through-cuts carry body contacts during travel. Other movements
# choose an endpoint hit, or leave a line for a deliberately separate attack.
PASS_THROUGH={'Eclipse','Afterstep','StarRun','Overtake'}
SEAMS={
    'PASSAGE': {'Eclipse','Afterstep','Horizon','Orbit','StarRun','Ebb','WeaveL','WeaveR',
                'SkyDivide','HaloL','HaloR','Overtake','Mirror','Breakout','Revolve','Vault',
                'Needle','Split','Gyre','FlankL','FlankR','Sever','Pursuit','HalfMoon'},
    'CROSSCUT': {'Light02','QuickSkill','Kick','ShortDash','Flurry_1','Bash2','Twin1','Flash','Slipcut'},
    'DETONATE': {'Light03','RightAttack','ChargeRelease','Flurry_4','Bash4','Rift','Reprise','Sweep',
                 'Turning','Dusk','StarFall','Backlash','KickMoon','Scatter','FinalEdge','Corona'},
}
SEAMS['PASSAGE'].update(('Fork','ForkL','Traverse','Reverse','Riposte'))
SEAMS['CROSSCUT'].update(('Refract','Converge','WakeWave'))
SEAMS['DETONATE'].update(('RearArc','Recall','Rupture','Collapse'))
def seam_action(name):
    return next((role for role,nodes in SEAMS.items() if name in nodes),'NONE')

EXTRA_LINKS={
    'Light01':{'Kick':'Kick','StarRun':'StarRun','Quick':'QuickSkill'},
    'Light02':{'Kick':'Kick','HaloL':'HaloL','HaloR':'HaloR','Release':'ChargeRelease'},
    'Light03':{'Kick':'Overtake','Secondary':'Backlash','Eclipse':'Eclipse','Orbit':'Orbit'},
    'RightAttack':{'Primary':'Slipcut','Quick':'Mirror','StarRun':'StarRun','Sever':'Sever'},
    'Kick':{'Primary':'Skewer','Secondary':'KickMoon','Flurry':'Flurry_1','Eclipse':'Eclipse'},
    'ShortDash':{'Kick':'Breakout','Secondary':'RightAttack','Flurry':'Flurry_1'},
    'QuickSkill':{'Secondary':'RightAttack','WeaveL':'WeaveL','WeaveR':'WeaveR'},
    'QuickFollow':{'Flurry':'Undertow','Secondary':'Scatter','StarRun':'StarRun'},
    'SprintAttack':{'Primary':'Light01','Quick':'QuickSkill','Secondary':'RightAttack'},
    'ChargeRelease':{'Finisher':'Finisher','Horizon':'Horizon'},
    'Flurry_1':{'Secondary':'Revolve','StarRun':'StarRun'},
    'Flurry_2':{'Kick':'Vault','WeaveL':'WeaveL','WeaveR':'WeaveR'},
    'Flurry_3':{'Secondary':'FinalEdge','Dusk':'Dusk'},
    'ChordLunge':{'Kick':'Needle','Flurry':'Flurry_1'},
    'Bash1':{'Secondary':'Split','Quick':'QuickSkill'},
    'Bash2':{'Secondary':'RightAttack','Orbit':'Orbit'},
    'Bash3':{'StarRun':'StarRun','Finisher':'Finisher'},
    'Twin1':{'Kick':'Gyre','Eclipse':'Eclipse'},
    'StarRun':{'Flurry':'StarFall','Secondary':'Reprise','Primary':'Sweep','Quick':'QuickSkill'},
    'StarFall':{'Primary':'Light01','Eclipse':'Eclipse','Finisher':'Finisher'},
    'Ebb':{'Release':'ChargeRelease','Eclipse':'Eclipse','Primary':'Light01'},
    'SkyDivide':{'Secondary':'RightAttack','Finisher':'Finisher','Release':'ChargeRelease'},
    'Dusk':{'Horizon':'Horizon','Quick':'QuickSkill'},
    'Overtake':{'Primary':'Sweep','Secondary':'Reprise','Flurry':'Flurry_1'},
    'Backlash':{'Quick':'QuickSkill','Horizon':'Horizon'},
    'Slipcut':{'Primary':'Light02','Release':'ChargeRelease','Kick':'Kick'},
    'Mirror':{'Release':'ChargeRelease','Flurry':'Flurry_1','Primary':'Turning'},
    'Skewer':{'Quick':'QuickSkill','Release':'ChargeRelease','Primary':'Light01'},
    'KickMoon':{'StarRun':'StarRun','Quick':'QuickSkill'},
    'Undertow':{'Flurry':'Flurry_2','Primary':'Flurry_2','Secondary':'RightAttack'},
    'Scatter':{'Horizon':'Horizon','Quick':'QuickSkill'},
    'Breakout':{'Primary':'Turning','Secondary':'Reprise','Flurry':'Flurry_1'},
    'Revolve':{'Primary':'Light03','Flurry':'Flurry_2','Release':'ChargeRelease'},
    'Vault':{'Flurry':'Flurry_3','Primary':'Light03','Secondary':'Reprise'},
    'Needle':{'Primary':'Sweep','Secondary':'RightAttack'},
    'Split':{'Flurry':'Bash2','Primary':'Bash2','Secondary':'RightAttack'},
    'Gyre':{'Secondary':'Twin2','Primary':'Turning','Release':'ChargeRelease'},
}
for name in ('WeaveL','WeaveR'):
    EXTRA_LINKS[name]={'Flurry':'Flurry_2','Primary':'Flurry_2','Secondary':'RightAttack','Release':'ChargeRelease'}
for name in ('HaloL','HaloR'):
    EXTRA_LINKS[name]={'Secondary':'Corona','Primary':'Turning','Flurry':'Flurry_1'}
for name,additions in EXTRA_LINKS.items():
    routes=LINKS.setdefault(name,{})
    assert not (routes.keys() & additions.keys()),name
    routes.update(additions)
LUNAR_LINKS = {
    'Crescent':dict(Secondary='Recall',Quick='Refract',Eclipse='Eclipse',Orbit='Orbit'),
    'Eclipse':dict(Crescent='Recall',ElbowRush='RearArc'),
    'Horizon':dict(ElbowRush='RearArc',Void='Void'),
    'StarRun':dict(ElbowRush='RearArc',Gate='Gate'),
    'Sever':dict(Secondary='WakeWave',Gate='Gate'),
    'Reflux':dict(Secondary='WakeWave',Ward='Ward'),
    'Ebb':dict(Secondary='WakeWave',Crescent='Crescent'),
    'HalfMoon':dict(Secondary='WakeWave'),
    'Light01':dict(Crescent='Crescent',Ward='Ward'),
    'Light02':dict(Gate='Gate',Fork='Fork',ForkL='ForkL'),
    'Light03':dict(Void='Void',Crescent='Crescent'),
    'Orbit':dict(Void='Void',Ward='Ward'),
    'Fork':dict(Quick='Reverse',ElbowRush='RearArc',Eclipse='Eclipse',Flurry='Flurry_1'),
    'Ward':dict(Primary='Riposte',Secondary='WakeWave',Sever='Sever'),
    'Gate':dict(Primary='Converge',Flurry='Traverse',Orbit='Orbit'),
    'Void':dict(Secondary='Collapse',Release='Rupture',Horizon='Horizon'),
    'Recall':dict(Flurry='Flurry_1',Release='ChargeRelease',Orbit='Orbit'),
    'Refract':dict(Horizon='Horizon',Eclipse='Eclipse',Gate='Gate'),
    'Reverse':dict(Eclipse='Eclipse',Secondary='RightAttack',Ward='Ward'),
    'RearArc':dict(Primary='Light01',Flurry='Flurry_1',Void='Void'),
    'Riposte':dict(Flurry='Flurry_1',Release='ChargeRelease',Eclipse='Eclipse'),
    'WakeWave':dict(Crescent='Crescent',Fork='Fork',ForkL='ForkL',Horizon='Horizon'),
    'Converge':dict(Flurry='Traverse',Release='ChargeRelease',Void='Void'),
    'Traverse':dict(Primary='Converge',ElbowRush='RearArc',Orbit='Orbit'),
    'Collapse':dict(Orbit='Orbit',Finisher='Finisher',Phantom='Phantom'),
    'Rupture':dict(Finisher='Finisher',Eclipse='Eclipse'),
}
LUNAR_LINKS['ForkL']=LUNAR_LINKS['Fork'].copy()
for name,extensions in LUNAR_LINKS.items():
    routes=LINKS.setdefault(name,{})
    assert not routes.keys() & extensions.keys(),name
    routes.update(extensions)
# Holding the initiating chord must not prevent deliberate mouse follow-ups.
for routes in LINKS.values():
    if 'Primary' in routes and 'Flash' not in routes:
        routes['Flash'] = routes['Primary']
    if 'Quick' in routes:
        for action in ('Pursuit','VeilL','VeilR'):
            routes.setdefault(action,action)
