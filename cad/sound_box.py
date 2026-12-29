# Torque-driven speaker enclosure. Print body floor down, lid outside face down.
#   uv run --python 3.12 --with build123d python sound_box.py
# Dimensions in mm. Assembly z=0 is the bed, +X is the cable end.
from itertools import combinations
from math import cos, radians, sqrt, pi
from pathlib import Path
from collections import Counter
from struct import iter_unpack

from build123d import (Axis, Box, Color, Compound, Cylinder, Plane, Polyline, Pos,
                       Rot, chamfer, export_step, export_stl, extrude, fillet, make_face)
import assembly as a
import motor_stand as s
from motor_stand import M3_POS, R_OUT, UP

OUT = Path(__file__).parent
X, Y, H, CORNER = 140, 90, 48, 7
FLOOR, END, PANEL, LID = 2.8, 2.8, 1.2, 2.6
RIM, TOP = H - LID, H + 1
INNER, GAP, SKIRT, LIP = 17.6, 0.8, 11, 1.6
PILOT, DEPTH = 2.6, 12
POSTS = [(i * 63, j * 38) for i in (-1, 1) for j in (-1, 1)]
BLADE, KNEE, SLOPE = 3.2, 21, 0.8
ARM, WEB, WEB_TOP = 19.6, 2.4, 33.6
WIDTH, HEIGHT, NECK, WALL = 16, 6, 9, 1.6
CY, CZ, BEVEL = -22, 8, 0.6


def rounded(x, y, h, r):
    p = Box(x, y, h, align=UP)
    return fillet(p.edges().filter_by(Axis.Z), r)


def ring(r, bore, h):
    return Cylinder(r, h, align=UP) - Cylinder(bore, h, align=UP)


def pilots(p, holes, z):
    for x, y in holes:
        p -= a.cyl(x, y, z - DEPTH, z + 1, PILOT)
    return p


def hub():
    # Six radial blades widen into a continuous ring. At the outside radius
    # the edge advances along the arc by at most 0.8/cos(30) per mm of rise.
    w = BLADE / 2
    z = KNEE + (R_OUT / 2 - w) / SLOPE
    profile = Polyline((-w, FLOOR), (w, FLOOR), (w, KNEE), (R_OUT/2, z),
                       (R_OUT/2, TOP), (-R_OUT/2, TOP), (-R_OUT/2, z), (-w, KNEE), close=True)
    strip = extrude(Plane.YZ * make_face(profile), R_OUT + 1, both=True)
    ribs = strip + Rot(0, 0, 60) * strip + Rot(0, 0, 120) * strip
    return pilots(ribs & (Pos(0, 0, FLOOR) * ring(R_OUT, INNER, TOP - FLOOR)), M3_POS, TOP)


def strut():
    # Two 45 degree haunches leave a short Y bridge. At +ARM, positive
    # rotation gives dy=+ARM*theta. Rotating the whole web 180 degrees
    # reverses both dy and the panel normal, keeping outward motion in phase.
    y = Y / 2 - PANEL
    profile = Polyline((0, 16), (1.6, 16), (12.6, 27), (y-9, 27),
                       (y, 18), (y, WEB_TOP), (0, WEB_TOP), close=True)
    return Pos(ARM-WEB/2, 0, 0) * extrude(Plane.YZ * make_face(profile), WEB)


def body():
    p = rounded(X, Y, RIM, CORNER)
    p -= Pos(0, 0, FLOOR) * rounded(X-2*END, Y-2*PANEL, RIM, 6)
    for x, y in POSTS:
        # Keep the post just inside the rounded exterior.
        p += Pos(x, y, FLOOR) * Cylinder(5, RIM-FLOOR, align=UP)
        p -= a.cyl(x, y, -1, 1, 10)
    p = pilots(p, POSTS, RIM)
    # The one cable tunnel doubles as the acoustic neck. Stand its walls
    # on the floor and bridge the roof across the 16 mm clear width.
    mouth = X/2 - NECK
    p += Pos((mouth+X/2-END)/2, CY, FLOOR) * Box(
        NECK-END, WIDTH+2*WALL, CZ+HEIGHT/2+WALL-FLOOR, align=UP)
    p -= Pos(X/2-NECK/2, CY, CZ) * Box(NECK+2, WIDTH, HEIGHT)
    edges = [e for e in p.edges() if any(abs(e.center().X-x)<1e-6 for x in (mouth, X/2))
             and abs(e.center().Y-CY)<=WIDTH/2 and abs(e.center().Z-CZ)<=HEIGHT/2]
    assert len(edges) == 8
    p = chamfer(edges, BEVEL)
    web = strut()
    return p + hub() + web + Rot(0, 0, 180) * web


def lid():
    # Print orientation. The skirt lengthens the annular acoustic path.
    r = R_OUT + GAP
    p = rounded(X, Y, LID, CORNER)
    p += Pos(0, 0, LID) * Cylinder(r+LIP, SKIRT, align=UP)
    p -= a.cyl(0, 0, -1, LID+SKIRT+1, 2*r)
    for x, y in POSTS:
        p -= a.cyl(x, y, -1, LID+1, 3.4)
    return p


def assembly(b, l):
    items = [('sound_box_body', a.BLUE, b), ('sound_box_lid', '#9ecbed', l)]
    for i, (x, y) in enumerate(POSTS, 1):
        items.append((f'lid_M3x8_{i}', a.STEEL, a.screw(x, y, H, 3, 8, 6, 2.4, False)))
    for name, _, colour, p in a.parts():
        if name != 'tube':
            items.append((name, colour, Pos(0, 0, TOP+s.PLATE_H) * p))
    solids = {}
    for name, colour, p in items:
        assert p.is_valid and len(p.solids()) == 1, name
        solid = p.solids()[0]
        solid.label, solid.color = name, Color(colour)
        solids[name] = solid
    export_step(Compound(label='sound_box', children=list(solids.values())),
                str(OUT / 'sound_box_assembly.step'))
    return solids


def save(name, p):
    assert len(p.solids()) == 1 and p.is_valid
    bounds = p.bounding_box()
    assert abs(bounds.min.Z) < 1e-5
    file = OUT / 'parts/stl' / (name + '.stl')
    export_step(p, str(OUT / 'parts/step' / (name + '.step')))
    export_stl(p, str(file), tolerance=0.01, angular_tolerance=0.08)
    edges = Counter()
    for t in iter_unpack('<12fH', file.read_bytes()[84:]):
        v = (t[3:6], t[6:9], t[9:12])
        assert len(set(v)) == 3
        edges.update(zip(v, v[1:]+v[:1]))
    assert all(n == edges[b, a] == 1 for (a, b), n in edges.items())
    print(name, bounds.size, 'single valid solid, closed oriented mesh', len(edges)//3, 'triangles')


def verify(parts):
    b, l = parts['sound_box_body'], parts['sound_box_lid']
    def centers(p, r):
        return {(round(e.arc_center.X, 5), round(e.arc_center.Y, 5)) for e in p.edges()
                if e.geom_type.name == 'CIRCLE' and abs(e.radius-r) < 1e-6
                and abs(e.arc_center.Z-TOP) < 1e-6}
    holes = centers(b, PILOT/2)
    assert holes == centers(parts['fixed_mount'], 1.7) and len(holes) == 3
    print('fixed mount/hub axes', sorted(holes))
    print('lid/hub radial gap', l.distance_to(hub()), 'web/floor', 16-FLOOR,
          'web/lid incl. skirt', l.distance_to(strut()))
    # Thread the plug before installing the fixed mount. For straight segments
    # the swept volume is exactly the bounding box of the two endpoints.
    length, width, thick = 14, 12.8, 2.6
    margins = ((WIDTH-width)/2, (HEIGHT-thick)/2)
    assert min(margins) >= 1
    print('Opening per side (Y,Z)', *[round(d,2) for d in margins])
    plug = Box(length, width, thick)
    def clearance(q):
        d = min(b.distance_to(q), l.distance_to(q))
        assert d > 0 and not (b & q) and not (l & q)
        return d

    def slide(start, end, size):
        center = [(u+v)/2 for u,v in zip(start,end)]
        dims = [d+abs(u-v) for d,u,v in zip(size,start,end)]
        return clearance(Pos(*center) * Box(*dims))

    def turn(center, rotation):
        # At most 2.5 degrees from a sample. Bound every point's travel
        # by the half-diagonal times that angle, covering between samples.
        d = min(clearance(Pos(*center)*rotation(t)*plug) for t in range(0,91,5))
        bound = d - sqrt(length**2+width**2+thick**2)/2*radians(2.5)
        assert bound > 0
        print(f'Turn at {center}: sampled min {d:.2f}, guaranteed > {bound:.3f} mm')

    route = [(80,CY,CZ), (40,CY,CZ), (40,-32,CZ), (0,-32,CZ)]
    straight = [slide(u,v,(length,width,thick)) for u,v in zip(route,route[1:])]
    turn(route[-1], lambda t: Rot(0,0,-t))
    middle, pivot = (0,-6.6,CZ), (0,-6.6,16)
    straight += [slide(route[-1],middle,(width,length,thick)),
                 slide(middle,pivot,(width,length,thick))]
    turn(pivot, lambda t: Rot(t,0,0)*Rot(0,0,-90))
    straight.append(slide(pivot,(0,-6.6,TOP+8),(width,thick,length)))
    print('Swept clearances (entry, offset, cross, window, lift, bore)',
          [round(d,3) for d in straight])
    assert TOP-FLOOR >= s.TUBE_H and SLOPE/cos(radians(30)) <= 1
    print(f'Free depth {TOP-FLOOR:g}, cable gauge clear. Minimum wall {PANEL:g}.')
    print('45 deg web ramps, hub advance/rise <=', round(SLOPE/cos(radians(30)), 3),
          'bridges: webs', round(Y/2-PANEL-9-12.6, 2), 'feet 10, tunnel', WIDTH)
    print(len(parts), 'parts,', len(parts)*(len(parts)-1)//2, 'pairs')
    for (i, p), (j, q) in combinations(parts.items(), 2):
        common = p & q
        if common and common.volume > 1e-6:
            print('overlap', i, j, round(common.volume, 6))


def estimates(parts):
    # Net envelope less actual solids (including sensor, posts, webs and
    # skirt). Exclude necks and foot pockets. Ignore small bevels, blind
    # bores, seams and elastic wall motion. Two parallel necks: sum A/L.
    envelope = rounded(X, Y, H, CORNER)
    volume = envelope.volume
    for p in parts.values():
        common = envelope & p
        if common:
            volume -= common.volume
    slot = pi*((R_OUT+GAP)**2-R_OUT**2)
    volume -= 4*pi*5**2 + slot*(SKIRT+LID) + NECK*WIDTH*HEIGHT
    # Approximate end corrections: 1.7 equivalent radii, including both
    # ends. Use one gap width per end for the narrow annulus instead.
    gap = slot/(SKIRT+LID+2*GAP)
    for wires in (4, 0):
        area = WIDTH*HEIGHT - wires*pi*(1.3/2)**2
        cable = area/(NECK+1.7*sqrt(area/pi))
        f = 343000/(2*pi)*sqrt((gap+cable)/volume)
        print(f'Net air {volume/1000:.1f} cm3, {wires} wires, free area {area:.2f} mm2, '
              f'A/L gap {gap:.2f} + tunnel {cable:.2f} mm, Helmholtz ~{f:.1f} Hz')

    # Plausible printed PLA E in N/mm². Treat each radial blade as a
    # fixed-guided beam with effective length to mid-haunch. Approximate
    # panel by a 20 mm wide vertical cantilever loaded 26 mm above floor.
    E = 1600
    length = KNEE-FLOOR + (R_OUT/2-BLADE/2)/(2*SLOPE)
    k_leg = E*(R_OUT-INNER)*BLADE**3/length**3
    k_panel = E*20*PANEL**3/(4*26**3)
    legs = 6*k_leg*((R_OUT+INNER)/2)**2/1000
    panels = 2*k_panel*ARM**2/1000
    print(f'Estimated K legs {legs:.1f} + panels {panels:.2f} Nm/rad, '
          f'twist {0.1/(legs+panels)*180/pi:.3f} deg at 0.1 Nm (rigid floor and hub)')


if __name__ == '__main__':
    b, l = body(), lid()
    save('sound_box_body', b)
    save('sound_box_lid', l)
    l = Pos(0, 0, H) * Rot(180, 0, 0) * l
    parts = assembly(b, l)
    verify(parts)
    estimates(parts)
