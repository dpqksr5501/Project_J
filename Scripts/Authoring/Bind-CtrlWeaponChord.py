"""Bind Ctrl + primary click to the existing secondary sword combo."""
import unreal as u

assets = u.EditorAssetLibrary
get = lambda obj, name: obj.get_editor_property(name)


def tag(name):
    t = u.GameplayTag()
    t.import_text(f'(TagName="{name}")')
    assert str(u.GameplayTagLibrary.get_tag_name(t)) == name
    return t


def tags(container):
    return list(u.GameplayTagLibrary.break_gameplay_tag_container(container))


def key(name):
    k = u.Key()
    k.import_text(name)
    assert k.export_text() == name
    return k


def save(obj):
    assert assets.save_loaded_asset(obj, False), obj


ctrl = tag("InputTag.Modifier.Ctrl")
secondary = tag("InputTag.Weapon.RMB")
folder = "/Game/Input/Actions"
name = "IA_Modifier_Ctrl"
action = assets.load_asset(folder + "/" + name) if assets.does_asset_exist(folder + "/" + name) else None
if action is None:
    factory = u.DataAssetFactory()
    factory.set_editor_property("data_asset_class", u.InputAction)
    action = u.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, u.InputAction, factory)
    assert action
    action.set_editor_property("consume_input", False)
    save(action)
assert isinstance(action, u.InputAction) and not get(action, "consume_input")
assert get(action, "value_type") == u.InputActionValueType.BOOLEAN

context = assets.load_asset("/Game/Input/IMC_Default")
rows = get(get(context, "default_key_mappings"), "mappings")
current = [get(row, "key").export_text() for row in rows if get(row, "action") == action]
assert len(current) == len(set(current))
changed = False
for side in ("LeftControl", "RightControl"):
    ctrl_key = key(side)
    if ctrl_key.export_text() not in current:
        context.modify()
        context.map_key(action, ctrl_key)
        changed = True
if changed:
    save(context)

for stem in ("Spellblade/DA_Spellblade", "GreatSword/DA_Greatsword"):
    mapping = assets.load_asset("/Game/DataAssetSets/Skill_Input_Mapping_Data/" + stem + "_Mapping_Data")
    assert mapping
    changed = False
    modifiers = get(mapping, "modifier_bindings")
    candidates = [binding for binding in modifiers if get(binding, "modifier_tag").export_text() == ctrl.export_text()]
    if not candidates:
        binding = u.Project_JSkillModifierBinding()
        binding.import_text(f'(InputAction="{action.get_path_name()}",ModifierTag=(TagName="InputTag.Modifier.Ctrl"))')
        assert get(binding, "input_action") == action and get(binding, "modifier_tag").export_text() == ctrl.export_text()
        mapping.modify()
        modifiers.append(binding)
        assert get(get(mapping, "modifier_bindings")[-1], "input_action") == action
        changed = True
    else:
        assert len(candidates) == 1 and get(candidates[0], "input_action") == action, stem

    chords = get(mapping, "chords")
    matching = [chord for chord in chords if any(t.export_text() == ctrl.export_text() for t in tags(get(chord, "required_modifier_tags")))]
    if not matching:
        chord = u.Project_JSkillInputChord()
        chord.import_text('(bRequiresLMB=True,bRequiresRMB=False,Priority=20,'
                          'InputTag=(TagName="InputTag.Weapon.RMB"),'
                          'RequiredModifierTags=(GameplayTags=((TagName="InputTag.Modifier.Ctrl"))),'
                          'BlockedModifierTags=(GameplayTags=((TagName="InputTag.Modifier.QuickSkill"))))')
        assert get(chord, "input_tag").export_text() == secondary.export_text()
        assert [t.export_text() for t in tags(get(chord, "required_modifier_tags"))] == [ctrl.export_text()]
        mapping.modify()
        chords.append(chord)
        assert get(get(mapping, "chords")[-1], "input_tag").export_text() == secondary.export_text()
        changed = True
    else:
        assert len(matching) == 1 and get(matching[0], "input_tag").export_text() == secondary.export_text(), stem
    for chord in chords:
        if get(chord, "requires_lmb") and get(chord, "requires_rmb"):
            blocked = tags(get(chord, "blocked_modifier_tags"))
            if all(t.export_text() != ctrl.export_text() for t in blocked):
                mapping.modify()
                chord.set_editor_property("blocked_modifier_tags", u.GameplayTagLibrary.make_gameplay_tag_container_from_array(blocked + [ctrl]))
                changed = True
    if changed:
        save(mapping)
    u.log("Validated Ctrl+LMB secondary sword binding: " + mapping.get_path_name())
