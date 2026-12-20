"""Generate a private clothing proxy from a mesh with authored Chaos cloth.

Pass -ProjectJClothSource=/Game/... and -ProjectJClothTrial=/Game/Tests/Cloth/...
as package paths. Neither the source nor the active character is modified.
"""

import re
import unreal


def package_option(key, root):
    value = unreal.SystemLibrary.get_command_line()
    options = re.findall(r'(?:^|\s)-' + key + r'=(?:"([^"]+)"|([^\s"]+))(?=\s|$)', value)
    path = ''.join(options[0]) if len(options) == 1 else ''
    if not re.fullmatch(re.escape(root) + r'(?:[a-zA-Z0-9_]+/)*[a-zA-Z0-9_]+', path):
        raise RuntimeError(f"Supply exactly one -{key}={root}... package path")
    return path


def build():
    source_path = package_option('ProjectJClothSource', '/Game/')
    output = package_option('ProjectJClothTrial', '/Game/Tests/Cloth/')
    assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
    if source_path.casefold() == output.casefold() or assets.does_asset_exist(output):
        raise RuntimeError(f"Preserve the existing trial at {output}")
    source = unreal.load_asset(source_path, unreal.SkeletalMesh)
    if not source or not source.get_editor_property('mesh_clothing_assets'):
        raise RuntimeError("The source must be a skeletal mesh with authored cloth")
    target = assets.duplicate_asset(source_path, output)
    if not target or target == source:
        raise RuntimeError("Unable to duplicate the source garment")
    result = unreal.Project_JPlayerLocomotionLibrary.build_surface_clothing_physics_proxy(target)
    if not result:
        raise RuntimeError("Proxy did not pass native section, anchor and reduction checks")
    if not assets.save_loaded_asset(target):
        raise RuntimeError("Unable to save the validated trial")
    unreal.log(f"PROJECT_J_CLOTH_PROXY {result}")


if __name__ == '__main__':
    build()
