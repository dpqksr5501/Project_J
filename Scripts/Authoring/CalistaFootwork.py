"""Author foot contacts on top of a gameplay root path, in sequence time.

The landing points are ball-of-foot pivots in centimetres, relative to the
start of the action (+forward, +right). A contact stays in world space
during the whole weight transfer, even if the donor took a longer stride.
These curves are resolved once in the offline bake, after the grip fit.
"""

import numpy as np
from scipy.spatial.transform import Rotation


from SpellbladeBaseTravel import TRAVEL


# Shared by the baked root and both feet. A combo must enter in the
# coordinate system at the end of the previous action.
SEQUENCE_TRAVEL = {
    'Direct_BasicCut01': TRAVEL['Light.1'],
    'Direct_BasicCut02': TRAVEL['Light.2'],
    'Direct_BasicCut03Ground': TRAVEL['Light.3'],
    'Direct_RightAttack': TRAVEL['Heavy'],
    'Direct_QuickSkill': TRAVEL['Quick'],
    'Direct_QuickFollow': TRAVEL['QuickFollow'],
    'Direct_ChargeRelease': TRAVEL['Release'],
    'Direct_Finisher': TRAVEL['Finisher'],
    'Direct_ChordLunge': TRAVEL['ChordLunge'],
    'Direct_SprintAttack': TRAVEL['SprintAttack'],
    'AirLight': TRAVEL['Air.Light'],
    'AirHeavy': TRAVEL['Air.Heavy'],
    'Direct_MovementDash': TRAVEL['MovementDash'],
    'Direct_Light01': ((.13,0),(.47,58)), 'Direct_Light02': ((.20,0),(.47,36)),
    'Direct_Light03': ((.165,0),(.50,26)), 'Direct_ShortDash': ((.065,0),(.40,145)),
    'Direct_ShortDash_Travel': ((.10,0),(.50,180)),
}


# Contact = forward, right, unwrapped heading (degrees), heel lift (cm).
# Each swing = start, landing, next contact, clearance[, outside bow].
# A change of heading with zero clearance pivots on the existing foothold.
READY_L = (27, -19, 7, 0)
READY_R = (-11, 23, 36, 0)


def _from_end(point, role):
    distance = SEQUENCE_TRAVEL[role][-1][1]
    forward, right, yaw, heel = point
    return forward - distance, right, yaw, heel


# Match both contacts at each combo boundary. Either hand can then release
# into procedural recovery without changing the root or the strike timing.
CUT_L = (62, -23, 6, 1)
CUT_R = (-11, 23, 69, 2)
REVERSE_L = (20, -23, -69, 2)
REVERSE_R = (73, 23, -6, 1)
FLURRY_L = (87, -36, -10, 1)
FLURRY_R = (21, 30, 38, 1)
CROSS_L = (71, -34, 18, 1)
CROSS_R = (5, 26, 62, 2)
TURN_L = (60, -29, 45, 1)
TURN_R = (-12, 18, 106, 2)
SPIN_L = (41, -36, 371, 1)
SPIN_R = (-59, 31, 387, 3)

CONTACTS = {
    # The opening weight shift lands before the right foot reaches its
    # target. Keep the striking leg and its gameplay socket untouched.
    'Kick': (
        ((-5, -16, -15, 4), (0., .085, (-21, -21, -38, 5), 5),
         (.085, .21, (-21, -21, -43, 2), 0), (.21, .45, (-21, -21, -63, 1), 0)),
        None),
    'Direct_Finisher': (
        ((19, -15, 0, 2), (.20, .62, (-5, -17, -26, 3), 8),
         (.64, 1.16, (-5, -17, -12, 3), 0), (1.96, 2.25, (19, -18, -19, 2), 7)),
        ((0, 15, 11, 2), (.03, .20, (24, 15, 9, 1), 4),
         (1.18, 1.96, (77, 15, -3, 2), 14, 3))),
    # The rotating chain has a raised free leg. Keep the turn unwrapped,
    # including the compressed transition into the next cut.
    'Bash2': (
        ((-26, 5, -141, 2), (.165, .60, (45, -13, 88, 2), 15, 39),
         (.62, 1.55, (45, -13, 130, 1), 0), (2.65, 3.92, (-8, 14, 179, 2), 9)),
        ((54, 12, -8, 4), (.00, .17, (14, 17, -43, 2), 10),
         (.18, .405, (14, 17, 42, 3), 0), (.405, .625, (-34, 7, 123, 2), 8, 4),
         (.64, 1.50, (-34, 7, 166, 1), 0), (1.85, 2.62, (-12, -35, 219, 2), 8))),
    'Bash3': (
        ((45, -13, 88, 2), (.0, .19, (45, -13, 184, 2), 0),
         (.20, .63, (50, 22, 483, 2), 62, (-76, -46))),
        ((-34, 7, 123, 2), (.0, .22, (1, 2, 247, 3), 16, -22),
         (.22, .54, (1, 2, 522, 4), 0), (.54, .72, (-33, -11, 548, 1), 5))),
    'Bash4': (
        ((50, 22, 123, 2), (.08, .295, (-8, -5, 42, 4), 12, -6),
         (.30, .5, (-8, -5, -30, 2), 0),
         (.51, 2.64, (15, -41, -11, 1), 34, (-49, -16))),
        ((-33, -11, 188, 1), (.145, .505, (-31, 25, 20, 2), 71, (-45, 15)),
         (.52, 3.07, (-31, 25, 86, 1), 0))),
    'Twin2': (
        ((-105, -12, -181, 2), (.02, .30, (-59, -27, -77, 2), 12, 6),
         (2.15, 3.04, (-22, -24, -54, 1), 8)),
        ((21, 16, 6, 0), (.15, .32, (38, 32, -4, 1), 16),
         (3.1, 3.82, (27, 27, 8, 0), 6))),
    'Collapse': (
        ((35, -24, 35, 2), (.13, .395, (-49, -23, -86, 2), 11, 11)),
        ((-42, 19, 94, 1), (.0, .145, (9, 17, 36, 3), 8),
         (.165, .38, (9, 17, -10, 1), 0), (.42, .61, (43, 23, -35, 1), 9))),
    'Converge': (
        ((24, -20, 37, 1), (.135, .435, (-42, -22, -73, 3), 11, 8)),
        ((-41, 23, 97, 2), (.01, .245, (12, 21, 0, 1), 10),
         (.355, .57, (46, 25, -9, 1), 9))),
    'Still': (
        ((23, -10, 74, 2), (.16, .54, (-49, -24, -59, 2), 10, 3)),
        ((-34, 4, 141, 3), (.05, .295, (29, 20, 12, 1), 14, 10))),
    'Zenith': (
        ((24, -26, 0, 1), (.22, .555, (-54, -21, 300, 3), 24, -44)),
        ((-57, 19, 54, 2), (.025, .255, (-8, 7, 98, 3), 13),
         (.27, .45, (-8, 7, 318, 4), 0), (.46, .625, (44, 28, 356, 1), 10, 4))),
    'Direct_BasicCut01': (
        (READY_L, (.15, .50, CUT_L, 10, 5)),
        (READY_R, (.36, .65, CUT_R, 0))),
    'Direct_BasicCut02': (
        (_from_end(CUT_L, 'Direct_BasicCut01'), (.38, .69, REVERSE_L, 0)),
        (_from_end(CUT_R, 'Direct_BasicCut01'), (.09, .565, REVERSE_R, 16, 4))),
    'Direct_BasicCut03Ground': (
        (_from_end(REVERSE_L, 'Direct_BasicCut02'), (.065, .535, (77, -38, 10, 1), 14, 6)),
        (_from_end(REVERSE_R, 'Direct_BasicCut02'), (.30, .59, (20, 23, 77, 2), 0))),
    'Direct_RightAttack': (
        (READY_L, (.24, .545, (87, -31, -23, 1), 15, 6)),
        (READY_R, (.04, .24, (26, 30, 22, 2), 7))),
    'Direct_QuickSkill': (
        (READY_L, (.255, .535, (-36, -23, -56, 2), 8, 4)),
        (READY_R, (.03, .255, (51, 24, 0, 0), 10))),
    'Direct_ChargeRelease': (
        (READY_L, (.34, .72, (73, -31, -8, 1), 11, 5)),
        (READY_R, (.23, .68, (-11, 23, 28, 3), 0))),
    'Direct_Light01': (
        (READY_L, (.065, .385, (87, -22, -11, 1), 13, 4), (.64, .82, FLURRY_L, 6)),
        (READY_R, (.38, .64, FLURRY_R, 8, 4))),
    'Direct_Light02': (
        (_from_end(FLURRY_L, 'Direct_Light01'), (.02, .36, (29, -36, -63, 3), 0), (.36, .635, CROSS_L, 15, 6)),
        (_from_end(FLURRY_R, 'Direct_Light01'), (.025, .30, (50, 26, -12, 0), 12, 5),
         (.32, .44, (50, 26, 12, 2), 0), (.627, .835, CROSS_R, 8, 6))),
    'Direct_Light03': (
        (_from_end(CROSS_L, 'Direct_Light02'), (.13, .37, TURN_L, 12, 4)),
        (_from_end(CROSS_R, 'Direct_Light02'), (.0, .14, TURN_R, 6, 2))),
    'Flurry4Travel': (
        (_from_end(TURN_L, 'Direct_Light03'), (.03, .24, (12, 18, 175, 2), 11, 7),
         (.345, .602, SPIN_L, 15, -32)),
        (_from_end(TURN_R, 'Direct_Light03'), (.08, .19, (-38, 18, 145, 3), 0),
         (.19, .36, (-12, -17, 258, 3), 12, -17), (.37, .59, (-12, -17, 361, 4), 0), (.595, .835, SPIN_R, 10, 12))),
    'Flurry4ReturnTravel': (
        (SPIN_L, (1.65, 2.31, (27, -19, 367, 0), 6)),
        (SPIN_R, (1.02, 1.65, (-11, 23, 396, 0), 10, 4))),
}


def _unit(v):
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1.e-9)


def _frame(primary, secondary):
    x = _unit(primary)
    z = _unit(np.cross(x, secondary))
    return Rotation.from_matrix(np.stack((x, np.cross(z, x), z), axis=-1))


def sample_contacts(times, steps, side):
    times = np.asarray(times, dtype=float)
    first, *swings = steps
    result = np.tile(np.array(first, dtype=float), (len(times), 1))
    height = np.zeros_like(times)
    last = first
    planted = 0.
    for begin, end, dest, clearance, *bow in swings:
        if not planted <= begin < end or clearance < 0 or (not clearance and dest[:2] != last[:2]):
            raise ValueError(f'Invalid planted turn or swing: {steps}')
        t = np.clip((times - begin) / (end - begin), 0., 1.)
        # Peel the heel away before the horizontal stride. Decelerate over
        # the forefoot before bringing the heel down at the next contact.
        w = t**3 * (10. + t * (-15. + 6. * t))
        result += (np.asarray(dest) - last) * w[:, None]
        if clearance:
            lift = np.sin(np.pi*t)**2
            height += clearance * lift
            result[:, 3] += (1. - t) * lift * 3.
            if bow:
                offset = bow[0] if isinstance(bow[0], tuple) else (0., bow[0] * side)
                result[:, :2] += np.asarray(offset) * (lift**2)[:, None]
        last, planted = dest, end
    return result, height


def fit_footwork(role, times, pose, world_to_local, bind, ix):
    # The animation mesh uses +Y forward and -X right. Pose() includes
    # the sampled gameplay root, so the inverse solve cancels that precise
    # amount at the supporting foot without touching the capsule track.
    plan = CONTACTS.get(role)
    if not plan:
        return
    for suffix, side, steps in zip(('l', 'r'), (-1, 1), plan, strict=True):
        if not steps:
            continue
        thigh, knee, ankle, toe = [f'{stem}_{suffix}' for stem in ('thigh', 'calf', 'foot', 'ball')]
        a, _ = pose(thigh)
        upper, lower, sole = [bind[ix[b], :3] for b in (knee, ankle, toe)]
        u, v, length = map(np.linalg.norm, (upper, lower, sole))
        contact, lift = sample_contacts(times, steps, side)
        yaw = np.deg2rad(contact[:, 2])
        heading = np.column_stack((-np.sin(yaw), np.cos(yaw), np.zeros_like(yaw)))
        vertical = np.array([0., 0., 1.])
        ball = np.column_stack((-contact[:, 1], contact[:, 0], 3.1 + lift))
        drop = np.minimum(6.9 + contact[:, 3], length - .25)
        to_ball = heading * np.sqrt(length**2 - drop**2)[:, None] - vertical * drop[:, None]
        axis = _unit(ball - to_ball - a)
        reach = np.linalg.norm(ball - to_ball - a, axis=-1)
        d = np.clip(reach, abs(u-v) + .1, u+v-.18)
        # Orient each segment about its actual long axis. Retaining the
        # donor twist after a different step can wind the knee backwards.
        pole = _unit(heading - axis * (axis * heading).sum(axis=-1, keepdims=True))
        along = (u*u-v*v+d*d)/(2.*d)
        bend = axis * along[:, None] + pole * np.sqrt(np.maximum(0., u*u-along**2))[:, None]
        shin = axis * d[:, None] - bend
        front = [0., -side, 0.]
        world_to_local(thigh, _frame(bend, pole) * _frame(upper, front).inv())
        world_to_local(knee, _frame(shin, pole) * _frame(lower, front).inv())
        foot = _frame(to_ball, vertical) * _frame(sole, [-side, 0., 0.]).inv()
        world_to_local(ankle, foot)
        world_to_local(toe, foot * Rotation.from_quat(bind[ix[toe], 3:]))
