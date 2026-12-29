# Magnet holder that plugs into the hollow shaft from the stator (base) side.
#   uv run --with build123d python magnet_holder.py
# Writes magnet_holder.stl and .step with one holder per bore, side by side and turned
# head-down (pocket on the bed, stem up), so no supports are needed.
# All sizes in mm.
import argparse
from math import cos, radians
from pathlib import Path

from build123d import (Align, Box, Cylinder, Compound, Pos, Cone, RegularPolygon, Rot, export_step,
                       export_stl, extrude)

UP = (Align.CENTER, Align.CENTER, Align.MIN)

STEM_LEN = 7.0      # inside the shaft
STEM_GRIP = 0.10    # tip is this much larger than the bore; the slits let it flex
SLIT = 1.2
COLLAR_H = 1.0      # only this rests on the shaft end, so the head clears the stator
COLLAR_EXTRA = 1.2  # collar diameter = bore + this
FLOOR = 1.0
WALL = 1.0
CLEARANCE = 0.10    # added to the magnet size (on-edge pocket)
HEX_FIT = 0.0       # hexagon across flats minus magnet diameter: the six flats grip, no glue
HEX_DEPTH = 0.2     # extra depth, so a sagging pocket ceiling cannot push the magnet out
MOUTH = 0.4         # chamfer at the pocket opening, clears the squashed first layer


def holder(bore, magnet_d, magnet_t, on_edge=True):
    """z = 0 is the end of the shaft. The stem points down, the magnet up."""
    if on_edge:  # ordinary disc standing on its rim
        w, l, depth = magnet_t + CLEARANCE, magnet_d + CLEARANCE, magnet_d
        head_d = (w**2 + l**2) ** 0.5 + 2 * WALL
        pocket = Box(l, w, depth + 1, align=UP)
    else:  # diametrically magnetised disc lying flat
        depth = magnet_t
        head_d = magnet_d + CLEARANCE + 2 * WALL
        flat = (magnet_d + HEX_FIT) / 2
        depth += HEX_DEPTH
        head_d = 2 * (flat / cos(radians(30)) + WALL - 0.1)
        pocket = extrude(RegularPolygon(flat, 6, major_radius=False), depth + 1)
        mouth_r = flat / cos(radians(30))
        pocket += Pos(0, 0, depth - MOUTH) * Cone(mouth_r - MOUTH, mouth_r + 0.1, MOUTH + 0.1, align=UP)

    collar_d = bore + COLLAR_EXTRA
    head_d = max(head_d, collar_d)  # no overhang when printed head-down

    tip_r, root_r = (bore + STEM_GRIP) / 2, (bore - 0.15) / 2
    lead = 0.8
    stem = Pos(0, 0, -STEM_LEN + lead) * Cone(tip_r, root_r, STEM_LEN - lead, align=UP)
    stem += Pos(0, 0, -STEM_LEN) * Cone(tip_r - 0.5, tip_r, lead, align=UP)
    slit = Pos(0, 0, -STEM_LEN) * Box(bore * 2, SLIT, STEM_LEN - 1.0, align=UP)
    stem -= slit
    stem -= Rot(0, 0, 90) * slit

    collar = Cylinder(collar_d / 2, COLLAR_H, align=UP)
    head = Pos(0, 0, COLLAR_H) * Cylinder(head_d / 2, FLOOR + depth, align=UP)
    part = stem + collar + head - Pos(0, 0, COLLAR_H + FLOOR) * pocket
    return part, head_d, COLLAR_H + FLOOR + depth


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--bore", type=float, nargs="+", default=[5.0, 5.2, 5.4])
    p.add_argument("--magnet", nargs="+", default=["4x2"], help="diameter x thickness")
    p.add_argument("--on-edge", action="store_true", help="ordinary disc magnet standing on its rim")
    a = p.parse_args()

    out = Path(__file__).parent
    stl, step = out / "parts/stl", out / "parts/step"
    for d in (stl, step):
        d.mkdir(parents=True, exist_ok=True)
    plate = []
    for row, magnet in enumerate(a.magnet):
        magnet_d, magnet_t = map(float, magnet.split("x"))
        for col, bore in enumerate(a.bore):
            part, head_d, height = holder(bore, magnet_d, magnet_t, a.on_edge)
            upright = Pos(0, 0, height) * Rot(180, 0, 0) * part
            plate.append(Pos(col * 16, -row * 16, 0) * upright)
            file = f"magnet_holder_{magnet}_bore{bore:.1f}"
            export_stl(upright, str(stl / f"{file}.stl"))
            export_step(upright, str(step / f"{file}.step"))
            print(f"magnet {magnet} bore {bore:g}: solids={len(part.solids())} valid={part.is_valid} "
                  f"head d={head_d:.1f}, sticks out {height:.1f} below the shaft end")
    export_stl(Compound(plate), str(out / "magnet_holder.stl"))
    export_step(Compound(plate), str(out / "magnet_holder.step"))
