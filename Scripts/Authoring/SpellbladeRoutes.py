"""Authored Spellblade graph delta. All lengths in cm, all timing in montage source seconds.
No engine imports. Runtime consumes cooked CombatStyle assets, never this table.
"""
from dataclasses import dataclass
import math
from SpellbladeMobility import MOTION, wire_additions

@dataclass(frozen=True)
class Move:
    name: str
    source: str
    keys: str
    start: float
    stop: float
    rate: float
    window: float = 0
    motif: str = 'edge'

    @property
    def forward(self):
        return MOTION[self.name].offset[0]

    @property
    def right(self):
        return MOTION[self.name].offset[1]


# Seconds on each donor. The fourth value is the peak pelvis offset in cm.
# SprintAttack already leaves the ground. Phantom has two separate impulses.
STRIDES = {
    'Bash1': ((.235,.59,1.,8.),),
    'Twin1': ((.105,.441,1.,10.),),
    'ShortDash': ((.068,.307,1.,4.),),
    'ChargeRelease': ((.24,.56,1.,13.),),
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
    from EclipseRelease import directional
    front=directional(MOTION[move.name])
    if front:return front
    # The broad rupture is reserved for gap closers. Ranged ground
    # effects keep their own destination and receive only a short launch.
    if move.name in LUNAR_NAMES and move.name not in STEPS and move.name!='Ward':
        from EclipseImpact import GROUND
        if move.name in GROUND:return GROUND[move.name].shape
        if move.name in ('Rupture','BlackSun'):return 'Break'
        if move.name in ('Crossing','Converge','WindL','WindR','Spiral','Still','Void','Zenith'):return 'Shear'
        return 'Cut'
    if move.source=='SprintAttack':
        return 'Break' if move.forward>=1200 else 'Cut'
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


def passage_times(move, reserved=1, include_end=False):
    # Sample in distance space so the overlap follows even a short speed peak.
    count=min(8-reserved,math.ceil(math.hypot(move.forward,move.right)/215.))
    for index in range(count):
        fraction=(index+1. if include_end else index+.5)/count
        if fraction>=1.:
            yield move.stop
            continue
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
    Move('Eclipse',       'SprintAttack',  'Shift.F',    0.170, 0.840, 1.24, 0.890, 'cross'),
    Move('Orbit',         'Light03',       'Shift.Q',    0.080, 0.560, 1.18, 0.670, 'orbit'),
    Move('Phantom',       'Flurry_1',      'Shift.E',    0.040, 0.930, 1.19, 0.000, 'cross'),
    Move('Rift',          'ChargeRelease', 'Shift.R',    0.400, 0.780, 1.06, 0.980, 'rift'),
    Move('Nightfall',     'Finisher',      'Shift.T',    1.290, 1.880, 1.14, 0.000, 'star'),
    Move('Horizon',       'SprintAttack',  'Shift.G',    0.080, 0.710, 1.06, 0.910, 'rift'),
    Move('Flash',         'QuickSkill',    'Shift.LMB',  0.050, 0.470, 1.23, 0.000, 'edge'),
    Move('Pierce',        'ChordLunge',    'W.F',        0.220, 0.610, 1.20, 0.670, 'edge'),
    Move('Sever',         'RightAttack',   'S.F',        0.110, 0.610, 1.16, 0.720, 'rift'),
    Move('FlankL',        'Light01',       'A.F',        0.100, 0.570, 1.18, 0.000, 'cross'),
    Move('FlankR',        'Light02',       'D.F',        0.080, 0.640, 1.18, 0.000, 'cross'),
    Move('Pursuit',       'QuickSkill',    'W.Q',        0.070, 0.470, 1.13, 0.000, 'edge'),
    Move('Reflux',        'QuickFollow',   'S.Q',        0.080, 0.510, 1.14, 0.540, 'edge'),
    Move('VeilL',         'QuickSkill',    'A.Q',        0.060, 0.410, 1.17, 0.440, 'edge'),
    Move('VeilR',         'QuickSkill',    'D.Q',        0.060, 0.410, 1.17, 0.440, 'edge'),
    Move('HalfMoon',      'Light03',       'S.RMB',      0.070, 0.490, 1.06, 0.710, 'orbit'),
    # Branch-only moves have no idle binding. A finite second dash costs a
    # separate press. It cannot loop into itself via the same held button.
    Move('Sweep',         'Light03',       '',           0.100, 0.530, 1.09, 0.730, 'orbit'),
    Move('Reprise',       'ChargeRelease', '',           0.180, 0.650, 1.14, 0.990, 'rift'),
    Move('Afterstep',     'SprintAttack',  '',           0.140, 0.780, 1.26, 0.910, 'cross'),
    Move('Turning',       'RightAttack',   '',           0.100, 0.560, 1.16, 0.770, 'orbit'),
    # Directional attacks. Width, approach, strike time and exit are independent.
    Move('StarRun',       'SprintAttack',  'W.E',        0.140, 0.780, 1.12, 0.910, 'edge'),
    Move('Ebb',           'RightAttack',   'S.E',        0.120, 0.620, 1.12, 0.760, 'cross'),
    Move('WeaveL',        'Flurry_1',      'A.E',        0.040, 0.930, 1.09, 0.000, 'cross'),
    Move('WeaveR',        'Flurry_1',      'D.E',        0.040, 0.930, 1.09, 0.000, 'cross'),
    Move('SkyDivide',     'SprintAttack',  'W.R',        0.120, 0.760, 1.02, 0.960, 'rift'),
    Move('Dusk',          'Light03',       'S.R',        0.080, 0.540, 1.03, 0.810, 'orbit'),
    Move('HaloL',         'Light02',       'A.R',        0.070, 0.610, 1.05, 0.000, 'orbit'),
    Move('HaloR',         'Light02',       'D.R',        0.070, 0.610, 1.05, 0.000, 'orbit'),
    # Chained only. Each entry below has an authored incoming command.
    Move('Overtake',      'SprintAttack',  '',           0.150, 0.790, 1.18, 0.900, 'cross'),
    Move('Backlash',      'RightAttack',   '',           0.120, 0.600, 1.14, 0.780, 'cross'),
    Move('Slipcut',       'QuickSkill',    '',           0.060, 0.450, 1.16, 0.000, 'cross'),
    Move('Mirror',        'Light01',       '',           0.090, 0.550, 1.10, 0.000, 'rift'),
    Move('Skewer',        'ChordLunge',    '',           0.190, 0.640, 1.18, 0.670, 'edge'),
    Move('KickMoon',      'Light03',       '',           0.080, 0.510, 1.11, 0.730, 'orbit'),
    Move('Undertow',      'Flurry_1',      '',           0.040, 0.930, 1.12, 0.000, 'orbit'),
    Move('Scatter',       'Light02',       '',           0.070, 0.520, 1.14, 0.000, 'rift'),
    Move('Breakout',      'Light03',       '',           0.080, 0.510, 1.11, 0.740, 'cross'),
    Move('Revolve',       'RightAttack',   '',           0.130, 0.590, 1.14, 0.760, 'orbit'),
    Move('Vault',         'Light01',       '',           0.090, 0.530, 1.15, 0.000, 'edge'),
    Move('FinalEdge',     'ChargeRelease', '',           0.280, 0.740, 1.09, 0.000, 'rift'),
    Move('Needle',        'QuickSkill',    '',           0.060, 0.470, 1.21, 0.000, 'rift'),
    Move('Split',         'Light02',       '',           0.070, 0.560, 1.09, 0.000, 'cross'),
    Move('Gyre',          'Light03',       '',           0.080, 0.510, 1.10, 0.740, 'orbit'),
    Move('StarFall',      'RightAttack',   '',           0.120, 0.620, 1.12, 0.800, 'rift'),
    Move('Corona',        'ChargeRelease', '',           0.380, 0.790, 1.05, 0.000, 'orbit'),
)

# Internal node ids are persistent asset ids. V is now a body cut, never a projectile.
LUNAR = (
    Move('Crescent',      'Light03',       'V',          0.075, 0.430, 1.19, 0.460, 'orbit'),
    Move('Fork',          'SprintAttack',  'Shift.V',    0.120, 0.630, 1.18, 0.660, 'cross'),

    Move('Ward',          'QuickSkill',    'S.G',        0.020, 0.240, 1.14, 0.440, 'edge'),
    Move('Gate',          'RightAttack',   'Caps.R',     0.120, 0.570, 1.14, 0.610, 'cross'),
    Move('Void',          'ChargeRelease', 'Caps.G',     0.150, 0.600, 1.12, 0.660, 'orbit'),
    Move('Recall',        'Light02',       '',           0.070, 0.430, 1.18, 0.470, 'cross'),
    Move('Refract',       'QuickSkill',    '',           0.060, 0.410, 1.16, 0.440, 'rift'),
    Move('Reverse',       'QuickFollow',   '',           0.080, 0.460, 1.16, 0.500, 'edge'),
    Move('RearArc',       'Light03',       '',           0.080, 0.440, 1.16, 0.490, 'orbit'),
    Move('Riposte',       'QuickSkill',    '',           0.060, 0.410, 1.21, 0.450, 'edge'),
    Move('WakeWave',      'RightAttack',   '',           0.140, 0.560, 1.15, 0.590, 'cross'),
    Move('Converge',      'Light01',       '',           0.100, 0.450, 1.13, 0.510, 'cross'),
    Move('Traverse',      'SprintAttack',  '',           0.150, 0.640, 1.21, 0.670, 'cross'),
    Move('Collapse',      'Light03',       '',           0.110, 0.460, 1.12, 0.540, 'orbit'),
    Move('Rupture',       'ChargeRelease', '',           0.180, 0.680, 1.10, 0.740, 'rift'),
)
# Four unarmed steps plus the independent Shift+RMB dodge. Steps are not invulnerability.
EXTENDED = (
    Move('MistIn',        'QuickSkill',    'W.G',        0.060, 0.405, 1.19, 0.430, 'edge'),
    Move('MistOut',       'QuickFollow',   'S.V',        0.070, 0.460, 1.17, 0.490, 'edge'),
    Move('DrawL',         'Light01',       'A.V',        0.080, 0.440, 1.20, 0.470, 'cross'),
    Move('DrawR',         'Light02',       'D.V',        0.070, 0.430, 1.20, 0.460, 'cross'),
    Move('Sundering',     'Light03',       'W.V',        0.060, 0.460, 1.09, 0.540, 'rift'),
    Move('HookL',         'RightAttack',   'A.G',        0.130, 0.560, 1.16, 0.590, 'orbit'),
    Move('HookR',         'RightAttack',   'D.G',        0.130, 0.560, 1.16, 0.590, 'orbit'),
    Move('BlackSun',      'ChargeRelease', 'Caps.F',     0.200, 0.690, 1.06, 0.770, 'orbit'),
    Move('CrossBack',     'Light03',       '',           0.075, 0.440, 1.19, 0.470, 'orbit'),
    Move('HollowThrust',  'ChordLunge',    '',           0.160, 0.580, 1.19, 0.620, 'edge'),
    Move('Sidewind',      'QuickFollow',   '',           0.080, 0.460, 1.17, 0.490, 'cross'),
    Move('Emerge',        'Light01',       '',           0.080, 0.440, 1.16, 0.470, 'cross'),
    Move('FallingStar',   'RightAttack',   '',           0.130, 0.560, 1.13, 0.610, 'rift'),
    Move('Zenith',        'ChargeRelease', '',           0.180, 0.660, 1.09, 0.740, 'orbit'),
    Move('ThirdFlash',    'QuickSkill',    '',           0.060, 0.400, 1.21, 0.430, 'cross'),
    Move('Spiral',        'Light02',       '',           0.070, 0.430, 1.15, 0.490, 'orbit'),
)
# Replace travel in these seven starters without changing their public tags,
# start conditions, transition order or the original motion used by other attacks.
RECAST = (
    Move('SprintAttack','SprintAttack','',.17,.65,1.13),
    Move('QuickFollow','QuickFollow','',.08,.55,1.17,.71, 'rift'),
    Move('ChordLunge','ChordLunge','',.19,.64,1.20,.73),
    Move('ShortDash','ShortDash','',.03,.39,1.12),
    Move('Bash1','Bash1','',.18,.65,1.11),
    Move('Twin1','Twin1','',.07,.51,1.14,0,'cross'),
    Move('GroundGush','ChargeRelease','',.15,.64,1.13,.74,'rift'),
)
RECAST_NAMES={m.name for m in RECAST}
# Keep authored contact, exit and recovery points in source seconds. Lengths,
# body axes and hit modes are shared with the four-way movement sheet.
CARDINAL = (
    Move('Dawn','SprintAttack','Shift.W.F',.14,.65,1.25,.69,'cross'),
    Move('Fade','QuickFollow','Shift.S.F',.075,.46,1.15,.51),
    Move('ShadeL','QuickSkill','Shift.A.Q',.05,.40,1.16,.45),
    Move('ShadeR','QuickSkill','Shift.D.Q',.05,.40,1.16,.45),
    Move('RailL','Light01','Shift.A.F',.07,.45,1.14,.50,'cross'),
    Move('RailR','Light02','Shift.D.F',.055,.44,1.12,.49,'cross'),
    Move('FootL','Light01','',.07,.43,1.14,.49),
    Move('FootR','Light02','',.055,.42,1.13,.48),
    Move('NeedleRain','ChordLunge','',.17,.58,1.22,.63),
    Move('RakeL','Light02','',.06,.43,1.16,.48,'cross'),
    Move('RakeR','Light01','',.07,.44,1.18,.49,'cross'),
    Move('Vacate','RightAttack','',.14,.55,1.21,.61),
    Move('Skip','SprintAttack','',.19,.63,1.25,.68),
    Move('Glide','QuickSkill','',.05,.40,1.23,.43),
    Move('BreakL','Light01','',.08,.44,1.19,.49,'cross'),
    Move('BreakR','Light02','',.065,.43,1.17,.48,'cross'),
    Move('Fold','QuickFollow','',.08,.46,1.19,.50),
    Move('Stitch','ChordLunge','',.19,.57,1.20,.63,'cross'),
    Move('Sheath','QuickSkill','',.05,.43,1.15,.49),
    Move('WindL','Light03','',.07,.44,1.12,.51,'orbit'),
    Move('WindR','Light03','',.07,.44,1.12,.51,'orbit'),
    Move('ScatterStep','RightAttack','',.13,.57,1.16,.62,'rift'),
    Move('Chase','SprintAttack','',.15,.65,1.23,.70),
    Move('Crossing','Light03','',.075,.45,1.13,.51,'cross'),
    Move('Downstroke','RightAttack','',.15,.57,1.13,.62,'rift'),
    Move('Quiet','Light02','',.06,.42,1.17,.46),
    Move('Flashpoint','QuickSkill','',.05,.41,1.12,.47),
    Move('Hammer','ChargeRelease','',.19,.62,1.14,.72,'rift'),
    Move('Wake','SprintAttack','',.14,.65,1.18,.71,'rift'),
    Move('LongNight','SprintAttack','',.14,.66,1.14,.73,'cross'),
    Move('Moonset','QuickFollow','',.08,.46,1.18,.50),
    Move('Still','Light03','',.11,.48,1.06,0,'cross'),
)
SHORT_STEPS={'MistIn','MistOut','VeilL','VeilR'}
STEPS=SHORT_STEPS | {'ShadeL','ShadeR','Glide'}
MOVES += LUNAR + EXTENDED + CARDINAL + RECAST
LUNAR_NAMES = {move.name for move in LUNAR + EXTENDED + CARDINAL} | STEPS | {
    'QuickFollow','ChordLunge','GroundGush','Pierce','Reflux','Skewer'}
# Approach skills retain normal collision. Crossings are explicit, never inferred from speed.
CROSSINGS={'Crescent','Fork','Gate','Recall','Refract','Reverse','RearArc','Traverse',
           'Rupture','DrawL','DrawR','Sundering','FallingStar','ThirdFlash','Eclipse','Afterstep',
           'StarRun','Overtake','Horizon','Phantom','Orbit','SkyDivide','Gyre','Vault','Split'}

CROSSINGS.update(('Dawn','Fade','RailL','RailR','NeedleRain','RakeL','RakeR','Skip',
                  'BreakL','BreakR','Fold','Stitch','Chase','Crossing','Flashpoint','Wake',
                  'LongNight','GroundGush','QuickFollow','ChordLunge','WindL','WindR'))
def translation(move,a):
    return move.forward*a, move.right*a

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

# Donor-based cuts keep their original weapon trajectory in addition to swept contacts.
BASE_RATES={'Light01':1.16,'Light02':1.19,'Light03':1.15,'ShortDash':1.12,
            'QuickSkill':1.19,'QuickFollow':1.17,'Kick':1.09,'RightAttack':1.08,
            'Flurry_1':1.21,'Flurry_2':1.22,'Flurry_3':1.18,'Flurry_4':1.09,
            'Bash1':1.11,'Bash2':1.16,'Bash3':1.16,'Twin1':1.14,'SprintAttack':1.13}
PASS_THROUGH={m.name for m in MOVES if MOTION[m.name].passage and m.name not in LUNAR_NAMES}
SEAMS={
    'PASSAGE': {'Eclipse','Afterstep','Horizon','Orbit','StarRun','Ebb','WeaveL','WeaveR',
                'SkyDivide','HaloL','HaloR','Overtake','Mirror','Breakout','Revolve','Vault',
                'Needle','Split','Gyre','FlankL','FlankR','Sever','Pursuit','HalfMoon'},
    'CROSSCUT': {'Light02','QuickSkill','Kick','ShortDash','Flurry_1','Bash2','Twin1','Flash','Slipcut'},
    'DETONATE': {'Light03','RightAttack','ChargeRelease','Flurry_4','Bash4','Rift','Reprise','Sweep',
                 'Turning','Dusk','StarFall','Backlash','KickMoon','Scatter','FinalEdge','Corona'},
}
SEAMS['PASSAGE'].update(('Fork','Traverse','Reverse','Riposte','Crescent','Gate','Sundering','DrawL','DrawR','HollowThrust','Sidewind','Spiral','FallingStar'))
SEAMS['CROSSCUT'].update(('Refract','Converge','WakeWave'))
SEAMS['DETONATE'].update(('RearArc','Recall','Rupture','Collapse','Zenith','CrossBack','BlackSun','ThirdFlash','Emerge'))
SEAMS['PASSAGE'].update(('Dawn','Fade','RailL','RailR','BreakL','BreakR','Skip','RakeL','RakeR',
                         'LongNight','Crossing','NeedleRain','Chase','Flashpoint','GroundGush','Wake'))
SEAMS['CROSSCUT'].update(('Stitch','WindL','WindR','QuickFollow','ChordLunge'))
SEAMS['DETONATE'].update(('Hammer','Still','Fold','Downstroke','Moonset','Sheath'))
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
    'Light02':dict(Gate='Gate',Fork='Fork'),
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
    'WakeWave':dict(Crescent='Crescent',Fork='Fork',Horizon='Horizon'),
    'Converge':dict(Flurry='Traverse',Release='ChargeRelease',Void='Void'),
    'Traverse':dict(Primary='Converge',ElbowRush='RearArc',Orbit='Orbit'),
    'Collapse':dict(Orbit='Orbit',Finisher='Finisher',Phantom='Phantom'),
    'Rupture':dict(Finisher='Finisher',Eclipse='Eclipse'),
}
for name,extensions in LUNAR_LINKS.items():
    routes=LINKS.setdefault(name,{})
    assert not routes.keys() & extensions.keys(),name
    routes.update(extensions)
# Explicit follow-up vocabulary. No idle mapping for branch-only moves.
def extend(source, **options):
    row=LINKS.setdefault(source,{})
    assert not row.keys() & options.keys(), (source,row.keys() & options.keys())
    row.update(options)

for step in sorted(SHORT_STEPS):
    extend(step,Crescent='Emerge',Secondary='CrossBack',Flurry='Flurry_1',
           FlankL='FlankL',FlankR='FlankR',Gate='Gate')
for step in ('MistIn','MistOut'):
    extend(step,Primary='Emerge',Kick='Pierce',Eclipse='Eclipse')
for cut in ('DrawL','DrawR'):
    extend(cut,Primary='Turning',Secondary='CrossBack',Quick='Refract',Kick='HollowThrust')
for hook in ('HookL','HookR'):
    extend(hook,Primary='Emerge',Secondary='RearArc',Crescent='Sundering',Quick='Spiral')
extend('Sundering',Secondary='CrossBack',Primary='Sweep',Kick='FallingStar',Quick='Sidewind')
extend('BlackSun',Primary='Spiral',Release='Zenith',ElbowRush='FallingStar')
extend('Refract',Quick='ThirdFlash',Primary='ThirdFlash',Secondary='CrossBack')
extend('ThirdFlash',Flurry='Flurry_1',Orbit='Orbit',Eclipse='Eclipse')
extend('CrossBack',Crescent='Crescent',Horizon='Horizon',Quick='Sidewind')
extend('Sidewind',Primary='Emerge',Kick='HollowThrust',Orbit='Orbit')
extend('Emerge',Primary='Light02',Quick='QuickSkill',Eclipse='Eclipse')
extend('HollowThrust',Primary='Sweep',Secondary='CrossBack',Flurry='Flurry_1')
extend('FallingStar',Release='Zenith',Finisher='Finisher',Primary='Turning')
extend('Zenith',Finisher='Finisher',Horizon='Horizon')
extend('Spiral',Flurry='Flurry_1',Secondary='RightAttack',Release='ChargeRelease')
extend('Rupture',Nightfall='Nightfall')
extend('Riposte',Phantom='Phantom')
extend('Crescent',Crescent='Refract',DrawL='DrawL',DrawR='DrawR')
extend('Converge',BlackSun='BlackSun')
extend('Sweep',Rift='Rift')
extend('Flurry_1',Rift='Rift')
extend('Flurry_2',Dusk='Dusk')
extend('Dusk',Fork='Fork')
for source in ('Light01','Light02','Light03','QuickFollow','Flurry_1','Flurry_2','SprintAttack',
               'Eclipse','StarRun','Turning','Sweep','Afterstep','Overtake','Gate','Fork'):
    extend(source,MistIn='MistIn',MistOut='MistOut',DrawL='DrawL',DrawR='DrawR')
# Holding the initiating chord must not prevent deliberate mouse follow-ups.
for routes in LINKS.values():
    if 'Primary' in routes and 'Flash' not in routes:
        routes['Flash'] = routes['Primary']
    if 'Quick' in routes:
        for action in ('Pursuit','VeilL','VeilR'):
            routes.setdefault(action,action)

wire_additions(LINKS,MOVES)
assert all(m.name in MOTION and (m.name in RECAST_NAMES or MOTION[m.name].keys==m.keys) for m in MOVES)
assert all((m.name in STEPS)==(MOTION[m.name].contact=='이동') for m in MOVES)
