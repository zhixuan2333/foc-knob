# Full assembly as CAD: the printed parts plus simple models of everything they hold.
#   uv run --python 3.12 --with build123d python assembly.py
# Writes assembly.step with named, coloured parts in three groups: rotor (turns), stand, sensor.
# Motor internals, board components and pin header are mock-ups. Sizes in mm, z = 0 is the
# motor's mounting face.
from math import cos, radians, sin
from pathlib import Path

from build123d import (Align, Axis, Box, Color, Compound, Cylinder, Pos, Rot, export_step, fillet)

import motor
import magnet_holder
import motor_stand as s

UP = (Align.CENTER, Align.CENTER, Align.MIN)
SPACER = 1.6
BOARD_TOP = -(s.PLATE_H + SPACER)
ORANGE, SKIN, GREY, STEEL, BLUE = "#e8853a", "#f2b27a", "#8b9099", "#c9ccd1", "#5b9bd5"


def cyl(x, y, z0, z1, d):
    return Pos(x, y, z0) * Cylinder(d / 2, z1 - z0, align=UP)


def screw(x, y, seat, d, length, head_d, head_h, up):
    """Phillips pan head screw; up = tip points up and the head hangs below the seat."""
    head = cyl(0, 0, 0, head_h, head_d)
    head = fillet(head.edges().group_by(Axis.Z)[-1], head_h * 0.6)
    for a in (0, 90):
        head -= Rot(0, 0, a) * Pos(0, 0, head_h * 0.45) * Box(head_d * 0.55, head_d * 0.14, head_h, align=UP)
    body = head + cyl(0, 0, -length, 0, d)
    return Pos(x, y, seat) * (Rot(180, 0, 0) * body if up else body)


def parts():
    """List of (name, group, colour, solid) in assembled position."""
    out = []
    add = lambda name, group, colour, solid: out.append((name, group, colour, solid))

    add("motor_bell", "rotor", ORANGE, motor.bell())
    holder, _, stick = magnet_holder.holder(motor.BORE, 4, 2, False)
    add("magnet_holder", "rotor", SKIN, Rot(180, 0, 0) * holder)
    magnet, half = cyl(0, 0, -stick, -stick + 2, 4), Pos(5, 0, 0) * Box(10, 10, 20)
    add("magnet_N", "rotor", "#c0392b", magnet & half)
    add("magnet_S", "rotor", "#2e5fb3", magnet - half)

    add("motor_base", "stand", GREY, motor.base())
    add("motor_stator", "stand", "#b87333", motor.stator())
    for name, colour, part in motor.details():
        add(name, "stand", colour, part)
    add("fixed_mount", "stand", BLUE, s.fixed_mount())
    add("tube", "stand", BLUE, Pos(0, 0, -s.PLATE_H - s.TUBE_H) * s.tube())
    for i, a in enumerate((0, 90, 180), 1):
        r = motor.BASE_PITCH[(i-1)%2]/2
        x, y = r * cos(radians(a)), r * sin(radians(a))
        add(f"M2.5x5_{i}", "stand", STEEL, screw(x, y, -s.MOTOR_SEAT, 2.5, 5, 5, 2.1, True))
    for i, (x, y) in enumerate(s.M3_POS, 1):
        add(f"M3x8_{i}", "stand", STEEL, screw(x, y, -s.BOSS_H, 3, 8, 6, 2.4, False))

    add("spacer", "sensor", "#7fc8a9",
        Pos(0, 0, BOARD_TOP) * s.spacer(SPACER, s.SPACERS.index(SPACER) + 1))
    board = Pos(0, 0, BOARD_TOP - 1.6) * Box(23, 23, 1.6, align=UP)
    for x, y in s.CORNERS:
        board -= cyl(x, y, BOARD_TOP - 1.6, BOARD_TOP, 2.1)
    header = Pos(0, -6.6, BOARD_TOP - 4.1) * Box(12.7, 2.5, 2.5, align=UP)
    for i in range(5):
        pin = Pos((i - 2) * 2.54, -6.6, BOARD_TOP - 13) * Box(0.64, 0.64, 14.2, align=UP)
        board, header = board - pin, header - pin
        add(f"pin_{i + 1}", "sensor", "#d4b04a", pin)
    add("MT6701_board", "sensor", "#2c4fa3", board)
    add("MT6701_chip", "sensor", "#222222", Pos(0, 0, BOARD_TOP) * Box(5, 4, 1.5, align=UP))
    add("pin_header", "sensor", "#333333", header)
    length = s.board_screw_length(SPACER)
    for i, (x, y) in enumerate(s.CORNERS, 1):
        add(f"M2x{length}_{i}", "sensor", STEEL,
            screw(x, y, BOARD_TOP - 1.6, 2, length, 4, 1.6, True))
    return out


if __name__ == "__main__":
    groups = {}
    for name, group, colour, solid in parts():
        solids = solid.solids()
        assert len(solids) == 1 and solid.is_valid, name
        solids[0].label, solids[0].color = name, Color(colour)
        groups.setdefault(group, []).append(solids[0])
    tree = Compound(label="foc_knob", children=[Compound(label=g, children=c) for g, c in groups.items()])
    export_step(tree, str(Path(__file__).parent / "assembly.step"))
    print({g: len(c) for g, c in groups.items()})
