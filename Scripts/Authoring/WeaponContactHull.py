"""Small, skin-specific support set for hand-held weapons. No render data needed in game."""
from math import isfinite, dist, sqrt, sin, cos, pi


def support_hull(vertices, grip, capacity=24, tolerance=.2):
    """Greedily bound plane support error over a deterministic set of directions."""
    points = sorted(set(vertices))
    if len(points) < 2 or not all(isfinite(x) for v in points+[grip] for x in v):
        raise ValueError('Missing or invalid weapon geometry')
    tip = max(points, key=lambda v: dist(v, grip))
    if dist(tip, grip) < 10:
        raise ValueError('No usable blade axis')
    hull = [tip]
    directions = [(i, j, k) for i in (-1, 0, 1) for j in (-1, 0, 1) for k in (-1, 0, 1)
                  if i*i+j*j+k*k == 1]
    for i in range(256):
        z = (i+.5)/128-1
        phi = i*pi*(3-sqrt(5))
        r = sqrt(1-z*z)
        directions.append((r*cos(phi), r*sin(phi), z))
    planes = []
    for x,y,z in directions:
        d, point = max((a*x+b*y+c*z, (a,b,c)) for a,b,c in points)
        planes.append((x,y,z,d,point))
    while True:
        error, point = max((d-max(a*x+b*y+c*z for a,b,c in hull), v) for x,y,z,d,v in planes)
        if error <= tolerance:
            break
        if len(hull) >= capacity:
            if error > 1.:
                raise ValueError(f'Insufficient support samples, {error:.2f} cm error')
            break
        hull.append(point)
    return hull


def bake_profile(profile, mesh):
    import unreal as u
    def function(name):
        return next(getattr(getattr(u, k), name) for k in dir(u)
                    if k.startswith('GeometryScript') and hasattr(getattr(u, k), name))
    dyn = u.DynamicMesh()
    function('copy_mesh_from_static_mesh')(mesh, dyn, u.GeometryScriptCopyMeshFromAssetOptions(),
                                           u.GeometryScriptMeshReadLOD())
    _, vector_list, _ = function('get_all_vertex_positions')(dyn, False)
    vertices = [v.to_tuple() for v in function('convert_vector_list_to_array')(vector_list)]
    grip_name = profile.get_editor_property('motion_presentation').get_editor_property('primary_grip_socket_name')
    grip = mesh.find_socket(grip_name).get_editor_property('relative_location').to_tuple()
    samples = support_hull(vertices, grip)
    profile.set_editor_property('contact_mesh', mesh)
    profile.set_editor_property('contact_hull', [u.Vector(*v) for v in samples])
    u.log(f'Blade support: {mesh.get_name()} {len(vertices)} vertices -> {len(samples)} samples')
