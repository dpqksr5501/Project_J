"""Offline visibility partitions for the purchased Calista 01 / UE5 bind pose.

Match the vendor's actual component surfaces, leaving the original bone weights,
tangents and morphs in MeshDescription. Never run a geometry search in game.
"""
from bisect import bisect_left, bisect_right
from collections import Counter


# Region id -> (imported material suffix, worn appearance, adjacent coverages).
# The two joint strips close the gap when *either* of two adjacent items is off.
REGIONS = {
    "Jacket": ("CLOTHES", "Chest", ()),
    "Gauntlets": ("GLOVES", "Hands", ()),
    "Trousers": ("LEGS", "Legs", ()),
    "Boots": ("BOOTS", "Feet", ()),
    "CloakRight": ("CLOTHES_sim", "Back", ()),
    "CloakLeft": ("CLOAK_L", "Back", ()),
    "BaseTop": ("BASE_TOP", "", ()),
    "BaseBottom": ("BASE_BOTTOM", "", ()),
    "SkinChest": ("TORSO", "", ()),
    "SkinArms": ("ARMS", "", ()),
    "SkinLegs": ("THIGHS", "", ()),
    "SkinFeet": ("CALVES", "", ()),
    "WaistJoint": ("WAIST", "", ("SkinChest", "SkinLegs")),
    "CalfJoint": ("CUFF", "", ("SkinLegs", "SkinFeet")),
}
ITEMS = {
    "Chest": ("Chest", "칼리스타의 흉갑", ("SkinChest", "BaseTop")),
    "Hands": ("Hands", "칼리스타의 완갑", ("SkinArms",)),
    "Legs": ("Legs", "칼리스타의 각반", ("SkinLegs", "BaseBottom")),
    "Feet": ("Feet", "칼리스타의 장화", ("SkinFeet",)),
    "Back": ("Back", "칼리스타의 망토", ()),
    "HalfMantle": ("Back", "칼리스타의 반망토", ("CloakLeft",)),
}
STARTING = ("Chest", "Hands", "Legs", "Feet", "Back")
PARTS = {
    "Jacket": ("JACKET", "SHOULDER_ARMOR_L", "SHOULDER_ARMOR_R",
               "SHOULDER_ARMOR_ADDITIONAL_L", "SHOULDER_ARMOR_ADDITIONAL_R", "BELT_05"),
    "Gauntlets": ("GLOVE_ARMOR_L", "GLOVE_ARMOR_R", "GLOVE_ARMOR_ADDITIONAL_L"),
    "Trousers": ("BELT_01", "BELT_02", "LEG_STRAP", "KNEE_ARMOR"),
    "Boots": ("SHOES_ARMOR", "ANKLE_ARMOR", "ANKLE_ORNAMENT"),
    "CloakLeft": ("CLOAK_L",),
    "CloakRight": ("CLOAK_R",),
    "Seamed": ("PANTS",),
}


def slot(region):
    return "MAT_CALISTA_" + REGIONS[region][0]


def skin(z):
    if z < 37:
        return "SkinFeet"
    if z < 43:
        return "CalfJoint"
    if z < 103:
        return "SkinLegs"
    return "WaistJoint" if z < 116 else "SkinChest"


def faces(surface, include=()):
    points, indices, slots = surface
    if len(indices) != len(slots) * 3:
        raise ValueError("incomplete triangle data")
    for index, name in enumerate(slots):
        if not include or name in include:
            yield index, tuple(points[i] for i in indices[index*3:index*3+3])


def center_z(tri):
    return sum(v[2] for v in tri) / 3


class FaceIndex:
    """Position tolerance in cm, independent of source winding and split UVs."""
    tolerance = 0.00005

    def __init__(self, pairs):
        ordered = sorted((center_z(tri), key, tri) for key, tri in pairs)
        self.heights = [z for z, _, _ in ordered]
        self.data = [(key, tri) for _, key, tri in ordered]

    def match(self, tri):
        z = center_z(tri)
        t = self.tolerance
        hits = set()
        for idx in range(bisect_left(self.heights, z-t), bisect_right(self.heights, z+t)):
            key, target = self.data[idx]
            left = list(target)
            for x, y, z0 in tri:
                for j, (a, b, c) in enumerate(left):
                    if abs(x-a) <= t and abs(y-b) <= t and abs(z0-c) <= t:
                        left.pop(j)
                        break
                else:
                    break
            else:
                hits.add(key)
        if len(hits) > 1:
            raise ValueError(f"ambiguous source surface {hits}")
        return next(iter(hits), None)


def partition(dressed, foundation, load_part):
    """Return slot names + per-face assignments. Only append missing surfaces."""
    body = "MAT_CALISTA_BODY"
    if Counter(dressed[2])[body] != 7650 or len(dressed[2]) != 70999:
        raise ValueError("expected the deduplicated 01 leader before wardrobe authoring")
    garments = FaceIndex((label, tri) for label, parts in PARTS.items() for part in parts
                         for _, tri in faces(load_part(part)))
    original = list(dressed[2])
    for i, tri in faces(dressed, (slot("Jacket"), slot("CloakRight"))):
        label = garments.match(tri)
        if not label:
            raise ValueError(f"unknown garment face {i}")
        if label == "Seamed":
            label = "Boots" if center_z(tri) < 40 else "Trousers"
        original[i] = slot(label)
    visible = FaceIndex(("Shared", tri) for _, tri in faces(dressed, (body,)))
    sleeves = FaceIndex(("Arm", tri) for _, tri in faces(load_part("BODY_PART_03")))
    extra = [None] * len(foundation[2])
    for i, tri in faces(foundation, (body, "MAT_LINGERIE")):
        if foundation[2][i] == "MAT_LINGERIE":
            region = "BaseTop" if center_z(tri) > 120 else "BaseBottom"
        elif visible.match(tri):
            continue
        elif sleeves.match(tri):
            region = "SkinArms"
        else:
            region = skin(center_z(tri))
        extra[i] = slot(region)
    counts = Counter(extra)
    if (counts[slot("SkinArms")], counts[slot("BaseTop")], counts[slot("BaseBottom")],
            len(extra) - counts[None]) != (764, 1998, 1352, 15122):
        raise ValueError(f"unexpected foundation topology {counts}")
    names = list(dict.fromkeys(s for s in original + extra if s))
    if not all(slot(key) in names for key in REGIONS) or len(names) != 22:
        raise ValueError(f"incomplete outfit {names}")
    indices = {s: i for i, s in enumerate(names)}
    return names, [indices[s] for s in original], [indices.get(s, -1) for s in extra]
