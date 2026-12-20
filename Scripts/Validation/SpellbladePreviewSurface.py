"""Transient PIE floors. No assets or level edits are saved."""
import unreal as u

def test_ground(path,normal,spacing):
    e=u.MaterialEditingLibrary
    mat=u.new_object(u.Material)
    def node(cls,y):return e.create_material_expression(mat,cls,0,y)
    pos=node(u.MaterialExpressionWorldPosition,0)
    mask=node(u.MaterialExpressionComponentMask,150)
    for k in 'rgba':mask.set_editor_property(k,k in 'rg')
    assert e.connect_material_expressions(pos,'',mask,'')
    scale=node(u.MaterialExpressionDivide,290)
    scale.set_editor_property('const_b',spacing)
    assert e.connect_material_expressions(mask,'',scale,'A')
    for offset,(name,kind) in enumerate(((path,u.MaterialProperty.MP_BASE_COLOR),(normal,u.MaterialProperty.MP_NORMAL))):
        tex=node(u.MaterialExpressionTextureSample,500+offset*120)
        asset=u.load_asset('/Game/Map_Resource/main_1/Textures/'+name)
        tex.set_editor_property('texture',asset)
        kindname='SAMPLERTYPE_'+('VIRTUAL' if asset.get_editor_property('virtual_texture_streaming') else '')+('NORMAL' if offset else 'COLOR')
        tex.set_editor_property('sampler_type',getattr(u.MaterialSamplerType,next(k for k in dir(u.MaterialSamplerType) if k.replace('_','')==kindname.replace('_',''))))
        assert e.connect_material_expressions(scale,'',tex,'UVs')
        assert e.connect_material_property(tex,'',kind)
    errors=list(e.recompile_material(mat))
    assert not errors,errors
    return mat

def make_surfaces():
    terrain={}
    for label,a,n,size in [('Stone','T_PavingStones142_2K-PNG_Color','T_PavingStones142_2K-PNG_NormalDX',510.),
                           ('Dirt','T_Mud_D','T_Mud_N',535.),('Grass','T_MossyGround_A','T_MossyGround_N',398.)]:
        terrain[label]=test_ground(a,n,size)
    return terrain
