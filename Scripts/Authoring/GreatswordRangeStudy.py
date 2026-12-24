"""Candidate dimensions for the player-camera range study. Distances are centimetres.

The preview uses the existing authority contact notifies. Run through the QA capture
before promoting a candidate to GreatswordRoutes and baking the affected assets.
"""
from math import cos, pi, radians, sin

from GreatswordRoutes import arc, line


SWEEPS = {"G01": (825., 138.), "G25": (850., 164.)}
FINISH_AXIS = 1090.
FINISH_HALF_WIDTH = 330.
PASS_HALF_WIDTH = 475.


def contact_shapes(art):
    """Use the same metre-based stroke builders as the production authoring path."""
    if art in SWEEPS:
        radius, angle = SWEEPS[art]
        return arc(radius / 100., angle)
    if art == "G26":
        return line(0., FINISH_AXIS / 100., FINISH_HALF_WIDTH / 100.)
    if art == "G08":
        return line(0., .35, PASS_HALF_WIDTH / 100.)
    raise ValueError(art)


def sweep_position(art, progress):
    """The stroke travels through the sector. Only its advancing crest nears the rim."""
    reach, angle = SWEEPS[art]
    reverse = art == "G25"
    phase = 1. - progress if reverse else progress
    theta = radians(angle * (phase - .5))
    radius = reach * (.54 + .43 * sin(pi * progress) ** .72 + .09 * progress)
    radius = min(radius, reach * .98)
    height = (-94. + 290. * progress ** 1.65 + 52. * sin(pi * progress)
              if reverse else -24. + 102. * sin(theta) + 37. * sin(2. * theta))
    return radius * cos(theta), radius * sin(theta), height


def finish_position(progress, branch):
    """A broad near fold opens first. A second fold carries the force into depth."""
    s = progress
    if branch == 0:
        across = sin(.5 * pi * min(1., s / .78))
        depth = 54. + FINISH_AXIS * (.19 * s + .77 * s ** 2.1)
        lateral = FINISH_HALF_WIDTH * (-.99 + 1.91 * across ** 1.28)
        height = -48. + 207. * sin(pi * s * .94) - 87. * s
    else:
        depth = 86. + FINISH_AXIS * (1.08 * s + .08 * sin(pi * s))
        lateral = FINISH_HALF_WIDTH * (-.77 + 1.32 * s - .24 * sin(2. * pi * s))
        height = -63. + 255. * sin(pi * s * .83) - 54. * s
    return depth, lateral, height
