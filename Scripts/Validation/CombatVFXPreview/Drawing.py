"""Local-space drawing adapter for short, isolated PIE skill studies."""

import math
import unreal as u


class Drawing:
    MODES = {"flat": 0, "body": 1, "thread": 2, "soft": 3, "dust": 4}

    def __init__(self, world, pawn, kit):
        self.world, self.pawn, self.kit = world, pawn, kit
        self.forward = pawn.get_actor_forward_vector()
        self.right = pawn.get_actor_right_vector()
        height = pawn.get_component_by_class(u.CapsuleComponent).get_scaled_capsule_half_height()
        self.origin = pawn.get_actor_location() - u.Vector(0, 0, height)
        self.offset = self.origin - kit["origin"]
        self.terrain = {}
        self.contact = None
        self.peak = 0

    def ground(self, x, y):
        key = (round(x, 1), round(y, 1))
        if key not in self.terrain:
            pos = self.origin + self.forward * x + self.right * y
            skip = [self.pawn] + ([self.kit["target"]] if "target" in self.kit else [])
            result = u.SystemLibrary.line_trace_single_for_objects(
                self.world,
                pos + u.Vector(0, 0, 130),
                pos - u.Vector(0, 0, 300),
                [u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],
                False,
                skip,
                u.DrawDebugTrace.NONE,
                True,
            )
            hit = result.to_tuple() if result else None
            self.terrain[key] = hit[4].z - self.origin.z if hit and hit[0] and hit[6].z > 0.57 else None
        return self.terrain[key]

    def vertex(self, pos, x, y, color, opacity, mode, seed):
        a, b, c = pos
        self.vs.append(self.offset + self.forward * a + self.right * b + u.Vector(0, 0, c))
        self.uv.append(u.Vector2D(0.003 + 0.994 * x + int(seed * 31), self.MODES[mode] + 0.003 + 0.994 * y))
        rgb = [math.sqrt(min(1.0, max(0.0, v / 16.0))) for v in color]
        self.colors.append(u.LinearColor(*rgb, min(1.0, max(0.0, opacity))))

    def strip(self, rows, mode, seed=0.0):
        n = len(rows[0])
        for i, row in enumerate(rows):
            assert len(row) == n
            for j, vertex in enumerate(row):
                k = len(self.vs)
                self.vertex(*vertex, mode, seed)
                if i and j:
                    self.indices.extend((k - n - 1, k - 1, k, k - n - 1, k, k - n))

    def card(self, center, half_axis_u, half_axis_v, color, opacity, mode="soft", seed=0.0):
        k = len(self.vs)
        for x, y in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            p = tuple(a + b * x + c * y for a, b, c in zip(center, half_axis_u, half_axis_v))
            self.vertex(p, 0.5 + 0.5 * x, 0.5 + 0.5 * y, color, opacity, mode, seed)
        self.indices.extend((k, k + 1, k + 2, k, k + 2, k + 3))

    def tri(self, a, b, c, color, opacity):
        for p in (a, b, c):
            self.indices.append(len(self.vs))
            self.vertex(p, 0.5, 0.5, color, opacity, "flat", 0.0)

    def render(self, draw, t, now):
        self.vs, self.uv, self.colors, self.indices = [], [], [], []
        target = self.kit.get("target")
        if (
            target
            and not self.contact
            and target.get_editor_property("strike_stats").get_editor_property("hit_count")
        ):
            delta = target.get_actor_location() - self.origin
            dot = u.MathLibrary.dot_vector_vector
            self.contact = (now, (dot(delta, self.forward), dot(delta, self.right), delta.z + 24))
        hit = (now - self.contact[0], self.contact[1]) if self.contact else None
        draw(self, t, hit)
        self.peak = max(self.peak, len(self.vs))
        mesh = self.kit["comp"]
        if self.indices:
            mesh.create_mesh_section_linear_color(
                0, self.vs, self.indices, [], self.uv, [], [], [], self.colors, [], False
            )
        else:
            mesh.clear_all_mesh_sections()
