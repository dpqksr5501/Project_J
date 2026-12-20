"""Store fitted poses on a compatible animation skeleton before UE playback."""

import numpy as np
from scipy.spatial.transform import Rotation as R


class CompatibleTracks:
    """Inverse of UE's FSkeletonRemapping for non-additive local tracks.

    The animation owns the source skeleton. The character plays the target.
    For D = sourceBindComponent^-1 * targetBindComponent, UE evaluates
    targetLocal = D_parent^-1 * storedLocal * D_bone. Invert this once in
    authoring, after posing the hands, sword and IK markers on the character.
    """

    def __init__(self, names, skeletons, source, target):
        if source == target or source not in skeletons or target not in skeletons:
            raise ValueError(f'Capture both skeletons with Capture-CalistaContract.py: {source} -> {target}')
        self.bases = []
        delta = {None: R.identity()}
        for name in names:
            if name not in skeletons[source] or name not in skeletons[target]:
                raise ValueError(f'Missing compatible bone: {name}')
            parent, src = skeletons[source][name]
            other, dst = skeletons[target][name]
            if parent != other or parent not in delta or name in delta or (parent is None) != (name == 'root'):
                raise ValueError(f'Incompatible hierarchy for {name}: {parent} -> {other}')
            if not np.isfinite([src, dst]).all():
                raise ValueError(f'Non-finite reference pose for {name}')
            before = delta[parent]
            delta[name] = R.from_quat(src[3:]).inv() * before * R.from_quat(dst[3:])
            # Match the fitted body's translation retarget modes. Skeleton
            # mode ignores animation offsets. AnimationScaled uses length,
            # including any horizontal pelvis offset, not just height.
            offset = None
            scale = 1.
            if name == 'pelvis':
                a, b = np.linalg.norm(src[:3]), np.linalg.norm(dst[:3])
                if min(a, b) <= 1.e-4:
                    raise ValueError('Degenerate pelvis in compatible reference pose')
                scale = a / b
            elif name != 'root' and not name.startswith('ik_'):
                offset = src[:3]
            self.bases.append((before, delta[name].inv(), offset, scale))

    def encode(self, tracks):
        """Convert the character keys in-place. No changes to runtime rigs."""
        if tracks.ndim != 3 or tracks.shape[1:] != (len(self.bases), 7):
            raise ValueError('Expected frame x bone x (translation, quaternion) tracks')
        for i, (before, after, offset, scale) in enumerate(self.bases):
            keys = tracks[:, i]
            keys[:, 3:] = (before * R.from_quat(keys[:, 3:]) * after).as_quat()
            keys[:, :3] = offset if offset is not None else before.apply(keys[:, :3]) * scale
