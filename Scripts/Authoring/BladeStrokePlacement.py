"""Rigid placement of an existing brush in the contact frame, at authoring time.

Both guides live in mesh space. The signed travel on the brush's UV axis
matters: reversing it makes the flash run against the edge. Do not deform
the brush, mirror the texture or turn its secondary glints into contacts.
"""
import math
from bisect import bisect_right
from BladeArcGuide import cross, delta, frame, unit


def same_rotation(q, other):
    # UE text export rounds each component to six decimals. A raw dot
    # product assumes unit inputs and is unstable close to identity here.
    return min(math.dist(q,other),math.dist(q,[-x for x in other])) <= 2.e-6


def _basis(guide):
    tangent = unit(delta(frame(guide, .65)[0], frame(guide, .35)[0]))
    radial = frame(guide, .5)[1]
    normal = cross(tangent, radial)
    if math.hypot(*normal) < .10:
        raise ValueError('Thrust has no reliable cutting plane')
    normal = unit(normal)
    return tangent, cross(normal, tangent), normal


def _dot(a,b):
    return sum(x*y for x,y in zip(a,b))


def _rotate(axes, p):
    return [sum(x*y for x,y in zip(p, row)) for row in zip(*axes)]


def stroke_capsules(strip, sections):
    """The authored reach and width of one damage band, before decoration."""
    if len(strip) != 3*(sections+1) or sections%4:
        raise ValueError('A strike needs four equal sections')
    stride = sections//4
    for i in range(0,sections,stride):
        start, end = (strip[3*j+1][2] for j in (i,i+stride))
        line = delta(end,start)
        length2 = _dot(line,line)
        if length2 <= .001:
            raise ValueError('Degenerate damage band')
        def distance(point):
            d = delta(point,start)
            t = min(1.,max(0.,_dot(d,line)/length2))
            return math.dist(d,[t*x for x in line])
        radius = max(distance(p) for _,_,p in strip[3*i:3*(i+stride+1)]) + 3.
        yield start, end, max(8.,radius)


def fit_core(reference, visible, bands, sections, tip):
    """Place the same four capsule budgets per band along the released rim.

    A wide painted arc can be clipped on one side or pitched into a plunge.
    Keep contact around the sword on that arc. Neither oversizing the paint
    nor adding a spray of sparks can extend the damaging length or radius.
    """
    stride = (sections+1)*3
    if not 1 <= bands <= 4 or len(reference)!=stride*bands or len(visible)!=stride*bands:
        raise ValueError('Unexpected blade bands')
    for offset in range(0,len(visible),stride):
        core = list(stroke_capsules(reference[offset:offset+stride],sections))
        rim = [v for _,_,v in visible[offset+1:offset+stride:3]]
        along = [0.]
        for a,b in zip(rim,rim[1:]):
            step = math.dist(a,b)
            if not step > 1.e-5:
                raise ValueError('Invalid cutting strip')
            along.append(along[-1]+step)
        def sample(distance):
            i = max(0,min(sections-1,bisect_right(along,distance)-1))
            t = min(1.,max(0.,(distance-along[i])/(along[i+1]-along[i])))
            return [a+t*(b-a) for a,b in zip(rim[i],rim[i+1])]
        length = sum(math.dist(a,b) for a,b,_ in core)
        scale = min(1.,along[-1]/length)
        mid = along[min(range(len(rim)),key=lambda i:math.dist(tip,rim[i]))]
        begin = max(0.,min(along[-1]-scale*length,mid-.5*scale*length))
        for a,b,radius in core:
            end = begin + scale*math.dist(a,b)
            yield sample(begin), sample(end), radius
            begin = end


def _face_roll(axes, tangent, vertices, bands, sections):
    """Avoid an edge-on sheet or merged bands without changing travel.

    Roll the existing geometry *around* the measured cut. This is one
    offline choice for all viewpoints. Never face the live camera.
    """
    rows = [[_rotate(axes,vertices[3*(i*(sections+1)+sections//2)+j][2])
             for j in (0,2)] for i in range(bands)]
    width = math.dist(*rows[0])
    sides = []
    for pitch in (18.,34.,58.):
        a = math.radians(pitch)
        projection = cross(tangent,(0.,-math.cos(a),math.sin(a)))
        if math.hypot(*projection) > .1:
            sides.append(unit(projection))

    def roll(vector, radians):
        c,s = math.cos(radians), math.sin(radians)
        axial = _dot(vector,tangent)*(1.-c)
        return [c*p+s*q+axial*r for p,q,r in zip(vector,cross(tangent,vector),tangent)]

    def loss(degrees):
        cost = 0.
        for side in sides:
            normal = roll(side,-math.radians(degrees))
            spans = sorted(sorted(_dot(normal,p) for p in row) for row in rows)
            # A quarter of the bright edge must survive projection. On a
            # multi-cut the negative space matters more than extra width.
            for a,b in spans:
                cost += max(0.,.29-(b-a)/width)**2
            for (_,end),(begin,_) in zip(spans,spans[1:]):
                cost += 5.*max(0.,(15.-(begin-end))/width)**2
        return cost + (degrees/180.)**2

    if loss(0.)==0.:
        return axes
    angle = min(range(-45,46,3),key=loss)
    return [roll(axis,math.radians(angle)) for axis in axes]


def placement(brush, contact, vertices, bands, sections=36):
    """Match the forward cutting pass, letting a steep stroke meet the ground.

    A tall arc rotated around the grip alone would bury one end. Find the
    lowest legal placement of the entire blade fan and move the registration
    point *along* the inner edge if needed. Never uniformly lift a diagonal
    away from the sword. Keep the existing forward stand-off and full span.
    """
    source = _basis(brush)
    target = _basis(contact)
    # Matrix columns of target * transpose(source), UE X/right, Y/forward.
    axes = [_rotate(target, row) for row in zip(*source)]
    if len(vertices) != bands*(sections+1)*3:
        raise ValueError('Expected only the cutting strips, without spark or haze geometry')
    old_pivot = brush['points'][len(brush['points'])//2][3:]
    tip = contact['points'][len(contact['points'])//2][:3]
    middle = (bands-1)//2
    offset = 3*middle*(sections+1)
    center = offset + 3*(sections//2)
    original = [p + a for p,a in zip(vertices[center][2], old_pivot)]
    angle = math.degrees(math.acos(max(-1.,min(1.,_dot(source[0],target[0])))))
    # A small directional variation already reads as the same stroke.
    # Leave both the asset and its authored placement alone in that case.
    if angle <= 12. and math.dist(original, tip) <= 65.:
        return old_pivot, [(1.,0.,0.),(0.,1.,0.),(0.,0.,1.)], angle

    axes = _face_roll(axes,target[0],vertices,bands,sections)
    points = [_rotate(axes, p) for _,_,p in vertices]
    tip = list(tip)
    tip[1] += 32.
    floor = 14. - min(p[2] for p in points)
    anchor = points[center]
    if tip[2]-anchor[2] < floor:
        # Sample the same primary band as the original. Prefer its belly
        # over a paper-thin endpoint and do not pull an edge behind the body.
        def cost(i):
            z_error = max(0., points[i][2]+floor-tip[2])
            return z_error**2 + .035 * math.dist(points[i],anchor)**2
        usable = range(offset+3,offset+3*sections,3)
        anchor = points[min(usable,key=cost)]
    position = delta(tip, anchor)
    position[2] = max(position[2], floor)
    position[1] = max(position[1], 132.-points[center][1])
    return position, axes, angle
