"""Fit the existing line's renderers to one bounded height profile uploaded at activation."""
import json
import unreal as u

import ForwardSlashAssets as art
import SkillGlintAssets as detail

ROOT = detail.ROOT + "/GroundLine"
STAMP = "ProjectJ ground profile"
PROJECTION = """
if (Layout.x == 0.) return float4(0,0,0,1);
// A negative pitch denotes a centred 3x3 patch, in world XY. Heights
// are residuals relative to the tangent plane already used by Niagara.
if (Layout.x < 0.) {
    // Fade residual stones and stains together after the expanding impact.
    float elapsed = View.GameTime - Frame.z - Frame.w;
    float remaining = 1.-smoothstep(.48,1.18,elapsed);
    if (Layout.x == -1.) return float4(0,0,0,remaining);
    float2 uv = clamp((Absolute.xy-Frame.xy)/(-Layout.x)+1.,0.,2.);
    int2 cell = min(int2(uv),int2(1,1));
    int j = cell.x + 3*cell.y;
    float grid[9] = {Layout.w,NearHeights.x,NearHeights.y,NearHeights.z,NearHeights.w,
                     FarHeights.x,FarHeights.y,FarHeights.z,FarHeights.w};
    float4 dz = float4(grid[j],grid[j+1],grid[j+3],grid[j+4]);
    float4 valid = 1.-step(500.,abs(dz));
    float2 w = uv-cell;
    float4 weights = float4(1.-w.x,w.x,1.-w.x,w.x)*float4(1.-w.y,1.-w.y,w.y,w.y);
    float support = dot(weights,valid);
    return float4(0,0,dot(weights*valid,dz)/max(.001,support)-Layout.y,
                  remaining*smoothstep(.35,.78,support));
}
float along = dot(Absolute.xy - Frame.xy, Frame.zw);
float t = clamp(along,0.,Layout.y)/Layout.x;
float heights[9] = {0., NearHeights.x,NearHeights.y,NearHeights.z,NearHeights.w,
                    FarHeights.x,FarHeights.y,FarHeights.z,FarHeights.w};
int i = min((int)floor(t),7);
float height = lerp(heights[i],heights[i+1],saturate(t-i));
height += clamp(dot(Absolute.xy-Frame.xy,float2(-Frame.w,Frame.z)),-120.,120.)*Layout.z;
float alpha = (1.-smoothstep(Layout.y-3.,Layout.y+3.,along)) * smoothstep(-48.,-24.,along);
return float4(0,0,height-Layout.w,alpha);
"""
editor = art.editor
get, put = art.get, art.put


def fit_material(material):
    nodes = editor.get_material_expressions(material)
    old = next((n for n in nodes if isinstance(n,u.MaterialExpressionCustom) and get(n,"desc")==STAMP),None)
    if old:
        if get(old,"code").strip()!=PROJECTION.strip():
            put(old,"code",PROJECTION)
            assert not list(editor.recompile_material(material))
            art.save(material)
        return
    def node(cls,x,y):
        return editor.create_material_expression(material,cls,x,y)
    material.modify()
    shader = node(u.MaterialExpressionCustom,320,950)
    put(shader,"desc",STAMP)
    put(shader,"code",PROJECTION)
    put(shader,"output_type",u.CustomMaterialOutputType.CMOT_FLOAT4)
    sources = []
    for i,name in enumerate(("Frame","Layout","NearHeights","FarHeights")):
        vector = node(u.MaterialExpressionVectorParameter,-260,850+i*135)
        put(vector,"parameter_name","GroundLine"+name)
        put(vector,"use_custom_primitive_data",True)
        put(vector,"primitive_data_index",16+4*i)
        # The unnamed parameter output is RGB: append its alpha explicitly.
        rgba = node(u.MaterialExpressionAppendVector,0,850+i*135)
        assert editor.connect_material_expressions(vector,"",rgba,"A")
        assert editor.connect_material_expressions(vector,"A",rgba,"B")
        sources.append((name,rgba))
    position = node(u.MaterialExpressionWorldPosition,-200,650)
    put(position,"world_position_shader_offset",u.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    sources.append(("Absolute",position))
    slots=[]
    for name,_ in sources:
        slot=u.CustomInput()
        put(slot,"input_name",name)
        slots.append(slot)
    put(shader,"inputs",slots)
    for name,source in sources:
        assert editor.connect_material_expressions(source,"",shader,name)
    blend = get(material,"blend_mode")
    if blend == u.BlendMode.BLEND_OPAQUE:
        put(material,"blend_mode",u.BlendMode.BLEND_MASKED)
        blend = u.BlendMode.BLEND_MASKED
    opacity = u.MaterialProperty.MP_OPACITY_MASK if blend==u.BlendMode.BLEND_MASKED else u.MaterialProperty.MP_OPACITY
    for prop,is_height in ((u.MaterialProperty.MP_WORLD_POSITION_OFFSET,True),(opacity,False)):
        previous = editor.get_material_property_input_node(material,prop)
        pin = editor.get_material_property_input_node_output_name(material,prop) if previous else ""
        mask=node(u.MaterialExpressionComponentMask,560,900 if is_height else 1100)
        for channel in ("r","g","b","a"):
            put(mask,channel,(channel!="a") == is_height)
        assert editor.connect_material_expressions(shader,"",mask,"")
        out=mask
        if previous:
            out=node(u.MaterialExpressionAdd if is_height else u.MaterialExpressionMultiply,800,900 if is_height else 1100)
            assert editor.connect_material_expressions(previous,pin,out,"A")
            assert editor.connect_material_expressions(mask,"",out,"B")
        assert editor.connect_material_property(out,"",prop)
    errors=list(editor.recompile_material(material))
    assert not errors,(material,errors)
    art.save(material)


def variant(source):
    # Preserve the artist's instance overrides (in particular the stone textures).
    if source.get_path_name().startswith(ROOT+"/"):
        if isinstance(source,u.Material):
            fit_material(source)
        elif isinstance(source,u.MaterialInstanceConstant):
            variant(get(source,"parent"))
        return source
    if source.get_name()=="M_SkillDetail":
        fit_material(source)
        return source
    assert source.get_path_name().startswith("/Game/Free_Magic/Materials/"),source
    dest=ROOT+"/"+source.get_name()+"_GroundLine"
    result=(art.assets.load_asset(dest) if art.assets.does_asset_exist(dest)
            else art.assets.duplicate_asset(source.get_path_name().split(".")[0],dest))
    assert result
    if isinstance(result,u.MaterialInstanceConstant):
        parent=variant(get(source,"parent"))
        if get(result,"parent")!=parent:
            editor.set_material_instance_parent(result,parent)
            art.save(result)
    else:
        fit_material(result)
    return result


def install():
    for kind in ("Attack_Line","Area1","Area2","Attack1"):
        fit_system(kind)


def fit_system(kind):
    system=art.assets.load_asset(detail.system_path(kind))
    assert system
    renderers=[r for r in u.ObjectIterator(u.NiagaraRendererProperties)
               if r.get_outermost()==system.get_outermost() and get(r,"is_enabled")]
    assert len(renderers)>=5
    for renderer in renderers:
        if renderer.get_class().get_name()=="NiagaraSpriteRendererProperties":
            old=get(renderer,"material")
            replacement=variant(old)
            if replacement!=old:
                renderer.modify()
                put(renderer,"material",replacement)
        else:
            assert renderer.get_class().get_name()=="NiagaraMeshRendererProperties",renderer
            props=json.loads(u.ToolsetLibrary.get_object_properties(renderer,["bOverrideMaterials","OverrideMaterials"]))
            rows=props.get("OverrideMaterials",props.get("overrideMaterials",[]))
            if not rows:
                mesh,=get(renderer,"meshes")
                old=mesh.get_editor_property("mesh").get_material(0)
                assert old.get_name()=="M_SkillDetail", (renderer,props)
                fit_material(old)
                continue
            modified=False
            for row in rows:
                key=next(k for k in row if k.lower()=="explicitmat")
                path=row[key]["refPath"]
                old=u.load_asset(path)
                new=variant(old)
                if new!=old:
                    row[key]={"refPath":new.get_path_name()}
                    modified=True
            if modified:
                renderer.modify()
                assert u.ToolsetLibrary.set_object_properties(renderer,json.dumps(dict(OverrideMaterials=rows)))
    # Keep deformed shards visible when their original undeformed bounds are behind a ridge.
    bounds=dict(min=dict(x=-200,y=-320,z=-750),max=dict(x=760,y=320,z=900),isValid=True)
    if kind != "Attack_Line":
        bounds=dict(min=dict(x=-600,y=-600,z=-480),max=dict(x=600,y=600,z=900),isValid=True)
    assert u.ToolsetLibrary.set_object_properties(system,json.dumps(dict(bFixedBounds=True)))
    assert u.ToolsetLibrary.set_object_properties(system,json.dumps(dict(FixedBounds=bounds)))
    assert art.assets.save_loaded_asset(system,True)
