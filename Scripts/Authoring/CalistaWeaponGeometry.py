"""Generate Project J's original Calista weapon from primitives in a clean Blender process.

blender --background --factory-startup --disable-autoexec --python-exit-code 1 \
    --python Scripts/Authoring/CalistaWeaponGeometry.py [-- --preview]
All coordinates are in centimetres. The two axes through the hand and the
blade endpoint match the gameplay probes in CalistaWeaponImport.py.
"""
from pathlib import Path
import json
import math
import struct
import sys
import traceback
import zlib

import bpy
import bmesh
import numpy as np
from mathutils import Vector

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'SourceArt' / 'Weapons' / 'Calista'
SAVED = ROOT / 'Saved'
LOG = SAVED / 'CalistaWeaponBlender.log'
NAMES = ('longblade', 'longblade_in', 'aiguillette', 'aiguillette_in')

# Each trim has 1/8 of a shared UV sheet. Keep the center half for the
# artwork and extend the edges into the sampling margins on both sides.
FULLER, SILVER, GOLD, BLUED, GRIP, AMETHYST, STEEL, ENAMEL = range(8)
SHEET = 'T_CalistaSteel'
MAT = 'M_CalistaSteel'


def write_rgb(file, rgb):
    """Lossless, untagged RGB for texture import. Materials select the color space."""
    def chunk(name, payload):
        return (struct.pack('>I', len(payload)) + name + payload +
                struct.pack('>I', zlib.crc32(name + payload)))

    pixels = np.uint8(np.clip(rgb, 0, 255) + .5)
    h, w, _ = pixels.shape
    data = b''.join(b'\x00' + row.tobytes() for row in pixels)
    file.write_bytes(b'\x89PNG\r\n\x1a\n' +
                     chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                     chunk(b'IDAT', zlib.compress(data, 9)) + chunk(b'IEND', b''))


def forge():
    """Build original albedo and metallic / roughness / emission trim sheets."""
    width, height = 1024, 128
    rng = np.random.default_rng(14167)
    v, u = np.mgrid[:height, :width]
    u = np.clip(((u + .5) / width - .016) / .968, 0, 1)
    v = np.clip(((v + .5) / height - .1875) / .625, 0, 1)
    brushed = rng.normal(0, .028, (height, 1))
    pitted = rng.normal(0, .019, u.shape)
    wave = .035 * np.cos(90*v + 2*np.sin(33*u)) + .026*np.sin(14*u)
    albedo = []
    masks = []
    for index, (base, metal, rough, glow) in enumerate((
        ((48, 42, 74), .92, .29, 0),           # dark central fuller
        ((218, 226, 243), .91, .20, 0),        # polished cutting edges
        ((218, 172, 103), .89, .27, 0),        # pale chased brass
        ((47, 51, 71), .87, .34, 0),           # blue-black steel
        ((41, 31, 51), .07, .63, 0),           # wrapped leather
        ((137, 65, 228), .27, .17, .56),       # inset crystals
        ((131, 144, 169), .88, .29, 0),        # satin steel
        ((36, 25, 55), .46, .23, 0),           # enamelled scabbard
    )):
        grain = brushed + pitted + wave
        intensity = 1 + grain
        if index == GRIP:
            # Crossing strips alternate above and below each intersection.
            d1, d2 = 10*u - 2*v, 10*u + 2*v
            a, b = np.abs((d1+.5) % 1 - .5), np.abs((d2+.5) % 1 - .5)
            over = (np.rint(d1) + np.rint(d2)) % 2 == 0
            rib = np.where((a < .19) & ((b >= .19) | over), a, b)
            intensity = np.where(rib < .19, .63 + 1.1*np.cos(7*rib), .4)
            grain = 2.5*pitted + .08*np.sin(d1*95) + .09*np.cos(d2*96)
            intensity += .25 * np.exp(-1200*(rib-.14)**2)
            intensity += grain
        elif index == AMETHYST:
            intensity += .17*np.sin(7*v+14*u) + .12*np.sin(19*v-32*u)
        elif index == ENAMEL:
            intensity += .16*np.cos(69*u + 3*np.cos(14*v)) + .5*np.sin(v*math.pi)
        elif index == SILVER:
            intensity += .09*np.cos(v*math.pi)
        else:
            intensity += .12*np.cos(2*math.pi*v)
        rgb = intensity[:, :, None] * np.array(base)
        mre = np.empty_like(rgb)
        mre[:, :, :] = (metal, rough, glow)
        mre[:, :, 1] += .59 * grain
        if index == FULLER:
            # An interrupted line of light with hand-designed angular sigils.
            # UV runs from the guard to the point. Keep the last quarter clear.
            t = u * 14
            stroke = np.abs(t - np.floor(t) - .5)
            facet = np.abs(v - .5)
            fade = np.clip((.84-u)*5, 0, 1)
            diamonds = np.abs(stroke/.21 + facet/.26 - 1)
            border = (np.abs(facet - .402) < .032) & (u < .93)
            rune = (t > 1) & (t < 9)
            phase = np.floor(t) % 3
            heart = np.where(phase == 0, .14, .085)
            moon = np.abs((t % 1 - .45) + .25*np.cos(8*facet))
            wing = np.abs(facet - .28 + stroke*.69)
            glyph = np.where(phase == 0, (moon < .035) & (facet < .21),
                             np.where(phase == 1, diamonds < .14,
                                      (wing < .035) & (stroke < .36)))
            core = (stroke/heart + facet/.109 < 1)
            line = (facet < .032) & ((stroke > .22) | (t >= 9)) & (t > .35)
            bright = ((core | glyph) & rune) | line
            rgb[border] = (190, 144, 84)
            rgb[bright] = (192, 101, 255)
            mre[bright] = (.35, .2, .78)
            rgb = rgb * fade[:, :, None] + intensity[:, :, None] * np.array(base) * (1 - fade[:, :, None])
            mre[:, :, 2] *= fade
        if index == GRIP:
            relief = np.clip((np.minimum(a, b)-.32)*32, 0, 1)
            rgb *= 1-relief[:, :, None]
            rgb += np.array((173, 129, 74)) * relief[:, :, None]
            mre[:, :, 0] += .78*relief
            mre[:, :, 1] -= .24*relief
        albedo.append(rgb)
        masks.append(255 * mre)
    write_rgb(OUT / (SHEET + '_BC.png'), np.vstack(albedo))
    write_rgb(OUT / (SHEET + '_MRE.png'), np.vstack(masks))


def uv(trim, u, v):
    return (.016 + .968*u, 1.0 - (trim + .1875 + .625*v)/8)


def steel_material():
    mat = bpy.data.materials.new(MAT)
    mat.use_nodes = True
    nodes = mat.node_tree.nodes
    link = mat.node_tree.links.new
    bsdf = nodes.get('Principled BSDF')

    def texture(suffix):
        tex = nodes.new('ShaderNodeTexImage')
        tex.image = bpy.data.images.load(str(OUT / (SHEET + suffix + '.png')))
        if suffix == '_MRE':
            tex.image.colorspace_settings.name = 'Non-Color'
        return tex.outputs['Color']

    base = texture('_BC')
    split = nodes.new('ShaderNodeSeparateColor')
    link(texture('_MRE'), split.inputs[0])
    link(base, bsdf.inputs['Base Color'])
    link(base, bsdf.inputs['Emission Color'])
    link(split.outputs[0], bsdf.inputs['Metallic'])
    link(split.outputs[1], bsdf.inputs['Roughness'])
    link(split.outputs[2], bsdf.inputs['Emission Strength'])
    return mat


class Piece:
    """Append closed cross sections. Every side shares the weapon material."""
    def __init__(self):
        self.points = []
        self.faces = []
        self.uvs = []

    def face(self, indices, trim, coords):
        self.faces.append(indices)
        self.uvs.append([uv(trim, *pair) for pair in coords])

    def loft(self, rings, trims, ends=BLUED, wrap=False, sections=None):
        count = len(rings[0])
        assert count >= 3
        if sections is None:
            # Limit UV density on tiny fittings, otherwise a short collar
            # samples a whole texture width and blends adjacent atlas rows.
            centers = [sum((Vector(p) for p in ring), Vector()) / count for ring in rings]
            travel = [0.0]
            for a, b in zip(centers, centers[1:]):
                travel.append(travel[-1] + (b-a).length)
            sections = [.08 + .84*d/max(115.0, travel[-1]) for d in travel]
        previous = None
        for j, ring in enumerate(rings):
            assert len(ring) == count
            current = list(range(len(self.points), len(self.points)+count))
            self.points.extend(ring)
            if previous:
                row = trims[j-1] if isinstance(trims[0], list) else trims
                for i in range(count):
                    k = (i + 1) % count
                    if wrap or len(row) == 1:
                        v0, v1 = i/count, (i+1)/count
                    elif row[i % len(row)] in (FULLER, ENAMEL):
                        v0, v1 = 0, 1
                    else:
                        span = min(1.0, max(.035, .15*math.dist(rings[0][i], rings[0][k])))
                        v0, v1 = .5-.5*span, .5+.5*span
                    a, b = sections[j-1], sections[j]
                    self.face([previous[i], previous[k], current[k], current[i]],
                              row[i % len(row)], [(a, v0), (a, v1), (b, v1), (b, v0)])
            else:
                first = current
            previous = current
        for edge in (first, current[::-1]):
            self.face(edge, ends, [(.5 + .46*math.cos(i*math.tau/count),
                                    .5 + .46*math.sin(i*math.tau/count)) for i in range(count)])

    def make_mesh(self, name, rig, material, offset):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata([offset(Vector(p)) for p in self.points], [], self.faces)
        assert not mesh.validate(verbose=False), name
        tex = mesh.uv_layers.new(name='CalistaTrim')
        for poly, coords in zip(mesh.polygons, self.uvs):
            for loop_idx, val in zip(poly.loop_indices, coords):
                tex.data[loop_idx].uv = val
        bm = bmesh.new()
        bm.from_mesh(mesh)
        bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
        # Smooth along a continuous trim before triangulation. Keep metal
        # bevel breaks and cap boundaries crisp without splitting vertices
        # on every diagonal of a quad.
        bm.normal_update()
        uv_layer = bm.loops.layers.uv.active
        for f in bm.faces:
            f.smooth = True
        for edge in bm.edges:
            assert edge.is_manifold, name
            a, b = edge.link_loops
            same_trim = ((a[uv_layer].uv-b.link_loop_next[uv_layer].uv).length < .00001
                         and (b[uv_layer].uv-a.link_loop_next[uv_layer].uv).length < .00001)
            edge.smooth = same_trim and edge.calc_face_angle() < math.radians(54)
        bmesh.ops.triangulate(bm, faces=list(bm.faces))
        for f in bm.faces:
            f.smooth = True
        assert min(f.calc_area() for f in bm.faces) > .0000001, name
        bm.to_mesh(mesh)
        bm.free()
        mesh.update()
        obj = bpy.data.objects.new(name, mesh)
        bpy.context.scene.collection.objects.link(obj)
        mesh.materials.append(material)
        group = obj.vertex_groups.new(name='calista_root')
        group.add(list(range(len(mesh.vertices))), 1.0, 'REPLACE')
        obj.modifiers.new('CalistaSkin', 'ARMATURE').object = rig
        return obj


# The blade points down -X. Its dorsal curvature climbs towards +Z.
GUARD = -10.5
TIP = Vector((-155.258, .684, 25.632))


def center(t):
    """Neutral axis from the guard to the tip of a single-edged blade."""
    return (GUARD + (TIP.x-GUARD)*t, TIP.y*t**3, TIP.z*t**2.4)


def blade(piece):
    """Side-by-side dark fuller, silver shoulder and long polished bevel."""
    profile = [(0, 1), (.36, .974), (.82, .83), (.94, .71), (.79, .61),
               (.79, .10), (1, 0), (.76, -.46), (.04, -.98), (0, -1)]
    bands = [SILVER, BLUED, GOLD, STEEL, FULLER, SILVER, STEEL, SILVER, SILVER]
    ring = profile + [(-y, z) for y, z in profile[-2:0:-1]]
    section = [(0, 5.9, 1.08), (.036, 5.65, 1.03), (.095, 5.22, .98),
               (.18, 4.6, .91), (.27, 4.2, .85), (.36, 4.0, .80), (.48, 3.9, .75),
               (.60, 3.85, .71), (.70, 3.8, .66), (.81, 3.6, .6), (.88, 3.4, .55),
               (.925, 3.04, .49), (.963, 2.22, .35), (.984, 1.12, .23), (1, .065, .041)]
    rings = []
    for t, w, thick in section:
        x, cy, cz = center(t)
        rings.append([(x, cy+y*thick, cz+z*w) for y, z in ring])
    piece.loft(rings, bands + bands[::-1], STEEL, sections=[s[0] for s in section])


def barrel(piece, sections, bands, sides=12, ends=BLUED, wrap=False):
    """Turned fittings and grip. Elliptic sections preserve edge orientation."""
    rings = []
    for x, radius, width in sections:
        rings.append([(x, radius*math.cos(i*math.tau/sides), width*math.sin(i*math.tau/sides))
                      for i in range(sides)])
    piece.loft(rings, [[s] for s in bands], ends, wrap=wrap,
               sections=[(x - sections[0][0])/(sections[-1][0]-sections[0][0])
                         for x, _, _ in sections] if wrap else None)


def strip(piece, stations, bevels, sides=8):
    """Swept beveled ribbons. Stations give a center and two semiaxes."""
    rings = []
    for i, (x, y, z, w, h) in enumerate(stations):
        # The wider axis is perpendicular to the ribbon in the blade's plane.
        prev = stations[max(0, i-1)]
        nex = stations[min(len(stations)-1, i+1)]
        dx, dz = nex[0]-prev[0], nex[2]-prev[2]
        length = math.hypot(dx, dz)
        nx, nz = -dz/length, dx/length
        rings.append([(x + nx*w*math.cos(math.tau*k/sides),
                       y + h*math.sin(math.tau*k/sides),
                       z + nz*w*math.cos(math.tau*k/sides))
                      for k in range(sides)])
    piece.loft(rings, bevels, bevels[0])


def swept_guard(piece):
    # Two offset arcs leave visible apertures between the body and quillons.
    # Both curl towards the blade, so neither occupies the palm's grip.
    for side in (1, -1):
        length = 1 if side == 1 else .79
        reach = 1 if side == 1 else .86

        def follow(profile):
            return [(GUARD+x*length, 0, z*side*reach, w, h) for x, z, w, h in profile]

        strip(piece, follow([(0, 1.5, 4.65, 2.8), (.3, 5.5, 3.42, 2.18),
                             (.2, 8.9, 2.48, 1.55), (-1.3, 11, 1.84, 1.25),
                             (-4.1, 12.65, 1.48, 1.04), (-8.1, 13.65, 1.18, .94),
                             (-12.6, 14.30, .78, .79), (-17, 15.3, .5, .52),
                             (-22, 17.1, .045, .045)]),
              [SILVER, BLUED, STEEL, GOLD, GOLD, STEEL, BLUED, SILVER])
        strip(piece, follow([(-.3, 3.2, 2.4, 2.16), (-3.1, 6.9, 1.85, 1.44),
                             (-7.6, 9.1, 1.17, .99), (-11.2, 11.3, .73, .73),
                             (-13.4, 14.3, .4, .41)]),
              [GOLD, STEEL, BLUED, SILVER, SILVER, BLUED, STEEL, GOLD])
        # Short, offset spur frames the inner cutout.
        strip(piece, follow([(.55, 6.65, 1.44, 1.48), (1.45, 10.42, 1.18, 1.06),
                             (1, 13.52, .84, .79), (-.35, 16, .54, .55),
                             (-4, 19.4, .038, .038)]),
              [SILVER, STEEL, BLUED, GOLD, GOLD, BLUED, STEEL, SILVER])

        # Fine brassy tracery frames the otherwise broad steel shoulders.
        for face in (-1, 1):
            trim = [(-.74, 2.1, .24, 2.49), (.32, 4.1, .57, 2.43), (.29, 6.3, .52, 2.01),
                    (-.09, 8.9, .36, 1.51), (-1.41, 10.87, .28, 1.2),
                    (-4.1, 12.56, .22, .99), (-8.4, 13.57, .032, .84)]
            strip(piece, [(GUARD+x*length, face*y, z*side*reach, w, .19)
                          for x, z, w, y in trim], [GOLD]*4, 4)

    # A tapered, armored ricasso with a chased ferrule.
    barrel(piece, [(-17, 1.34, 5.84), (-16.1, 1.52, 6.34), (-15.3, 1.56, 6.4),
                   (-14.75, 1.46, 6.3), (-11.5, 2.52, 6.62), (-9.9, 2.78, 6.17),
                   (-7.75, 2.64, 4.87), (-6.9, 2.19, 3.11), (-6.65, 2.06, 2.75)],
           [GOLD, GOLD, BLUED, STEEL, BLUED, BLUED, STEEL, GOLD], 12)
    for side in (1, -1):
        # Blade-side lance down the center of the ricasso.
        strip(piece, [(-8.2, side*1.88, 0, 2.61, .79), (-12.4, side*2.3, .15, 3.96, .96),
                      (-17.3, side*1.66, .52, 1.76, .74), (-23.5, side*1.03, .88, 1.0, .38),
                      (-31.6, side*.86, 1.11, .036, .038)],
              [GOLD, BLUED, STEEL, GOLD, GOLD, STEEL, BLUED, GOLD])


def hilt(piece):
    # A low-profile oval grip avoids a visibly circular gap in the hand.
    barrel(piece, [(-6.93, 1.87, 2.14), (-5.2, 1.57, 1.96),
                   (5.1, 1.52, 1.89), (15, 1.54, 1.89),
                   (24.9, 1.67, 1.98), (26.2, 1.77, 2.13)],
           [GRIP]*5, 16, wrap=True)
    for x in (-6.54, 24.8):
        barrel(piece, [(x-.23, 1.94, 2.33), (x, 2.05, 2.42),
                       (x+.65, 2.05, 2.42), (x+.85, 1.82, 2.18),
                       (x+1.15, 1.89, 2.24), (x+1.45, 1.62, 1.95)],
               [GOLD, STEEL, BLUED, GOLD, GOLD])
    # Turned center spacer between the hands.
    barrel(piece, [(8.92, 1.52, 1.88), (9.17, 1.66, 2.06),
                   (9.66, 1.66, 2.06), (9.91, 1.52, 1.88)],
           [STEEL, GOLD, STEEL])
    barrel(piece, [(25.68, 1.88, 2.33), (26.64, 2.15, 3.2), (27.42, 2.12, 3.33),
                   (28.12, 2.04, 3.22), (29.32, 2.12, 3.78),
                   (31.09, 1.94, 3.15), (32.23, 1.34, 2.15),
                   (35.57, .067, .098)], [STEEL, GOLD, BLUED, BLUED, STEEL, GOLD, STEEL])


def seal(piece, x, z, radius, inset, side):
    """Faceted violet cabochon set in an eight-pointed bezel."""
    shape = [(1, 0), (.32, .27), (0, .72), (-.32, .27),
             (-1, 0), (-.32, -.27), (0, -.72), (.32, -.27)]
    rings = []
    for r, y in [(1.04, -.17), (1, -.034), (.95, 0), (.81, .017),
                 (.69, -.037), (.52, .078), (.21, .134)]:
        rings.append([(x+dx*r*radius, side*(inset+y*radius), z+dz*r*radius) for dx, dz in shape])
    piece.loft(rings, [[m] for m in (BLUED, STEEL, GOLD, BLUED, AMETHYST, AMETHYST)], AMETHYST)


def ornament(piece):
    for side in (1, -1):
        seal(piece, -11.5, .03, 5.25, 3.25, side)
        seal(piece, 29.28, 0, 2.22, 2.29, side)


def scabbard(piece):
    """Tapered lacquer sheath and raised throat / chape. The opening clears the heel."""
    profile = [(0, 1), (.76, .91), (1, .62), (1, -.62), (.76, -.91), (0, -1)]
    ring = profile + [(-y, z) for y, z in profile[-2:0:-1]]
    sections = [(.034, 6.57, 1.72), (.07, 6.13, 1.64), (.12, 5.91, 1.61),
                (.19, 5.19, 1.52), (.32, 4.85, 1.44), (.45, 4.8, 1.39),
                (.55, 4.72, 1.34), (.65, 4.69, 1.32), (.75, 4.64, 1.29),
                (.82, 4.63, 1.25), (.89, 4.38, 1.25), (.93, 4.02, 1.17),
                (.96, 3.48, 1.1), (.982, 2.45, .96), (1, 1.02, .69), (1.01, .07, .07)]

    def girth(t):
        for (ta, a, b), (tb, c, d) in zip(sections, sections[1:]):
            if ta <= t <= tb:
                f = (t-ta)/(tb-ta)
                return a+(c-a)*f, b+(d-b)*f
        raise ValueError(t)

    def collar(t, delta):
        x, y, z = center(t)
        w, h = girth(t)
        return [(x, y+dy*(h+delta), z+dz*(w+delta)) for dy, dz in ring]

    bands = [GOLD, BLUED, ENAMEL, BLUED, GOLD]
    piece.loft([collar(t, 0) for t, _, _ in sections], bands+bands[::-1], BLUED)
    for start, end in [(.034, .069), (.153, .168), (.34, .352), (.84, .851), (.94, .996)]:
        pieces = [(0, .09), (.08, .23), (.19, .31), (.29, .2), (.74, .2), (.87, .32), (1, .08)]
        rings = [collar(start+(end-start)*a, b) for a, b in pieces]
        piece.loft(rings, [[m] for m in (GOLD, STEEL, GOLD, BLUED, GOLD, STEEL)], BLUED)

    for side in (1, -1):
        # Matched sweeps on both faces of the scabbard.
        for start, end in [(.069, .151), (.167, .334), (.352, .54), (.84, .702), (.94, .851)]:
            stations = []
            for f, width in [(0, .31), (.15, 1.29), (.43, .79), (.69, .4), (1, .04)]:
                t = start+(end-start)*f
                x, y, z = center(t)
                stations.append((x, y+side*girth(t)[1], z, width, .21 if f < 1 else .02))
            strip(piece, stations, [GOLD, STEEL, BLUED, GOLD, GOLD, BLUED, STEEL, GOLD])


def mount(sheathed):
    # Socket-space positions only. The stowed hilt sits above the shoulder.
    if not sheathed:
        return lambda v: Vector((v.x, -v.y, v.z))
    cap = Vector(center(1.01))
    pivot = Vector((-105.003407, -7.579988, 74.926066))
    target = Vector((57.95, -2.2, -29.85))
    rot = (Vector((35.57, 0, 0))-cap).rotation_difference(target-pivot)

    def stow(v):
        v = rot @ (v-cap) + pivot
        return Vector((v.x, -v.y, v.z))
    return stow


def armature():
    data = bpy.data.armatures.new('CalistaWeapon')
    rig = bpy.data.objects.new('Armature', data)
    bpy.context.scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    rig.select_set(True)
    bpy.ops.object.mode_set(mode='EDIT')
    bones = [
        ('calista_root', None, (0, 0, 0)),
        ('grip_end', 'calista_root', (14, 0, 0)),
        ('pommel', 'grip_end', (29.28, 0, 0)),
        ('guard', 'calista_root', (GUARD, 0, 0)),
        ('quillon_upper', 'guard', (-32.5, 0, 17.1)),
        ('quillon_lower', 'guard', (-27.88, 0, -14.706)),
        ('blade_heel', 'guard', (-17, 0, 0)),
        ('blade_tip', 'blade_heel', (TIP.x, -TIP.y, TIP.z))]
    for name, parent, head in bones:
        b = data.edit_bones.new(name)
        b.head = head
        b.tail = Vector(head) + Vector((0, 2, 0))
        if parent:
            b.parent = data.edit_bones[parent]
    bpy.ops.object.mode_set(mode='OBJECT')
    return rig


def geometry(part):
    piece = Piece()
    if part.startswith('longblade'):
        hilt(piece)
        swept_guard(piece)
        if part.endswith('_in'):
            scabbard(piece)
        else:
            blade(piece)
    else:
        ornament(piece)
    return piece


def export(rig, material):
    report = {}
    for part in NAMES:
        name = 'SK_Spellblade_' + part
        obj = geometry(part).make_mesh(name, rig, material, mount(part.endswith('_in')))
        bpy.ops.object.select_all(action='DESELECT')
        rig.select_set(True)
        obj.select_set(True)
        bpy.context.view_layer.objects.active = rig
        status = bpy.ops.export_scene.fbx(
            filepath=str(OUT / (name+'.fbx')), check_existing=False,
            use_selection=True, object_types={'ARMATURE', 'MESH'}, apply_unit_scale=True,
            apply_scale_options='FBX_SCALE_NONE', axis_forward='-Y', axis_up='Z',
            add_leaf_bones=False, use_armature_deform_only=False, armature_nodetype='NULL',
            primary_bone_axis='Y', secondary_bone_axis='X', bake_anim=False,
            path_mode='STRIP', use_mesh_modifiers=True, use_tspace=True, mesh_smooth_type='FACE')
        assert status == {'FINISHED'}, name
        vertices = np.array([tuple(v.co) for v in obj.data.vertices])
        report[name] = {'triangles': len(obj.data.polygons),
                        'vertices': len(obj.data.vertices),
                        'bounds': [vertices.min(axis=0).tolist(), vertices.max(axis=0).tolist()]}
        bpy.data.objects.remove(obj, do_unlink=True)
    return report


def preview(rig, material):
    """Render the exact original mesh sections, laid out in parallel for review."""
    scene = bpy.context.scene
    for part in NAMES:
        obj = geometry(part).make_mesh(part, rig, material, mount(False))
        obj.location.z = -28 if part.endswith('_in') else 28
    world = bpy.data.worlds.new('Studio')
    scene.world = world
    world.use_nodes = True
    nodes = world.node_tree.nodes
    links = world.node_tree.links
    sky = nodes.get('Background')
    sky.inputs[0].default_value = (.53, .58, .71, 1)
    sky.inputs[1].default_value = .58
    camera_ray = nodes.new('ShaderNodeLightPath')
    dark = nodes.new('ShaderNodeBackground')
    dark.inputs[0].default_value = (.014, .013, .026, 1)
    mix = nodes.new('ShaderNodeMixShader')
    links.new(camera_ray.outputs[0], mix.inputs[0])
    links.new(sky.outputs[0], mix.inputs[1])
    links.new(dark.outputs[0], mix.inputs[2])
    links.new(mix.outputs[0], nodes.get('World Output').inputs[0])

    def light(position, destination, energy, width, height, color):
        d = bpy.data.lights.new('Studio', 'AREA')
        d.shape = 'RECTANGLE'
        d.energy, d.size, d.size_y, d.color = energy, width, height, color
        lamp = bpy.data.objects.new(d.name, d)
        scene.collection.objects.link(lamp)
        lamp.location = position
        lamp.rotation_euler = (Vector(destination)-Vector(position)).to_track_quat('-Z', 'Y').to_euler()

    light((-20, 90, 105), (-40, 0, 0), 220000, 206, 26, (1, .85, .76))
    light((-112, 65, -68), (-92, 0, 10), 115000, 166, 45, (.58, .77, 1))
    light((42, -37, 51), (-14, 0, 30), 174000, 64, 15, (.64, .47, 1))
    light((21, 68, -29), (0, 0, 0), 39000, 36, 64, (.91, .75, .54))
    light((-64, 99, -15), (-32, 0, -4), 96000, 171, 8, (.92, .96, 1))
    camera = bpy.data.cameras.new('Blade')
    camera.type = 'ORTHO'
    scene.camera = bpy.data.objects.new('Camera', camera)
    scene.collection.objects.link(scene.camera)
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = 10
    scene.cycles.max_bounces = 4
    scene.cycles.use_denoising = True
    scene.render.threads_mode = 'FIXED'
    scene.render.threads = 6
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = 'PNG'

    def capture(suffix, w, h, center_point, normal, scale):
        scene.render.resolution_x, scene.render.resolution_y = w, h
        scene.camera.location = Vector(center_point) + Vector(normal)
        scene.camera.rotation_euler = (-Vector(normal)).to_track_quat('-Z', 'Y').to_euler()
        camera.ortho_scale = scale
        scene.render.filepath = str(SAVED / ('CalistaWeapon' + suffix + '.png'))
        bpy.ops.render.render(write_still=True)

    capture('Preview', 1860, 1030, (-59, 0, 3), (5, 150, 19), 210)
    capture('Grip', 1536, 864, (-6, 0, 28), (51, 118, 24), 84)


def main():
    if not bpy.app.background:
        raise RuntimeError('Use an isolated Blender background process.')
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.unit_settings.system = 'METRIC'
    scene.unit_settings.scale_length = .01
    OUT.mkdir(parents=True, exist_ok=True)
    SAVED.mkdir(exist_ok=True)
    forge()
    # Do not embed workstation-specific image paths in FBX. UE builds the
    # material from the two adjacent sheets and the exported slot name.
    rig = armature()
    result = export(rig, bpy.data.materials.new(MAT))
    LOG.write_text(json.dumps(result, indent=2), encoding='utf-8')
    if '--preview' in sys.argv:
        preview(rig, steel_material())


if __name__ == '__main__':
    try:
        main()
    except Exception:
        LOG.write_text(traceback.format_exc(), encoding='utf-8')
        raise
