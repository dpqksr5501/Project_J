"""Refresh only the blade and impact surfaces and geometry in a full editor."""
import sys
from pathlib import Path

import unreal as u

sys.path.insert(0,str(Path(__file__).resolve().parent))
import ForwardSlashAssets as art
import LunarBursts
import SpellbladeEclipse
import SpellbladeCataclysm as impacts
import SpellbladeParticles as particles
from EclipseBrush import ENERGY_MAPS, FRONT_MAPS
from EclipseRelease import PROFILES


def main():
    assert u.get_editor_subsystem(u.StaticMeshEditorSubsystem),'Use -ExecutePythonScript for custom LODs'
    for _,path in ENERGY_MAPS+FRONT_MAPS:
        assert isinstance(art.assets.load_asset(path),u.Texture2D),path
    melee=SpellbladeEclipse.surface()
    lunar=LunarBursts.material()
    front=particles.front_material()
    shear=particles.shear_material()
    surfaces=((melee,ENERGY_MAPS),(lunar,ENERGY_MAPS),(front,FRONT_MAPS),(shear,FRONT_MAPS))
    for mat,maps in surfaces:
        nodes=art.editor.get_material_expressions(mat)
        shader,=[n for n in nodes if isinstance(n,u.MaterialExpressionCustom)]
        inputs=[str(art.get(i,'input_name')) for i in art.get(shader,'inputs')]
        textures=[art.get(n,'texture') for n in nodes if isinstance(n,u.MaterialExpressionTextureObject)]
        for pin,path in maps:
            assert inputs.count(pin)==1 and pin in art.get(shader,'code'),(mat,pin)
            assert textures.count(art.assets.load_asset(path))==1,(mat,path)
    for shape in PROFILES:
        particles.front_mesh(shape,front)
        particles.front_mesh(shape,front,verify=True)
    shapes = dict.fromkeys(impact.shape for impact in impacts.GROUND.values())
    for shape in shapes:
        impacts.impact_mesh(shape)
        impacts.impact_mesh(shape,verify=True)
    u.log(f'ART_RESULT SpellbladeSurfaces blades={len(surfaces)} directional={len(PROFILES)} lods=3 ground={len(shapes)}')


if __name__=='__main__':
    main()
