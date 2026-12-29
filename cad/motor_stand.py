# Stand that holds the motor on top and the MT6701 board centred under the shaft.
#   uv run --python 3.12 --with build123d python motor_stand.py
# Writes motor_stand.stl and .step: fixed mount, tube and four spacer frames, laid out for
# printing without supports. Each part also goes to parts/ on its own. All sizes in mm; z = 0 is the motor's mounting face.
from math import cos, radians, sin
from pathlib import Path

from build123d import (Align, Box, ThreePointArc, Compound, Cylinder, Plane, Polyline, Pos, Rot,
                       RectangleRounded, Axis, fillet, chamfer, SlotCenterToCenter, export_step, export_stl, extrude, make_face)

UP = (Align.CENTER, Align.CENTER, Align.MIN)

R_OUT = 24.0
BOSS_R, BOSS_H = 11.5, 2.8   # clearance under the fixed base for a single layer of leads
DISC_H = 2.5
PLATE_H = BOSS_H + DISC_H
SHAFT_HOLE = 10.0
WIDE_BORE = 13.0              # 0.75 radial clearance around the photo's silver ring
WIDE_PITCH = 19.0             # measured motor only, fixed M2.5 screw locations

MOTOR_R = (8.0, 9.5)         # 16 and 19 mm hole spacing, one slot covers both
MOTOR_SLOT = 3.3             # M2 (with washer), M2.5 or M3
MOTOR_HEAD = 6.4
MOTOR_SEAT = 2.7             # plastic under the screw head: M2.5x5 goes 2.3 into the motor

BOARD = 8.625                # half the MT6701 board's hole spacing, measured from a photo
BOARD_PILOT = 1.8            # M2 screws cut their own thread, no nuts or inserts
SPACER_HOLE = 2.2            # snug, so a spacer doubles as a gauge for the hole spacing
PILLAR_D, PILLAR_TOP = 6.8, -0.5

M3_R, M3_ANGLES = 20.5, (90, 210, 330)
TUBE_H, TUBE_WALL = 32.0, 2.6
SPACERS = (1.2, 1.6, 2.0, 2.4)

LAYER = 0.2                  # print layer height

WIRE_OD = 1.0                # measured per insulated motor lead
EXIT = (BOARD, -BOARD)       # low post under the solder joints
SHORT_R = 2.55               # 1.65 wall around the blind pilot
PILOT_DEPTH = 3.0            # 0.2 beyond M2x6 with a 1.6 spacer
CAP = 2*LAYER                # bridge the 1.8 pilot under the leads
# V1 as printed and tested on hardware. V2/V3 use the photo-based slot.
V1_X, V1_Y = 12.8, EXIT[1]
V1_PITCH, V1_ANGLE = WIRE_OD+.2, 74
V1_WIDTH, V1_EDGE = WIRE_OD+.7, .3
# Underside photo scaled by the 19 mm base-hole span. The leads run
# radially, with the row tangent to the bell between two mounting holes.
LEAD_PITCH = 2.9
LEAD_R = 16.08               # between the spacer pad and the sound-box ring
LEAD_X, LEAD_Y = LEAD_R/2**.5, -LEAD_R/2**.5
LEAD_ANGLE = 45
EDGE_BREAK = .2
SLOT_WIDTH = WIRE_OD + 1.1
END_OFFSET = LEAD_PITCH            # keep the entire 6 mm M3 head seat
INNER_RISE = .25            # follow the spacer pad and preserve its face
CROWN = .64                 # extra width over the PCB corner


def board_screw_length(spacer):
    # Use one length at all four corners. Never drive through the blind end.
    return 5 if spacer == 1.2 else 6


def lead_slot(version=1):
    if version==1:
        return Pos(V1_X,V1_Y)*SlotCenterToCenter(2*V1_PITCH,V1_WIDTH,rotation=V1_ANGLE)
    # Tangent outer arc gives the middle wire its own straight path
    # between the square PCB corner and the circular sound-box aperture.
    a, t = SLOT_WIDTH/2, END_OFFSET
    radius = (t*t+CROWN*CROWN)/(2*CROWN)
    u, v = a*(radius-CROWN)/radius, t*(1+a/radius)
    inner = (t*t+INNER_RISE*INNER_RISE)/(2*INNER_RISE)
    i, j = -a*(inner-INNER_RISE)/inner, t*(1-a/inner)
    edges = [ThreePointArc((i,j),(-a+INNER_RISE,0),(i,-j)),
             ThreePointArc((i,-j),(0,-t-a),(u,-v)),
             ThreePointArc((u,-v),(a+CROWN,0),(u,v)),
             ThreePointArc((u,v),(0,t+a),(i,j))]
    return Pos(LEAD_X, LEAD_Y)*Rot(0,0,LEAD_ANGLE-90)*make_face(edges)


CORNERS = [(x, y) for x in (-BOARD, BOARD) for y in (-BOARD, BOARD)]
M3_POS = [(M3_R * cos(radians(a)), M3_R * sin(radians(a))) for a in M3_ANGLES]


def fixed_mount(version=1):
    """V1 is the hardware-tested mount. V2 moves the slot; V3 also opens the bore."""
    if version not in (1,2,3):
        raise ValueError('Expected version 1, 2 or 3')
    wide_bore = version == 3
    p = Pos(0, 0, -PLATE_H) * Cylinder(R_OUT, DISC_H, align=UP)
    p += Pos(0, 0, -PLATE_H) * Cylinder(BOSS_R, PLATE_H, align=UP)
    for x, y in CORNERS:
        if (x,y) == EXIT:
            continue
        p += Pos(x, y, -PLATE_H) * Cylinder(PILLAR_D / 2, PLATE_H + PILLAR_TOP, align=UP)
    mid, span = sum(MOTOR_R) / 2, MOTOR_R[1] - MOTOR_R[0] + 0.4
    sides = (0, 90, 180)     # the fourth hole would sit over the board's pin header
    for a in sides:          # wall around the screw slots
        p += Rot(0, 0, a) * Pos(mid, 0, -PLATE_H) * extrude(SlotCenterToCenter(span, MOTOR_SLOT + 5), PLATE_H)
    # Clear the outlet sector but retain the full +X screw boss.
    relief = Pos(14.4,-14.3,-BOSS_H)*RectangleRounded(20,20,4)
    p -= extrude(relief,BOSS_H+1)
    short = Pos(*EXIT, -PLATE_H)*Cylinder(SHORT_R, PILOT_DEPTH+CAP, align=UP)
    p += fillet(short.edges().group_by(Axis.Z)[-1], .3)
    bore = WIDE_BORE if wide_bore else SHAFT_HOLE
    p -= Pos(0, 0, -PLATE_H) * Cylinder(bore / 2, PLATE_H, align=UP)
    for a in sides:
        if wide_bore:
            # Join the counterbore to the central opening rather than printing
            # a fragile web. Keep a full circular seat for a 5 mm pan head.
            loc = Rot(0,0,a)*Pos(WIDE_PITCH/2,0,-PLATE_H)
            p -= loc*Cylinder(1.55, PLATE_H, align=UP)
            p -= loc*Cylinder(MOTOR_HEAD/2, PLATE_H-MOTOR_SEAT, align=UP)
            continue
        slot = extrude(SlotCenterToCenter(span, MOTOR_SLOT), PLATE_H)
        slot += extrude(SlotCenterToCenter(span, MOTOR_HEAD), PLATE_H - MOTOR_SEAT)
        # The first two layers over the screw head bridge wall to wall, first along the slot and
        # then across it, so the edge of the hole is never printed in mid-air.
        head = extrude(SlotCenterToCenter(span, MOTOR_HEAD), LAYER)
        z = PLATE_H - MOTOR_SEAT
        slot += Pos(0, 0, z) * (head & Box(20, MOTOR_SLOT, LAYER, align=UP))
        slot += Pos(0, 0, z + LAYER) * (head & Box(span + MOTOR_SLOT, MOTOR_SLOT, LAYER, align=UP))
        p -= Rot(0, 0, a) * Pos(mid, 0, -PLATE_H) * slot
    for x, y in CORNERS:
        depth = PILOT_DEPTH if (x,y) == EXIT else PLATE_H
        p -= Pos(x, y, -PLATE_H) * Cylinder(BOARD_PILOT / 2, depth, align=UP)
    for x, y in M3_POS:
        p -= Pos(x, y, -PLATE_H) * Cylinder(3.4 / 2, PLATE_H, align=UP)
    # Retain the complete bearing surfaces under both header-side pads.
    pocket = Pos(0, -6.5, -PLATE_H)*Box(14, 4, 1.2, align=UP)
    for x in (-BOARD, BOARD):
        pocket -= Pos(x, -BOARD, -PLATE_H)*Cylinder(2.8, 1.2, align=UP)
    p -= pocket
    slot = lead_slot(version)
    p -= Pos(0,0,-PLATE_H-1)*extrude(slot, DISC_H+2)
    x,y,dx,dy = (V1_X,V1_Y,1.5,2.2) if version==1 else (LEAD_X,LEAD_Y,3.3,3.3)
    rim = [e for e in p.edges() if e.bounding_box().size.Z<1e-6
           and abs(e.center().X-x)<dx and abs(e.center().Y-y)<dy]
    assert len(rim)==8
    return chamfer(rim,V1_EDGE if version==1 else EDGE_BREAK)


def tube():
    outer = Cylinder(R_OUT, TUBE_H, align=UP)
    t = outer - Cylinder(R_OUT - TUBE_WALL, TUBE_H, align=UP)
    for x, y in M3_POS:
        t += (Pos(x, y, 0) * Cylinder(4, TUBE_H, align=UP)) & outer
        t -= Pos(x, y, TUBE_H - 12) * Cylinder(2.6 / 2, 12, align=UP)
    # wire opening: 45 degree shoulders leave only 8 mm of flat ceiling to bridge
    opening = Polyline((-9, 0), (9, 0), (9, 9), (4, 14), (-4, 14), (-9, 9), close=True)
    return t - Pos(0, -R_OUT + 6, 0) * extrude(Plane.XZ * make_face(opening), 12)


def spacer(h, notches):      # the flat frame side goes against the board
    bar = 0.8
    s = Box(22, 22, bar, align=UP) - Box(17.6, 17.6, bar, align=UP)
    for x, y in CORNERS:
        s += Pos(x, y, 0) * Cylinder(5.5 / 2, h, align=UP)
    for x, y in CORNERS:
        s -= Pos(x, y, 0) * Cylinder(SPACER_HOLE / 2, h, align=UP)
    for i in range(notches):  # 1 notch = thinnest
        s -= Pos((i - (notches - 1) / 2) * 2.5, 11, 0) * Box(1.2, 1.6, bar, align=UP)
    return s


def export_mounts():
    out = Path(__file__).parent/'parts'
    for folder in ("step", "stl"):
        (out/folder).mkdir(parents=True, exist_ok=True)
    for version in (1,2,3):
        p = Pos(0,0,PLATE_H)*fixed_mount(version)
        assert p.is_valid and len(p.solids()) == 1
        p.label = 'fixed_mount'
        name = f'fixed_mount_v{version}'
        export_step(p,str(out/'step'/f'{name}.step'))
        export_stl(p,str(out/'stl'/f'{name}.stl'),tolerance=.01,angular_tolerance=.08)


if __name__ == "__main__":
    export_mounts()
    out = Path(__file__).parent
    parts = {"fixed_mount": Pos(0,0,PLATE_H)*fixed_mount(), "tube": Pos(52,0,0)*tube()}
    for i,h in enumerate(SPACERS):
        parts[f"spacer {h}"] = Pos(-12+i*26,-40,0)*spacer(h,i+1)
    for name,p in parts.items():
        p.label = name
        if name != 'fixed_mount':
            c = p.bounding_box().center()
            file = name.replace(" ", "_")
            export_stl(Pos(-c.X,-c.Y,0)*p,str(out/'parts/stl'/f'{file}.stl'))
            export_step(Pos(-c.X,-c.Y,0)*p,str(out/'parts/step'/f'{file}.step'))
    layout = Compound(label="motor_stand",children=list(parts.values()))
    export_stl(layout,str(out/'motor_stand.stl'))
    export_step(layout,str(out/'motor_stand.step'))
