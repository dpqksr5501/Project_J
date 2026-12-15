"""Read-only Unreal Python commandlet. Audit every /Game attack, including disabled bakes.

Set PROJECT_J_MELEE_AUDIT to a new JSON file under Saved. Optionally provide
PROJECT_J_LIVE_MELEE as a JSON object mapping reviewed object paths to reasons.
An unreviewed live path, a stale exemption, or missing content fails the gate.
"""
from collections import Counter, defaultdict
import json
import os
from pathlib import Path

import unreal


def read(obj, prop):
    return obj.get_editor_property(prop)


def assets(registry, name):
    key = unreal.TopLevelAssetPath("/Script/Project_JCharacter", "Project_J" + name)
    entries = registry.get_assets_by_class(key, True)
    for entry in sorted(entries, key=lambda x: str(x.package_name)):
        if str(entry.package_name).startswith("/Game/"):
            obj = entry.get_asset()
            if not obj:
                raise RuntimeError(f"Failed to load {entry.package_name}")
            yield obj


def check_attack(attack, validator, live):
    path = attack.get_path_name()
    montage = read(attack, "montage")
    primary = read(attack, "melee_trajectory")
    additional = read(attack, "additional_melee_trajectories")
    windows = [] if not montage else [
        index for index, event in enumerate(unreal.AnimationLibrary.get_animation_notify_events(montage))
        if isinstance(read(event, "notify_state_class"), unreal.Project_JAnimNotifyState_MeleeHit)
    ]
    row = dict(montage=montage.get_path_name() if montage else None, windows=windows,
               enabled=read(primary, "enabled"), additional=len(additional))
    if not montage and (read(attack, "montage_driven") or
                        read(attack, "movement_policy") != unreal.Project_JAttackMovementPolicy.IN_PLACE):
        row["status"] = "missing_montage"
    elif row["enabled"]:
        data = unreal.EditorAssetLibrary.find_asset_data(path)
        status, errors, warnings = validator.is_asset_valid(data, unreal.DataValidationUsecase.MANUAL)
        row.update(errors=list(map(str, errors)), warnings=list(map(str, warnings)))
        # Native validation recomputes source stamps, including additional windows.
        valid = status == unreal.DataValidationResult.VALID and not errors and len(windows) == 1 + len(additional)
        row["status"] = "baked" if valid else "invalid_bake"
    elif additional:
        row["status"] = "orphan_windows"
    elif not windows:
        row["status"] = "no_melee_windows"
    elif path in live:
        row.update(status="reviewed_live", reason=live[path])
    else:
        row["status"] = "unreviewed_live"
    return row


def main():
    output = Path(os.environ["PROJECT_J_MELEE_AUDIT"]).resolve()
    saved = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir())).resolve()
    if not output.is_relative_to(saved) or output.suffix != ".json" or output.exists():
        raise RuntimeError("Choose a new .json report under Saved")
    live_path = os.environ.get("PROJECT_J_LIVE_MELEE")
    live = json.loads(Path(live_path).read_text(encoding="utf-8-sig")) if live_path else {}
    if not isinstance(live, dict) or any(not isinstance(v, str) or not v.strip() for v in live.values()):
        raise RuntimeError("Every reviewed live path requires a reason")
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.wait_for_completion()
    validator = unreal.get_editor_subsystem(unreal.EditorValidatorSubsystem)
    equipment = defaultdict(list)
    for item in assets(registry, "EquipmentItemDefinition"):
        style = read(item, "combat_style_definition")
        if style:
            equipment[style.get_path_name()].append(item.get_path_name())
    styles = {}
    issues = []
    for style in assets(registry, "CombatStyleDefinition"):
        path = style.get_path_name()
        combo = read(style, "combo_definition")
        nodes = [read(n, "attack_definition") for n in read(combo, "nodes")] if combo else []
        attack_set = read(style, "attack_set")
        if read(style, "derive_attack_catalog"):
            attacks = nodes + list(read(style, "additional_attacks"))
            if attack_set:
                issues.append(f"Conflicting attack catalogs: {path}")
        else:
            attacks = list(read(attack_set, "attacks")) if attack_set else []
        if (read(style, "uses_combo") and (not nodes or any(a not in attacks for a in nodes))) or None in attacks:
            issues.append(f"Incomplete attack catalog: {path}")
        styles[path] = dict(equipment=equipment.get(path, []),
                            attacks=sorted({a.get_path_name() for a in attacks if a}))
    rows = {a.get_path_name(): check_attack(a, validator, live) for a in assets(registry, "AttackDefinition")}
    counts = Counter(r["status"] for r in rows.values())
    if not rows or not styles or not equipment or sum(counts.values()) != len(rows):
        issues.append("Incomplete registry coverage")
    issues.extend(f"Unknown equipped style: {key}" for key in sorted(equipment.keys() - styles.keys()))
    referenced = {key for style in styles.values() for key in style["attacks"]}
    issues.extend(f"Missing referenced attack: {key}" for key in sorted(referenced - rows.keys()))
    issues.extend(f"Obsolete live exemption: {key}" for key in live if rows.get(key, {}).get("status") != "reviewed_live")
    for key, row in rows.items():
        if row["status"] not in ("baked", "no_melee_windows", "reviewed_live") or row.get("warnings"):
            issues.append(f"{row['status']}: {key}")
    report = dict(passed=not issues, discovered=len(rows), counts=dict(counts), styles=styles,
                  attacks=rows, outside_style_catalogs=sorted(rows.keys() - referenced), issues=issues)
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("x", encoding="utf-8") as stream:
        json.dump(report, stream, indent=2, ensure_ascii=False)
    unreal.log(f"ProjectJ melee coverage {len(rows)} definitions, {dict(counts)}, {len(issues)} issues")
    if issues:
        raise RuntimeError(f"Melee coverage requires review. See {output}")


if __name__ == "__main__":
    main()
