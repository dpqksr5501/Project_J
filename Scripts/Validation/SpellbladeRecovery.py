"""Real-input checks for the last attack, its foot contacts and the idle pose.

Use Verify-SpellbladeBranchesPIE.py -Cardinal with -CardinalRecovery for
stationary returns or -CardinalTransfer to start moving at handoff. Use fixed
30 or 60 Hz open floor. Positions are final game mesh bones in world cm.
No debug actors, overrides, saved traces or changes to animation budgets.
"""
import math

import unreal as u


CASES = [
    ('L', 'BasicCut01'),
    ('L L', 'BasicCut01 BasicCut02'),
    ('L L L', 'BasicCut01 BasicCut02 BasicCut03Ground'),
    ('B', 'RightAttack'),
    ('Q', 'QuickSkill'),
    ('E E', 'Flurry_1 Flurry_2'),
    ('E E E', 'Flurry_1 Flurry_2 Flurry_3'),
    ('E E E E', 'Flurry_1 Flurry_2 Flurry_3 Flurry_4'),
    ('R', 'ChargeRelease'),
    ('T', 'Finisher'),
    ('F', 'Kick'),
    ('Q L', 'QuickSkill QuickFollow'),
    ('G', 'ShortDash'),
    ('CapsLock.Q', 'Twin1'),
    ('CapsLock.E', 'Bash1'),
    ('CapsLock.E E', 'Bash1 Bash2'),
    ('CapsLock.E E E', 'Bash1 Bash2 Bash3'),
    ('A.R B', 'HaloL Corona'),
    ('LeftShift.L', 'Flash'),
    ('S.G', 'Ward'),
    ('CapsLock.F R', 'BlackSun Zenith'),
    ('CapsLock.V F R R', 'GroundGush Wake Hammer Still'),
    ('V A.F LeftShift.G', 'Crescent BreakL LongNight'),
]

# Independent, interior support windows in montage seconds. They deliberately
# exclude the heel peel, toe-off and landing of the next step.
SUPPORT = {
    'BasicCut01': ('ball_r', .16, .65),
    'BasicCut02': ('ball_l', .12, .70),
    'BasicCut03Ground': ('ball_r', .10, .61),
    'RightAttack': ('ball_r', .27, .69),
    'QuickSkill': ('ball_r', .30, .67),
    'Flurry_2': ('ball_l', .08, .33),
    'Flurry_3': ('ball_r', .18, .52),
    'ChargeRelease': ('ball_r', .14, .86),
    'Finisher': ('ball_l', .64, 1.94),
    'Kick': ('ball_l', .10, .67),
}
BONES = ('pelvis', 'calf_l', 'calf_r', 'ball_l', 'ball_r', 'hand_r')


def rotation_step(a, b, hz):
    dot = abs(sum(x*y for x,y in zip(a.rotation.to_tuple(), b.rotation.to_tuple())))
    return math.degrees(2*math.acos(min(1., dot)))*hz/60.


class Probe:
    def __init__(self, player, final, hz):
        self.mesh = player.get_mesh()
        self.anim = self.mesh.get_anim_instance()
        self.support = SUPPORT.get(final)
        self.hz = hz
        self.planted = []
        self.previous = None
        self.active = self.released = 0
        self.peaks = dict(hip=0., knee=0., toe=0., idle=0.)
        self.turn = self.wrist = 0.
        self.lowest = math.inf

    def sample(self):
        def transform(bone):
            return self.mesh.get_socket_transform(bone, u.RelativeTransformSpace.RTS_WORLD)
        now = [transform(bone) for bone in BONES]
        if self.support:
            bone, start, end = self.support
            active = self.anim.get_current_active_montage()
            if active and start <= self.anim.montage_get_position(active) <= end:
                self.planted.append(now[BONES.index(bone)].translation.to_tuple())

        frame = self.anim.get_editor_property('attack_recovery_frame')
        # A new montage can be visible one update before it owns a visit.
        solving = (frame.get_editor_property('visit') != -1 and frame.get_editor_property('settle')
                   and frame.get_editor_property('grounded_stance'))
        if solving or self.active:
            if solving:
                self.active += 1
            else:
                self.released += 1
            self.lowest = min(self.lowest, now[3].translation.z, now[4].translation.z)
            if self.previous:
                # A pivot can reverse its rotation without breaking the knee position limit.
                self.turn = max(self.turn, rotation_step(self.previous[0], now[0], self.hz))
                self.wrist = max(self.wrist, rotation_step(self.previous[-1], now[-1], self.hz))
                speeds = [(a.translation-b.translation).length()*self.hz/60.
                          for a,b in zip(now[:-1],self.previous[:-1])]
                for metric, speed in zip(('hip','knee','knee','toe','toe'), speeds):
                    self.peaks[metric] = max(self.peaks[metric], speed)
                if not solving:
                    self.peaks['idle'] = max(self.peaks['idle'], *speeds)
        self.previous = now

    def finish(self, branch, misses):
        data = dict(grounded=self.active, idle_samples=self.released,
                    hip_degrees_per_60hz=round(self.turn, 3), wrist_degrees_per_60hz=round(self.wrist, 3),
                    cm_per_60hz={k:round(v,3) for k,v in self.peaks.items()})
        errors = []
        base = self.mesh.get_socket_transform('root', u.RelativeTransformSpace.RTS_WORLD).translation.z
        if self.active < self.hz*.2 or self.released < self.hz*.1:
            errors.append('incomplete grounded return')
        else:
            data['min_ball_cm'] = round(self.lowest-base,3)
            if self.turn > 12. or self.wrist > 15.:
                errors.append('stationary return rotation')
            if self.lowest-base < -1.:
                errors.append('toe below floor')
            for key, limit in dict(hip=5., knee=8., toe=10., idle=2.).items():
                if self.peaks[key] > limit:
                    errors.append(key)
        if self.support:
            drift = max((math.dist(a[:2],b[:2]) for a in self.planted for b in self.planted), default=0.)
            data['support_drift_cm'] = round(drift,3)
            if self.planted:
                data['peak_support_z_cm'] = round(max(p[2] for p in self.planted)-base, 3)
                if data['peak_support_z_cm'] > 5.:
                    errors.append('support foot lifted during impact')
            if len(self.planted)<3 or drift>3.:
                errors.append('support drift or missing samples')
        branch['recovery'] = data
        if errors:
            misses.append((branch['keys'],errors,data))


# The second round presses during a pivot, as the slot fades. This catches
# changes of rotation direction which an immediate move or idle would miss.
_MOVE_OUT = {
    'BasicCut01': 'W', 'BasicCut03Ground': 'W', 'Bash2': 'D', 'Bash3': 'A',
    'Corona': 'W', 'Flurry_4': 'S', 'Kick': 'D',
}
TRANSFERS = [(keys, names, _MOVE_OUT[names.split()[-1]], 0.)
             for keys, names in CASES if names.split()[-1] in _MOVE_OUT]
TRANSFERS.extend([
    ('CapsLock.E E', 'Bash1 Bash2', 'D', .26),
    ('CapsLock.E E', 'Bash1 Bash2', 'S', .44),
])
TRACKED = ('pelvis', 'thigh_l', 'calf_l', 'foot_l', 'thigh_r', 'calf_r', 'foot_r', 'hand_l', 'hand_r')


class MovementProbe:
    def __init__(self, player, hz, edge, direction, delay):
        self.player, self.hz = player, hz
        self.mesh = player.get_mesh()
        self.anim = self.mesh.get_anim_instance()
        self.key, self.edge = direction, edge
        self.delay = self.wait = round(hz * delay)
        self.start = self.previous = None
        self.frames = 0
        self.turn = self.wrist = self.knee = self.distance = 0.
        self.lowest = math.inf
        self.held = False

    def sample(self):
        if self.start is None:
            frame = self.anim.get_editor_property('attack_recovery_frame')
            if not (frame.get_editor_property('visit') >= 0 and frame.get_editor_property('settle')
                    and frame.get_editor_property('grounded_stance')):
                return
            if self.wait:
                self.wait -= 1
                return
            self.start = self.player.get_actor_location()
            self.edge(self.key, True)
            self.held = True
        if not self.held:
            return
        self.frames += 1
        if self.frames > round(self.hz*.6):
            self.edge(self.key, False)
            self.held = False
            self.distance = math.dist(self.start.to_tuple()[:2], self.player.get_actor_location().to_tuple()[:2])
            return
        if self.frames > round(self.hz*.36):
            return
        def transform(bone):
            return self.mesh.get_socket_transform(bone, u.RelativeTransformSpace.RTS_WORLD)
        now = [transform(bone) for bone in TRACKED]
        base = transform('root').translation.z
        self.lowest = min(self.lowest, *(transform(b).translation.z-base for b in ('ball_l', 'ball_r')))
        if self.previous:
            for i, (a, b) in enumerate(zip(self.previous, now)):
                angle = rotation_step(a, b, self.hz)
                if TRACKED[i].startswith('hand'):
                    self.wrist = max(self.wrist, angle)
                else:
                    self.turn = max(self.turn, angle)
                if TRACKED[i].startswith('calf'):
                    self.knee = max(self.knee, (a.translation-b.translation).length()*self.hz/60.)
        self.previous = now

    def finish(self, branch, misses):
        if self.held:
            self.edge(self.key, False)
        metrics = dict(direction=self.key, delay_frames=self.delay, travel_cm=round(self.distance, 2),
                       leg_degrees_per_60hz=round(self.turn, 2), wrist_degrees_per_60hz=round(self.wrist, 2),
                       knee_cm_per_60hz=round(self.knee, 2),
                       min_ball_cm=round(self.lowest, 2) if self.previous else None)
        branch['movement_return'] = metrics
        if self.distance < 10. or self.turn > 24. or self.wrist > 26. or self.knee > 14. or self.lowest < -1.:
            misses.append((branch['keys'], 'movement return', metrics))
