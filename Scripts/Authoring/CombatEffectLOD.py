"""Offline LOD policy for combat bursts. Keep the full source and all material IDs intact."""
import hashlib
import json
import math
import struct

STAMP='ProjectJ.CombatLOD.v1'

def source_radius(vertices):
    """Use the imported LOD0 bounds even after the editor loads other LODs.

    ForwardSlashAssets.mesh_source writes float metres. Interchange converts
    those to float centimetres before the mesh builds its double bounds.
    """
    xyz = struct.Struct('<fff')
    def position(p):
        metres = xyz.unpack(xyz.pack(*(x*.01 for x in p)))
        return xyz.unpack(xyz.pack(*(x*100. for x in metres)))

    points = [position(p) for _, _, p in vertices]
    cx, cy, cz = [(min(axis)+max(axis))*.5 for axis in zip(*points)]
    # Keep UE's XYZ addition order. The exact screen sizes enter the bake stamp.
    return math.sqrt(max((x-cx)**2 + (y-cy)**2 + (z-cz)**2 for x,y,z in points))


def screens(radius,padding=0.):
    # UE pads the sphere by the diagonal of the material displacement box.
    # Keep the complete effect at normal melee range, including long strokes.
    span=1.778*(radius+math.sqrt(3.)*padding)
    near=max(1500.,min(2450.,radius*1.58))
    mid=max(2650.,near*1.48)
    return (max(2.,span/near+.2),span/near,span/mid)

def strips(vertices,indices,lod):
    """Sample entire rows on an authored sweep, keeping UV seams and endpoints.
    Each continuous strip has 37 three-vertex or two-vertex rows. Small quads
    are independent glints. Unknown topology must get its own recipe."""
    if lod not in (1,2) or len(indices)%3:raise ValueError('Invalid combat strip level or index count')
    v,f=[],[]
    i=j=card=0
    while i<len(vertices):
        lo=i
        # Consecutive faces for a strip share an index across each boundary.
        end=i
        while j<len(indices):
            tri=[x for x, in indices[j:j+3]]
            if min(tri)<lo or max(tri)>=len(vertices):raise ValueError(('Invalid strip index',tri))
            if min(tri)>=end and end>lo:break
            end=max(end,max(tri)+1)
            j+=3
        n=end-lo
        if n not in (4,74,111):raise ValueError(('Unknown stroke layout',lo,n))
        tile=int(vertices[lo][0])
        i=end
        if n==4:
            card+=1
            if card%(3 if lod==1 else 9):continue
            start=len(v)
            v.extend(vertices[lo:end])
            f.extend((start+x-lo,) for x, in indices[j-6:j])
            continue
        if n==74 and lod==2 and tile in (26,60,61):continue
        stride=n//37
        hop=2 if lod==1 else 4
        for row in range(0,37,hop):
            start=len(v)
            v.extend(vertices[lo+row*stride:lo+(row+1)*stride])
            if row:
                for k in range(stride-1):
                    a=start-stride+k
                    f.extend((x,) for x in (a,a+1,a+stride,a+stride,a+1,a+stride+1))
    assert j==len(indices) and 0<len(f)<len(indices)
    return v,f

def bake(mesh,levels,sizes,*,verify=False):
    import unreal as u
    import ForwardSlashAssets as arc
    assert len(levels)+1==len(sizes) and all(a>b>0 for a,b in zip(sizes,sizes[1:]))
    digest=hashlib.sha256(repr(sizes).encode())
    sources=[]
    for i,(v,f) in enumerate(levels,1):
        assert len(f)%3==0 and len(v)<65535
        path,doc,data=arc.mesh_source(mesh.get_name()+'Detail'+str(i),v,f)
        digest.update(data)
        sources.append((path,doc,len(f)//3))
    stamp=digest.hexdigest()
    same=(mesh.get_num_lods()==len(sizes) and not mesh.is_lod_screen_size_auto_computed()
        and arc.assets.get_metadata_tag(mesh,STAMP)==stamp and all(
            mesh.get_num_triangles(i)==n and mesh.get_num_sections(i)==1
            for i,(_,_,n) in enumerate(sources,1)))
    if same:return False
    if verify:
        raise ValueError(f"Missing or stale combat LODs: {mesh.get_name()}")
    ed=u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    assert ed,'Use -ExecutePythonScript in a full editor to author custom LODs'
    assert mesh.get_num_sections(0)==1 and mesh.get_material(0)
    mesh.modify()
    for i,(path,doc,n) in enumerate(sources,1):
        path.parent.mkdir(exist_ok=True)
        path.write_text(json.dumps(doc))
        result=ed.import_lod(mesh,i,str(path.resolve()))
        assert result==i and mesh.get_num_triangles(i)==n,(mesh,i,n,result,mesh.get_num_triangles(i))
        assert mesh.get_num_sections(i)==1 and ed.get_lod_material_slot(mesh,i,0)==0
    applied=ed.set_lod_screen_sizes(mesh,list(sizes))
    assert applied and mesh.get_num_lods()==len(sizes) and ed.get_number_materials(mesh)==1
    arc.assets.set_metadata_tag(mesh,STAMP,stamp)
    if arc.assets.get_metadata_tag(mesh,'ProjectJHeaveLODs'):
        arc.assets.remove_metadata_tag(mesh,'ProjectJHeaveLODs')
    arc.save(mesh)
    return True

def bake_arc(mesh,v,f):
    if mesh.get_num_triangles(0)<300:return False
    sizes=screens(mesh.get_bounds().sphere_radius)
    return bake(mesh,[strips(v,f,i) for i in (1,2)],sizes)
