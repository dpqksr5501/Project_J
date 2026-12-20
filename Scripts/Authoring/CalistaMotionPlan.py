"""Calista's Combat Master Bundle motion plan for offline authoring only.

Source coordinates are UE5 Manny (Y forward, Z up). All clips are driven by
the right hand. two_handed marks the intended grip during the action, never
a permanent hand lock. The actual incoming and outgoing hand separation must
drive any support-hand correction. The existing montage owns hit timing and
movement distance. Discard donor root travel before applying gameplay motion.

Sample indices below use N = ceil(source seconds * 30), with N+1 uniformly
spaced samples including both endpoints. They are independent of import FPS.
Fractional indices place a fast Calista blade crossing between survey frames.
Entry and release points are also constrained by the outgoing and incoming
branches. For wide turns, start on the side of the wind-up that can connect
without flipping the pelvis halfway through a shortest-path blend.
The public time values are fractions of the entire untrimmed source. For a
two-hit clip, review each window separately. A held point is not a second cut.
"""
from dataclasses import dataclass


@dataclass(frozen=True)
class Clip:
    name: str
    start: float
    impact: float
    settle: float
    end: float
    two_handed: bool
    notes: str
    contacts: tuple[float, ...]
    settle_on_combo: bool = False
    blade_yaw_degrees: float = 0.
    # Optional entry pose. Leave the timing curve from start through contact intact.
    lead_from: float | None = None


_ROOT = '/Game/CombatMasterBundle/Animations/'

_DGS_BUFF = 'DynamicGreatSword/RootMotion/Manny_UE5/Buff'
_DGS_COMBOATTACK = 'DynamicGreatSword/RootMotion/Manny_UE5/ComboAttack'
_DGS_EQUIP = 'DynamicGreatSword/RootMotion/Manny_UE5/Equip'
_DGS_SKILL = 'DynamicGreatSword/RootMotion/Manny_UE5/Skill'
_DK_COMBO = 'DynamicKatanaV1/Manny_UE5/RootMotion/Attack/Combo'
_DK_HIT = 'DynamicKatanaV1/Manny_UE5/RootMotion/Hit'
_DK2_COMBO = 'DynamicKatanaV2/Manny_UE5/RootMotion/Attack/Combo'
_DK2_IDLE = 'DynamicKatanaV2/Manny_UE5/RootMotion/Idle'
_DK2_LOCOMOTION = 'DynamicKatanaV2/Manny_UE5/RootMotion/Locomotion'
_KT3_ATTACK = 'DynamicKatanaV3/Manny_UE5/RootMotion/Attack'
_KT3_INTRO = 'DynamicKatanaV3/Manny_UE5/RootMotion/Intro'
_HK_ATTACK = 'HandsomeKatana/Manny_UE5/RootMotion/Attack'
_HK_BLOCK = 'HandsomeKatana/Manny_UE5/RootMotion/Block'
_HS1_ATTACK = 'HandsomeSwordV1/Manny_UE5/RootMotion/Attack'
_HS1_EQUIP = 'HandsomeSwordV1/Manny_UE5/RootMotion/Equip'
_HS1_IDLE = 'HandsomeSwordV1/Manny_UE5/RootMotion/Idle'
_SWORDV2_COMBOATTACK = 'HandsomeSwordV2/Manny_UE5/RootMotion/Attack/ComboAttack'
_SWORDV2_COMMON = 'HandsomeSwordV2/Manny_UE5/RootMotion/Attack/CommonAttack'
_SWORDV2_EVADE = 'HandsomeSwordV2/Manny_UE5/RootMotion/Evade'
_PS_COMBOATTACK = 'PowerfulSword/Mannequin_UE5/RootMotion/Attack/ComboAttack'

# The directory, exact asset stem and measured interval count are kept together.
_SOURCES = {
    'DGS_Buff': (_DGS_BUFF, 'AS_DGS_Buff', 49),
    'DGS_A1': (_DGS_COMBOATTACK, 'AS_DGS_ComboA1', 73),
    'DGS_A2': (_DGS_COMBOATTACK, 'AS_DGS_ComboA2', 78),
    'DGS_A3': (_DGS_COMBOATTACK, 'AS_DGS_ComboA3', 70),
    'DGS_B1': (_DGS_COMBOATTACK, 'AS_DGS_ComboB1', 61),
    'DGS_B2': (_DGS_COMBOATTACK, 'AS_DGS_ComboB2', 61),
    'DGS_B3': (_DGS_COMBOATTACK, 'AS_DGS_ComboB3', 65),
    'DGS_B4': (_DGS_COMBOATTACK, 'AS_DGS_ComboB4', 72),
    'DGS_B5': (_DGS_COMBOATTACK, 'AS_DGS_ComboB5', 76),
    'DGS_C1': (_DGS_COMBOATTACK, 'AS_DGS_ComboC1', 57),
    'DGS_C2': (_DGS_COMBOATTACK, 'AS_DGS_ComboC2', 75),
    'DGS_C3': (_DGS_COMBOATTACK, 'AS_DGS_ComboC3', 60),
    'DGS_GetSword': (_DGS_EQUIP, 'AS_DGS_GetSword', 38),
    'DGS_PutSword': (_DGS_EQUIP, 'AS_DGS_PutSword', 35),
    'DGS_Skill_E': (_DGS_SKILL, 'AS_DGS_Skill_E', 77),
    'DGS_Skill_F': (_DGS_SKILL, 'AS_DGS_Skill_F', 95),
    'DK_A03': (_DK_COMBO, 'Anim_DK_Combo_A03_RM', 61),
    'DK_A': (_DK_COMBO, 'Anim_DK_Combo_A_RM', 91),
    'DK_B02': (_DK_COMBO, 'Anim_DK_Combo_B02_RM', 60),
    'DK_B03': (_DK_COMBO, 'Anim_DK_Combo_B03_RM', 47),
    'DK_C01': (_DK_COMBO, 'Anim_DK_Combo_C01_RM', 29),
    'DK_C02': (_DK_COMBO, 'Anim_DK_Combo_C02_RM', 44),
    'DK_D01': (_DK_COMBO, 'Anim_DK_Combo_D01_RM', 49),
    'DK_D02': (_DK_COMBO, 'Anim_DK_Combo_D02_RM', 45),
    'DK_D03': (_DK_COMBO, 'Anim_DK_Combo_D03_RM', 49),
    'DK_D': (_DK_COMBO, 'Anim_DK_Combo_D_RM', 81),
    'DK_Hit_Back': (_DK_HIT, 'Anim_DK_Hit_Back_RM', 28),
    'DK_Hit_Front': (_DK_HIT, 'Anim_DK_Hit_Front_RM', 25),
    'DK2_A1': (_DK2_COMBO, 'Anim_DK2_Combo_A1_RM', 47),
    'DK2_A2': (_DK2_COMBO, 'Anim_DK2_Combo_A2_RM', 43),
    'DK2_A3': (_DK2_COMBO, 'Anim_DK2_Combo_A3_RM', 57),
    'DK2_B1': (_DK2_COMBO, 'Anim_DK2_Combo_B1_RM', 37),
    'DK2_B2': (_DK2_COMBO, 'Anim_DK2_Combo_B2_RM', 47),
    'DK2_C1': (_DK2_COMBO, 'Anim_DK2_Combo_C1_RM', 49),
    'DK2_C2': (_DK2_COMBO, 'Anim_DK2_Combo_C2_RM', 38),
    'DK2_D2': (_DK2_COMBO, 'Anim_DK2_Combo_D2_RM', 52),
    'DK2_Idle': (_DK2_IDLE, 'Anim_DK2_Idle_RM', 45),
    'DK2_Run_F': (_DK2_LOCOMOTION, 'Anim_DK2_Run_F_RM', 21),
    'DK2_Walk_B': (_DK2_LOCOMOTION, 'Anim_DK2_Walk_B_RM', 30),
    'DK2_Walk_F': (_DK2_LOCOMOTION, 'Anim_DK2_Walk_F_RM', 30),
    'DK2_Walk_L': (_DK2_LOCOMOTION, 'Anim_DK2_Walk_L_RM', 30),
    'DK2_Walk_R': (_DK2_LOCOMOTION, 'Anim_DK2_Walk_R_RM', 30),
    'KT3_B2': (_KT3_ATTACK, 'Anim_KT3_Combo_B2_RM', 42),
    'KT3_B3': (_KT3_ATTACK, 'Anim_KT3_Combo_B3_RM', 50),
    'KT3_C1': (_KT3_ATTACK, 'Anim_KT3_Combo_C1_RM', 60),
    'KT3_C2': (_KT3_ATTACK, 'Anim_KT3_Combo_C2_RM', 49),
    'KT3_D1': (_KT3_ATTACK, 'Anim_KT3_Combo_D1_RM', 48),
    'KT3_D2': (_KT3_ATTACK, 'Anim_KT3_Combo_D2_RM', 69),
    'KT3_E1': (_KT3_ATTACK, 'Anim_KT3_Combo_E1_RM', 37),
    'KT3_Intro': (_KT3_INTRO, 'Anim_KT3_Intro_RM', 36),
    'HK_2': (_HK_ATTACK, 'AS_HK_Combo2', 68),
    'HK_3': (_HK_ATTACK, 'AS_HK_Combo3', 73),
    'HK_4': (_HK_ATTACK, 'AS_HK_Combo4', 119),
    'HK_5': (_HK_ATTACK, 'AS_HK_Combo5', 70),
    'HK_Impact': (_HK_ATTACK, 'AS_HK_Impact', 45),
    'HK_JumpAttack2': (_HK_ATTACK, 'AS_HK_JumpAttack2', 73),
    'HK_Kick1': (_HK_ATTACK, 'AS_HK_Kick1', 49),
    'HK_Slash1': (_HK_ATTACK, 'AS_HK_Slash1', 57),
    'HK_Slash2': (_HK_ATTACK, 'AS_HK_Slash2', 53),
    'HK_Slash3': (_HK_ATTACK, 'AS_HK_Slash3', 77),
    'HK_Slash4': (_HK_ATTACK, 'AS_HK_Slash4', 60),
    'HK_Slash5': (_HK_ATTACK, 'AS_HK_Slash5', 60),
    'HK_Slash6': (_HK_ATTACK, 'AS_HK_Slash6', 52),
    'HK_Slash7': (_HK_ATTACK, 'AS_HK_Slash7', 75),
    'HK_Slash8': (_HK_ATTACK, 'AS_HK_Slash8', 63),
    'HK_Stab': (_HK_ATTACK, 'AS_HK_Stab', 56),
    'HK_Block': (_HK_BLOCK, 'AS_HK_Block', 46),
    'HS1_1': (_HS1_ATTACK, 'Anim_HS1_Combo1', 98),
    'HS1_JumpAttack1': (_HS1_ATTACK, 'Anim_HS1_JumpAttack1', 46),
    'HS1_JumpAttack3': (_HS1_ATTACK, 'Anim_HS1_JumpAttack3', 42),
    'HS1_Slash1': (_HS1_ATTACK, 'Anim_HS1_Slash1', 38),
    'HS1_Slash2': (_HS1_ATTACK, 'Anim_HS1_Slash2', 46),
    'HS1_Slash3': (_HS1_ATTACK, 'Anim_HS1_Slash3', 48),
    'HS1_Slash4': (_HS1_ATTACK, 'Anim_HS1_Slash4', 38),
    'HS1_Slash5': (_HS1_ATTACK, 'Anim_HS1_Slash5', 48),
    'HS1_Slash6': (_HS1_ATTACK, 'Anim_HS1_Slash6', 46),
    'HS1_Stab1': (_HS1_ATTACK, 'Anim_HS1_Stab1', 62),
    'HS1_Stab2': (_HS1_ATTACK, 'Anim_HS1_Stab2', 37),
    'HS1_Stab3': (_HS1_ATTACK, 'Anim_HS1_Stab3', 35),
    'HS1_Stab4': (_HS1_ATTACK, 'Anim_HS1_Stab4', 52),
    'HS1_RaiseWeapon': (_HS1_EQUIP, 'Anim_HS1_RaiseWeapon', 17),
    'HS1_Idle2': (_HS1_IDLE, 'Anim_HS1_Idle2', 50),
    'SwordV2_1_1': (_SWORDV2_COMBOATTACK, 'Anim_SwordV2_Combo1_1', 57),
    'SwordV2_1_2': (_SWORDV2_COMBOATTACK, 'Anim_SwordV2_Combo1_2', 45),
    'SwordV2_2': (_SWORDV2_COMBOATTACK, 'Anim_SwordV2_Combo2', 86),
    'SwordV2_2_1': (_SWORDV2_COMBOATTACK, 'Anim_SwordV2_Combo2_1', 37),
    'SwordV2_2_2': (_SWORDV2_COMBOATTACK, 'Anim_SwordV2_Combo2_2', 35),
    'SwordV2_2_3': (_SWORDV2_COMBOATTACK, 'Anim_SwordV2_Combo2_3', 53),
    'SwordV2_3_1': (_SWORDV2_COMBOATTACK, 'Anim_SwordV2_Combo3_1', 41),
    'SwordV2_3_2': (_SWORDV2_COMBOATTACK, 'Anim_SwordV2_Combo3_2', 40),
    'SwordV2_4': (_SWORDV2_COMBOATTACK, 'Anim_SwordV2_Combo4', 53),
    'SwordV2_HeavyAttack': (_SWORDV2_COMMON, 'Anim_SwordV2_HeavyAttack', 65),
    'SwordV2_Evade_Back': (_SWORDV2_EVADE, 'Anim_SwordV2_Evade_Back', 33),
    'SwordV2_Slash1': (_SWORDV2_COMMON, 'Anim_SwordV2_Slash1', 34),
    'SwordV2_Slash2': (_SWORDV2_COMMON, 'Anim_SwordV2_Slash2', 67),
    'SwordV2_Slash3': (_SWORDV2_COMMON, 'Anim_SwordV2_Slash3', 56),
    'PS_B1': (_PS_COMBOATTACK, 'Anim_PS_Combo_B1_RM', 39),
    'PS_C3': (_PS_COMBOATTACK, 'Anim_PS_Combo_C3_RM', 22),
    'PS_C4': (_PS_COMBOATTACK, 'Anim_PS_Combo_C4_RM', 59),
    'PS_C': (_PS_COMBOATTACK, 'Anim_PS_Combo_C_RM', 105),
}
_PATHS = {stem: _ROOT + directory + '/' + stem for directory, stem, _ in _SOURCES.values()}


def path(clip):
    """Return the original UE package path for a Clip or its asset stem."""
    return _PATHS[clip.name if isinstance(clip, Clip) else clip]


def _cut(source, start, hits, settle, end, two_handed, notes, *, settle_on_combo=False,
         blade_yaw_degrees=0., lead_from=None):
    _, stem, count = _SOURCES[source]
    contacts = hits if isinstance(hits, tuple) else (hits,)
    times = (start, *contacts, settle, end)
    if not (0 <= start < end <= count and all(a < b for a, b in zip(times, times[1:]))):
        raise ValueError(f'Invalid source interval for {stem}: {times} / {count}')
    phases = tuple(i / count for i in contacts)
    if lead_from is not None and not 0 <= lead_from < contacts[0]:
        raise ValueError(f'Invalid approach frame for {stem}: {lead_from}')
    return Clip(stem, start / count, phases[0], settle / count, end / count,
                two_handed, notes, phases, settle_on_combo, blade_yaw_degrees,
                None if lead_from is None else lead_from / count)


# The first two Flurry stages split one continuous four-contact performance.
_BASE = {
    'Light01': _cut('DK_D01', 5, 17.8, 24, 36, True,
        'Step through a two-hand rising backhand. Hold high right for the next cut.'),
    'Light02': _cut('DK_D02', 0, 10.15, 16, 27, True,
        'Carry the high guard down across the left knee and keep the low exit.'),
    'Light03': _cut('DK_D03', 0, 15.42, 24.52, 40.12, True,
        'Recover the low edge, then commit to the final overhead with a wide planted base.'),
    'RightAttack': _cut('DK2_A1', 2, 18.1, 24, 33, True,
        'Rising diagonal from a deep right hip draw, stopping before the loose wrist flourish.'),
    'QuickSkill': _cut('DK2_B1', 3, 14, 18, 26, False,
        'Fast high horizontal snap, off arm opens as counterweight.'),
    'QuickFollow': _cut('SwordV2_1_2', 3, 16.6, 22, 31, True,
        'Drive a rising two-handed cut through the forward opening.', blade_yaw_degrees=10.),
    'SprintAttack': _cut('HS1_Slash5', 3, 20.75, 28.25, 39.05, True,
        'Moving draw from the left hip, drive forward and finish high with the point clear.'),
    'ChordLunge': _cut('HS1_Stab4', 2, 26, 32, 40, True,
        'High chamber to extended two-hand thrust with a long leading step.'),
    'ShortDash': _cut('HK_Slash8', 3, 12, 16, 20, True,
        'Keep only the coiled shoulder drive before the rising slash.'),
    'Kick': _cut('HK_Kick1', 12, 16, 23, 35, False,
        'Lead with the right foot, keep the blade clear until both feet replant.'),
    'ChargeRelease': _cut('HS1_1', 9, 24.8, 29, 31, True,
        'Use the exact held shoulder pose, then a single low cleave. Omit the reversal.'),
    'Finisher': _cut('HK_Slash3', 0, 31, 42, 56, True,
        'Sustained two-hand overhead preparation, vertical impact, then low brace.'),
    'AirLight': _cut('HS1_JumpAttack3', 9, 19, 24, 30, False,
        'Descending cross-body snap with trailing foot ready for landing.'),
    'AirHeavy': _cut('HS1_JumpAttack1', 12, 22, 29, 38, True,
        'Overhead from the apex to a full crouched two-hand landing.'),
    'DownCut': _cut('DK_C02', 5, 11, 17, 25, False,
        'Short fall into a single low extended landing cut.'),
    'Flurry_1': _cut('HS1_1', 12, (24.8, 37), 41, 45, True,
        'First pair of the four-contact phrase. Low sweep then reverse across the ribs.'),
    'Flurry_2': _cut('HS1_1', 41, (52.9, 67.15), 78, 85, True,
        'Two contacts from the same continuous phrase. Follow the gripping palm until it opens.'),
    'Flurry_3': _cut('SwordV2_2_3', 10, 19.95, 27, 36, True,
        'Collect the lifted wrist into a diagonal cut and follow it into the next rotation.', lead_from=13.5),
    'Flurry_4': _cut('HS1_Slash6', 1, 19, 23, 26, True,
        'Turn through a full waist-height sweep and release the off hand on exit.'),
    'Bash1': _cut('DGS_B1', 8, 17.5, 24, 30, True,
        'Long crossing diagonal with planted lead leg and weight behind the edge.', settle_on_combo=True),
    'Bash2': _cut('DGS_B2', 0, 11.7, 17, 27, True,
        'Reverse the first diagonal up and through the opposite shoulder.', settle_on_combo=True),
    'Bash3': _cut('DGS_B4', 3, 23, 29, 40, True,
        'Open the chest for a high rotational cut before the heavy finish.', settle_on_combo=True),
    'Bash4': _cut('DGS_B5', 0, 17.25, 25, 41, True,
        'Two-hand vertical breaker. Stay down through the impact.'),
    'Twin1': _cut('KT3_C1', 4, 22.35, 28, 38, True,
        'Long two-hand turning crosscut, settle into a deep right-hand exit.'),
    'Twin2': _cut('KT3_C2', 0, 16.9, 23, 32, True,
        'Carry the first low exit into a steep opposite cut, both hands on the hilt.'),
    'GroundGush': _cut('DGS_C2', 1, 20, 27, 41, True,
        'Grounded two-hand spike driving into the floor ahead of the feet.'),
    'Focus': _cut('DGS_Buff', 0, 15, 27, 44, False,
        'Open the one-hand guard away from the neck while the left palm channels.',
        blade_yaw_degrees=30.),
    'Mend': _cut('HK_Impact', 1, 16, 28, 39, True,
        'Draw the blade close and hold a centered two-hand salute through the healing pulse.'),
    'Haste': _cut('KT3_Intro', 1, 17, 25, 35, False,
        'Short right-wrist flourish and low reset, no leg displacement.'),
}


# Directional variants keep the existing skill keys and motion profiles.
VARIANTS = {
    # Drawn cuts, lateral pairs and low evasive entries. L and R describe travel.
    'Flash': _cut('PS_C', 20, 27.85, 32.83, 37.63, False,
        'Take only the low return of the advancing cross, one hand open at waist height.'),
    'Overtake': _cut('DGS_C3', 4, 18.3, 23, 32, True,
        'Recover from a deeply folded guard into a rising two-hand draw and release the off hand late.'),
    'Crescent': _cut('HK_2', 18, 28.6, 30.65, 33.53, True,
        'Enter the last turn at the coiled hip and release a flat two-hand edge below the belt.'),
    'Breakout': _cut('DK_B03', 3, 11, 16, 23, True,
        'Short rising counter out of a crouch. Gather both palms through the low crossing.'),
    'Refract': _cut('DK_B03', 4.8, 10.95, 17, 23, True,
        'Reorient on a rising two-handed edge, settle back into the compressed stance.'),
    'ThirdFlash': _cut('HK_3', 8, 18.9, 20.4, 21.66, True,
        'One level two-hand cut across the new line. Stop before the quick reversal.'),
    'Quiet': _cut('KT3_D2', 1, 12, 14, 17.5, False,
        'A short floor-skimming return. End before the source turns into a jump.'),
    'Flashpoint': _cut('SwordV2_Slash2', 9.5, 20.25, 23.25, 25.5, False,
        'Counter out of the folded right shoulder into a single rising one-hand cut.'),
    'Emerge': _cut('HS1_Slash4', 1, 13, 19, 25, False,
        'Compact rotational draw and a high one-hand finish.'),
    'DrawL': _cut('DK2_A3', 5, 19.75, 25, 32, True,
        'Turn through a low draw on the left flank.'),
    'DrawR': _cut('DK2_C2', 0, 8.3, 14, 21, True,
        'Drive the point to the right from a low gathered stance.'),
    'FlankL': _cut('SwordV2_3_1', 6, 16.1, 22, 28, False,
        'Low fast left sweep, torso follows the hips.'),
    'FlankR': _cut('HS1_Slash1', 0, 10, 15, 22, False,
        'Pivot out to the right with an extended high line.'),
    'WeaveL': _cut('SwordV2_2', 4, (13.75, 29.8), 34, 38, False,
        'Left-leading double cut with opposing hand and hip motion.'),
    'WeaveR': _cut('DK_D', 7, (17.6, 29.83), 33, 35, True,
        'Right-leading double cut, stop below the knee before the next upswing.'),
    'Slipcut': _cut('HK_Slash2', 6, 16.85, 22, 27, False,
        'Tight shoulder cut, release to the right.'),
    'Mirror': _cut('HS1_Slash2', 9.5, 18.2, 24, 30, True,
        'Diagonal sweep spilling across the left hip.'),
    'Vault': _cut('SwordV2_3_2', 12, 15.6, 22, 32, False,
        'Finish the second passing sweep as the feet come back under the hips.'),
    'Split': _cut('HK_Slash6', 4, 14, 19, 26, False,
        'One-hand diagonal with a low left palm finish.'),
    'HookL': _cut('KT3_D1', 7, 18.65, 24, 31, True,
        'Catch the left flank with a long low arc.'),
    'HookR': _cut('HK_5', 29.25, 35.2, 38.68, 44.68, False,
        'Use the final turn out of a low shoulder pivot. Omit the earlier ground hold.'),
    'Sidewind': _cut('PS_C4', 2, 9, 11, 12.5, False,
        'Low leftward pass, release the arm before the source leaves the floor.'),
    'RailL': _cut('DK2_C1', 8, 18.3, 24, 31, True,
        'Uncoil across the left lane on a long descending diagonal.'),
    'RailR': _cut('PS_B1', 2, 15.72, 17.9, 20.25, True,
        'Hip draw into a fast rightward horizontal crossing.'),
    'FootL': _cut('SwordV2_2_1', 8, 14, 19, 24, False,
        'Short descending crosscut for a close left sidestep.'),
    'FootR': _cut('SwordV2_2_2', 8, 13.3, 18, 23, False,
        'Short returning crosscut for a close right sidestep.'),
    'RakeL': _cut('HS1_Slash3', 6, 16.45, 24, 30, False,
        'Rake low to the left, release the supporting arm.'),
    'RakeR': _cut('HK_Slash5', 29, 34.4, 41, 50, False,
        'Take the back half of the one-hand turn, ending low as the rear foot lands.'),
    'BreakL': _cut('HK_Slash6', 7, 14, 20, 30, False,
        'Open the off arm and drop a long diagonal across the new left lane.'),
    'BreakR': _cut('KT3_C1', 7, 22.4, 27, 34, True,
        'Turn onto the right flank with a level two-handed cut.'),

    # One decisive blade contact on long travel. A second contact requires a second actual hit window.
    'Horizon': _cut('HK_Slash8', 5, 25, 31, 39, False,
        'Low sprint entry opening into an ascending draw.'),
    'Fork': _cut('DK_A03', 1, 15.2, 17.18, 18.38, True,
        'First diagonal of the turning phrase. Stop before the next drop, one cut over two strides.'),
    'Traverse': _cut('SwordV2_Slash2', 27, 36.1, 43, 53, False,
        'Release the second one-handed level sweep from the high turn.'),
    'Sundering': _cut('SwordV2_Slash2', 9.5, 20.25, 23.25, 25.5, False,
        'Turn the edge up and out through the gap. Cut away before the second attack.'),
    'MistIn': _cut('SwordV2_1_1', 8, 13, 17, 20, True,
        'Slip into a forward crouch, stop before the rising cut.'),
    'MistOut': _cut('SwordV2_Evade_Back', 5, 11, 17, 20, False,
        'Release the low retreat before the donor folds the hilt across the thigh.'),
    'Dawn': _cut('SwordV2_1_1', 8, 26.55, 33, 41, True,
        'Forward rush rising out of a low draw.'),
    'Chase': _cut('DK_B02', 3, 19.35, 24, 32, False,
        'Drive out of a low shoulder coil to one rising cut at the end of the approach.'),
    'Skip': _cut('HS1_Slash5', 10, 20.75, 26, 34, True,
        'Enter on a loaded two-hand hip draw and carry the blade high through the next pack.'),
    'Glide': _cut('HK_Slash8', 4, 10, 14, 17, True,
        'Low forward glide ending in a loaded draw, blade still held in reserve.'),
    'LongNight': _cut('DGS_B3', 10.8, 17.85, 24, 34, True,
        'Lift out of a deeply braced hip turn. Return both hands toward the far shoulder.'),
    'Pursuit': _cut('DGS_A1', 15, 19.4, 26, 37, False,
        'Drop the point on the forward step, then recover the weight above the planted leg.'),
    'VeilL': _cut('HK_Slash6', 5, 8, 10, 11, False,
        'Coil the free shoulder to the left. Stop before the cut.'),
    'VeilR': _cut('HK_Slash2', 4, 8, 11, 13, False,
        'Slip right under a raised guard. No contact on this step.'),
    'ShadeL': _cut('DK2_C1', 5, 9, 12, 14, True,
        'Gather both hands above the shoulder and travel left without striking.'),
    'ShadeR': _cut('HS1_Slash5', 3, 10, 14, 17, True,
        'Compact low right-side entry, stop at the loaded hip.'),
    'Phantom': _cut('DK_A', 8, (16.8, 26.9), 32, 39, True,
        'Two visible crossings on the two rushing contacts, rising right then returning left.'),
    'Undertow': _cut('PS_C', 9, (16.8, 27.7), 31.14, 35.14, False,
        'One-hand diagonal opener and low reverse cut. End before the following kick.'),

    # Long point extensions, crossing entries and the grounded counter.
    'Pierce': _cut('HS1_Stab2', 5, 17, 22, 33, False,
        'Extend the point toward the center of the lane with the lead hand.'),
    'Afterstep': _cut('DGS_Skill_E', 38, 50.95, 58, 63, True,
        'Drive the point diagonally from low right through center. Rejoin the second palm on exit.'),
    'Skewer': _cut('DK2_D2', 6, 24, 31, 38, True,
        'Crossed wrist preparation and planted point.'),
    'Needle': _cut('HS1_Stab2', 3, 16.65, 22, 29, False,
        'Quick direct point with a small lead step.'),
    'Riposte': _cut('HS1_Stab3', 4, 16, 21, 26, False,
        'High single-hand return from a compact chamber.'),
    'HollowThrust': _cut('HS1_Stab4', 11, 26, 32, 39, True,
        'Lift the hilt then drive down into a long point.'),
    'NeedleRain': _cut('HS1_Stab1', 16, 32, 39, 54, False,
        'One long reaching thrust. The off hand balances the extension through the visual pulses.'),
    'Eclipse': _cut('SwordV2_2_3', 12, 20, 25, 32, True,
        'Commit to a steep traveling crosscut with a low planted exit.'),
    'Gate': _cut('SwordV2_Slash3', 3, 17.4, 19, 20, False,
        'One high descending crosscut. Release before the second sweep in this performance.'),
    'Converge': _cut('HS1_Slash2', 7.5, 18.2, 24, 31, True,
        'Both hands converge and finish left of the stance.'),
    'Stitch': _cut('SwordV2_1_2', 3, 16, 23, 31, True,
        'Step through a rising crossing thrust and return to front guard.'),
    'Crossing': _cut('SwordV2_Slash3', 6, 17.4, 18.96, 21.36, False,
        'Open the first diagonal directly from the traveling shoulder.'),
    'Still': _cut('SwordV2_Slash3', 22, 27, 33, 42, False,
        'Resolve the second diagonal from the planted guard, free arm extended.'),
    'Ward': _cut('HK_Block', 3, 12, 21, 29, False,
        'Catch on an upright blade, slight recoil and guarded exit.'),
    'Sheath': _cut('DGS_C1', 7, 13.5, 19, 30, True,
        'Lead with the short hilt push. Both hands arrest the blade low in front.'),

    # Retreats keep eyes and blade facing the threat. No reversed playback.
    'Sever': _cut('DK2_A2', 0, 7.2, 14, 26, True,
        'Retreat under a descending counter, free hand opens late.'),
    'Reflux': _cut('DGS_A2', 32, 46.8, 53, 61, False,
        'One open-arm reverse pass across the front, before the shoulder carry returns.'),
    'HalfMoon': _cut('HK_Slash2', 5.5, 16.85, 21, 27, False,
        'Sweep a low right half-circle with the support arm clear of the belt.'),
    'Reprise': _cut('HK_3', 5, 18.95, 21, 22.6, True,
        'Receive the retreat with the blade folded back and gather both hands into a level crosscut.'),
    'Ebb': _cut('KT3_B2', 0, 11.3, 17, 24, True,
        'Sink into the backward step, then raise the point in a low two-handed counter.'),
    'Dusk': _cut('KT3_C2', 8, 16.9, 23, 32, True,
        'Recover backward beneath a high descending cut.'),
    'Backlash': _cut('KT3_B3', 4, 13.1, 19, 26, True,
        'Backstep, then drive straight down to stop pursuit.'),
    'KickMoon': _cut('PS_C3', 3, 13, 17, 21, False,
        'Continue from the kicking leg into a low passing cut as the foot returns.'),
    'Scatter': _cut('SwordV2_Slash1', 4, 17.5, 22, 28, True,
        'Release from the compact two-hand chamber to a short opening slash.'),
    'FinalEdge': _cut('DGS_B5', 4, 17.5, 26, 41, True,
        'Plant the last retreat under a two-hand vertical drop and brace near the floor.'),
    'Recall': _cut('DK_B03', 22, 30.5, 35, 41, False,
        'Use the delayed high return of the draw. Release the left palm as the body rises.'),
    'Reverse': _cut('DK_D03', 7, 15.42, 23, 33, True,
        'Turn the raised guard over into a steep returning cut, without reversing time.'),
    'RearArc': _cut('SwordV2_4', 6, 13.85, 17, 21, False,
        'Sweep across the opening on the retreat with a slight downward angle.'),
    'WakeWave': _cut('DGS_A2', 4, 22, 25, 31, False,
        'One sweeping return on a retreating base.'),
    'CrossBack': _cut('DGS_A2', 38, 47.2, 53, 61, False,
        'Release the returning edge with an open chest and a quick exit on the rear foot.'),
    'Fade': _cut('KT3_E1', 3, 13.9, 15.85, 17.77, False,
        'One descending cut across the front with the free arm trailing on retreat.'),
    'Vacate': _cut('PS_C4', 2, 9, 11, 13, False,
        'Skim the low line at the start of the withdrawal and stop before lift-off.'),
    'Fold': _cut('HK_4', 81, 83.9, 88, 92, False,
        'Cut cleanly across the return lane on the second crossing.'),
    'ScatterStep': _cut('DGS_Skill_E', 12, 28, 33, 39, False,
        'Drive a wide rising fan from a low shoulder pivot. Omit the second rising pass.'),
    'Moonset': _cut('HK_Slash2', 8, 16.8, 21, 26, False,
        'Brace and recover the short low turn across the retreating stance.'),

    # Spins and heavy releases. Suppress follow-up flourishes beyond each exit.
    'Orbit': _cut('HS1_Slash6', 2, 19, 25, 32, True,
        'Full spinning draw at torso height.'),
    'Sweep': _cut('DGS_A3', 24, 40.35, 45, 53, False,
        'Extend from the back hip in one long low sweep with the off arm open.'),
    'Turning': _cut('HK_Slash5', 10, 20.1, 22.38, 24.18, False,
        'Turn the leading shoulder through a level cut before the second blade pass.'),
    'HaloL': _cut('DGS_A3', 25, 40.35, 46, 53, False,
        'Arc from low right through left as the body rises on the crossing.'),
    'HaloR': _cut('HS1_Slash4', 0, 13.05, 19, 27, False,
        'Compact one-hand turn high across the shoulder, opposite the low left orbit.'),
    'Revolve': _cut('KT3_C1', 5, 22.4, 28, 36, True,
        'Rolling upper body and low right exit.'),
    'Gyre': _cut('HK_5', 29.1, 35.1, 42, 50, False,
        'Cut through the last loaded turn, before the shoulder settles into carry.'),
    'Corona': _cut('DGS_B4', 14, 23, 31, 40, True,
        'High heavy arc over a planted step.'),
    'Void': _cut('SwordV2_HeavyAttack', 30.5, 34.35, 39, 44, False,
        'Bring the horizontal swing through its fastest arc on arrival.'),
    'Collapse': _cut('DK2_A3', 7, 19.7, 29, 37, True,
        'Planted low sweep with a wide finish.'),
    'BlackSun': _cut('DGS_B4', 14, 23, 25.56, 28.44, True,
        'Wide upper rotation loaded on both hands.'),
    'Spiral': _cut('DGS_Skill_F', 20, 28.2, 32, 36, True,
        'One ascending rotation from the two-hand coil. Stop before the repeated flourish.'),
    'WindL': _cut('KT3_D1', 6, 18.65, 25, 34, True,
        'Long low left spin.'),
    'WindR': _cut('SwordV2_3_2', 11.5, 15.7, 22, 32, False,
        'Slip into the second horizontal pass and balance the point on the right exit.'),
    'Rift': _cut('HK_3', 26.2, 32.3, 38, 50, True,
        'Center the two-hand vertical break from the final turn of the three-cut phrase.'),
    'Nightfall': _cut('HK_Slash7', 12, 35.55, 44, 58, True,
        'Gather the blade low, lift both hands and commit to a steep turning ground cut.', lead_from=2),
    'StarRun': _cut('DK_A03', 23, 31.4, 37, 40, True,
        'Use the second descending cross of the spinning phrase, with a long low finish.'),
    'SkyDivide': _cut('HK_JumpAttack2', 19, 24.95, 28, 34, True,
        'From the descending phase only, land the heavy cut in front of the lead foot.'),
    'StarFall': _cut('DK_D02', 0, 10.2, 17, 26, True,
        'Step down across the leading knee, leaving the point low through the rupture.'),
    'Rupture': _cut('DGS_B5', 5, 17, 24, 40, True,
        'Drive through the breach and hold the floor.'),
    'FallingStar': _cut('HK_Slash1', 6, 24, 30, 38, False,
        'Descend with a fully extended sword arm.'),
    'Zenith': _cut('DGS_C2', 1, 20.08, 29, 44, True,
        'Long planted downward spike. Brace against the floor through the release.'),
    'Downstroke': _cut('HK_Slash4', 2, 14, 18, 23, True,
        'One compact overhead blow. Keep the rebound clear of the traveling leg.'),
    'Hammer': _cut('KT3_B3', 3, 13.15, 20, 29, True,
        'Drop to a braced kneel on the last vertical strike.'),
    'Wake': _cut('HS1_Slash2', 9, 18.22, 24, 33, True,
        'Closing overhead falling across the left side.'),
}


_AUXILIARY = {
    # Movement, stances, held phases and equipment. Impact is the synchronization point.
    'Draw': _cut('DGS_GetSword', 0, 18, 28, 38, False,
        'Back-grip pickup. The equipment pass clears the shoulder and meets Stance_Ready.'),
    'Sheathe': _cut('DGS_PutSword', 0, 14, 25, 35, False,
        'Release the off-hand from Stance_Ready, stow the hilt and lower the free arm.'),
    'MovementDash': _cut('DK2_Run_F', 0, 6, 14, 21, False,
        'Full forward stride under the dash, no roll or extra strike.'),
    'ChargeStart': _cut('HS1_RaiseWeapon', 0, 9, 14, 17, True,
        'Gather front guard and lift onto the right shoulder.'),
    'ChargeLoop': _cut('HS1_Idle2', 0, 18, 34, 50, True,
        'Live two-hand shoulder hold that joins the first low sweep.'),
    'ReadyIdle': _cut('DK2_Idle', 0, 15, 30, 45, True,
        'Breathing base for the held two-hand ready and guard overlays.'),
    'ReadyForward': _cut('DK2_Walk_F', 0, 6, 21, 30, True,
        'Forward walk cycle under the held upper-body pose.'),
    'ReadyBackward': _cut('DK2_Walk_B', 0, 4, 19, 30, True,
        'Backpedal under the held upper-body pose.'),
    'ReadyLeft': _cut('DK2_Walk_L', 0, 7, 22, 30, True,
        'Left walk cycle, component-space positive X.'),
    'ReadyRight': _cut('DK2_Walk_R', 0, 7, 22, 30, True,
        'Right walk cycle, component-space negative X.'),
    'JumpUp': _cut('DK_C01', 0, 5, 9, 12, False,
        'Takeoff, right hand clear of the knee. Strip the ballistic pelvis rise.'),
    'JumpLoop': _cut('DK_C01', 12, 13, 14, 15, False,
        'Compact apex. Hold or ping-pong, omit ballistic height.'),
    'JumpLand': _cut('DK_C01', 21, 25, 27, 29, False,
        'Two-foot contact and knee recovery only.'),
    'Flurry4ReturnTravel': _cut('HS1_Slash6', 26, 33, 40, 46, False,
        'Continue the exact trailing wrist path into the relaxed stance.'),
    'BlockStart': _cut('HK_Block', 0, 9, 14, 18, False,
        'Raise the blade between opponent and torso.'),
    'BlockHit': _cut('HK_Block', 10, 15, 21, 26, False,
        'Short recoil with blade upright.'),
    'BlockEnd': _cut('HK_Block', 22, 30, 37, 46, False,
        'Lower the point before releasing the stance.'),
    'HitFront': _cut('DK_Hit_Front', 0, 4, 12, 25, False,
        'Short recoil while keeping the weapon hand intact.'),
    'HitBack': _cut('DK_Hit_Back', 0, 4, 12, 28, False,
        'Back impact without changing the sword hand.'),
    'GuardPose': _cut('DK2_B2', 31, 35, 37, 39, True,
        'Upright two-hand center guard during the recovery of the thrust.'),
    'LowPose': _cut('HK_Stab', 29, 33, 35, 37, True,
        'Hands ahead of the chest with the point low and to the right.'),
    # Sample the settled arms at source key 73/92. The breathing / walking
    # base owns the spine and legs, keeping the jump out of the carry pose.
    'ReadyPose': _cut('HS1_JumpAttack1', 34, 36.5, 38, 40, True,
        'Two-hand side guard with room for the forward lean at run onset.'),
}


# Pose donors are sampled once onto the breathing / directional base.
IDLE_POSES = {
    mode: (clip, clip.impact)
    for mode, clip in (
        ('Ready', _AUXILIARY['ReadyPose']),
        ('Guard', _AUXILIARY['GuardPose']),
        ('Low', _AUXILIARY['LowPose']),
    )
}


CLIPS = {**_BASE, **VARIANTS, **_AUXILIARY}

# Existing on-disk sequence suffixes differ from the gameplay roles. In
# particular Direct_Light01..03 drive E while BasicCut01..03 drive LMB.
_ALIASES = {
    'ForkL': 'Fork',  # Pre-consolidation track retained outside the active graph.
    'BasicCut01': 'Light01', 'BasicCut02': 'Light02', 'BasicCut03Ground': 'Light03',
    'Direct_BasicCut01': 'Light01', 'Direct_BasicCut02': 'Light02',
    'Direct_BasicCut03Ground': 'Light03',
    'Direct_Light01': 'Flurry_1', 'Direct_Light02': 'Flurry_2', 'Direct_Light03': 'Flurry_3',
    'Flurry4Travel': 'Flurry_4', 'Light04': 'Flurry_4', 'Light04Recovery': 'Flurry4ReturnTravel',
    'Direct_ShortDash_Travel': 'ShortDash', 'DownCutVertical': 'DownCut', 'GroundSkill': 'DownCut',
    'Buff': 'Focus', 'CastLeft': 'Mend', 'CastRight': 'Haste',
    'Cast_Buff': 'Focus', 'Cast_CastLeft': 'Mend', 'Cast_CastRight': 'Haste',
    'Direct_Buff': 'Focus', 'Direct_CastLeft': 'Mend', 'Direct_CastRight': 'Haste',
    'ArmedIdle02': 'ReadyIdle', 'ArmedIdle02_DirectBody': 'ReadyIdle', 'Stance_Ready': 'ReadyIdle',
    'Guard_Idle': 'ReadyIdle', 'Guard_Forward': 'ReadyForward', 'BlockLoop': 'ReadyIdle',
}
for _role in ('MovementDash', 'Draw', 'Sheathe', 'ChordLunge', 'QuickFollow', 'ChargeRelease',
              'Finisher', 'QuickSkill', 'RightAttack', 'ShortDash', 'SprintAttack'):
    _ALIASES['Direct_' + _role] = _role
for _direction in ('Forward', 'Backward', 'Left', 'Right'):
    for _key in ('Stance_' + _direction, 'GuardReady' + _direction):
        _ALIASES[_key] = 'Ready' + _direction
CLIPS.update({key: CLIPS[role] for key, role in _ALIASES.items()})
