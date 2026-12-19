"""Retire the superseded smoke emitter from the project-owned weapon ribbon."""
import unreal as u

import ForwardSlashAssets as art
from SkillGlintAssets import count_emitters


def retire():
    system = art.existing("NS_CombatTrail", "/Game/Effects/ProjectJ/Combat/Shared/Trails")
    assert system
    name = "ProjectJ_BladeWake"
    if not count_emitters(system, name):
        return
    tool_class = u.load_class(None, "/Script/NiagaraToolsets.NiagaraToolset_System")
    assert tool_class, "Enable NiagaraToolsets to migrate the old blade smoke emitter"
    ref = u.NiagaraExt_StackItemReference()
    ref.set_editor_property("system", system)
    ref.set_editor_property("emitter_name", name)
    count = len(art.get(system, "emitter_handles"))
    assert count_emitters(system, name) == 1 and count > 1
    system.modify()
    u.get_default_object(tool_class).call_method("RemoveEmitter", (ref,))
    assert not count_emitters(system, name) and len(art.get(system, "emitter_handles")) == count - 1
    art.save(system)
