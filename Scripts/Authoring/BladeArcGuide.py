"""Reduce drawn-socket samples to a short, smooth stroke per contact window.
Coordinates are in the character pose source (Y forward, Z up), centimeters.
"""
from bisect import bisect_right
import math


def delta(a,b):
    return [x-y for x,y in zip(a,b)]


def unit(v):
    length=math.hypot(*v)
    assert length>1.e-5
    return [x/length for x in v]


def cross(a,b):
    return [a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]]


def interpolate(rows, positions, value):
    """Cubic Hermite interpolation with distance-weighted endpoint tangents."""
    i=max(0,min(len(rows)-2,bisect_right(positions,value)-1))
    prev=max(0,i-1)
    nxt=min(i+2,len(rows)-1)
    step=positions[i+1]-positions[i]
    t=max(0,min(1,(value-positions[i])/step))
    result=[]
    for a,b,c,d in zip(rows[prev],rows[i],rows[i+1],rows[nxt]):
        incoming=(c-a)*step/(positions[i+1]-positions[prev])
        outgoing=(d-b)*step/(positions[nxt]-positions[i])
        result.append(b+(c-b)*t*t*(3-2*t)+t*(1-t)*((1-t)*incoming-t*outgoing))
    return result


# Artist-selected portions of overheads, whirls and ground rebounds. Only
# the visible stroke is clipped. Damage windows remain independently authored.
portions = {
    ("Finisher", 0): (1.92,2.003), ("DownCut",0): (.17,.31),
    ("Flurry_1",0): (.248,.36), ("Flurry_2",1): (.638,.707),
    ("Q1",0): (1.238,1.30), ("Q2",0): (1.175,1.20),
    ("RMB1",0): (.84,.966),  # Rising cut, before the blend pulls the blade back.
    ("T",0): (1.809,1.831), ("LMBRMB",0): (1.232,1.268),
}


def contact_guide(keys, length, start, end):
    """Use one final, baked melee window in mesh space, in montage order.

    The gameplay keys already contain the transformed offset's unit vector.
    The hand anchor is reconstructed from it, not from another character's
    pose or a second sample clock. Foot, elbow and magic contacts have no
    blade axis and must never silently turn into cuts.
    """
    if not math.isfinite(length) or length <= 0 or not end > start or len(keys) < 3:
        raise ValueError('Expected a blade with a non-empty contact interval')
    if abs(keys[0][0]-start) > 1.e-4 or abs(keys[-1][0]-end) > 1.e-4:
        raise ValueError('Contact window and trajectory endpoints disagree')
    samples = []
    for t, tip, axis in keys:
        if (len(tip)!=3 or len(axis)!=3 or not all(map(math.isfinite, (t,*tip,*axis)))
                or abs(math.hypot(*axis)-1.) > .001 or (samples and t <= samples[-1][0])):
            raise ValueError(f'Invalid blade key at {t}')
        samples.append((t, tip, [p-length*d for p,d in zip(tip,axis)]))
    return extract(samples, start, end-start, None, None)


def extract(samples, start, duration, name, window):
    rows=[]
    distances=[]
    low,high=portions.get((name,window),(start-.015,start+duration+.015))
    for t,tip,grip in samples:
        if not low<=t<=high or tip[2]<-8:
            continue
        length=math.dist(tip,rows[-1][1:4]) if rows else 0.
        if rows and (length<.25 or t<=rows[-1][0]):
            continue
        distances.append((distances[-1] if rows else 0)+length)
        rows.append([t,*tip,*grip])
    if len(rows)<3 or distances[-1] <= 65:
        raise ValueError(("Insufficient drawn swing",name,start,len(rows)))

    # Reject the windup and recovery of spins and long holds. Prefer the
    # forward crossing among fast sections of the authored window.
    def score(i):
        lo=max(0,i-2)
        hi=min(len(rows)-1,i+2)
        speed=(distances[hi]-distances[lo])/(rows[hi][0]-rows[lo][0])
        return rows[i][2]+min(85,speed*.025)
    peak=max(range(len(rows)),key=score)
    span=min(265.,distances[-1]*.92)
    begin=max(0,min(distances[peak]-span*.5,distances[-1]-span))
    knots=[interpolate(rows,distances,begin+span*i/10) for i in range(11)]
    length=math.dist(rows[peak][1:4],rows[peak][4:])
    # Chords across very fast cuts shorten a rigid blade. Restore the
    # measured grip-to-tip distance throughout the interpolated arc.
    for row in knots:
        axis=unit(delta(row[1:4],row[4:]))
        row[1:4]=[p+d*length for p,d in zip(row[4:],axis)]
    middle=knots[5]
    # The shader reaches half reveal roughly 35 ms after activation.
    onset=max(start,min(middle[0]-.035,start+duration-.005))
    result = dict(window=[round(start,5),round(duration,5)],onset=round(onset,5),
                  length=round(length,2),
                  points=[[round(v,2) for v in row[1:]] for row in knots])
    if name is None:
        result['crossing'] = round(middle[0], 5)
    return result


def frame(guide, along):
    points=guide["points"]
    coords=range(len(points))
    s=along*(len(points)-1)
    row=interpolate(points,coords,s)
    radial=unit(delta(row[:3],row[3:]))
    before=interpolate(points,coords,s-.05)
    after=interpolate(points,coords,s+.05)
    normal=unit(cross(radial,unit(delta(after[:3],before[:3]))))
    return delta(row[:3],points[len(points)//2][3:]), radial, normal


def crescent_vertices(guide, width, scale, clearance, sections=36, bands=1, *, breadth=1.):
    """Form tapered crescents in one pose-space frame (centimeters)."""
    middle, blade, _ = frame(guide, .5)
    tangent = unit(delta(frame(guide, .65)[0], frame(guide, .35)[0]))
    projected = sum(a*b for a, b in zip(blade, tangent))
    outward = unit([a-projected*t for a, t in zip(blade, tangent)])
    normal = unit(cross(tangent, outward))
    if normal[2] < 0.:
        normal = [-d for d in normal]
    points = guide["points"]
    span = sum(math.dist(a[:3], b[:3]) for a, b in zip(points, points[1:]))
    chord = min(380., max(190., span * scale * .62))*breadth
    sagitta = chord * .17 / math.sqrt(breadth)
    origin = [p + clearance*d for p, d in zip(middle, blade)]
    pivot_height = points[len(points)//2][5]
    band_width = width if bands == 1 else width * .68
    # Tilt the face continuously across its width so it stays legible above it.
    face_lift = min(15. if bands == 1 else 8., band_width * .34)

    if bands > 1:
        # Perpendicular to the swing chord and roughly in the third-person
        # viewing plane. A depth-only offset can project to the same line.
        separation = unit(cross((0., -.84, .54), tangent))
        if separation[2] < 0.:
            separation = [-d for d in separation]
        # In steep diagonal cuts a sheet parallel to the viewing ray reads as
        # a hairline. Tip its face across the projected chord in the authored
        # frame; the released slash never billboards or follows the camera.
        alignment = sum(a*b for a,b in zip(outward,separation))
        face_across = [d * (1. if alignment >= 0. else -1.) for d in separation]
        if abs(alignment) < .64:
            outward = unit([o + (.85-abs(alignment))*d for o,d in zip(outward,face_across)])
        face_lift *= 1. if sum(a*b for a,b in zip(normal,face_across)) >= 0. else -1.
        origin[1] += 9.
        step = max(54., band_width*1.82)
        if bands == 3:
            band_layout = ((-step, .83), (0., 1.), (step, .84))
        elif bands == 2:
            band_layout = ((-.42*step, 1.), (.45*step, .77))
        elif bands == 4:
            band_layout = ((-.92*step, .68), (-.29*step, 1.), (.42*step, .84), (1.12*step, .66))
        else:
            raise ValueError(f"Unsupported stroke count {bands}")
    else:
        separation = (0., 0., 0.)
        band_layout = ((0., 1.),)
    assert len(band_layout) == bands

    # Keep the visible belly in front of the torso. Apply one common lift to
    # the fan before trimming the tips, so lower strands cannot pile up at the floor.
    pivot_forward = points[len(points)//2][4]
    origin[1] = max(origin[1], (146. if bands > 1 else 132.) - pivot_forward)
    outer_edge_z = min(0., outward[2]*band_width + normal[2]*face_lift)
    lowest_mid = pivot_height + origin[2] + min(off*separation[2] for off,_ in band_layout) + outer_edge_z
    origin[2] += max(0., 66. - lowest_mid)
    margin = 18. - outer_edge_z
    for offset, length_scale in band_layout:
        center = [p + offset*d for p,d in zip(origin, separation)]

        def inner(q):
            return [p + along*(q*chord*.5*length_scale) - out*(sagitta*q*q*length_scale)
                    for p, along, out in zip(center, tangent, outward)]

        def extent(sign):
            for index in range(1, 65):
                q = sign*index/64.
                if inner(q)[2] + pivot_height < margin:
                    return (index-1)/64.
            return 1.

        left, right = extent(-1), extent(1)
        assert left + right >= .5, (left, right)
        for index in range(sections+1):
            u = index/sections
            t = 2*u-1
            base = inner(t*(left if t < 0 else right))
            taper = max(.001, (1-t*t)**.82)
            for v in (0., .54, 1.):
                point = [p + direction*taper*v*band_width + taper*v*n*face_lift
                         for p, direction, n in zip(base, outward, normal)]
                yield u, v, point


def rim(strokes, start, sections, along):
    at = min(sections, max(0, round(sections*along)))
    edge = start + 3*at + 2
    point = strokes[edge][2]
    across = unit(delta(point, strokes[edge-2][2]))
    chord = delta(strokes[start+3*sections][2], strokes[start][2])
    projected = sum(a*b for a,b in zip(chord, across))
    tangent = unit([a-projected*d for a,d in zip(chord, across)])
    return point, tangent, across


def detail_cards(strokes, pivot_height, sections, bands, progressive=False):
    # Glassy glints ride the rim. Tiny flakes follow the same direction and
    # trail off it with ordered delays instead of scattered star sprites.
    standard = ((.22,16.,8.,2.,0), (.81,25.,11.,1.,0),
                (.29,12.,3.,11.,1), (.46,15.,4.,18.,1),
                (.59,9.,2.5,25.,1), (.72,15.,3.,13.,1), (.90,10.,2.5,19.,1))
    quiet = (((.78,14.,6.,1.,0),), ((.24,17.,7.,1.,0), (.85,18.,8.,1.,0)),
             ((.69,13.,6.,1.,0),))
    for band in range(bands):
        start = band * 3 * (sections+1)
        cards = quiet[min(band, 2)] if bands > 1 else standard
        for along, length, height, gap, is_flake in cards:
            point, tangent, outward = rim(strokes, start, sections, along)
            # Mostly upright cards at each small highlight retain readability
            # through common camera pitches, with their long axis on the cut.
            normal = unit(cross(tangent, outward))
            up = unit([.50*out + .866*n for out,n in zip(outward, normal)])
            center = [p + gap*out + 2.*n for p,out,n in zip(point, outward, normal)]
            vertical_extent = (length*abs(tangent[2]) + height*abs(up[2]))*.5
            center[2] = max(center[2], 5.+vertical_extent-pivot_height)
            phase = round(along*7)
            style = 5 if is_flake else (2 if bands > 1 else int(progressive))
            tile = 2 + style*8 + phase
            yield [(tile + .875*u, v,
                    [p + length*(u-.5)*a + height*(v-.5)*b
                     for p, a, b in zip(center, tangent, up)])
                   for u, v in ((0.,0.),(1.,0.),(0.,1.),(1.,1.))]


def smoke_strip(strokes, pivot_height, sections, bands):
    band = 1 if bands >= 3 else 0
    start = band * 3 * (sections+1)
    for index in range(sections+1):
        along = index/sections
        t = 2.*along-1.
        point, tangent, outward = rim(strokes, start, sections, along)
        # Lift the vapor on one side of the blade plane so it clears the
        # surface without a second broad sheet over the whole cut.
        normal = unit(cross(tangent,outward))
        if normal[2] < 0.:
            normal = [-n for n in normal]
        taper = max(.01, 1.-t*t)**.66
        width = (25. if bands > 1 else 60.) * taper
        for v in (0., 1.):
            # Start inside the colored rim. Only the outer wisps lift clear of the plane.
            edge = [p + (v-.23)*width*o + (1.+v*.29*width)*n
                    for p,o,n in zip(point,outward,normal)]
            edge[2] = max(edge[2], 5.-pivot_height)
            yield 26.+.875*along, v, edge
