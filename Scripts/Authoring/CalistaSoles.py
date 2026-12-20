"""Recompute section-specific contact after rebuilding the combined leader mesh."""
import json
import unreal as u
from CalistaOutfit import slot


def bake(mesh):
    slots = [slot('Boots'), slot('SkinFeet')]
    feet = ['foot_l', 'foot_r']
    data = json.loads(u.Project_JPlayerLocomotionLibrary.author_section_foot_support(
        mesh, *feet, slots, 0.7, 0.15, 10.0))
    expected = {(slot, foot) for slot in slots for foot in feet}
    if not data.get('completed') or {(s['slot'], s['foot']) for s in data['soles']} != expected:
        raise RuntimeError(f'Invalid Calista contact surfaces {data}')
    return data
