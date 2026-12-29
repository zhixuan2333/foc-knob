# MiToot 2804 100T. Mounting face z=0, mm. Thread envelopes only.
from pathlib import Path
from build123d import (Axis, Box, Color, Compound, Cylinder, Pos, Rot,
                       RectangleRounded, chamfer, fillet, extrude, export_step)
from motor_stand import UP

OD, HEIGHT = 34, 15             # MiToot seller, docs/HARDWARE.md, nominal mass 41.5 g
CORE_D, CORE_H = 28, 4          # seller, stator laminations
# The seller lists 16/19. Scaling the user's underside photo by OD gives
# 18.85/18.74. Use the nearest nominal 19/19 until measured with calipers.
BASE_PITCH = (19, 19)
PCD = 12                        # docs/mitoot_motors.png, 2804/100KV crop:
# face 753 x 602 px at 4x, hole spans 266 x 212 px -> 12.01 x 11.97 mm
THREAD, BASE_THREAD = 2, 2.5    # rotor M2 verified on hardware, base assumed
DEPTH = 2.5                     # placeholder both ends, NOT a safe depth specification
SHAFT, BORE = 7, 5              # similar iFlight GBM2804H-100T PDF, flush per photo
BASE_H, GAP = 3.2, .4           # estimate from lower seam in photo and assumed air gap
BEVEL = .3                      # edge break visible in photo, size estimated
ROOF, ID = 2.6, 28.6            # guessed bell section for clearance model
CORE_Z, WINDING_Z = 6.8, 11.2   # guessed core location and winding envelope top
BEARING = 14.4                  # underside photo, black opening
RING_OD = 11.5                  # silver annulus, rotation unknown
RING_H = 2.4                    # assumed thickness, flush unless specified
RECESS = 1.0                    # pocket depth and all lead Z levels assumed
SOLDER_H = 1.5                  # maximum projection below the seating face
LEAD_PITCH = 2.9                # projected on the tangent, from photo
LEAD_START = 14.5
LEAD_Z = -.7
ANGLES = (0,90,180,270)


def disc(d, z, top):
    return Pos(0,0,z)*Cylinder(d/2,top-z,align=UP)


def rotor_holes(pcd=PCD):
    return [Rot(0,0,t)*Pos(pcd/2,0,0) for t in ANGLES]


def bell():
    shell = disc(OD,BASE_H+GAP,HEIGHT)
    shell = chamfer(shell.edges().filter_by(Axis.Z,reverse=True),BEVEL)
    shell -= disc(ID,0,HEIGHT-ROOF)
    shell += disc(SHAFT,0,HEIGHT)
    shell -= disc(BORE,0,HEIGHT)
    for loc in rotor_holes():
        shell -= loc*disc(THREAD,HEIGHT-DEPTH,HEIGHT)
    return shell


def base():
    p = disc(OD,0,BASE_H)
    p = chamfer(p.edges().filter_by(Axis.Z,reverse=True),BEVEL)
    p -= disc(BEARING,0,BASE_H)
    # Open to the rim, midway between two mounting holes.
    pocket = Pos(14.75,0,-1)*extrude(RectangleRounded(11,10.6,2),RECESS+1)
    p -= Rot(0,0,-45)*pocket
    for i,t in enumerate(ANGLES):
        p -= Rot(0,0,t)*Pos(BASE_PITCH[i%2]/2,0,0)*disc(BASE_THREAD,0,DEPTH)
    return p


def stator():
    # Simplified support and winding envelope, internal pole geometry omitted.
    p = disc(CORE_D-1,BASE_H,WINDING_Z)
    p += disc(CORE_D,CORE_Z,CORE_Z+CORE_H)
    return p-disc(BEARING,BASE_H,WINDING_Z)


def ring(projection=0):
    # Separate part: do not assume which race rotates. The shaft and
    # holder dimensions are unchanged because the bore is obscured.
    return disc(RING_OD,-projection,RING_H)-disc(SHAFT,-projection,RING_H)


def details(free_leads=False):
    yield 'motor_ring', '#dce0e3', ring()
    for i in range(3):
        loc = Rot(0,0,-45)*Pos(0,(i-1)*LEAD_PITCH,0)
        pad = Pos(12.1,0,-SOLDER_H)*Box(3.2,2.2,SOLDER_H+RECESS,align=UP)
        pad = fillet(pad.edges().filter_by(Axis.Z),.5)
        yield f'motor_solder_{i+1}', '#b7abaa', loc*pad
        # Tinned end, followed by either a short free lead or the assembly harness.
        start = Pos(13.7,0,LEAD_Z)*Rot(0,90,0)
        yield f'motor_tail_{i+1}', '#c4b39c', loc*start*Cylinder(.35,LEAD_START-13.7,align=UP)
        if free_leads:
            wire = Pos(LEAD_START,0,LEAD_Z)*Rot(0,90,0)*Cylinder(.5,8,align=UP)
            yield f'motor_wire_{i+1}', ('#c93430' if i==1 else '#20232b'), loc*wire


def components():
    yield 'motor_bell', '#455261', bell()
    yield 'motor_base', '#697583', base()
    yield 'motor_stator', '#a45c32', stator()
    yield from details(True)


if __name__ == '__main__':
    solids = []
    for label, color, part in components():
        assert part.is_valid and len(part.solids()) == 1, label
        solid = part.solids()[0]
        solid.label, solid.color = label, Color(color)
        solids.append(solid)
    out = Path(__file__).parent/'parts/step/motor.step'
    out.parent.mkdir(parents=True,exist_ok=True)
    export_step(Compound(label='MiToot 2804',children=solids),str(out))
