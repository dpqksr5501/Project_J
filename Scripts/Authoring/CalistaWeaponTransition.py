"""Fit the longblade's WeaponArms slot between the back mount and the live guard.

The equipment donors begin or end with the blade resting on one shoulder.
That is not the stance the linked combat layer will expose during its fade.
Keep the donor's empty-handed reach, then author the held interval in local
arm rotations. The same keys work on a running, breathing or turning chest.
"""
import numpy as np
from scipy.spatial.transform import Rotation as R


FINGERS = ('middle', 'ring', 'index', 'thumb', 'pinky')
ARM_BONES = ('clavicle', 'upperarm', 'lowerarm', 'hand_') + FINGERS
TRANSFER_HOLD = .047  # existing short palm lock around WeaponPresentation, seconds


def fit_weapon_arms(tracks, ix, times, contact, drawing, ready, *, ramp, nlerp):
    """Return off-hand contact weight while editing only the two clavicle chains."""
    # Measure from the synchronized grip towards Ready in both directions.
    # Sheathing keeps its own transfer pose, release and unarmed follow-through.
    elapsed = times - contact if drawing else contact - times
    held = elapsed >= 0.
    if elapsed.max() <= TRANSFER_HOLD or elapsed.min() >= -TRANSFER_HOLD:
        raise ValueError('Equipment needs a reach and a carry on either side of the grip')
    u = np.clip((elapsed - TRANSFER_HOLD) / (elapsed.max() - TRANSFER_HOLD), 0., 1.)
    grip = tracks[np.argmin(np.abs(elapsed)), :, 3:].copy()
    relaxed = tracks[0 if drawing else -1, :, 3:].copy()

    # Lead the point with the shoulder and elbow. The wrist catches up as the
    # blade clears the head. Delay the off-hand fingers until the grip is in front.
    sweep = ramp(u, 0., 1.)
    drag = .07 * np.sin(np.pi * u)**2
    support = ramp(u, .14, .90) if drawing else ramp(u, .02, .88)
    grasp = 1. - ramp(-elapsed, 0., min(.20, -elapsed.min()))
    close = ramp(u, .73, .915)
    # Let the empty arm fall while the sword goes back. Retain a small
    # component of the donor's counter-motion through the final release.
    release = .85 * ramp(times / contact, .17, 1.15)
    for bone, i in ix.items():
        if not bone.startswith(ARM_BONES):
            continue
        if bone.startswith(FINGERS):
            if bone.endswith('_l'):
                tracks[:, i, 3:] = nlerp(relaxed[i], ready[i, 3:], close[:, None])
            else:
                tracks[:, i, 3:] = nlerp(tracks[:, i, 3:], ready[i, 3:], grasp[:, None])
            continue
        if bone.endswith('_l'):
            weight = support
        elif bone.startswith('lowerarm'):
            weight = sweep - .5 * drag
        elif bone == 'hand_r':
            weight = sweep - drag
        else:
            weight = sweep
        tracks[held, i, 3:] = nlerp(grip[i], ready[i, 3:], weight[held, None])
        if not drawing and bone.endswith('_l'):
            tracks[:, i, 3:] = nlerp(tracks[:, i, 3:], relaxed[i], release[:, None])

    # Swing the entire arm out around the chest's forward axis. The hand and
    # guard miss the ear without twisting the wrist or stretching either link.
    # Both arcs vanish at the socket handoff and at the stance boundary.
    lift = ramp(u, 0., .30) * (1. - ramp(u, .40, .76))
    roll = 17. * lift
    if drawing:
        reach = times / contact
        roll += 26. * ramp(reach, .35, .69) * (1. - ramp(reach, .69, .95))
    clavicle = R.from_quat(tracks[:, ix['clavicle_r'], 3:])
    axis = clavicle.inv().apply([0., -1., 0.])
    upper = tracks[:, ix['upperarm_r'], 3:]
    upper[:] = (R.from_rotvec(axis * np.radians(roll[:, None])) * R.from_quat(upper)).as_quat()
    return ramp(u, .68, .90)
