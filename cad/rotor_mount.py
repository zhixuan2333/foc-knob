# Rotating accessories for the 2804. Dimensions in mm, motor mounting face at z=0.
#   uv run --python 3.12 --with build123d --with shapely python rotor_mount.py
from math import atan2, degrees, ceil, pi, cos, sin, radians, hypot, sqrt
from pathlib import Path

from build123d import (Text, Axis, Box, Circle, Ellipse, CenterOf, Color, Compound, Cone, Cylinder, Plane,
                       RegularPolygon, Polygon, Pos, Rot, Sphere, export_step, export_stl, extrude, fillet, loft)
import motor as m
import assembly as a
import sound_box as box
from motor_stand import UP

OUT = Path(__file__).parent
FACE, PCD = m.HEIGHT, m.PCD
FLOOR, HOLE = 2.7, 2.9       # 2.3 engagement, +/-0.45 radial shank clearance
# DIN 7985 maxima from Boellhoff, DIN_7985_Edelstahl_A2_Kreuzschlitz_H___en.pdf
HEAD_H, LENGTH = 2.12, 5
TOP, DECK = FACE+8, FACE+9.6
R, FLAT, FIT = 12.25, 11.75, .10
AXES, Z = (45,225), FACE+3.4
NUT_IN, NUT_OUT = 7.95,10.55
AF, NUT_T, SLOT = 5.5,2.4,5.8
OUTER, SEAT = 15,13.05
THICK, PEG_R, PEG_D = 1.2,38.8,1.44
LABELS = ('大吉','中吉','小吉','吉','末吉','凶')
WHITE, GREEN, LINE, INK, GREY = '#ffffff','#dcebe4','#cfd5d1','#17201c','#5a6761'
TEAL, CREAM, GOLD = '#218d92', '#ffcf84', '#f0ac42'


def turn(angle):
    return Rot(0, 0, angle)


def post(r, bottom, top):
    return a.cyl(0, 0, bottom, top, 2*r)


def radial(x,z=Z):
    return Pos(x,0,z)*Rot(0,90,0)


def profile(clearance=0):
    # Straight, opposed torque flats. The tiny internal tab fits only
    # the groove on the +Y side. No diagonal cuts or tapered shoulders.
    c = clearance
    p = post(R+c,FACE-1,TOP) & Box(2*(FLAT+c),19.2+2*c,30,align=UP)
    p -= Pos(0,9.6+c,FACE-1)*Box(3-2*c,2.4-4*c,12,align=UP)
    return turn(45)*p


def hub():
    # Floor down. Nut pockets open on the underside. The rotor closes
    # both slots and the two narrow sides lock each nut against rotation.
    p = profile() & post(14,FACE,TOP)
    p -= post(4,FACE-1,FACE+.8)
    for loc in m.rotor_holes(PCD):
        p -= loc*post(HOLE/2,FACE-1,TOP+1)
        p -= loc*post(2.7,FACE+FLOOR,TOP+1)
    for loc in board_locations():
        p -= loc*post(3.15,FACE+5,TOP+1)
    for t in AXES:
        slot = Pos((NUT_IN+NUT_OUT)/2,0,FACE-1)*Box(
            NUT_OUT-NUT_IN,SLOT,7.75,align=UP)
        p -= turn(t)*slot
        p -= turn(t)*radial(6.2)*Cylinder(1.7,8,align=UP)
    return p


def nut():
    return extrude(RegularPolygon(AF/2,6,major_radius=False),NUT_T)-post(1.5,0,NUT_T)


def nuts():
    return [turn(t)*radial(NUT_OUT-NUT_T)*nut() for t in AXES]


def fasteners():
    return [turn(t)*radial(SEAT)*a.screw(0,0,0,3,5,6,2.52,False) for t in AXES]


def cup():
    # Both pan heads clamp the sides directly against the puck flats.
    # Press the cup onto the top datum while tightening alternately.
    p = post(OUTER,FACE+.2,DECK)-profile(FIT)
    for t in AXES:
        p -= turn(t)*radial(10)*Cylinder(1.65,7,align=UP)
        p -= turn(t)*radial(SEAT)*Cylinder(3.35,5,align=UP)
    return p


KNOB_TOP = FACE+19.2   # 19 mm tall from the lower rim, like cup() leaves 0.2 below
KNOB_R, FLUTES = 20, 32
MARK_W, MARK_D = 1.2, .4


def knob():
    # Face down. Both lightening pockets open towards the motor. The
    # central pocket leaves an annular stop on the same datum as cup().
    z0, roof = FACE+.2, KNOB_TOP-2
    p = post(KNOB_R,z0,KNOB_TOP-.8)
    p += Pos(0,0,KNOB_TOP-.8)*Cone(KNOB_R,KNOB_R-.8,.8,align=UP)
    p -= profile(FIT)
    p -= post(7.8,TOP-.1,roof)
    pocket = post(17.6,FACE,roof)-post(14,FACE-1,roof+1)
    # Keep solid lands around both straight driver bores.
    pocket -= turn(45)*Pos(0,0,FACE)*Box(44,10.2,22,align=UP)
    p -= pocket
    for i in range(FLUTES):
        p -= turn((i+.5)*360/FLUTES)*Pos(21,0,0)*post(1.65,FACE,KNOB_TOP+1)
    for t in AXES:
        p -= turn(t)*radial(10)*Cylinder(1.65,12,align=UP)
        # Preserve cup's 1.2 mm local clamp web and open lower edge.
        p -= turn(t)*radial(SEAT)*Cylinder(3.35,9,align=UP)
    p -= Pos(0,13,KNOB_TOP-MARK_D)*Box(MARK_W,11,1,align=UP)
    return p


def save_knob():
    p = Pos(0,0,KNOB_TOP)*Rot(180,0,0)*knob()
    p.label = 'rotor_knob'
    properties('rotor_knob',p)
    save('rotor_knob',p)


def mounting_screws():
    return [loc*a.screw(0,0,FACE+FLOOR,m.THREAD,LENGTH,4,1.72,False)
            for loc in m.rotor_holes()]


def board_locations():
    return [turn(t)*Pos(PCD/2,0,0) for t in (0,180)]


def adapter():
    p = cup()
    bolts = []
    for loc in board_locations():
        p -= loc*post(1.4,TOP-1,DECK+1)
        bolts += [loc*a.screw(0,0,DECK+THICK,2.5,5,5,HEAD_H,False),
                  loc*Pos(0,0,TOP-2)*(extrude(RegularPolygon(2.5,6,major_radius=False),2)
                                       -post(1.25,0,2))]
    return p,bolts


TIP_R, TIP_TOP = 41.6, DECK+THICK+2.6
LIP_GAP, LIP_DROP = .18, 1.8
FOOT_T, HALF_W = 2.4, 4.8


def needle_screw():
    x,y = box.s.M3_POS[0]
    return a.screw(x,y,FOOT_T-box.s.BOSS_H,3,10,6,2.52,False)


def needle():
    # Print on the -X face. The inward point advances at 45 degrees.
    # All material above the motor face stays outside the lowering path.
    bottom = -box.s.BOSS_H
    width = 2*HALF_W
    x,y = box.s.M3_POS[0]
    front, back = TIP_R+HALF_W-.3, TIP_R+HALF_W+3.3
    foot = Pos(0,(17.5+back)/2,bottom)*Box(width,back-17.5,FOOT_T,align=UP)
    foot -= Pos(x,y,0)*post(1.7,bottom-1,1)
    # One continuous saddle bears on opposite ends of the arc for
    # clockwise and counterclockwise loads. It ends above the tube.
    lip = Pos(0,24,bottom-LIP_DROP)*Box(width,5,LIP_DROP,align=UP)
    lip -= post(box.s.R_OUT+LIP_GAP,bottom-3,bottom+1)
    spine = Pos(0,(front+back)/2,bottom)*Box(width,back-front,TIP_TOP-bottom,align=UP)
    gusset = Polygon((front-6,bottom+FOOT_T),(front,bottom+FOOT_T),
                      (front,bottom+FOOT_T+6),align=None)
    brace = extrude(Plane.YZ*gusset,HALF_W,both=True)
    tip = Polygon((-HALF_W,TIP_R+HALF_W),(0,TIP_R),(HALF_W,TIP_R+HALF_W),align=None)
    return foot+lip+spine+brace+Pos(0,0,TIP_TOP-2)*extrude(tip,2)


def cat(paint_guide=False):
    # Original faceted loft studies from Maxwell the cat (Dingus),
    # alwayshasbean, Sketchfab, CC BY 4.0. See ref/maxwell_{front,side}.jpg.
    # Each row gives height, fore/aft centre, half-width and half-length.
    def bean(rows,x=0,n=12):
        return loft([Pos(x,y,DECK+z)*Polygon(*[
            (w*cos(2*pi*i/n),d*sin(2*pi*i/n)) for i in range(n)],align=None)
            for z,y,w,d in rows],ruled=True)
    coat = bean([(-.3,.6,10.6,13.1),(3.6,1,12.3,16.7),(8,1.8,12.7,17.5),
                        (13,3,11.6,15.6),(16,4,9.1,12),(18,5,5.1,7),(18.6,5,2,3)])
    coat += bean([(6,-10,4.9,4),(10,-11.4,7.9,6.3),(14,-11.5,8.5,6.5),
                  (17,-11,7.7,5.6),(19,-10.5,5.6,4),(19.6,-10,2,2)])
    # A continuous sloping breast supports the chin. No paint goes
    # between the paws or onto the underside of a projecting muzzle.
    coat += bean([(-.2,-10.4,3,2.1),(3.6,-12.5,4.4,3.5),(8,-13.4,6,4.35),
                  (10.6,-13.7,6.6,4.65),(12.5,-13,5.7,4.65)])
    for s in (-1,1):
        coat += bean([(-.25,-9.2,3.6,3.5),(3,-11,4.4,5.2),(6,-10,4,4.1),
                      (8,-9,2.5,3)],s*5.6,8)
        coat += loft([Pos(s*x,y,DECK+z)*Polygon((-w,-d),(w,-d),(0,d),align=None)
                      for z,x,y,w,d in [(14,6,-10,2.3,2.8),(17,6.7,-10.2,2.7,2.2),
                                        (22,9,-10.9,.45,.48)]],ruled=True)
    # Project the pads onto the actual facets. Both edges of each
    # pupil are steps, so a pen can skip across the black channel.
    half = [(1.25,4.4),(2.25,5.4),(3.8,8.3),(5.1,9.5),
            (5.1,10.9),(4.25,11.6),(2.1,11.6),(.85,10.25)]
    outlines = [half+[(-x,z) for x,z in reversed(half)]]
    for side in (-1,1):
        for strip in [[(1.5,14.5),(3.25,14.95),(3.25,13.0),(2.45,13.08),(1.8,13.45)],
                      [(4.45,15.25),(6.45,15.7),(6.05,14.35),(5.4,13.55),(4.45,13.12)]]:
            outlines.append([(side*x,z) for x,z in strip])
    pads, ramps = [], []
    for path in outlines:
        stencil = Pos(0,-12,DECK)*extrude(Plane.XZ*Polygon(*path,align=None),
                                           10,dir=(0,-1,0))
        pads.append(Pos(0,-.48,0)*(coat & stencil))
        # Grow the bottom of each step over four 0.2 mm layers.
        # The extra three terraces stay black, below the pen surface.
        for i in (1,2,3):
            ramps.append(Pos(0,-.12*i,0)*(coat & (Pos(0,0,.2*(i-4))*stencil)))
    nose = bean([(10.35,-17.5,.65,.78),(11.65,-17.9,1.62,1.44),
                 (12.35,-17.1,1.42,1.1)],0,8)
    shift = Pos(0,-.22,0)
    base = cup()+shift*coat.fuse(nose,*ramps)
    raised = [shift*p for p in pads]
    whole = base.fuse(*raised)
    if paint_guide:
        return whole,[('Black','#242329',base),('Pen',WHITE,Compound(raised))]
    return whole


def properties(name, p, density=1.24):
    c = p.center(CenterOf.MASS)
    e = hypot(c.X,c.Y)
    m = p.volume*density/1000
    j = p.matrix_of_inertia[2][2]*density/1000 + m*e**2
    print(f'{name}: {m:.3f} g, {j:.1f} g mm^2, xy=({c.X:.3f},{c.Y:.3f}), offset {e:.3f}')
    return m, j


def overlap(p,q):
    common = p & q
    return common.volume if common else 0


def clear(p,q):
    v = overlap(p,q)
    assert v < 1e-5, v


def save(name,p):
    from collections import Counter
    from struct import iter_unpack, pack

    assert p.is_valid and len(p.solids()) == 1
    assert abs(p.bounding_box().min.Z) < 1e-5
    export_step(p,str(OUT/'parts/step'/f'{name}.step'))
    path = OUT/'parts/stl'/f'{name}.stl'
    coarse = name == 'rotor_wheel'
    export_stl(p,str(path),tolerance=.04 if coarse else .01,
               angular_tolerance=.32 if coarse else .08)
    # OCCT emits collapsed triangles at sphere poles and cone apices.
    raw = path.read_bytes()
    edges, faces = Counter(), []
    for t in iter_unpack('<12fH',raw[84:]):
        t = tuple(0 if abs(x)<1e-6 else x for x in t)
        v = (t[3:6],t[6:9],t[9:12])
        if len(set(v))==3:
            edges.update(zip(v,v[1:]+v[:1]))
            faces.append(pack('<12fH',*t))
    assert all(n==edges[b,a]==1 for (a,b),n in edges.items())
    path.write_bytes(raw[:80]+pack('<I',len(faces))+b''.join(faces))
    print(name,p.bounding_box().size,len(faces),'triangles, closed')



def lettering(word,size):
    # Outline the supplied marker font. Round off sub-nozzle tips and
    # preserve the enclosed counters. Return flat planar polygons.
    from shapely import Polygon as Poly, unary_union
    from shapely.affinity import translate
    def ring(w):
        n = max(8,ceil(w.length/.085))
        return [(p.X,p.Y) for p in w.positions([i/n for i in range(n)])]
    font = Text(word,size,font_path=str(OUT/'fonts/YuseiMagic-Regular.ttf'))
    glyphs = unary_union([Poly(ring(f.outer_wire()),[ring(w) for w in f.inner_wires()])
                          for f in font.faces()])
    x,y,u,v = glyphs.bounds
    return translate(glyphs,-(x+u)/2,-(y+v)/2).simplify(.025).buffer(.055,quad_segs=2).simplify(.035)


def wheel(plain=False):
    from shapely import get_parts
    from shapely.affinity import rotate
    from build123d import Face, Wire
    count = len(LABELS)
    assert 2<=count<=12
    z = DECK+THICK
    skin = post(40,z-.4,z)
    base = post(40,DECK,z-.4)
    for loc in board_locations():
        hole = loc*post(1.4,DECK-1,z+1)
        base -= hole
        skin -= hole
    pegs,dividers = [],[]
    for i in range(24):
        peg = turn(7.5-i*15)*Pos(0,PEG_R,0)*post(PEG_D/2,z,z+2.6)
        pegs.append(peg)
    for i in range(count):
        rot = turn(7.5-ceil(i*24/count)*15)
        dividers.append(rot*Pos(0,20,z-.2)*Box(.48,42,.4))
    lines = dividers[0].fuse(*dividers[1:])
    slices = skin-lines
    sectors = sorted(slices.solids(),key=lambda s: (degrees(atan2(s.center().X,s.center().Y))+7.5)%360)
    assert len(sectors)==count
    tones = [[],[],[]]
    ink = []
    for i,sector in enumerate(sectors):
        start,end = ceil(i*24/count),ceil((i+1)*24/count)
        angle = 7.5-(start+end)*7.5
        if not plain:
            word = LABELS[i]
            word = word if len(word)<=6 else word[:5]+'…'
            glyph = lettering(word,min(8.4, (22 if count<=8 else 20)/len(word)))
            if count>8:
                glyph = rotate(glyph,90,origin=(0,0))
            def wire(r):
                return Wire.make_polygon([(x,y,0) for x,y in list(r.coords)[:-1]],close=True)
            letters = []
            for g in get_parts(glyph):
                f = Face(wire(g.exterior),[wire(h) for h in g.interiors])
                letters.append(turn(angle)*Pos(0,24.8,z-.4)*extrude(f,.4,dir=(0,0,1)))
            sector = sector.cut(*letters)
            ink.extend(letters)
        tones[2 if count%2 and i==count-1 else i%2].append(sector)
    parts = [('White',WHITE,base.fuse(*tones[1])),('Mint',GREEN,Compound(tones[0])),
             ('Lines',LINE,Compound([skin & lines,*tones[2]])),('Pegs',GREY,Compound(pegs))]
    if ink:
        parts.append(('Yusei Magic',INK,Compound(ink)))
    whole = base.fuse(skin,*pegs)
    return whole,parts


def paint_word(word, size):
    # Keep the marker contours, with more air above the box in 吉 and
    # around the cross in 凶. Size and spacing are in the print plane.
    from shapely import get_parts, unary_union
    from shapely.affinity import translate, scale
    letters = []
    for i,char in enumerate(word):
        shape = lettering(char,size)
        parts = sorted(get_parts(shape),key=lambda q:q.area)
        if char == '吉':
            parts = [translate(q,yoff=.14 if q.centroid.y>0 else -.14) for q in parts]
        if char == '凶':
            parts[0] = translate(scale(parts[0],.75,.8,origin=(0,0)),yoff=.1)
        shape = unary_union(parts)
        if char!='凶':
            shape = shape.buffer(.035,quad_segs=3)
        # Round tips for a 0.4 nozzle. Reject labels whose strokes or
        # counters collapse rather than silently dropping strokes.
        core = shape.buffer(-.325,quad_segs=4)
        def topology(p):
            return sorted(len(q.interiors) for q in get_parts(p) if not q.is_empty)
        assert not core.is_empty and topology(core)==topology(shape),char
        assert topology(shape.buffer(.30))==topology(shape),char
        shape = core.buffer(.325,quad_segs=4).simplify(.008)
        letters.append(translate(shape,xoff=(i-(len(word)-1)/2)*size))
    return unary_union(letters)


def wheel_black(guide=False):
    # One black solid. Wipe the tops of the two raised layers and pegs
    # with a white pen. The centre stays clear for the pan heads.
    from build123d import Wire, Face
    from shapely import get_parts
    from shapely.affinity import rotate
    z, relief = DECK+THICK, .4
    base = post(40,DECK,z)
    for loc in board_locations():
        base -= loc*post(1.4,DECK-1,z+1)
    pegs = [turn(7.5-i*15)*Pos(0,PEG_R,0)*post(PEG_D/2,z,z+2.6) for i in range(24)]
    count = len(LABELS)
    assert 2<=count<=12
    lines, letters = [], []
    for i,word in enumerate(LABELS):
        start,end = ceil(i*24/count),ceil((i+1)*24/count)
        angle = 7.5-(start+end)*7.5
        inner = 9.5
        lines.append(turn(7.5-start*15)*Pos(0,(inner+PEG_R)/2,z)*
                     Box(.8,PEG_R-inner,relief,align=UP))
        glyph = paint_word(word,min(9.5,(22 if count<=8 else 20)/len(word)))
        if count>8:
            glyph = rotate(glyph,90,origin=(0,0))
        def wire(ring):
            return Wire.make_polygon([(x,y,0) for x,y in list(ring.coords)[:-1]],close=True)
        for g in get_parts(glyph):
            f = Face(wire(g.exterior),[wire(h) for h in g.interiors])
            letters.append(turn(angle)*Pos(0,24.8,z)*extrude(f,relief,dir=(0,0,1)))
    if guide:
        return base,pegs,lines,letters
    ink = Compound(letters)
    for label,other in [('dividers',Compound(lines)),('pegs',Compound(pegs))]:
        gap = ink.distance_to(other)
        print('letter clearance to',label,gap)
        assert gap>.6
    heads = Compound([loc*post(2.5,z,z+HEAD_H) for loc in board_locations()])
    print('pan head clearance to dividers',heads.distance_to(Compound(lines)))
    assert heads.distance_to(Compound(lines))>=1
    result = base.fuse(*pegs,*lines,*letters)
    plate,hardware = adapter()
    for p in [plate,*hardware]:
        clear(result,p)
    gap = needle().distance_to(post(40,DECK,z+2.6))
    assert gap>=1.5
    print('needle swept clearance',gap)
    return result


def save_black():
    p = wheel_black()
    properties('wheel_black',p)
    save('rotor_wheel_black',Pos(0,0,-DECK)*p)


def project(name,parts,bed):
    # A standard component assembly and Bambu part/extruder assignments.
    from collections import Counter
    import json, zipfile
    import xml.etree.ElementTree as ET
    sub = ET.SubElement
    model = ET.Element('model',unit='millimeter',xmlns='http://schemas.microsoft.com/3dmanufacturing/core/2015/02')
    model.set('xmlns:BambuStudio','http://schemas.bambulab.com/package/2021')
    # Match the Bambu project schema so Studio keeps the assembly and
    # per-part extruder IDs. No sliced data or printer actions.
    sub(model,'metadata',name='Application').text='BambuStudio-02.05.00.66'
    sub(model,'metadata',name='BambuStudio:3mfVersion').text='1'
    sub(model,'metadata',name='Designer').text='rotor_mount.py'
    resources = sub(model,'resources')
    materials = sub(resources,'basematerials',id='1')
    group = ET.Element('object',id='99',name=name,type='model')
    components = sub(group,'components')
    config = ET.Element('config')
    meta = sub(config,'object',id='99')
    sub(meta,'metadata',key='name',value=name)
    for i,(label,col,shape) in enumerate(parts,2):
        sub(materials,'base',name=label,displaycolor=col.upper())
        obj = sub(resources,'object',id=str(i),type='model',name=label,pid='1',pindex=str(i-2))
        mesh = sub(obj,'mesh')
        vs,ts = sub(mesh,'vertices'),sub(mesh,'triangles')
        index,edges = {},Counter()
        for solid in shape.solids():
            verts,faces = solid.tessellate(.008,.08)
            ids = []
            for p in verts:
                pt = tuple(round(x,6) for x in (p.X,p.Y,p.Z-bed))
                if pt not in index:
                    index[pt] = str(len(index))
                    sub(vs,'vertex',x=str(pt[0]),y=str(pt[1]),z=str(pt[2]))
                ids.append(index[pt])
            for f in faces:
                v = [ids[k] for k in f]
                if len(set(v))==3:
                    sub(ts,'triangle',v1=v[0],v2=v[1],v3=v[2])
                    edges.update(zip(v,v[1:]+v[:1]))
        assert all(n==edges[y,x]==1 for (x,y),n in edges.items()),label
        sub(components,'component',objectid=str(i))
        part = sub(meta,'part',id=str(i),subtype='normal_part')
        sub(part,'metadata',key='name',value=label)
        sub(part,'metadata',key='extruder',value=str(i-1))
    plate = sub(config,'plate')
    sub(plate,'metadata',key='plater_id',value='1')
    instance = sub(plate,'model_instance')
    for key,value in [('object_id','99'),('instance_id','0'),('identify_id','17')]:
        sub(instance,'metadata',key=key,value=value)
    resources.append(group)
    sub(sub(model,'build'),'item',objectid='99',transform='1 0 0 0 1 0 0 0 1 90 90 0')
    path = OUT/'print'/(name+'.3mf')
    with zipfile.ZipFile(path,'w',zipfile.ZIP_DEFLATED) as z:
        z.writestr('[Content_Types].xml','<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Default Extension="model" ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/><Default Extension="config" ContentType="application/octet-stream"/></Types>')
        z.writestr('_rels/.rels','<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Target="/3D/3dmodel.model" Id="rel0" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/></Relationships>')
        z.writestr('3D/3dmodel.model',ET.tostring(model,encoding='utf-8',xml_declaration=True))
        z.writestr('Metadata/model_settings.config',ET.tostring(config))
        n = len(parts)
        settings = dict(name='project_settings',version='02.05.00.66',
            printer_model='Bambu Lab A1 mini',printer_variant='0.4',printer_technology='FFF',
            printer_settings_id='Bambu Lab A1 mini 0.4 nozzle',nozzle_diameter=['0.4'],
            print_settings_id='0.20mm Standard @BBL A1M',enable_support='0',
            printable_area=['0x0','180x0','180x180','0x180'],printable_height='180',
            filament_type=['PLA']*n,filament_vendor=['Bambu Lab']*n,filament_ids=['GFA01']*n,
            filament_settings_id=['Bambu PLA Matte @BBL A1M']*n,
            filament_colour=[c.upper() for _,c,_ in parts],wall_loops='4',wall_generator='arachne',
            inherits_group=['']*(n+2),different_settings_to_system=['wall_generator;wall_loops']+['']*(n+1))
        settings['from']='project'
        z.writestr('Metadata/project_settings.config',json.dumps(settings))
    print(path)


def verify_needle(pointer,screw,motor,shell,disk,kitty):
    fixed_mount = box.s.fixed_mount()
    tube = next(p for n,_,_,p in motor if n=='tube')
    x,y = box.s.M3_POS[0]
    # Radial envelope covers every phase and every intermediate height.
    sweep = post(40,DECK,TIP_TOP+15)
    gap = sweep.distance_to(pointer)
    print('wheel sweep clearance',gap)
    assert gap>=1.5 and not (pointer & sweep)
    for phase in (0,3.75,7.5,11.25,15):
        turned = turn(phase)*disk
        for step in range(61):
            clear(pointer,Pos(0,0,15-step*.25)*turned)
    # The fixed mount and the two alternative threaded supports share a datum.
    # Only the cut thread annulus may overlap the 2.6 mm pilot.
    for p in [fixed_mount,pointer,motor[0][3],motor[4][3],shell[1]]:
        clear(screw,p)
    engagement = 10-FOOT_T-box.s.DISC_H
    assert engagement>0
    core = Pos(x,y,0)*post(1.3,-box.s.PLATE_H-engagement,-box.s.PLATE_H)
    for p in [tube,shell[0]]:
        clear(p,core)
        assert abs(overlap(p,screw)-pi*(1.5**2-1.3**2)*engagement)<1e-4
        assert p.distance_to(Pos(x,y,0)*post(1.29,-box.s.PLATE_H-11.99,-box.s.PLATE_H))>0
    print('M3 engagement / bottom clearance',engagement,12-engagement)
    for name,group,_,p in motor:
        if name!='M3x8_1':
            clear(pointer,p)
    for p in shell:
        clear(pointer,p)
    print('body/lid/tube/bell/base gaps',*[round(pointer.distance_to(p),3)
          for p in [*shell,tube,motor[0][3],motor[4][3]]])
    # Install pointer before the wheel. Tighten accessory screws at
    # the indexed phase so neither driver points along the upright.
    driver = Pos(x,y,0)*post(3.1,FOOT_T-box.s.BOSS_H,65)
    for p in [pointer,motor[0][3],motor[4][3],hub()]:
        clear(driver,p)
    for p in [hub(),kitty,*mounting_screws(),*nuts(),*fasteners()]:
        clear(pointer,p)
        clear(screw,p)
    for t in AXES:
        tool = turn(t)*radial(SEAT)*Cylinder(3.1,60,align=UP)
        clear(pointer,tool)
        clear(screw,tool)
    for loc in m.rotor_holes():
        clear(pointer,loc*post(2.65,FACE+FLOOR,TOP+40))
    # A bounding cylinder for the cat and puck during vertical insertion.
    clear(pointer,post(25,FACE,80))


def build():
    save_knob()
    motor = a.parts()
    bell = motor[0][3]
    h, pad, (carrier,bolts) = hub(),cup(),adapter()
    mount, screws, keepers = mounting_screws(),fasteners(),nuts()
    pointer = needle()
    screw = needle_screw()
    for name,p in [('hub',h),('blank',pad),('adapter',carrier),('needle',pointer)]:
        properties(name,p)
        q = Rot(0,-90,0)*p if name=='needle' else Rot(180,0,0)*p if name!='hub' else p
        save('rotor_'+name,Pos(0,0,-q.bounding_box().min.Z)*q)
    kitty = cat()
    properties('cat',kitty)
    save('rotor_cat',Pos(0,0,-FACE-.2)*kitty)
    save_black()
    variants = []
    for name,fn,bed in [('wheel',wheel,DECK),('wheel_plain',lambda:wheel(True),DECK)]:
        p,colors = fn()
        properties(name,p)
        assert abs(p.volume-sum(q.volume for _,_,q in colors))<.01
        for label,_,q in colors:
            assert q.is_valid,label
        save('rotor_'+name,Pos(0,0,-bed)*p)
        project('rotor_'+name,colors,bed)
        if name=='wheel':
            # One AMS Lite: share the dark ink with the rim pegs.
            project('rotor_wheel_4color',colors[:3]+[
                ('Ink and pegs',INK,Compound([colors[3][2],colors[4][2]]))],bed)
        variants.append((p,colors))
    (disk,art),_ = variants
    options = [kitty,carrier,pad]
    properties('mounting screws',Compound(mount),7.85)
    properties('side screws + nuts',Compound(screws+keepers),7.85)
    properties('board hardware',Compound(bolts),7.85)
    fixed = [p for _,g,_,p in motor if g=='stand']
    shift = Pos(0,0,-box.TOP-box.s.PLATE_H)
    shell = [shift*box.body(),shift*Pos(0,0,box.H)*Rot(180,0,0)*box.lid()]
    for p in fixed+shell+[bell,post(m.SHAFT/2,FACE,FACE+.5),*options,*bolts]:
        clear(h,p)
    for p in options:
        clear(p,bell)
    for p in shell+[bell,h,disk,carrier,screw]:
        clear(pointer,p)
    verify_needle(pointer,screw,motor,shell,disk,kitty)
    for b in bolts:
        for p in [carrier,disk,*mount,*screws,*keepers]:
            clear(b,p)
    for angle in (90,180,270):
        assert overlap(h,turn(angle)*pad)>1
    for t,n,s in zip(AXES,keepers,screws):
        clear(h,turn(t)*Pos(NUT_OUT-NUT_T/2,0,FACE-1)*Box(NUT_T,AF,7.6,align=UP))
        clear(n,s)
        for p in [h,bell,*options]:
            clear(n,p)
            clear(s,p)
            clear(turn(t)*radial(SEAT)*Cylinder(3.1,38,align=UP),p)
        assert s.distance_to(pad)<1e-5
    for loc,b in zip(m.rotor_holes(),mount):
        for p in [h,bell,*options,*screws,*keepers,*fixed,*shell]:
            clear(b,p)
        for p in [h,*keepers,*screws]:
            clear(p,loc*post(2.65,FACE+FLOOR,TOP+30))
        print('tip to stator',b.distance_to(motor[5][3]))
    groups=[]
    for name,items in [('cat',[('Black cat','#242329',kitty)]),('roulette',art+[('adapter',GOLD,carrier),('needle','#b3402a',pointer),
            ('needle_M3x10',a.STEEL,screw),('fixed_mount',a.BLUE,box.s.fixed_mount())]+
            [(f'board_{i}',a.STEEL,b) for i,b in enumerate(bolts)]),('platform',[('blank',GOLD,pad)])]:
        children=[]
        items += [(n,c,p) for n,_,c,p in motor if n in ('motor_bell','motor_base','motor_stator')]
        items += [('hub',TEAL,h)]
        for family,parts in [('M2x5',mount),('M3x5',screws),('nut',keepers)]:
            items += [(f'{family}_{i}',a.STEEL,p) for i,p in enumerate(parts)]
        for label,col,p in items:
            for i,solid in enumerate(p.solids()):
                q = Pos(len(groups)*80,0,0)*solid
                q.label = label if label=='fixed_mount' else label+'_'+str(i)
                q.color = Color(col)
                children.append(q)
        groups.append(Compound(label=name,children=children))
    export_step(Compound(label='rotor_mount',children=groups),str(OUT/'rotor_mount.step'))


if __name__=='__main__':
    import sys
    if '--knob-only' in sys.argv:
        save_knob()
    elif '--black-only' in sys.argv:
        save_black()
    else:
        build()
