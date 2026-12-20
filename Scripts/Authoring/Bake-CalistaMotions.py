"""Bake owned Manny performances to local-space transforms for direct Calista playback.

Run from a development Python with NumPy and SciPy after exporting the source
poses and montage contract. No editor, network service or runtime rig required.
"""
import argparse
import hashlib
import json
from functools import cached_property
from pathlib import Path

import numpy as np
from scipy.interpolate import PchipInterpolator
from scipy.ndimage import gaussian_filter1d, maximum_filter1d
from scipy.spatial.transform import Rotation as R

from CalistaCompatibleTracks import CompatibleTracks
from CalistaFootwork import SEQUENCE_TRAVEL, fit_footwork
from CalistaComboFit import CHAIN, ComboFit
from CalistaMotionPlan import CLIPS, IDLE_POSES
from CalistaMotionTiming import approach_phases, clip_for, phase_map
from CalistaWeaponTransition import ARM_BONES, TRANSFER_HOLD, fit_weapon_arms
import SpellbladePackages as packages
from CalistaGrip import MOUNT, SUPPORT, GRIP_SPACING, READY_GRIP_REACH, STOW, TIP, SHEATH_FRAME
from SpellbladeBaseTravel import travel_curve
from SpellbladeRoutes import MOVES, LUNAR_NAMES, STEPS, MOTION, stride, translation, leg_fold

BASE = Path(__file__).resolve().parents[2] / 'Saved'
SOURCE = BASE / 'CalistaMotionSources'
OUT = BASE / 'CalistaTracks'
MOVEMENT = {m.name:m for m in MOVES}


def norm(v):
    return np.linalg.norm(v, axis=-1)


def unit(v):
    return v / np.maximum(norm(v)[..., None], 1.e-12)


def ramp(t, low, high):
    x = np.clip((t-low)/(high-low), 0., 1.)
    return x*x*(3.-2.*x)


def arc(a, b):
    a, b = unit(a), unit(b)
    v = np.cross(a, b)
    q = np.concatenate((v, (1. + (a*b).sum(axis=-1))[..., None]), axis=-1)
    return R.from_quat(unit(q))


def nlerp(a, b, alpha):
    side = np.where(np.sum(a*b, axis=-1, keepdims=True) < 0., -1., 1.)
    return unit(a + alpha*(side*b-a))


def interpolate(data, phase):
    at = np.clip(np.asarray(phase), 0., 1.) * (len(data)-1)
    i = np.minimum(at.astype(int), len(data)-2)
    k = (at-i)[:,None,None]
    a, b = data[i], data[i+1]
    return np.concatenate((a[:,:,:3]+(b[:,:,:3]-a[:,:,:3])*k, nlerp(a[:,:,3:],b[:,:,3:],k)), axis=-1)


class Baker:
    def __init__(self):
        self.sources = json.loads((SOURCE/'index.json').read_text(encoding='utf-8'))
        fitted = json.loads((BASE/'CalistaFitted.json').read_text(encoding='utf-8'))
        self.reference = fitted['ref']
        self.skeletons = fitted.get('skeletons', {})
        self.compatible = {}
        contract = json.loads((BASE/'CalistaStudy.json').read_text(encoding='utf-8'))
        self.items = contract['items']
        self.combo = contract.get('combo', {})
        self.fitted_chain = {}
        donor = next(iter(self.sources.values()))
        self.names = [b for b in self.reference if b in donor['names']]
        self.ix = {b:i for i,b in enumerate(self.names)}
        self.parent = {b:self.reference[b][0] for b in self.names}
        self.select = [donor['names'].index(b) for b in self.names]
        self.source_bind = np.asarray(donor['ref'])[self.select]
        self.bind = np.asarray([self.reference[b][1] for b in self.names])
        for b,i in zip(self.names[1:], self.select[1:]):
            assert donor['parents'][i] == self.parent[b], b
        assert all(r['names']==donor['names'] and r['ref']==donor['ref'] for r in self.sources.values())
        self.cache = {}

    def raw(self, name):
        if name not in self.cache:
            d = self.sources[name]
            data = np.fromfile(SOURCE/(name+'.bin'), dtype='<f4').reshape(d['keys'],len(d['names']),7)
            self.cache[name] = data[:,self.select,:].astype(float)
        return self.cache[name]

    @cached_property
    def ready(self):
        # Resolve the actual fitted stance once, even when an equipment
        # sequence precedes it in the export. Never read a previous bake.
        return self.build(packages.STANCE_READY)

    def fit_combo(self):
        if self.fitted_chain or any(self.parent[b] != parent for parent, b in zip(('root', *CHAIN), CHAIN)):
            raise ValueError('Expected an unfitted, continuous pelvis-to-grip chain')
        self.chain = [self.ix[b] for b in CHAIN]

        def sample(path):
            return self.build(path, preview=True)[0][:, self.chain]

        tip = R.from_quat(MOUNT[1]).apply(TIP) + MOUNT[0]
        graph = ComboFit(self.combo, self.items, sample, tip, interpolate, self.ready[0][0, self.chain])
        fitted = graph.solve()
        minimum = graph.verify()
        self.fitted_chain = fitted
        print(f'Minimum sampled blade height during transitions: {minimum:.2f} cm')
        print('Fitted', len(self.fitted_chain), 'sequences across', len(graph.links), 'distinct timed links', flush=True)
        return graph

    def build(self, path, *, preview=False):
        info = self.items[path]
        name = path.rsplit('/',1)[-1]
        role = packages.sequence_role(path)
        clip = clip_for(path)
        ix = self.ix
        is_art = path.startswith(packages.ART_SEQUENCE)
        move = MOVEMENT.get('Fork' if role == 'ForkL' else role) if is_art else None
        assert (move is not None) == is_art, role
        target_manny = info['sk'].endswith('SK_Mannequin')
        n = info['frames']
        times = np.linspace(0.,info['length'],n)
        seconds, phases = phase_map(path,self.items,clip)
        phase = approach_phases(path, self.items, clip, times, PchipInterpolator(seconds, phases)(times))
        raw = interpolate(self.raw(clip.name), phase)
        tracks = raw.copy()
        tracks[:,:,:3] = self.bind[:,:3]
        tracks[:,0] = self.bind[0]
        # The movement component owns the airborne arc. Keep the jump pose, not
        # a second vertical displacement at the hips.
        hips = tracks[:,1,:3]
        hips[:] = raw[:,1,:3] * (self.bind[1,2]/self.source_bind[1,2])
        air = role.startswith(('Air','Jump','DownCut'))
        if air or hips[:,2].max() > 123:
            hips[:,2] = np.minimum(hips[:,2], self.bind[1,2] + 1.)
        carry = role.startswith(('Stance_', 'Ready', 'Guard', 'ArmedIdle'))
        equip = role.removeprefix('Direct_') in ('Draw','Sheathe')
        summary = {'source':self.sources[clip.name]['source'], 'role':role, 'times':seconds,
                   'phases':phases,'carry':role.startswith('Stance_'), 'two_handed':clip.two_handed}
        if carry:
            stance = 'Guard' if role.startswith('Guard') else 'Ready'
            donor, moment = IDLE_POSES[stance]
            upper = interpolate(self.raw(donor.name), [moment])[0]
            # A moving, breathing torso drives the same guard at all phase
            # boundaries. Avoid inheriting attack-root or lunge translations.
            for b,i in ix.items():
                if b.startswith(ARM_BONES):
                    tracks[:,i,3:] = upper[i,3:]
            summary['overlay'] = self.sources[donor.name]['source']
        rot = lambda b:R.from_quat(tracks[:,ix[b],3:])
        def pose(b):
            i = ix[b]
            if i == 0:
                return tracks[:,0,:3], rot('root')
            parent, q = pose(self.parent[b])
            return parent + q.apply(tracks[:,i,:3]), q * rot(b)
        def world_to_local(b, world):
            tracks[:,ix[b],3:] = (pose(self.parent[b])[1].inv()*world).as_quat()

        def drive(upper, lower, tip, goal, influence):
            # Two-link analytic reach with the source elbow plane retained.
            a, aq = pose(upper)
            b, bq = pose(lower)
            c, cq = pose(tip)
            ab, bc = norm(b-a), norm(c-b)
            aim = c + (goal-c)*influence[:,None]
            axis = unit(aim-a)
            d = np.clip(norm(aim-a), np.abs(ab-bc)+.05, ab+bc-.06)
            side = unit((b-a) - axis*((b-a)*axis).sum(axis=1,keepdims=True))
            length = (ab*ab-bc*bc+d*d)/(2*d)
            elbow = a + axis*length[:,None] + side*np.sqrt(np.maximum(0,ab**2-length**2))[:,None]
            end = a + axis*d[:,None]
            # Preserve untouched/straight poses at zero weight and the wrist
            # orientation throughout the solve.
            use = (influence > 1.e-5)[:,None]
            elbow = np.where(use,elbow,b)
            end = np.where(use,end,c)
            world_to_local(upper, arc(b-a,elbow-a)*aq)
            world_to_local(lower, arc(c-b,end-elbow)*bq)
            world_to_local(tip, cq)

        # Feet. Project the supporting heel/toe pair onto the sole plane
        # before adding the deliberate lift from the combat travel profile.
        if not air:
            floor = np.minimum.reduce([pose('foot_'+s)[0][:,2]-9.4 for s in ('l','r')] +
                                      [pose('ball_'+s)[0][:,2]-3.1 for s in ('l','r')])
            hips[:,2] -= gaussian_filter1d(np.clip(floor,-7.,4.), max(.65,n/info['length']*.028))
        if move:
            step = np.array([stride(move,t) for t in times])
            path_cm = np.array([translation(move,t) for t in step[:,0]])
            tracks[:,0,0], tracks[:,0,1] = -path_cm[:,1], path_cm[:,0]
            distance = np.hypot(move.forward,move.right)
            if distance >= 300:
                lunar = role in LUNAR_NAMES
                if move.source != 'SprintAttack':
                    hips[:,0] -= move.right*step[:,2]/distance
                    hips[:,1] += move.forward*step[:,2]/distance
                    hips[:,2] += step[:,1]*(.46 if lunar else 1.)
                    for side in ('l','r'):
                        thigh, knee, foot = [f'{j}_{side}' for j in ('thigh','calf','foot')]
                        a, qa = pose(thigh)
                        b, qb = pose(knee)
                        c, qc = pose(foot)
                        axis = np.cross(b-a,c-b)
                        length = norm(b-a) + norm(c-b)
                        fold = np.array([leg_fold(move,t,side) for t in times])
                        fold *= np.clip(np.minimum((norm(c-a)/length-.68)*5.,norm(axis)/(length*length*.055)),0.,1.)
                        v = unit(axis)*np.deg2rad(fold)[:,None]
                        world_to_local(thigh, R.from_rotvec(-.46*v)*qa)
                        world_to_local(knee, R.from_rotvec(.54*v)*qb)
                        world_to_local(foot, qc)
                if lunar:
                    progress = np.clip(times/move.stop,0.,1.)
                    load = np.sin(np.pi*np.minimum(1.,progress*1.64))**2
                    drive_wave = np.sin(np.pi*progress)**2
                    release = np.sin(np.pi*np.maximum(0.,(progress-.36)/.64))**2
                    sign = -1. if move.right < 0 or role in ('Recall','ThirdFlash') else 1.
                    low = MOTION[role].shape in ('발도','소실') and role not in STEPS
                    pitch = -(12.*load+8.*drive_wave) if low else -7.*drive_wave
                    roll = -np.clip(move.right/600.,-1.,1.)*12.*drive_wave
                    turn = sign*(12.*load-7.*release) if low else sign*5.*load
                    extra = R.from_euler('xyz',np.column_stack([pitch,roll,turn]),degrees=True)
                    world_to_local('spine_01', extra*pose('spine_01')[1])
        elif info['root'] and not info['lock']:
            curve = travel_curve(SEQUENCE_TRAVEL[role])
            tracks[:,0,1] = [curve(t) for t in times]

        # The hand is the authoritative sword attachment. Never pull the right
        # arm behind an independently simulated sword. Meet the stowed hilt
        # only over the short draw / sheathe transfer interval.
        if equip:
            # The arms slot starts at the clavicles. Solve relative to their
            # common parent, so gameplay spine yaw cannot split the grip.
            torso, q = pose('spine_05')
            contact = np.interp(clip.impact, phases, seconds)
            stowed = q*R.from_quat(STOW[1])
            target = torso + q.apply(STOW[0]) + stowed.apply(SHEATH_FRAME[0])
            goal_q = stowed*R.from_quat(SHEATH_FRAME[1])*R.from_quat(MOUNT[1]).inv()
            _, wrist = pose('hand_r')
            alpha = 1.-ramp(np.abs(times-contact),TRANSFER_HOLD,.305)
            desired = R.from_quat(nlerp(wrist.as_quat(),goal_q.as_quat(),alpha[:,None]))
            world_to_local('hand_r',desired)
            drive('upperarm_r','lowerarm_r','hand_r',target-goal_q.apply(MOUNT[0]),alpha)
            drawing = role.removeprefix('Direct_') == 'Draw'
            ready, stance_info = self.ready
            catch = fit_weapon_arms(tracks, ix, times, contact, drawing, ready[0],
                                    ramp=ramp, nlerp=nlerp)
            summary['overlay'] = stance_info['overlay']
            wrist, q = pose('hand_r')
            summary['transfer_cm'] = float(norm(wrist+q.apply(MOUNT[0])-target)[np.argmin(abs(times-contact))])
            # There is no blade on the free wrist before the draw or after
            # stowing. A fictitious ground contact would rotate that hand.
            attached = times >= contact if drawing else times <= contact
            alpha[~attached] = 1.

        # Fit the wrist in the weapon's local frame. Leave the shared mount
        # and socket alone, then solve lift and support from the fitted pose.
        if clip.blade_yaw_degrees:
            mount = R.from_quat(MOUNT[1])
            opening = R.from_euler('z', clip.blade_yaw_degrees, degrees=True)
            tracks[:,ix['hand_r'],3:] = (rot('hand_r')*mount*opening*mount.inv()).as_quat()

        # Enforce minimal sole-plane clearance only where the actual drawn blade
        # would go underground. Ease angular velocity across neighboring samples
        # without lifting the attacking shoulder or changing montage timing.
        if not air or role.startswith(('Air', 'DownCut')):
            wrist, q = pose('hand_r')
            ray = q.apply(R.from_quat(MOUNT[1]).apply(TIP) + MOUNT[0])
            length = norm(ray)
            elevation = np.arcsin(np.clip(ray[:,2]/length,-1.,1.))
            # Release the blade after the last contact. A low strike can skim
            # the surface, then needs room for the support hip to drop when
            # locomotion retakes the lower body during an early exit.
            clearance = 1.5
            if not (equip or carry):
                last_contact = clip.contacts[-1]
                # Reserve the observed 15 cm hip/lean excursion plus the
                # thickness of the guard at stride release, in model scale.
                clearance += .18*self.bind[1,2] * ramp(phase,last_contact,max(clip.settle,last_contact+.01))
            floor_angle = np.arcsin(np.clip((clearance-wrist[:,2])/length,-1.,1.))
            lift = np.maximum(0.,floor_angle-elevation)
            if equip:
                lift *= 1.-alpha
            if lift.max() > .0001:
                width = max(.55,n/info['length']*.035)
                smooth = gaussian_filter1d(maximum_filter1d(lift,int(2*round(width)+1)),width)
                axis = unit(np.cross(ray,[0.,0.,1.]))
                correction = gaussian_filter1d(axis*np.maximum(smooth,lift)[:,None],width*.5,axis=0)
                if equip:
                    correction *= (1.-alpha)[:,None]
                # Fast sweeps can rotate the required lift axis across adjacent
                # samples. Reproject the filtered ray once onto the cone to keep
                # its tip above the sole plane even on the shortest cuts.
                eased = R.from_rotvec(correction)
                projected = eased.apply(ray)
                residual = np.maximum(0.,floor_angle-np.arcsin(np.clip(projected[:,2]/length,-1.,1.)))
                if equip:
                    residual *= 1.-alpha
                extra = R.from_rotvec(unit(np.cross(projected,[0.,0.,1.]))*residual[:,None])
                world_to_local('hand_r',extra*eased*q)
                summary['floor_angle'] = float(np.degrees((extra*eased).magnitude().max()))

        if carry:
            # The combat overlay plays on a moving spine. Raise the blade into
            # a side guard to leave room for the forward lean at stride onset.
            # Share the adjustment with the elbow, cascading back toward the
            # source pose at low speed through the existing blend space.
            moving = 'Forward' in role
            target_angle = [35.67,27.7,5.36] if moving else [15.,15.,3.]
            change = R.from_rotvec(np.deg2rad(target_angle))
            a, q = pose('hand_r')
            pivot, elbow = pose('lowerarm_r')
            effect = q * R.from_rotvec(np.deg2rad(target_angle)*.27) * q.inv()
            world_to_local('lowerarm_r',effect*elbow)
            world_to_local('hand_r',q*change)
            if stance == 'Ready' and clip == CLIPS['ReadyIdle']:
                # Place the primary palm relative to the chest that carries
                # both arms. The same local solution survives a different
                # locomotion pelvis, breathing and the additive ready posture.
                chest, frame = pose('spine_05')
                length = sum(norm(self.bind[ix[b], :3]) for b in ('lowerarm_r', 'hand_r'))
                goal = chest + frame.apply(length*np.asarray(READY_GRIP_REACH))
                grip = pose('hand_r')[1].apply(MOUNT[0])
                drive('upperarm_r', 'lowerarm_r', 'hand_r', goal-grip, np.ones(n))
        if preview:
            # Sample before off-hand IK and compatible skeleton conversion.
            return tracks, summary

        def sword():
            r, q = pose('hand_r')
            return r+q.apply(MOUNT[0]), q*R.from_quat(MOUNT[1])
        origin, blade = sword()
        target = origin + blade.apply([GRIP_SPACING,0.,0.])
        left, ql = pose('hand_l')
        delta = norm(left+ql.apply(SUPPORT[0])-target)
        if path in self.fitted_chain:
            # Preserve the donor's hand-open / hand-closed intent. The palm
            # follows the corrected grip only where it was already engaged.
            tracks[:, self.chain, 3:] = self.fitted_chain[path]
            origin, blade = sword()
            target = origin + blade.apply([GRIP_SPACING, 0., 0.])
            left, ql = pose('hand_l')
        if carry or equip or clip.two_handed:
            # When the palms separate the second hand can act freely as a
            # counterweight. Smooth that weight before applying the IK solve.
            if equip:
                chest, frame = pose('spine_05')
                forward = frame.inv().apply(target - chest)[:,1]
                alpha = catch * ramp(forward, 0., GRIP_SPACING)
            elif carry:
                alpha = np.ones(n)
            else:
                alpha = gaussian_filter1d(1.-ramp(delta,10.,24.), max(.85,n/info['length']*.042))
            goal = target-ql.apply(SUPPORT[0])
            drive('upperarm_l','lowerarm_l','hand_l',goal,alpha)
            after, r = pose('hand_l')
            residual = norm(after+r.apply(SUPPORT[0])-target)
            if equip:
                locked = residual[alpha >= .99999]
                if not len(locked) or locked.max() > .1:
                    raise ValueError(f'{name}: the forward guard is out of reach for the support palm')
                summary['support_lock_cm'] = float(locked.max())
            else:
                summary['support'] = [float(np.median(delta)),float(np.median(residual)),float(residual.max())]
        fit_footwork(role, times, pose, world_to_local, self.bind, ix)
        tip_height = (origin+blade.apply(TIP))[:,2]
        summary['tip_low'] = float((tip_height[attached] if equip else tip_height).min())
        summary['root'] = tracks[-1,0,:3].tolist()
        for marker, joint in [('ik_hand_gun','hand_r'), ('ik_hand_l','hand_l'), ('ik_hand_r','hand_r'),
                              ('ik_foot_l','foot_l'), ('ik_foot_r','foot_r')]:
            loc,q = pose(joint)
            ref,qref = pose(self.parent[marker])
            tracks[:,ix[marker],:3] = qref.inv().apply(loc-ref)
            tracks[:,ix[marker],3:] = (qref.inv()*q).as_quat()
        if target_manny:
            source = info['sk']
            if source not in self.compatible:
                target = self.items[packages.STANCE_READY]['sk']
                self.compatible[source] = CompatibleTracks(self.names, self.skeletons, source, target)
            self.compatible[source].encode(tracks)
        if carry or role in ('JumpLoop','ChargeLoop'):
            # Preserve full velocity through a breathing or gait seam.
            k = min(max(2,round(.12*n/info['length'])),n//4)
            alpha = ramp(np.linspace(0.,1.,k),0.,1.)[:,None,None]
            tracks[-k:,:,:3] += (tracks[0,:,:3]-tracks[-1,:,:3])*alpha
            tracks[-k:,:,3:] = nlerp(tracks[-k:,:,3:],tracks[0,:,3:],alpha)
        # Correct quaternion antipodes before compression (including spin cuts).
        q = tracks[:,:,3:]
        q[1:] *= np.cumprod(np.where(np.sum(q[1:]*q[:-1],axis=2)<0.,-1.,1.),axis=0)[:,:,None]
        if not np.all(np.isfinite(tracks)) or not np.allclose(norm(q),1.,atol=1.e-5):
            raise ValueError(name)
        return tracks, summary

    def bake(self, path):
        name = path.rsplit('/',1)[-1]
        tracks, summary = self.ready if path == packages.STANCE_READY else self.build(path)
        tracks.transpose(1,0,2).astype('<f4').tofile(OUT/(name+'.bin'))
        return summary


def run():
    b = Baker()
    packages.check_contract(b.items)
    b.fit_combo()
    OUT.mkdir(exist_ok=True)
    report = {}
    for path, info in b.items.items():
        if info['frames'] is not None:
            report[path] = b.bake(path)
            if len(report)%40 == 0:
                print('Baked',len(report), flush=True)
    (OUT/'index.json').write_text(json.dumps(dict(names=b.names, clips=report),indent=1), encoding='utf-8')
    print('CALISTA_TRACKS_OK',len(report),len(b.names))


def write_provenance():
    """Publish baked clip identities and montage-time ribbon windows, never donor tracks."""
    from BladeMotionWindow import CATALOG, build_windows
    report = json.loads((OUT/'index.json').read_text(encoding='utf-8'))['clips']
    packages.check_track_targets(report)
    catalog = CATALOG
    windows = build_windows(BASE.parent)
    records = {}
    for path, spec in sorted(report.items()):
        binary = OUT / (path.rsplit('/', 1)[-1] + '.bin')
        records[path] = {field: spec[field] for field in ('role', 'source', 'overlay') if field in spec}
        records[path]['sha256'] = hashlib.sha256(binary.read_bytes()).hexdigest()
        if path == packages.ART_SEQUENCE + spec['role'] and spec['role'] in windows:
            records[path]['bladeTrailSeconds'] = windows.pop(spec['role'])
    if windows:
        raise ValueError(f'Missing motion tracks for blade windows: {sorted(windows)}')
    catalog.parent.mkdir(parents=True, exist_ok=True)
    catalog.write_text(json.dumps(records, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--write-provenance', action='store_true',
                        help='Refresh documentation from existing Saved/CalistaTracks instead of baking.')
    if parser.parse_args().write_provenance:
        write_provenance()
    else:
        run()
