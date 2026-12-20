"""Project-owned, single-mesh melee accents. No runtime mesh generation."""
import base64
import json
import hashlib
import struct
from pathlib import Path

import unreal as u

from BladeArcGuide import crescent_vertices, detail_cards, smoke_strip

folder = "/Game/Effects/ProjectJ/Combat/Shared/ForwardSlash"
work = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir())) / "ForwardSlash"
assets = u.EditorAssetLibrary
editor = u.MaterialEditingLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
STROKE_SCALE = 2.42
STROKE_SECTIONS = 36
FORWARD_OFFSET_CM = 24.0
EXTRA_HOLD = .20
MASKS = "/Game/SlashTrail_SoftTofu/Resource/Texture/"
SPARK_TEXTURE = MASKS + "T_Spark_M"
PLUME_TEXTURE = MASKS + "T_Cloud_Blur_M"
HAZE_TEXTURE = MASKS + "T_CloudTiled_03_M"
LEGACY_SPARK = "/Game/Free_Magic/Textures/T_Free_Magic_Star"
LEGACY_SMOKE = "/Game/Free_Magic/Textures/T_Free_Magic_Smoke"

# Width, lifetime and violet rim.
styles = {
    "Dawn": (14, .31, (.41, .025, .88)),
    "Moon": (11, .33, (.53, .079, 1.1)),
    "Sun": (18, .39, (.55, .035, 1.1)),
    "Ember": (16, .36, (.78, .035, 1.25)),
}


def get(obj,key):
    return obj.get_editor_property(key)


def put(obj,key,value):
    obj.set_editor_property(key,value)


def save(obj):
    assert assets.save_loaded_asset(obj,False), obj


def existing(name, target_folder=folder):
    path = target_folder+"/"+name
    return assets.load_asset(path) if assets.does_asset_exist(path) else None


def imported(source, target_folder, replace=False):
    task = u.AssetImportTask()
    for k,v in dict(filename=str(source),destination_name=source.stem,destination_path=target_folder,
                    automated=True,replace_existing=replace,save=False).items():
        put(task,k,v)
    pipeline=u.InterchangeGenericAssetsPipeline()
    put(pipeline,'scene_name_sub_folder',False)
    put(pipeline,'asset_type_sub_folders',False)
    # Preserve UV-coded faces and custom LODs from the first build.
    put(get(pipeline,'mesh_pipeline'),'build_nanite',False)
    stack=u.InterchangePipelineStackOverride()
    stack.add_pipeline(pipeline)
    put(task,'options',stack)
    tools.import_asset_tasks([task])
    obj, = task.get_objects()
    assert obj.get_name() == source.stem, obj
    return obj


def duration(shape):
    return round(styles[shape][1]+EXTRA_HOLD,3)


def cutting_strips(shape, guide, bands, *, breadth=1.):
    """Only the primary bands. Keep authoring, calibration and screen probes identical."""
    width = styles[shape][0] * STROKE_SCALE * breadth
    return list(crescent_vertices(guide, width, STROKE_SCALE, 8.+FORWARD_OFFSET_CM,
                                  STROKE_SECTIONS, bands, breadth=breadth))


def geometry(name, shape, guide, palette, bands=1, progressive=False, *,
             ornament=None, material_override=None, destination=folder, breadth=1.):
    indices = []
    section_count = STROKE_SECTIONS
    vertices = cutting_strips(shape, guide, bands, breadth=breadth)
    for band in range(bands):
        start = 3 * (section_count + 1) * band
        for index in range(section_count):
            for left in (start+3*index, start+3*index+1):
                indices.extend((vertex,) for vertex in (left, left+1, left+3, left+3, left+1, left+4))
    pivot_height = guide["points"][len(guide["points"])//2][5]
    for card in detail_cards(vertices, pivot_height, section_count, bands, progressive):
        start = len(vertices)
        vertices.extend(card)
        indices.extend((start + i,) for i in (0,1,2,2,1,3))
    start = len(vertices)
    vertices.extend(smoke_strip(vertices, pivot_height, section_count, bands))
    for index in range(section_count):
        left = start+2*index
        indices.extend((left + i,) for i in (0,1,2,2,1,3))
    if ornament:
        ornament(vertices, indices, section_count, bands, pivot_height)
    mesh = save_mesh(name, vertices, indices, material_override or existing("MI_Arc"+palette), destination)
    from CombatEffectLOD import bake_arc
    bake_arc(mesh,vertices,indices)
    assert u.Project_JAssetMigrationLibrary.bake_blade_floor_sockets(mesh), name
    assert assets.save_loaded_asset(mesh,only_if_is_dirty=True)
    return mesh


def mesh_source(name, vertices, indices):
    points = [(x*.01, z*.01, y*.01) for _, _, (x, y, z) in vertices]
    uv = [(u_coord, v_coord) for u_coord, v_coord, _ in vertices]

    doc = dict(asset={"version":"2.0"},scene=0,scenes=[{"nodes":[0]}],
               nodes=[dict(mesh=0,name=name)],meshes=[dict(name=name,primitives=[
                   dict(attributes={"POSITION":0,"TEXCOORD_0":1},indices=2)])],bufferViews=[],accessors=[])
    data=bytearray()
    for rows,fmt,kind in ((points,"fff","VEC3"),(uv,"ff","VEC2"),(indices,"H","SCALAR")):
        raw=b"".join(struct.pack("<"+fmt,*row) for row in rows)
        doc["accessors"].append(dict(bufferView=len(doc["bufferViews"]),componentType=5123 if fmt=="H" else 5126,
            count=len(rows),type=kind,min=list(map(min,zip(*rows))),max=list(map(max,zip(*rows)))))
        doc["bufferViews"].append(dict(buffer=0,byteOffset=len(data),byteLength=len(raw)))
        data.extend(raw)
    doc["buffers"]=[dict(byteLength=len(data),uri="data:application/octet-stream;base64,"+base64.b64encode(data).decode())]
    source=work/(name+".gltf")
    return source, doc, data


def save_mesh(name, vertices, indices, material, target_folder=folder, *, verify=False):
    assert material, name
    if not target_folder.endswith("/Meshes"):
        target_folder += "/Meshes"
    mesh = existing(name, target_folder)
    source, doc, data = mesh_source(name, vertices, indices)
    digest=hashlib.sha256(data+material.get_path_name().encode()).hexdigest()
    if mesh and assets.get_metadata_tag(mesh,"ProjectJArcShape")==digest and mesh.get_material(0)==material:
        return mesh
    if verify:
        raise ValueError(f"Missing or stale combat geometry: {name}")
    source.parent.mkdir(exist_ok=True)
    source.write_text(json.dumps(doc))
    mesh=imported(source,target_folder,bool(mesh))
    assert mesh.get_path_name().split('.')[0]==target_folder+'/'+name,mesh
    settings=get(mesh,"nanite_settings")
    if get(settings,"enabled"):
        put(settings,"enabled",False)
        put(mesh,"nanite_settings",settings)
    mesh.set_material(0,material)
    assets.set_metadata_tag(mesh,"ProjectJArcShape",digest)
    save(mesh)
    return mesh


GLINT_DERIVATIVES = """
float2 sparkGradUV = float2(UV.x/.875, UV.y);
float2 sparkDx = ddx(sparkGradUV);
float2 sparkDy = ddy(sparkGradUV);
"""
GLINT_SAMPLE = """
    float2 sparkUV = saturate(float2(frac(UV.x)/.875, UV.y));
    float4 spark = Texture2DSampleGrad(SparkTex, SparkTexSampler, sparkUV, sparkDx, sparkDy);
    float mask = max(spark.r, max(spark.g, spark.b)) * spark.a;
"""
HAZE_SAMPLE = """
    float2 hazeUV = frac(sampleUV);
    float4 coarse = Texture2DSampleGrad(HazeTex, HazeTexSampler, hazeUV, hazeDx, hazeDy);
    float4 fine = Texture2DSampleGrad(HazeTex, HazeTexSampler, frac(sampleUV * 1.79 + float2(.28,.43)), hazeDx*1.79, hazeDy*1.79);
    float cloud = max(coarse.r,max(coarse.g,coarse.b))*coarse.a;
    float wisps = max(fine.r,max(fine.g,fine.b))*fine.a;
    float density = smoothstep(.085,.58,.68*cloud+.32*wisps);
"""
ARC_DETAILS = """
float age = Timing.g > 0 ? saturate((Clock-Timing.r)/max(.05,Timing.g)) : .35;
float opacity = Timing.g > 0 ? Timing.b : 1;
// Glint quads use U islands above 2. The tile selects the phase and treatment.
""" + GLINT_DERIVATIVES + """
[branch] if (UV.x > 1.5)
{
    float tile = floor(UV.x) - 2;
    float mode = floor(tile / 8);
    float phase = fmod(tile, 8);
    float arcU = frac(UV.x) / .875;
    [branch] if (mode == 3)
    {
        float smokeAge = age - arcU * .095;
        float2 frequency = float2(2.68,.88);
        float2 sampleUV = float2(arcU,UV.y)*frequency + float2(-.33,.14)*smokeAge + .13;
        float2 hazeDx = sparkDx*frequency, hazeDy = sparkDy*frequency;
""" + HAZE_SAMPLE + """
        float2 plumeUV = float2(arcU*3.25+.10-smokeAge*.30, UV.y*.81+.09-smokeAge*.09);
        float4 plume = Texture2DSampleGrad(PlumeTex,PlumeTexSampler,frac(plumeUV),sparkDx*float2(3.25,.81),sparkDy*float2(3.25,.81));
        float billow = smoothstep(.05,.57,max(plume.r,max(plume.g,plume.b))*plume.a);
        float edge = smoothstep(0,.13,UV.y) * (1-smoothstep(.48+.17*billow,1,UV.y));
        float seam = smoothstep(.02,.17,UV.y)*(1-smoothstep(.46,.76,UV.y));
        float tips = smoothstep(0,.085,arcU)*(1-smoothstep(.91,1.,arcU));
        float fade = smoothstep(.005,.105,smokeAge)*(1-smoothstep(.43,.98,smokeAge));
        float3 smokeTint = lerp(float3(.029,.011,.047),float3(.29,.097,.40),.62*wisps+.38*billow);
        float vapor = max(seam*(.72+.18*wisps),edge*(.34+.41*density+.25*billow));
        return float4(smokeTint, opacity * tips * fade * vapor);
    }
    float delay = mode == 1 ? phase * .042 : phase * .016;
    float localAge = age - delay;
    float fade = smoothstep(0,.045,localAge)*(1-smoothstep(.13,.53,localAge));
""" + GLINT_SAMPLE + """
    if (mode == 5)
    {
        float2 cell = float2((arcU-.5)*2 - saturate(localAge)*.55,(UV.y-.5)*2);
        float flake = pow(saturate(1-dot(cell,cell)),1.55);
        return float4(Tint.rgb*1.75,opacity*fade*flake*(.46+.35*mask));
    }
    float pin = pow(saturate(1-length(float2((arcU-.5)*2,(UV.y-.5)*2))),1.35);
    float3 sparkColor = lerp(Tint.rgb, float3(.95,.65,1.12), .50) * 2.55;
    return float4(sparkColor,opacity*fade*pin*(.34+.55*mask)*(mode==2?.48:.82));
}
"""
ARC_SHADER = ARC_DETAILS + """
// The whole crescent shares one fade. No moving highlight along the stroke.
float lifetime = 1 - smoothstep(.14, 1, age);
float edge = smoothstep(0, .08, UV.y) * (1 - smoothstep(.94, 1, UV.y));
float rim = saturate(1 - abs(UV.y-.79)*6.5);
float3 color = lerp(float3(.018,.002,.032), Tint.rgb*1.52, rim);
return float4(color, opacity*lifetime*edge);
"""


def material():
    name="M_ForwardArc"
    m=existing(name)
    if m:
        shader, = [n for n in editor.get_material_expressions(m) if isinstance(n,u.MaterialExpressionCustom)]
        graph_changed = connect_texture(m, shader, SPARK_TEXTURE, "SparkTex", 510, LEGACY_SPARK)
        graph_changed = connect_texture(m, shader, HAZE_TEXTURE, "HazeTex", 730, LEGACY_SMOKE) or graph_changed
        graph_changed = connect_texture(m, shader, PLUME_TEXTURE, "PlumeTex", 920, None) or graph_changed
        if graph_changed or get(shader,"code").strip() != ARC_SHADER.strip():
            put(shader,"code",ARC_SHADER)
            editor.recompile_material(m)
            save(m)
        return m
    m=tools.create_asset(name,folder,u.Material,u.MaterialFactoryNew())
    return author_material(m)


def connect_texture(material, shader, path, input_name, y, previous):
    texture = assets.load_asset(path)
    assert texture, path
    inputs = list(get(shader,"inputs"))
    sampler = (u.MaterialSamplerType.SAMPLERTYPE_COLOR if get(texture,"srgb")
               else u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    if get(texture,'compression_settings')==u.TextureCompressionSettings.TC_MASKS:
        sampler=u.MaterialSamplerType.SAMPLERTYPE_MASKS
    if any(str(get(entry,"input_name")) == input_name for entry in inputs):
        node, = [n for n in editor.get_material_expressions(material)
                 if isinstance(n,u.MaterialExpressionTextureObject) and get(n,"texture")
                 and get(n,"texture").get_path_name().split(".")[0] in (path,previous)]
        if get(node,"texture") == texture and get(node,"sampler_type") == sampler:
            return False
        put(node,"texture",texture)
        put(node,"sampler_type",sampler)
        assert editor.connect_material_expressions(node,"",shader,input_name)
        return True
    # Configure the source first. An automatic PostEditChange between
    # creating the required pin and connecting it compiles a broken graph.
    # Each caller recompiles the completed material before saving it.
    material.modify()
    shader.modify()
    node = editor.create_material_expression(material,u.MaterialExpressionTextureObject,-940,y)
    put(node,"texture",texture)
    put(node,"sampler_type",sampler)
    entry = u.CustomInput()
    put(entry,"input_name",input_name)
    shader.set_editor_property("inputs",inputs+[entry],notify_mode=u.PropertyAccessChangeNotifyMode.NEVER)
    assert editor.connect_material_expressions(node,"",shader,input_name)
    return True


def connect_surface_maps(material, shader, surface_maps):
    """Append optional per-style texture pins consistently on build and refresh."""
    changed=False
    for i,(key,path) in enumerate(surface_maps):
        changed=connect_texture(material,shader,path,key,1110+190*i,None) or changed
    return changed


def author_material(m, shader_code=ARC_SHADER, *, surface_maps=()):
    put(m,"shading_model",u.MaterialShadingModel.MSM_UNLIT)
    put(m,"blend_mode",u.BlendMode.BLEND_TRANSLUCENT)
    put(m,"two_sided",True)
    def node(cls,x,y):
        return editor.create_material_expression(m,cls,x,y)
    uv=node(u.MaterialExpressionTextureCoordinate,-940,0)
    clock=node(u.MaterialExpressionTime,-940,170)
    timing=node(u.MaterialExpressionVectorParameter,-940,560)
    put(timing,"parameter_name","BurstTiming")
    put(timing,"use_custom_primitive_data",True)
    put(timing,"primitive_data_index",0)
    rim=node(u.MaterialExpressionVectorParameter,-940,320)
    put(rim,"parameter_name","Rim")
    shader=node(u.MaterialExpressionCustom,-650,0)
    put(shader,"output_type",u.CustomMaterialOutputType.CMOT_FLOAT4)
    inputs=[]
    for key in ("UV","Clock","Tint","Timing"):
        arg=u.CustomInput()
        put(arg,"input_name",key)
        inputs.append(arg)
    put(shader,"inputs",inputs)
    put(shader,"code", shader_code)
    for src,key in ((uv,"UV"),(rim,"Tint"),(clock,"Clock"),(timing,"Timing")):
        assert editor.connect_material_expressions(src,"",shader,key)
    connect_texture(m, shader, SPARK_TEXTURE, "SparkTex", 510, LEGACY_SPARK)
    connect_texture(m, shader, HAZE_TEXTURE, "HazeTex", 730, LEGACY_SMOKE)
    connect_texture(m, shader, PLUME_TEXTURE, "PlumeTex", 920, None)
    connect_surface_maps(m,shader,surface_maps)
    connect_material_output(m, shader)
    errors=list(editor.recompile_material(m))
    assert not errors,errors
    save(m)
    return m


def connect_material_output(m, shader):
    def node(cls, x, y):
        return editor.create_material_expression(m, cls, x, y)

    for alpha in (False,True):
        mask=node(u.MaterialExpressionComponentMask,-380,240 if alpha else 0)
        for key in "rgba":
            put(mask,key,alpha if key=="a" else not alpha)
        assert editor.connect_material_expressions(shader,"",mask,"")
        if alpha:
            assert editor.connect_material_property(mask,"",u.MaterialProperty.MP_OPACITY)
        else:
            exposure=node(u.MaterialExpressionEyeAdaptationInverse,-170,0)
            assert editor.connect_material_expressions(mask,"",exposure,editor.get_material_expression_input_names(exposure)[0])
            assert editor.connect_material_property(exposure,"",u.MaterialProperty.MP_EMISSIVE_COLOR)


def build():
    work.mkdir(exist_ok=True)
    parent=material()
    for style,(_,_,color) in styles.items():
        name="MI_Arc"+style
        mi=existing(name)
        if not mi:
            mi=tools.create_asset(name,folder,u.MaterialInstanceConstant,u.MaterialInstanceConstantFactoryNew())
            editor.set_material_instance_parent(mi,parent)
        tint = u.LinearColor(*color,1)
        current = editor.get_material_instance_vector_parameter_value(mi,"Rim")
        if any(abs(a-b)>.001 for a,b in zip((current.r,current.g,current.b),(tint.r,tint.g,tint.b))):
            editor.set_material_instance_vector_parameter_value(mi,"Rim",tint)
            save(mi)


if __name__=="__main__":
    build()
