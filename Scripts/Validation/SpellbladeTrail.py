"""PIE checks for attached weapon points, independent of fading world particles."""
import unreal as u


# Physical input, observed montage suffixes, which attacks must emit a ribbon.
CASES = (
    ('F', 'Kick', (False,)),
    ('G', 'ShortDash', (False,)),
    ('S.G', 'Ward', (False,)),
    ('LeftShift.A.F F', 'RailL Sheath', (True, False)),
    ('F B', 'Kick KickMoon', (False, True)),
    ('A.Q B', 'VeilL CrossBack', (False, True)),
    ('W.F', 'Pierce', (True,)),
    ('R', 'ChargeRelease', (True,)),
    ('L L L', 'BasicCut01 BasicCut02 BasicCut03Ground', (True, True, True)),
    ('E E E E', 'Flurry_1 Flurry_2 Flurry_3 Flurry_4', (True, True, True, True)),
)


def trail_tags():
    # A cue named Release can drive a weapon ribbon on one profile and
    # a ground pulse on another. Resolve it against the equipped style.
    from SpellbladePackages import STYLE
    style = u.load_asset(STYLE)
    def prop(obj, name):
        return obj.get_editor_property(name)
    bindings = prop(prop(style, 'combat_presentation_set'), 'attack_presentations')
    tags = {prop(entry,'attack_tag').export_text(): {
                prop(cue, 'cue_tag').export_text() for cue in prop(prop(entry,'profile'),'cues')
                if prop(cue,'niagara_system') and prop(cue,'niagara_system').get_name() == 'NS_CombatTrail'}
            for entry in bindings}
    return {prop(attack, 'montage').get_path_name(): tags[prop(attack,'attack_tag').export_text()]
            for node in prop(prop(style,'combo_definition'),'nodes')
            for attack in (prop(node,'attack_definition'),)}


def windows(montage, tags):
    anim = u.AnimationLibrary
    for event in anim.get_animation_notify_events(montage):
        state = event.get_editor_property('notify_state_class')
        if isinstance(state, u.Project_JAnimNotifyState_CombatPresentationCue):
            if state.get_editor_property('cue_tag').export_text() in tags:
                start = anim.get_anim_notify_event_trigger_time(event)
                yield start, start + anim.get_anim_notify_event_duration(event)


class Probe:
    def __init__(self, actor, index, hz, tags):
        self.tags = tags
        self.mesh = actor.get_mesh()
        self.anim = self.mesh.get_anim_instance()
        self.hz = hz
        self.rows = [dict(motion=name, expected=wanted, samples=0, attached=0, outside=0)
                     for name, wanted in zip(CASES[index][1].split(), CASES[index][2], strict=True)]
        self.at = -1

    def sample(self, observed):
        if not observed:
            return
        row = self.rows[len(observed)-1]
        montage = self.anim.get_current_active_montage()
        if self.at != len(observed)-1:
            self.at = len(observed)-1
            assert montage and observed[-1] == row['motion']
            row['windows'] = list(windows(montage,self.tags[montage.get_path_name()]))
            self.tolerance = self.anim.montage_get_play_rate(montage) / self.hz + .002
        row['samples'] += 1
        # A particle system in its decay period can still be active in the
        # world. Only children of the equipped rig can follow the next pose.
        attached = sum(1 for c in self.mesh.get_children_components(True)
                       if isinstance(c,u.NiagaraComponent) and c.is_active() and c.get_asset()
                       and c.get_asset().get_name() == 'NS_CombatTrail')
        if not attached:
            return
        row['attached'] += 1
        position = self.anim.montage_get_position(montage) if montage else -1.
        if attached > 1 or not any(a-self.tolerance <= position <= b+self.tolerance for a,b in row['windows']):
            row['outside'] += 1
            row.setdefault('first_outside', position)

    def finish(self, branch, misses):
        branch['trails'] = self.rows
        for row in self.rows:
            if (not row['samples'] or row['outside'] or bool(row.get('windows')) != row['expected']
                    or bool(row['attached']) != row['expected']):
                misses.append((branch['keys'], 'weapon trail', row))
