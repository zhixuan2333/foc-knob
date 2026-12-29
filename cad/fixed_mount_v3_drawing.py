"""A4 shop drawing from the released V1 or V3 STEP. No model exports.
uv run --python 3.12 --with build123d --with reportlab --with pymupdf python fixed_mount_v3_drawing.py
"""
from math import atan2, degrees, hypot, ceil
from pathlib import Path
from collections import Counter
import pymupdf as fitz
from PIL import Image
from reportlab.pdfgen.canvas import Canvas
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.lib.units import mm
from reportlab.lib.colors import HexColor
from build123d import Face, GeomType, Plane, Rot, section, import_step
import motor_stand as s
import assembly
import rotor_mount

out = Path(__file__).resolve().parent
import sys
v1 = '--v1' in sys.argv
version = 1 if v1 else 3
title_text = f'Fixed mount V{version}'
part = import_step(out/f'parts/step/fixed_mount_v{version}.step')
assert part.is_valid and len(part.solids()) == 1
planes = [f for f in part.faces() if f.geom_type == GeomType.PLANE and abs(f.normal_at().Z)>.999]
cyl = [f for f in part.faces() if f.geom_type == GeomType.CYLINDER]
def near(a,b):
    return abs(a-b)<.001
def center(f):
    x,y,_=f.axis_of_rotation.position
    return x,y
def radial(f):
    return hypot(*center(f))
def angle(f):
    return round(degrees(atan2(*center(f)[::-1]))%360,4)%360
def span(f):
    return f.bounding_box().size.Z
def group(radius):
    return [f for f in cyl if near(f.radius,radius)]
def fmt(n):
    return f'{n:.3f}'.rstrip('0').rstrip('.')
def angles(fs):
    return ' / '.join(fmt(angle(f))+'°' for f in sorted(fs,key=angle))
def check(name,measured,nominal):
    print(name,fmt(measured))
    assert near(measured,nominal),(name,measured,nominal)
    return measured

# Classify by axes, then measure the faces in the exported part.
od=check('OD',part.bounding_box().size.X,2*s.R_OUT)
height=check('height',part.bounding_box().size.Z,s.PLATE_H)
disc=check('disc',span(max(cyl,key=lambda f:f.radius)),s.DISC_H)
boss=check('boss height',height-disc,s.BOSS_H)
central=sorted([f for f in cyl if radial(f)<.001], key=lambda f:f.radius)
bore=check('bore',2*central[0].radius,s.SHAFT_HOLE if v1 else s.WIDE_BORE)
boss_d=check('boss diameter',2*central[1].radius,2*s.BOSS_R)
top=next(f for f in planes if near(f.center().Z,height))
boss_w=top.bounding_box().size.X
boss_y=top.bounding_box().size.Y
if v1:
    # Each elongated hole has two end circles. Use the outer end for its angle.
    holes=[f for f in group(s.MOTOR_SLOT/2) if radial(f)>max(s.MOTOR_R)]
    seats=[f for f in group(s.MOTOR_HEAD/2) if radial(f)>max(s.MOTOR_R)]
    pitch=2*max(s.MOTOR_R)
    slot_span=max(map(radial,group(s.MOTOR_SLOT/2)))-min(map(radial,group(s.MOTOR_SLOT/2)))
    seat=check('seat',height-min(f.bounding_box().min.Z for f in planes if
        f.normal_at().Z<0 and f.bounding_box().min.Z>disc),s.MOTOR_SEAT)
else:
    mot=[f for f in cyl if near(radial(f),s.WIDE_PITCH/2)]
    holes=[f for f in mot if f.bounding_box().min.Z>1]
    seats=[f for f in mot if f not in holes]
    pitch=check('pitch',sum(radial(f) for f in holes)*2/len(holes),s.WIDE_PITCH)
    seat=check('seat',span(holes[0]),s.MOTOR_SEAT)
assert len(holes)==len(seats)==3 and sorted(map(angle,holes))==[0,90,180]
motor_d=holes[0].radius*2
head=check('counterbore',2*seats[0].radius,s.MOTOR_HEAD)
mount=sorted([f for f in cyl if radial(f)>s.R_OUT*.8],key=angle)
assert tuple(map(angle,mount))==s.M3_ANGLES
mount_r=check('mount R',radial(mount[0]),s.M3_R)
pilots=group(s.BOARD_PILOT/2)
blind=min(pilots,key=span)
assert len(pilots)==4 and sum(near(span(f),height) for f in pilots)==3
assert all(near(x,y) for x,y in zip(center(blind),s.EXIT))
depth=check('blind depth',span(blind),s.PILOT_DEPTH)
ceiling=next(f for f in planes if near(f.center().Z,depth+s.CAP))
cap=check('cap',ceiling.center().Z-depth,s.CAP)
board=check('board pitch',2*center(blind)[0],2*s.BOARD)
post=check('post',span(group(s.PILLAR_D/2)[0]),s.BOSS_H+s.PILLAR_TOP)
short=check('low post',ceiling.center().Z-disc,depth+cap-s.DISC_H)
pocket=next(f.bounding_box() for f in planes if f.normal_at().Z<0 and f.bounding_box().min.Y<0 and f.bounding_box().max.Y<0 and f.bounding_box().size.X>10)
slot_width,slot_end,slot_x,slot_y,slot_angle,edge_break = (
    (s.V1_WIDTH,s.V1_PITCH,s.V1_X,s.V1_Y,s.V1_ANGLE,s.V1_EDGE) if v1 else
    (s.SLOT_WIDTH,s.END_OFFSET,s.LEAD_X,s.LEAD_Y,s.LEAD_ANGLE,s.EDGE_BREAK))
ends=group(slot_width/2)
assert len(ends)==2
(x1,y1),(x2,y2)=sorted(map(center,ends))
x,y=(x1+x2)/2,(y1+y2)/2
radius=check('slot datum',hypot(x,y),hypot(slot_x,slot_y))
direction=check('tangent',degrees(atan2(y2-y1,x2-x1)),slot_angle)
length=check('slot length',hypot(x2-x1,y2-y1)+2*ends[0].radius,2*slot_end+slot_width)
edge=check('chamfer',ends[0].bounding_box().min.Z,edge_break)
sections=[section(Rot(0,0,a)*part,section_by=Plane.XZ) for a in (0,45)]
pos=sorted([f.bounding_box() for f in sections[1].faces() if f.center().X>0],key=lambda b:b.min.X)
width=slot_width if v1 else check('slot middle',pos[-1].min.X-pos[-2].max.X,s.SLOT_WIDTH+s.CROWN-s.INNER_RISE)
print('motor hole',motor_d,'pocket',pocket,'boss',boss_w,boss_y)
# Use the hardware BOM from the assembly, including the needle variant.
hardware=Counter(n.split('_')[0].replace('x','×') for n,*_ in assembly.parts() if n.startswith('M2') or n.startswith('M3'))
motor,pcb,stand=sorted(hardware)
needle=rotor_mount.needle_screw()
shank=max((f for f in needle.faces() if f.geom_type==GeomType.CYLINDER),key=span)
# Verify constant-derived callouts and the printed screw schedules.
for f in holes:
    check('motor through diameter',f.radius*2,motor_d)
    if not v1: check('seat',height-f.bounding_box().min.Z,s.MOTOR_SEAT)
for f in mount:
    check('M3 clearance',2*f.radius,2*mount[0].radius)
for f in pilots:
    assert all(near(abs(z),s.BOARD) for z in center(f))
for f in ends:
    check('exit chamfer',disc-f.bounding_box().max.Z,edge_break)
check('slot X',x,slot_x)
check('slot Y',y,slot_y)
check('Pillar OD',2*group(s.PILLAR_D/2)[0].radius,s.PILLAR_D)
check('Short OD',2*group(s.SHORT_R)[0].radius,2*s.SHORT_R)
check('Boss max X',boss_w,2*(max(s.MOTOR_R)+.2+(s.MOTOR_SLOT+5)/2))
check('Boss max Y',boss_y,boss_w/2+s.BOSS_R)
assert hardware[motor]==len(holes) and hardware[pcb]==len(pilots) and hardware[stand]==len(mount)
needle_size=f'M{fmt(2*shank.radius)}×{fmt(span(shank))}'

pdfmetrics.registerFont(TTFont('JP','/Library/Fonts/Arial Unicode.ttf'))
pdf=out/f'fixed_mount_v{version}_drawing.pdf'
c=Canvas(str(pdf),pagesize=(297*mm,210*mm))
c.setTitle(title_text)
ink='#142d42'; blue='#006589'; teal='#007868'; gold='#ad470a'; gray='#496376'; rule='#b8cbd3'
def line(x,y,u,v,col=ink,w=.22,dash=None):
    c.setStrokeColor(HexColor(col));c.setLineWidth(w)
    c.setDash(dash or [])
    c.line(x,y,u,v);c.setDash([])
def txt(x,y,t,h=3.35,col=ink,align='l',bold=False,rot=0):
    c.saveState();c.translate(x,y);c.rotate(rot);c.scale(1,-1)
    f='Helvetica-Bold' if bold and t.isascii() else 'JP'
    c.setFillColor(HexColor(col));c.setFont(f,h)
    L=pdfmetrics.stringWidth(t,f,h)
    c.drawString(-L*{'l':0,'r':1,'c':.5}[align],-h*.34,t)
    c.restoreState()
def band(x,y,w,h,fill):
    c.setFillColor(HexColor(fill));c.rect(x,y,w,h,fill=1,stroke=0)
def dot(x,y,col,r=.5):
    c.setFillColor(HexColor(col));c.circle(x,y,r,fill=1,stroke=0)
def page(num,title):
    c.translate(0,210*mm);c.scale(mm,-mm);c.setLineJoin(1)
    txt(10,11,title_text,6.1,ink,'l',True)
    txt(67,11,title,4,blue)
    txt(287,11,f'{title_text}      {num}  /  2',3.6,gray,'r',True)
    line(10,18,287,18,ink,.42)
    line(10,193,287,193,rule)
    txt(10,199,'A4 横　｜　縮尺 2:1　｜　単位 mm　｜　印刷は「実際のサイズ」100%',3.1)
    txt(137,199,'＊ 写真推定に基づく設計値',3.1,gold)
    txt(229,199,'印刷確認',3,gray,'r')
    line(237,199,287,199)
    for x0 in (237,287):line(x0,197,x0,201)
    txt(262,196.5,'50 mm',2.6,gray,'c')
def poly(face,project,fill,hatch=False):
    p=c.beginPath()
    for wire in face.wires():
        for j,e in enumerate(wire.order_edges()):
            count=1 if e.geom_type==GeomType.LINE else max(16,ceil(e.length/.22))
            pts=[project(e.position_at(i/count)) for i in range(count+1)]
            if j==0:p.moveTo(*pts[0])
            for pt in pts[1:]:p.lineTo(*pt)
        p.close()
    c.setStrokeColor(HexColor(ink));c.setLineWidth(.25);c.setFillColor(HexColor(fill))
    c.drawPath(p,stroke=1,fill=1,fillMode=0)
    if hatch:
        c.saveState();c.clipPath(p,stroke=0,fillMode=0)
        for j in range(-100,300,2):line(j,0,j-200,200,blue,.12)
        c.restoreState()
def dim(a,b,y0,y1,t,vert=False):
    def pt(x,y):return (y,x) if vert else (x,y)
    for x0 in (a,b):
        line(*pt(x0,y0),*pt(x0,y1+(1 if y1>y0 else -1)),blue,.14)
        for j in [-.5,.5]:line(*pt(x0,y1),*pt(x0+(1.7 if x0==a else -1.7),y1+j),blue,.23)
    line(*pt(a,y1),*pt(b,y1),blue,.19)
    level=y1+3 if vert and y1>y0 else y1-3
    txt(*pt((a+b)/2,level),t,3.35,blue,'c',rot=90 if vert else 0)
def tag(a,b,x0,y0,t,col=blue):
    d=1 if x0>a else -1
    dot(a,b,col,.46);line(a,b,x0-d*3,y0,col,.19);line(x0-d*3,y0,x0,y0,col,.19)
    txt(x0+d,y0,t,3.15,col,'l' if d==1 else 'r')
def row(x0,y0,key,value):
    txt(x0,y0,key,3.35,blue);txt(x0+27,y0,value,3.32)
def heading(x0,y0,t):
    band(x0,y0-2,1,4,teal);txt(x0+3,y0,t,3.95,ink)
def cross(x0,y0):
    line(x0-1.5,y0,x0+1.5,y0,gray,.13);line(x0,y0-1.5,x0,y0+1.5,gray,.13)
page(1,'取付穴と位置　／　上面・下面')
Y=84
for X,sign in [(74,1),(220,-1)]:
    def project(v):return X+2*sign*v.X,Y-2*v.Y
    for f in sorted(planes,key=lambda f:sign*f.center().Z):
        if f.normal_at().Z*sign<0:continue
        z=f.center().Z
        fill='#edf3f6'
        if sign==1:
            if near(z,height):fill='#bcd6e7'
            elif near(z,disc+short):fill='#ffcda2'
            elif near(z,disc+post):fill='#9bd3c8'
        elif near(z,depth):fill='#ffcda2'
        elif near(z,pocket.max.Z):fill='#9bd3c8'
        elif near(z,height-seat):fill='#bcd6e7'
        poly(f,project,fill)
    for x0,y0 in s.M3_POS+s.CORNERS+[(0,0)]:
        if sign==1 and (x0,y0)==s.EXIT:continue
        cross(X+2*x0*sign,Y-2*y0)
    for f in holes:
        u,v=center(f)
        scale=pitch/radial(f)
        cross(X+sign*scale*u,Y-scale*v)
heading(10,25,'上面　モーター側')
heading(158,25,'下面　基板側')
txt(287,25,'左右反転',3.2,gray,'r')
line(148,22,148,146,rule)
dim(74-pitch,74+pitch,Y,31,fmt(pitch)+'＊')
dim(74-od,74+od,Y,143,'φ'+fmt(od))
dim(220-board,220+board,Y-board,31,fmt(board)+'＊')
dim(Y-board,Y+board,220+board,276,fmt(board)+'＊',True)
for dx,dy,t in [(1,0,'A'),(2**-.5,2**-.5,'B')]:
    for k in [-1,1]:
        line(74+dx*4*k,Y+dy*4*k,74+dx*51*k,Y+dy*51*k,gray,.16,[3,1,.5,1])
        txt(74+dx*54*k,Y+dy*54*k,t,3.6,gray,'c',True)
band(68.5,Y-2.3,11,4.6,'#ffffff')
txt(74,Y,'φ'+fmt(bore),3.15,ink,'c')
tag(74,Y-41,107,38,'台の固定穴')
tag(74,Y-19,119,55,'モーター')
tag(74-board,Y+board,49,110,'通し穴',teal)
tag(74+board,Y+board,126,94 if v1 else 100,'低い柱',gold)
tag(74+2*x,Y-2*y,126,119,'配線穴＊')
tag(220-pitch,Y-3,174,59,'座ぐり')
tag(220-board,Y+board,177,116,'止まり穴',gold)
tag(220+11,Y+14,262,118,'ピン逃げ',teal)
txt(37,136,'＋X →　＋Y ↑',3,gray)
txt(220,140,'角度・座標は上面基準。＋X から反時計回り。',3.2,gray,'c')
line(10,150,287,150,rule)
heading(10,157,'モーターと台')
if v1:
    row(10,166,'モーター',f'{len(holes)} × 長穴 {fmt(motor_d)} × {fmt(motor_d+slot_span)}　 {angles(holes)}')
    row(10,175,'取付半径',f'R{fmt(min(s.MOTOR_R))} ～ {fmt(pitch/2)}　座ぐり {fmt(head)} × {fmt(head+slot_span)}　深さ {fmt(height-seat)}')
else:
    row(10,166,'モーター',f'{len(holes)} × φ{fmt(motor_d)}　 {angles(holes)}')
    row(10,175,'取付半径',f'R{fmt(pitch/2)}＊　座ぐり φ{fmt(head)}　深さ {fmt(height-seat)}')
row(10,184,'台の固定穴',f'{len(mount)} × φ{fmt(mount[0].radius*2)}　R{fmt(mount_r)}　 {angles(mount)}')
heading(158,157,'センサー基板とピン逃げ')
row(158,166,'M2 下穴',f'φ{fmt(blind.radius*2)}　通し {len(pilots)-1} か所、止まり 1 か所')
row(158,175,'ピン逃げ',f'{fmt(pocket.size.X)} × {fmt(pocket.size.Y)}　深さ {fmt(pocket.max.Z)}　中心 ({fmt(pocket.center().X)}, {fmt(pocket.center().Y)})')
row(158,184,'逃げの形状',f'中央穴と連通。両端は柱の周囲 R{fmt(group(2.8)[0].radius)} を残す。')
c.showPage()

page(2,'断面・配線穴・取付ねじ')
for i,(base,caption) in enumerate([(55,'A–A　中心断面　／　X 軸'),(114,'B–B　低い柱の断面　／　−45°' if v1 else 'B–B　配線出口断面　／　−45°')]):
    heading(10,base-29,caption)
    for face in sections[i].faces():
        poly(face,lambda v:(75+2*v.X,base-2*v.Z),'#e6f1f7',True)
    line(75,base-16,75,base+4,gray,.16,[2,1])
    line(27,base+1,123,base+1,gray,.13,[2,1])
    txt(75,base+5,'中心',2.9,gray,'c')
dim(55-2*height,55,75-boss_w,17,fmt(height),True)
dim(55-2*disc,55,123,138,fmt(disc),True)
dim(75-boss_w,75+boss_w,55-2*height,35,fmt(boss_w))
dim(75-bore,75+bore,55-2*(height-seat),68,'φ'+fmt(bore))
tag(75+pitch+4,48,115,37,'座面厚 '+fmt(seat))
tag(75-pitch-4,53,41,65,('座ぐり幅 ' if v1 else '座ぐり φ')+fmt(head))
tag(75-2*hypot(*s.EXIT),109,28,123,'通し',teal)
tag(75+2*hypot(*s.EXIT),111,114,128,'止まり',gold)
if not v1: tag(75+2*radius,110,120,94,'配線穴＊')
tag(75+2*hypot(*s.EXIT),107.6,108,86,'天井 '+fmt(cap),gold)
tag(75-2*hypot(*s.EXIT)-3,106,34,95,'通常柱',teal)
line(148,24,148,133,rule)
heading(156,26,'ボス・柱　／　円板上面からの高さ')
row(156,36,'ボス',f'基本径 φ{fmt(boss_d)}　高さ {fmt(boss)}　外接寸法 {fmt(boss_w)} × {fmt(boss_y)}')
row(156,45,'通常柱',f'φ{fmt(s.PILLAR_D)}　高さ {fmt(post)}　上面からの段差 {fmt(boss-post)}')
row(156,54,'低い柱',f'φ{fmt(2*s.SHORT_R)}　高さ {fmt(short)}　上面からの段差 {fmt(boss-short)}')
row(156,63,'止まり穴',f'下面から深さ {fmt(depth)}　天井厚 {fmt(cap)}　中心 ({fmt(s.EXIT[0])}, {fmt(s.EXIT[1])})')
line(156,71,287,71,rule)
heading(156,79,'配線穴＊　／　拡大図 6:1')
# Unroll the actual throat profile along its tangent for dimensioning.
profile=section(part,section_by=Plane.XY.offset(disc/2))
wire=next(w for f in profile.faces() for w in f.inner_wires()
          if hypot(w.bounding_box().center().X-x,w.bounding_box().center().Y-y)<1)
def detail(v):
    u,vv=(x2-x1)/(2*slot_end),(y2-y1)/(2*slot_end)
    return 183+6*((v.X-x)*u+(v.Y-y)*vv),110+6*((v.X-x)*vv-(v.Y-y)*u)
poly(Face(wire),detail,'#d0ebe6')
dim(183-length*3,183+length*3,110,92,fmt(length))
for off in (-slot_end,slot_end):
    cross(183+6*off,110)
line(154,110,211,110,teal,.15,[2,1])
txt(183,127,'基準点は両端円弧の中心間の中点',2.85,gray,'c')
for k,t in enumerate([f'基準点　R{fmt(radius)}　角度 {fmt(degrees(atan2(y,x)))}°',
                     f'XY　({fmt(x)}, {fmt(y)})' if v1 else f'XY　({x:.2f}, {y:.2f})',
                     f'長手方向　＋X から {fmt(direction)}°',
                     f'端部 φ{fmt(2*ends[0].radius)}　中央幅 {fmt(width)}',
                     f'両面 C{fmt(edge)}　線径 φ{fmt(s.WIRE_OD)}']):
    txt(216,90+k*8.5,t,3.15)
line(10,136,287,136,rule)
heading(10,144,'使用ねじ　／　なべ小ねじ')
for i,(a,b,d,e) in enumerate([('固定先','ねじ','本数','組立条件'),
        ('モーター',motor,hardware[motor],'固定側の対向穴間隔 '+(fmt(min(s.MOTOR_R)*2)+' / ' if v1 else '')+fmt(pitch)+(' mm＊' if v1 else ' mm 専用＊')),
        ('センサー基板',pcb,hardware[pcb],f'スペーサー {fmt(min(s.SPACERS))} mm のときは全数 M2×{s.board_screw_length(min(s.SPACERS))} に変更'),
        ('台',stand,hardware[stand],f'固定針を付けるときは ＋Y 側の 1 本を {needle_size} に変更')]):
    v=153+10*i
    band(10,v-4.7,277,9.8,ink if not i else ('#eff5f7' if i%2 else '#ffffff'))
    for xx,t in zip([14,70,113,142],[a,b,d,e]):txt(xx,v,str(t),3.45,'#ffffff' if not i else ink)
c.showPage()
c.save()
pages=[]
with fitz.open(pdf) as doc:
    for pg in doc:
        pix=pg.get_pixmap(dpi=240)
        pages.append(Image.frombytes('RGB',(pix.width,pix.height),pix.samples))
w,h=pages[0].size
image=Image.new('RGB',(w,2*h+6),'#cbd8df')
for i,pg in enumerate(pages):image.paste(pg,(0,i*(h+6)))
image.save(pdf.with_suffix('.png'),dpi=(240,240))
