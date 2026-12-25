"""Refresh the two equipped classes from their live profiles. Never install gameplay data."""
import json
import os
from pathlib import Path
import sys
import unreal as u

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import ForwardSlashAssets as art
import GreatswordBursts as gs
import GreatswordParticles as fire
import SpellbladeEclipse as spell
import SpellbladeParticles as motes
import SpellbladeCataclysm as ground
import SpellbladePackages
import LunarBursts
import SkillGlintAssets
from SpellbladeMobility import MOTION
from EclipseBrush import stroke


def inspect(style_path, expected):
    style = art.assets.load_asset(style_path)
    get = art.get
    table = get(style, 'combat_presentation_set')
    nodes = get(get(style,'combo_definition'),'nodes')
    rows = get(table,'attack_presentations')
    attacks = {get(get(n,'attack_definition'),'attack_tag').export_text():
               get(n,'attack_definition') for n in nodes}
    assert len(rows)==len(attacks)==len(nodes)==len(expected)
    data = {}
    for row in rows:
        profile = get(row,'profile')
        attack = attacks.pop(get(row,'attack_tag').export_text())
        name = profile.get_name().split('_',3)[-1]
        assert name in expected and name not in data, name
        assert u.Project_JAssetMigrationLibrary.validate_combat_asset(profile),name
        cues = get(profile,'cues')
        assets = [get(c,k) for c in cues for k in ('world_burst_mesh','niagara_system')]
        assert any(assets), name
        data[name] = dict(attack=attack.get_path_name(), montage=get(attack,'montage').get_path_name(),
                          assets=[obj.get_name() for obj in assets if obj],
                          cues=[c.export_text() for c in cues])
    assert not attacks
    return data


def catalog():
    return dict(great=inspect('/Game/DataAssetSets/CombatStyle/Greatsword/DA_CombatStyle_Greatsword',
                              {m.name for m in gs.ARTS}),
                spell=inspect(SpellbladePackages.STYLE, set(MOTION)))


def materials():
    fire.make(materials_only=True)
    spell.surface()
    spell.primary_surface()
    LunarBursts.material()
    motes.front_material()
    motes.shear_material()
    for name,code,grain in [('Ink',motes.INK,True),('Needle',motes.NEEDLE,False),
                            ('Flash',motes.FLASH,True),('Splinter',motes.SPLINTER,False)]:
        motes.material('M_Eclipse'+name,code,grain)
    motes.material('M_EclipseGather',ground.GATHER_SHADER,True,mesh=True)
    for name,code,motion in [('Fault',ground.SHADER,ground.MOTION),
                             ('Ruin',ground.RUIN_SHADER,ground.RUIN_MOTION)]:
        motes.material('M_Eclipse'+name,code,True,mesh=True,ground_motion=motion,
                       surface_maps=ground.ARC_MAPS)
    SkillGlintAssets.detail_material()
    # Refresh only colour expressions. Don't recreate dodge timelines or bind equipment.
    wake = motes.wake
    for name,key in [('LaunchPressure','PRESSURE'),('ArrivalAura','ARRIVAL'),
                     ('WakeWisp','WISP'),('WindFilament','WIND_PARTICLE'),('MagicMote','MAGIC_PARTICLE')]:
        mat = art.existing('M_Dodge'+name,wake['FOLDER'])
        node, = [n for n in art.editor.get_material_expressions(mat)
                 if isinstance(n,u.MaterialExpressionCustom) and
                 art.get(n,'output_type') == u.CustomMaterialOutputType.CMOT_FLOAT4]
        code = wake[key+'_SHADER']
        if art.get(node,'code') != code:
            mat.modify()
            node.modify()
            art.put(node,'code',code)
            assert not list(art.editor.recompile_material(mat)),name
            art.save(mat)


def build():
    assert u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    before = catalog()
    targets = gs.load_fronts()
    guides = json.loads((HERE/'BladeArcGuides.json').read_text(encoding='utf8'))
    names = {a for d in before['spell'].values() for a in d['assets'] if a.startswith('SM_Eclipse_')}
    cuts = {}
    for name in sorted(names):
        src,sub,motif = name.removeprefix('SM_Eclipse_').rsplit('_',2)
        assert name == stroke(src,motif,int(sub))[0]
        cuts[name] = (src,motif,int(sub))
    packages = list(targets.values())+[art.existing(name,spell.folder+'/Meshes') for name in cuts]
    originals = {m.get_path_name():m.get_material(0).get_path_name() for m in packages}
    u.log('SURFACE_CATALOG '+str((len(targets),len(cuts))))
    materials()
    gs.build()
    for name,(src,motif,sub) in cuts.items():
        material = art.existing('M_EclipsePrimary' if spell.basics.painting(src,motif) in spell.basics.ARCS else 'MI_Eclipse_'+motif,spell.folder)
        spell.bake_cut(src,motif,sub,guides,material)
    result = {}
    for path,old in originals.items():
        mesh = art.assets.load_asset(path)
        assert mesh.get_material(0).get_path_name()==old, path
        levels = mesh.get_num_lods()
        assert all(mesh.get_num_sections(i)==1 for i in range(levels)), path
        counts = [mesh.get_num_triangles(i) for i in range(levels)]
        assert counts[0] <= (2500 if mesh.get_name().startswith('SM_GS_') else 1024), (path,counts)
        assert counts[0]<300 or levels==3,(path,counts)
        assert all(x>y>0 for x,y in zip(counts,counts[1:])), (path,counts)
        result[mesh.get_name()]=counts
    assert catalog()==before,'Presentation changed during surface-only refresh'
    retired='/Game/DataAssetSets/Presentation/Spellblade/Arts/DA_AP_SB_ForkL'
    refs = list(map(str,art.assets.find_package_referencers_for_asset(retired,True))) if art.assets.does_asset_exist(retired) else []
    u.log('SURFACE_RESULT '+str((len(result),len(before['great']),len(before['spell']),refs)))
    if os.getenv('PROJECT_J_HUNT_PACK_REPORT'):
        Path(os.environ['PROJECT_J_HUNT_PACK_REPORT']).write_text(
            json.dumps(dict(passed=True,profiles=before,meshes=result,retired_refs=refs),indent=2),
            encoding='utf8')


def verify_saved(reference=None):
    data = catalog()
    targets = gs.load_fronts()
    for label,m in gs.recipes().items():
        mesh = targets[label]
        geo = gs.draw(m,label)
        art.save_mesh('SM_GS_'+label,geo.v,geo.f,mesh.get_material(0),gs.MESHES,verify=True)
        assert 0 < mesh.get_num_triangles(0)<=len(geo.f)//3 and mesh.get_num_sections(0)==1, label
        gs.bake_levels(mesh,m,label,geo.v,verify=True)
    names = {n for d in data['spell'].values() for n in d['assets'] if n.startswith('SM_Eclipse_')}
    for name in names:
        mesh = art.existing(name,spell.folder+'/Meshes')
        assert mesh.get_material(0) and mesh.get_num_triangles(0)>0, name
        assert all(mesh.get_num_sections(i)==1 for i in range(mesh.get_num_lods())), name
    if reference:
        for mesh in list(targets.values())+[art.existing(n,spell.folder+'/Meshes') for n in names]:
            counts = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
            assert reference['meshes'][mesh.get_name()] == counts, mesh.get_name()
        assert reference['profiles'] == data
    u.log('SURFACE_RELOAD '+str((len(targets),len(names))))


if __name__=='__main__':
    lock = HERE.parents[1]/'Saved'/'CombatSurfaces.lock'
    flags = os.O_CREAT | os.O_EXCL | os.O_WRONLY | getattr(os,'O_TEMPORARY',0)
    handle = os.open(lock,flags)
    try:
        if '-InstallPrimary' in u.SystemLibrary.get_command_line().split():
            spell.install_primary()
        if '-UpgradeSharedCuts' in u.SystemLibrary.get_command_line().split():
            spell.install_primary(branches=True)
        build()
    finally:
        os.close(handle)
        if not hasattr(os,'O_TEMPORARY'):
            lock.unlink()
