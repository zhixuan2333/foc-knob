# Complete stacks. Run from cad with uv run --python 3.12 --with build123d python full_assembly.py
# Use the production STEP solids directly and undo their print orientations.
from copy import deepcopy
from functools import cache
from itertools import combinations
from pathlib import Path
from math import acos, tan, cos, sin, radians
from build123d import Vector, Edge, Wire, Plane, Circle, Box, sweep

from build123d import Color, Compound, Pos, Rot, export_step, import_step
import motor
import assembly as a
import motor_stand as s
import rotor_mount as r
import sound_box as box

OUT = Path(__file__).parent
BLACK, RED = '#3a3c44', '#b3402a'
GROUPS = ('base','sensor','motor','rotor_mount','top')
NAMES = ('cat','roulette','cat_sound_box','roulette_sound_box','knob_sound_box')


# Radial outlets from the motor underside photo. Solder height unknown.
# Keep the three wires side by side below the fixed motor base. Colours distinguish phases, not insulation.
WIRE_R = s.WIRE_OD/2
PHASES = ('#ef5137','#ffbc20','#1db895')


def round_lead(points,radii):
    # Tangent circular elbows, including the turn below the sound-box web.
    pts = [Vector(*p) for p in points]
    edges,previous = [],pts[0]
    for i,(a0,b,c) in enumerate(zip(pts,pts[1:],pts[2:])):
        u,v = (b-a0).normalized(),(c-b).normalized()
        bend = radii[i]
        d = bend*tan(acos(u.dot(v))/2)
        start,end = b-u*d,b+v*d
        assert (start-previous).dot(u)>-1e-6,(i,start,previous)
        if (start-previous).length>1e-6:
            edges.append(Edge.make_line(previous,start))
        edges.append(Edge.make_tangent_arc(start,u,end))
        previous=end
    edges.append(Edge.make_line(previous,pts[-1]))
    return sweep(Plane(origin=pts[0],z_dir=pts[1]-pts[0])*Circle(WIRE_R),path=Wire(edges))


@cache
def harness(sound):
    height = s.PLATE_H+(box.TOP if sound else s.TUBE_H)
    z = (box.CZ if sound else 7)-height
    leads=[]
    for k in (-1,0,1):
        offset = k*motor.LEAD_PITCH
        # Local coordinates along the -45 degree radius and its tangent.
        def outlet(r,t,h):
            return ((r+t)/2**.5,(t-r)/2**.5,h)
        # V1 is offset from the measured row. Illustrate the forced bends
        # without shifting the motor terminals or the printed aperture.
        x = s.V1_X+k*s.V1_PITCH*cos(radians(s.V1_ANGLE))
        y = s.V1_Y+k*s.V1_PITCH*sin(radians(s.V1_ANGLE))
        start = outlet(motor.LEAD_START,offset,motor.LEAD_Z)
        h = motor.LEAD_Z
        if k==1:
            points=[start,outlet(16.05,offset,h),(15.35,y,h),(x,y,h)]
            radii=[.78,.60,.67]
        elif k<0:
            points=[start,outlet(16.9,offset,h),(x,-13.2,h),(x,y,h)]
            radii=[1.3,1.4,.9]
        else:
            points=[start,outlet(15.9,offset,h),(11.55,-8.72,-1.55),(x,y,-2.06)]
            radii=[.59,.64,.78]
        points.append((x,y,z))
        radii.append(3)
        if sound:
            points += [(31+.8*k,y,z),(51,box.CY+2.1*k,z),(80,box.CY+2.1*k,z)]
            radii += [4,4]
        else:
            points += [(-2*k,y,z),(-2*k,-36,z)]
            radii.append(3)
        leads.append(round_lead(points,radii))
    return leads


@cache
def printed(name):
    p = import_step(OUT/'parts/step'/f'{name}.step')
    assert len(p.solids())==1 and p.is_valid,name
    return p.solids()[0]


@cache
def components():
    return a.parts()


def stack(name,axis=0):
    sound = name.endswith('sound_box')
    wheel = name.startswith('roulette')
    height = s.PLATE_H+(box.TOP if sound else s.TUBE_H)
    groups = {g:[] for g in GROUPS}
    def add(group,label,color,part):
        # Make independent STEP definitions so copies retain their own names.
        solid = deepcopy((Pos(axis,0,height)*part).solids()[0])
        solid.label,solid.color = name+'_'+label,Color(color)
        groups[group].append(solid)

    for label,group,color,p in components():
        if (sound and label=='tube') or (wheel and label=='M3x8_1'):
            continue
        if label in ('tube','fixed_mount','spacer','magnet_holder'):
            file = dict(fixed_mount='fixed_mount_v1',spacer=f'spacer_{a.SPACER}',magnet_holder='magnet_holder_4x2_bore5.0').get(label,label)
            q = Pos(0,0,p.bounding_box().min.Z)*printed(file)
            assert abs(q.volume-p.volume)<.01,(label,q.volume,p.volume)
            p=q
        target = 'sensor' if group=='sensor' else 'motor' if label.startswith('motor_') or group=='rotor' else 'base'
        add(target,label,color,p)
    if sound:
        bottom=Pos(0,0,-height)
        add('base','box_body',a.BLUE,bottom*printed('sound_box_body'))
        add('base','box_lid','#9ecbed',bottom*Pos(0,0,box.H)*Rot(180,0,0)*printed('sound_box_lid'))
        for i,(x,y) in enumerate(box.POSTS,1):
            add('base',f'lid_M3x8_{i}',a.STEEL,bottom*a.screw(x,y,box.H,3,8,6,2.4,False))
    leads = harness(sound)
    for i,(wire,col) in enumerate(zip(leads,PHASES),1):
        add('motor',f'phase_{i}',col,wire)
    add('rotor_mount','hub',r.TEAL,Pos(0,0,r.FACE)*printed('rotor_hub'))
    for family,parts in [('hub_M2x5',r.mounting_screws()),('side_M3x5',r.fasteners()),('M3_nut',r.nuts())]:
        for i,p in enumerate(parts,1):
            add('rotor_mount',f'{family}_{i}',a.STEEL,p)
    if wheel:
        add('top','adapter',BLACK,Pos(0,0,r.DECK)*Rot(180,0,0)*printed('rotor_adapter'))
        add('top','wheel_black',BLACK,Pos(0,0,r.DECK)*printed('rotor_wheel_black'))
        for i,p in enumerate(r.adapter()[1]):
            add('top',('wheel_nut_' if i%2 else 'wheel_M2.5x5_')+str(i//2+1),a.STEEL,p)
        add('base','needle',RED,Rot(0,90,0)*Pos(0,0,-r.HALF_W)*printed('rotor_needle'))
        add('base','needle_M3x10',a.STEEL,r.needle_screw())
    elif name.startswith('knob'):
        add('top','rotor_knob',BLACK,Pos(0,0,r.KNOB_TOP)*Rot(180,0,0)*printed('rotor_knob'))
    else:
        add('top','cat_black',BLACK,Pos(0,0,r.FACE+.2)*printed('rotor_cat'))
    return Compound(label=name,children=[Compound(label=name+'_'+g,children=v) for g,v in groups.items()])


def parts(tree):
    return {p.label.removeprefix(tree.label+'_'):p for group in tree.children for p in group.children}


def check(tree):
    items = parts(tree)
    assert len(items)==len(tree.solids())
    assert abs(tree.bounding_box().min.Z)<1e-5
    print(tree.label,len(items),tree.bounding_box().size)
    bounds = {k:v.bounding_box() for k,v in items.items()}
    # Model screws at their major diameters. These pilots are smaller
    # by design. The split stem of the magnet holder is a press fit.
    support = 'box_body' if 'box_body' in items else 'tube'
    expected = {frozenset(('motor_bell','magnet_holder')):'press fit'}
    for key in items:
        if key.startswith('M2x'):
            expected[frozenset(('fixed_mount',key))]='M2 pilot'
        if key.startswith(('M3x8_','needle_M3x10','lid_M3x8_')):
            expected[frozenset((support,key))]='M3 pilot'
    for i,j in combinations(items,2):
        b,c = bounds[i],bounds[j]
        if any(x<=y+1e-6 or u<=v+1e-6 for x,y,u,v in zip(b.max,c.min,c.max,b.min)):
            continue
        volume = r.overlap(items[i],items[j])
        if volume>1e-5:
            kind = expected.pop(frozenset((i,j)),None)
            assert kind,(tree.label,i,j,volume)
            print(' ',kind,i,j,round(volume,5))
    assert not expected,expected


def save(tree):
    path=OUT/f'full_{tree.label}.step'
    export_step(tree,path)
    actual=import_step(path)
    def verify(p,q):
        assert p.label==q.label and len(p.children)==len(q.children),(p.label,q.label)
        if not p.children:
            assert q.color and max(abs(x-y) for x,y in zip(p.color,q.color))<.001,p.label
            assert abs(p.volume-q.volume)<.01,p.label
        for u,v in zip(p.children,q.children):
            verify(u,v)
    verify(tree,actual)
    assert actual.is_valid
    print(path.name,'round trip OK')


if __name__=='__main__':
    for name in NAMES:
        tree=stack(name)
        check(tree)
        save(tree)
    save(Compound(label='all',children=[stack(n,i*170) for i,n in enumerate(NAMES)]))
