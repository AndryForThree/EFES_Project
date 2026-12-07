#!/usr/bin/env python3
"""Generate the approved Premium startup as two 320x240 SVG files.
All artwork, including the outlined wordmark, is embedded in this source.
Python standard library only; no fonts or rasterizer required.
"""
import argparse
import bisect
import copy
import math
import xml.etree.ElementTree as ET
from pathlib import Path

SVG = 'http://www.w3.org/2000/svg'
INK = 'http://www.inkscape.org/namespaces/inkscape'
ET.register_namespace('', SVG)
ET.register_namespace('inkscape', INK)
WIDTH, HEIGHT = 320, 240

PALETTE = {
    'navy': '#082745',
    'deep': '#041426',
    'deep2': '#071D35',
    'cyan': '#00D9FF',
    'cyan2': '#05B8F4',
    'blue': '#1484E6',
    'blue2': '#1A5FB4',
    'white': '#F4F9FF',
    'ice': '#DFECF8',
    'ink': '#092641',
    'shadow': '#001227',
}

WIDTH_F = float(WIDTH)
HEIGHT_F = float(HEIGHT)
LOGO_X, LOGO_Y, LOGO_WIDTH = 74, 15, 172
TEXT_CENTER_X = 160
TEXT_BASELINE_Y = 183
UNDERLINE_Y = 194


def el(parent, tag, **attrs):
    return ET.SubElement(parent, f'{{{SVG}}}{tag}', {k.rstrip('_').replace('_', '-'): str(v) for k, v in attrs.items()})


def layer(parent, id_, label, **attrs):
    g = el(parent, 'g', id=id_, **attrs)
    g.set(f'{{{INK}}}groupmode', 'layer')
    g.set(f'{{{INK}}}label', label)
    return g


def path(parent, d, **attrs):
    return el(parent, 'path', d=d, **attrs)


def rect(parent, **attrs):
    return el(parent, 'rect', **attrs)


def circle(parent, **attrs):
    return el(parent, 'circle', **attrs)


def polygon(parent, points, **attrs):
    return el(parent, 'polygon', points=' '.join(f'{x},{y}' for x, y in points), **attrs)


def gradient(defs, id_, stops, kind='linear', **attrs):
    g = el(defs, f'{kind}Gradient', id=id_, **attrs)
    for stop in stops:
        pos, color, *rest = stop
        extra = {'offset': pos, 'stop_color': color}
        if rest:
            extra['stop_opacity'] = rest[0]
        el(g, 'stop', **extra)
    return g


def filters(defs):
    # Soft text shadow
    f = el(defs, 'filter', id='soft-shadow', x='-20%', y='-20%', width='140%', height='160%')
    el(f, 'feOffset', dx='0', dy='1.2', result='off')
    el(f, 'feGaussianBlur', in_='off', stdDeviation='1.1', result='blur')
    el(f, 'feColorMatrix', in_='blur', type='matrix',
       values='0 0 0 0 0  0 0 0 0 0.05  0 0 0 0 0.12  0 0 0 0.45 0', result='shadow')
    merge = el(f, 'feMerge')
    el(merge, 'feMergeNode', in_='shadow')
    el(merge, 'feMergeNode', in_='SourceGraphic')

    # Small glow for cyan details
    f2 = el(defs, 'filter', id='cyan-glow', x='-30%', y='-30%', width='160%', height='160%')
    el(f2, 'feGaussianBlur', stdDeviation='1.1', result='blur')
    el(f2, 'feColorMatrix', in_='blur', type='matrix',
       values='0 0 0 0 0  0 0 0 0 0.75  0 0 0 0 1  0 0 0 0.35 0', result='glow')
    merge2 = el(f2, 'feMerge')
    el(merge2, 'feMergeNode', in_='glow')
    el(merge2, 'feMergeNode', in_='SourceGraphic')


def add_defs(root):
    c = PALETTE
    defs = el(root, 'defs')
    gradient(defs, 'bg', [('0%', c['navy']), ('100%', c['deep'])], x1='0%', y1='0%', x2='0%', y2='100%')
    gradient(defs, 'bg-vignette', [('0%', '#0B3157', '0.0'), ('65%', '#06213D', '0.0'), ('100%', '#02101E', '0.62')],
             kind='radial', cx='50%', cy='48%', r='72%')
    gradient(defs, 'glow-radial', [('0%', '#16D8FF', '0.14'), ('55%', '#16D8FF', '0.04'), ('100%', '#16D8FF', '0')],
             kind='radial', cx='50%', cy='42%', r='45%')
    gradient(defs, 'accent', [('0%', c['cyan']), ('55%', c['cyan2']), ('100%', c['blue'])], x1='0%', y1='0%', x2='100%', y2='100%')
    gradient(defs, 'accent-h', [('0%', c['blue']), ('52%', c['cyan']), ('100%', c['blue'])], x1='0%', y1='0%', x2='100%', y2='0%')
    gradient(defs, 'wheel', [('0%', '#FFFFFF'), ('65%', '#F1F7FF'), ('100%', '#D8E4F2')], x1='0%', y1='0%', x2='0%', y2='100%')
    gradient(defs, 'road-blue', [('0%', '#31D7FA'), ('55%', '#12B9EA'), ('100%', '#1683CD')], gradientUnits='userSpaceOnUse', x1=5, y1=257, x2=238, y2=171)
    gradient(defs, 'road-white', [('0%', '#FFFFFF'), ('70%', '#F0F6FD'), ('100%', '#D9E7F7')], x1='0%', y1='0%', x2='0%', y2='100%')
    gradient(defs, 'wordmark-fill', [('0%', '#FFFFFF'), ('100%', '#E8F2FC')], x1='0%', y1='0%', x2='0%', y2='100%')
    gradient(defs, 'gauge-metal', [('0%', '#53E7FF'), ('30%', '#00CEF3'), ('66%', '#09A7E9'), ('100%', '#2082CB')], gradientUnits='userSpaceOnUse', x1=32, y1=20, x2=276, y2=110)
    gradient(defs, 'lane-ink', [('0%', '#1165A5'), ('52%', '#073656'), ('100%', '#082440')], gradientUnits='userSpaceOnUse', x1=210, y1=172, x2=125, y2=257)
    gradient(defs, 'pulse-metal', [('0%', '#2D96E6'), ('55%', '#39DBFF'), ('100%', '#1889D7')], gradientUnits='userSpaceOnUse', x1=210, y1=200, x2=332, y2=165)
    filters(defs)
    return defs


def add_background(root):
    c = PALETTE
    bg = layer(root, 'background', '01 · Background')
    rect(bg, x='0', y='0', width=WIDTH, height=HEIGHT, fill='url(#bg)')
    rect(bg, x='0', y='0', width=WIDTH, height=HEIGHT, fill='url(#bg-vignette)')
    circle(bg, cx='160', cy='86', r='88', fill='url(#glow-radial)')
    return bg


# HUD corners: one master geometry, reflected about the display center.
HUD_MARGIN_X = 10.0
HUD_MARGIN_Y = 9.0
HUD_OUTER_STROKE = 1.55
HUD_INNER_STROKE = 1.55
HUD_NODE_RADIUS = 2.7
HUD_SLASH_COUNT = 3
HUD_SLASH_WIDTH = 4.5
HUD_SLASH_PITCH = 7.0
HUD_SLASH_HEIGHT = 7.2
HUD_SLASH_SHEAR = 5.7
HUD_SLASH_X = 51.0


def add_corners(root):
    corners = layer(root, 'corners', '02 · HUD corners', fill='none')
    outer_color = '#18C9F0'
    inner_color = '#68A9D6'
    for side, transform in (
        ('left', f'translate({HUD_MARGIN_X} {HUD_MARGIN_Y})'),
        ('right', f'translate({WIDTH-HUD_MARGIN_X} {HUD_MARGIN_Y}) scale(-1 1)'),
    ):
        g = el(corners, 'g', id=f'hud-{side}', transform=transform)
        # Outer rail is joined to the first of three sheared bars.
        path(g, f'M0 26 V13 Q0 11 1.7 9.3 L9.5 1.7 Q11.2 0 14 0 H{HUD_SLASH_X+HUD_SLASH_WIDTH/2}',
             stroke=outer_color, stroke_width=HUD_OUTER_STROKE,
             stroke_linecap='round', stroke_linejoin='round')
        # Inner rail stops at the ring rather than drawing through it.
        path(g, 'M6.5 35 V21 M8.7 14.8 L15 8.5 Q17 6.5 20 6.5 H43.3',
             stroke=inner_color, stroke_width=HUD_INNER_STROKE,
             stroke_linecap='round', stroke_linejoin='round')
        circle(g, cx=6.5, cy=17.5, r=HUD_NODE_RADIUS,
               stroke=inner_color, stroke_width=HUD_INNER_STROKE, fill='none')
        for i in range(HUD_SLASH_COUNT):
            x = HUD_SLASH_X + i*HUD_SLASH_PITCH
            top, bottom = -HUD_OUTER_STROKE/2, -HUD_OUTER_STROKE/2+HUD_SLASH_HEIGHT
            polygon(g, [(x,top),(x+HUD_SLASH_WIDTH,top),
                        (x+HUD_SLASH_WIDTH-HUD_SLASH_SHEAR,bottom),
                        (x-HUD_SLASH_SHEAR,bottom)],
                    id=f'hud-{side}-slash-{i+1}', fill=outer_color)
    return corners


# Geometry in the original 344-unit logo coordinate system (2 units/display pixel).
# Gauge is one continuous tapered sweep followed by three coaxial sectors.
# Shared outer rim, from lower-left to upper-right. These are the exact
# cubic Beziers of the approved wheel, not an independently fitted circle.
WHEEL_RIM = (
    ((74,190),(61,174),(50,150),(52,126)),
    ((52,126),(55,74),(99,35),(153,35)),
    ((153,35),(183,35),(207,47),(229,72)),
    ((229,72),(242,87),(250,105),(251,126)),
)
# All distances are logo units (2 units = 1 display pixel by default).
GAUGE_CLEARANCE = 7.5
GAUGE_THICKNESS = 15.5
GAUGE_START_S = 51.0
GAUGE_SWEEP_END_S = 244.0
GAUGE_GAP_S = 6.0
GAUGE_SEGMENT_S = 23.0
GAUGE_SEGMENTS = 3


def xy(p):
    return f'{p[0]:.4f} {p[1]:.4f}'


def rim_tangent(curve,t):
    a,b,c,d=curve
    v=tuple(3*((1-t)**2*(b[j]-a[j])+2*(1-t)*t*(c[j]-b[j])+t*t*(d[j]-c[j])) for j in (0,1))
    length=math.hypot(*v)
    return tuple(x/length for x in v)


def rim_arc_table():
    # Arc-length lookup: dense sampling gives uniform spacing in length,
    # rather than in the arbitrary Bezier parameter. At the original rim's
    # nearly tangent joins, average the two normals for a continuous offset.
    lengths,points,normals=[],[],[]
    distance=0.0
    for k,curve in enumerate(WHEEL_RIM):
        for i in range(513):
            t=i/512
            point=bezier(curve,t)
            tx,ty=rim_tangent(curve,t)
            normal=(ty,-tx) # outward for clockwise traversal in SVG coordinates
            if k and i==0:
                prev=normals[-1]
                avg=(prev[0]+normal[0],prev[1]+normal[1])
                mag=math.hypot(*avg)
                normals[-1]=tuple(x/mag for x in avg)
                continue
            if points:
                distance+=math.dist(points[-1],point)
            lengths.append(distance)
            points.append(point)
            normals.append(normal)
    return lengths,points,normals


def rim_frame(table,s):
    lengths,points,normals=table
    if not 0 <= s <= lengths[-1]:
        raise ValueError(f'Gauge arc length out of range: {s}')
    i=min(bisect.bisect_right(lengths,s)-1,len(lengths)-2)
    f=(s-lengths[i])/(lengths[i+1]-lengths[i])
    lerp=lambda a,b: tuple(x+(y-x)*f for x,y in zip(a,b))
    point=lerp(points[i],points[i+1])
    n=lerp(normals[i],normals[i+1])
    mag=math.hypot(*n)
    return point,tuple(x/mag for x in n)


def gauge_point(table,s,offset):
    p,n=rim_frame(table,s)
    return tuple(p[j]+offset*n[j] for j in (0,1))


def gauge_sweep_thickness(s):
    u=(s-GAUGE_START_S)/(GAUGE_SWEEP_END_S-GAUGE_START_S)
    # Smooth cubic taper: pointed tail, zero thickness slope at both ends.
    return 0.0+GAUGE_THICKNESS*u*u*(3-2*u)


def gauge_band(table,start,end,thickness):
    # P_inner(s) = P_rim(s) + clearance*N(s)
    # P_outer(s) = P_rim(s) + (clearance+thickness(s))*N(s)
    # Approximate both analytic offset curves by short cubic Hermite spans.
    def edge(s,outer):
        return gauge_point(table,s,GAUGE_CLEARANCE+(thickness(s) if outer else 0))
    def chain(a,b,outer):
        n=max(1,math.ceil(abs(b-a)/3))
        def derivative(s):
            lo=max(start,s-0.35);hi=min(end,s+0.35)
            p,q=edge(lo,outer),edge(hi,outer)
            return tuple((q[j]-p[j])/(hi-lo) for j in (0,1))
        commands=[]
        for i in range(n):
            s0=a+(b-a)*i/n;s1=a+(b-a)*(i+1)/n
            p,q=edge(s0,outer),edge(s1,outer)
            v,w=derivative(s0),derivative(s1)
            h=(s1-s0)/3
            c1=tuple(p[j]+h*v[j] for j in (0,1))
            c2=tuple(q[j]-h*w[j] for j in (0,1))
            commands.append(f'C {xy(c1)} {xy(c2)} {xy(q)}')
        return ' '.join(commands)
    return (f'M {xy(edge(start,True))} '+chain(start,end,True)
            +f' L {xy(edge(end,False))} '+chain(end,start,False)+' Z')


def validate_gauge(table,end):
    # Check clearance against the actual sampled wheel, not a nominal radius.
    # Table resolution is <0.4 logo unit; the tolerance is subpixel.
    points=table[1]
    for i in range(301):
        s=GAUGE_START_S+(end-GAUGE_START_S)*i/300
        p=gauge_point(table,s,GAUGE_CLEARANCE)
        nearest=min(math.dist(p,q) for q in points)
        if abs(nearest-GAUGE_CLEARANCE)>0.15:
            raise ValueError(f'Gauge clearance inconsistent at s={s:.3f}: {nearest:.3f}')
    if GAUGE_SWEEP_END_S<=GAUGE_START_S or end>table[0][-1]:
        raise ValueError('Gauge arc does not fit the rim')


def add_gauge(logo):
    table=rim_arc_table()
    end=GAUGE_SWEEP_END_S+GAUGE_SEGMENTS*(GAUGE_GAP_S+GAUGE_SEGMENT_S)
    validate_gauge(table,end)
    arc=layer(logo,'gauge','03a · Steering-angle arc')
    path(arc,gauge_band(table,GAUGE_START_S,GAUGE_SWEEP_END_S,gauge_sweep_thickness),id='gauge-sweep',fill='url(#gauge-metal)')
    for i in range(GAUGE_SEGMENTS):
        a=GAUGE_SWEEP_END_S+GAUGE_GAP_S+i*(GAUGE_SEGMENT_S+GAUGE_GAP_S)
        path(arc,gauge_band(table,a,a+GAUGE_SEGMENT_S,lambda s:GAUGE_THICKNESS),id=f'gauge-segment-{i+1}',fill='url(#gauge-metal)')
    return arc


# All road geometry shares the same actual endpoint. Coordinates are in
# logo units; 2 units = 1 display pixel at the default logo scale.
ROAD_VANISH = (238.0, 171.0)
ROAD_LEFT = ((44,257),(87,209),(152,184),ROAD_VANISH)
ROAD_RIGHT_NEAR = ((241,257),(214,245),(191,230),(191,211))
ROAD_RIGHT_FAR = ((191,211),(191,193),(212,178),ROAD_VANISH)
ROAD_HORIZON = ROAD_VANISH[1]
# Near-plane horizontal dimensions, in logo units. At the default scale
# these are 20 px of cyan and 4 px of background separating it from white.
# Both shrink linearly with projected depth to the exact shared vanishing point.
SHOULDER_WIDTH_NEAR = 40.0
SHOULDER_GAP_NEAR = 8.0
ROAD_NEAR = 254.0
LANE_START = 0.035
LANE_DASH_LENGTH = 0.24
LANE_GAP = 0.14
LANE_WIDTH_FRACTION = 0.13
# Lateral fraction smoothly varies along the road for an optically centered
# trajectory on the asymmetric perspective silhouette. 0 = left, 1 = right.
# The linear blend keeps the curve smooth and the first dash tilted correctly.
LANE_CENTER_NEAR = 0.38
LANE_CENTER_FAR = 0.60
# Merge the remaining distant markings when the next gap becomes subpixel.
LANE_MIN_GAP_PX = 0.65


def bezier(points,t):
    u=1-t
    return tuple(u**3*points[0][j]+3*u*u*t*points[1][j]+3*u*t*t*points[2][j]+t**3*points[3][j] for j in range(2))


def x_at_y(points,y):
    if not points[-1][1] <= y <= points[0][1]:
        raise ValueError(f'Road section outside boundary: y={y}')
    if y == points[-1][1]:
        return points[-1][0]
    if y == points[0][1]:
        return points[0][0]
    lo,hi=0.0,1.0
    for _ in range(48):
        t=(lo+hi)/2
        if bezier(points,t)[1]>y:
            lo=t
        else:
            hi=t
    return bezier(points,(lo+hi)/2)[0]


def road_section(y):
    left=x_at_y(ROAD_LEFT,y)
    right=x_at_y(ROAD_RIGHT_NEAR if y>=211 else ROAD_RIGHT_FAR,y)
    return left,right


def project_depth(s):
    # Equal dash/gap distances in road space; nonlinear screen projection.
    return ROAD_HORIZON+(ROAD_NEAR-ROAD_HORIZON)/(1+s)


def marker_edge(y, side):
    # A single surface parameterization for the road and every lane marking:
    # X(y,u) = (1-u)*L(y) + u*R(y).
    # At the horizon L=R=Vx, so both marker edges meet EXACTLY at V.
    left,right=road_section(y)
    t=(257-y)/(257-ROAD_HORIZON)
    center_fraction=(1-t)*LANE_CENTER_NEAR+t*LANE_CENTER_FAR
    u=center_fraction+side*LANE_WIDTH_FRACTION/2
    if not 0 < u < 1:
        raise ValueError('Lane fraction is outside the road')
    if y == ROAD_HORIZON:
        return ROAD_VANISH
    if not left < right:
        raise ValueError(f'Road edges cross at y={y}')
    return left+u*(right-left),y


def marker_path_y(y0,y1):
    # Dense sampling of the same mathematical road cross-sections. No clamping,
    # no independent curve and no extrapolated intersection of tangents.
    n=48
    ys=[y0+(y1-y0)*i/n for i in range(n)]+[y1]
    # Include the join between the two right-edge Beziers if crossed.
    if y1 < 211 < y0:
        ys=sorted(set(ys+[211.0]),reverse=True)
    pts=[marker_edge(y,-1) for y in ys]+[marker_edge(y,+1) for y in reversed(ys)]
    return 'M '+' L '.join(xy(p) for p in pts)+' Z'


def lane_intervals():
    scale=LOGO_WIDTH/344.0
    s=LANE_START
    while True:
        end=s+LANE_DASH_LENGTH
        next_s=end+LANE_GAP
        if (project_depth(end)-project_depth(next_s))*scale < LANE_MIN_GAP_PX:
            yield project_depth(s), ROAD_HORIZON
            return
        yield project_depth(s),project_depth(end)
        s=next_s


def validate_road():
    assert ROAD_LEFT[-1] == ROAD_RIGHT_FAR[-1] == ROAD_VANISH
    assert marker_edge(ROAD_HORIZON,-1)==marker_edge(ROAD_HORIZON,1)==ROAD_VANISH
    old_width=0.0
    old_center=ROAD_VANISH[0]
    for i in range(1,1001):
        y=ROAD_HORIZON+(257-ROAD_HORIZON)*i/1000
        l,r=road_section(y)
        a,b=marker_edge(y,-1)[0],marker_edge(y,1)[0]
        if not l<a<b<r or r-l<old_width-1e-8 or (a+b)/2>old_center+1e-8:
            raise ValueError(f'Invalid road cross-section at y={y}')
        old_width=r-l
        old_center=(a+b)/2
    intervals=list(lane_intervals())
    assert intervals[-1][1]==ROAD_HORIZON
    assert all(a>b>c for (a,b),(c,d) in zip(intervals,intervals[1:]))


def cubic_command(points):
    return 'C '+' '.join(xy(p) for p in points[1:])


def shoulder_edge(offset_near):
    """Exact affine transformation of the approved left cubic Bezier.

    For each point (x,y) of ROAD_LEFT, x' = x - offset_near *
    (y - horizon)/(base_y - horizon). Since this mapping is affine,
    applying it to the four control points gives the exact transformed cubic.
    No independent control points, sampling, strokes or overlay shapes.
    """
    depth = ROAD_LEFT[0][1] - ROAD_HORIZON
    if depth <= 0 or offset_near < 0:
        raise ValueError('Invalid shoulder geometry')
    return tuple((x-offset_near*(y-ROAD_HORIZON)/depth,y) for x,y in ROAD_LEFT)


def shoulder_path():
    if SHOULDER_GAP_NEAR <= 0 or SHOULDER_WIDTH_NEAR <= 0:
        raise ValueError('Shoulder width and gap must be positive')
    inner = shoulder_edge(SHOULDER_GAP_NEAR)
    outer = shoulder_edge(SHOULDER_GAP_NEAR + SHOULDER_WIDTH_NEAR)
    if inner[-1] != ROAD_VANISH or outer[-1] != ROAD_VANISH:
        raise ValueError('Shoulder does not converge at the road vanishing point')
    # The entire strip is ONE closed filled path, with a flat common baseline.
    return ('M '+xy(outer[0])+' '+cubic_command(outer)
            +' '+cubic_command(inner[::-1])+' Z')


def road_path():
    return ('M '+xy(ROAD_LEFT[0])+' '+cubic_command(ROAD_LEFT)
            +' '+cubic_command(ROAD_RIGHT_FAR[::-1])
            +' '+cubic_command(ROAD_RIGHT_NEAR[::-1])+' Z')


# Chip geometry in logo units, centered on the approved wheel hub.
CHIP_CENTER = (153.0, 133.0)
CHIP_BODY = 32.0
CHIP_PIN_PITCH = 10.0
CHIP_PIN_WIDTH = 4.0
CHIP_PIN_LENGTH = 10.0


def add_chip(logo):
    c = PALETTE
    chip = layer(logo, 'chip', '03c · Microcontroller')
    cx, cy = CHIP_CENTER
    g = el(chip, 'g', id='chip-package', transform=f'translate({cx} {cy})')
    half = CHIP_BODY/2
    # Three rounded leads per side, connected underneath the package.
    # Navy gives the leads contrast against the existing white wheel.
    for side in range(4):
        leads = el(g, 'g', id=f'chip-pins-{side}', transform=f'rotate({90*side})')
        for i in (-1,0,1):
            rect(leads, x=i*CHIP_PIN_PITCH-CHIP_PIN_WIDTH/2,
                 y=-half-CHIP_PIN_LENGTH+2, width=CHIP_PIN_WIDTH,
                 height=CHIP_PIN_LENGTH, rx=CHIP_PIN_WIDTH/2, fill=c['ink'])
    rect(g, id='chip-body', x=-half, y=-half, width=CHIP_BODY,
         height=CHIP_BODY, rx=4.2, fill='#13C9F0')
    rect(g, id='chip-inset', x=-11.7, y=-11.7, width=23.4, height=23.4,
         rx=2.3, fill=c['white'])
    rect(g, id='chip-die', x=-8.9, y=-8.9, width=17.8, height=17.8,
         rx=0.9, fill='#117BC5')
    return chip


def add_logo(root):
    c = PALETTE
    scale = LOGO_WIDTH / 344.0
    logo = layer(root, 'logo', '03 · Logo / editable vector', transform=f'translate({LOGO_X} {LOGO_Y}) scale({scale:.8f})')
    add_gauge(logo)

    wheel = layer(logo, 'wheel', '03b · Steering wheel')
    path(wheel,
         ('M '+xy(WHEEL_RIM[2][-1])+' '+ ' '.join(cubic_command(c[::-1]) for c in WHEEL_RIM[:3][::-1])+' L97 184 C84 175 72 157 72 142 C72 130 90 129 104 134 C123 141 134 155 138 175 L168 171 C172 154 188 137 210 132 C223 129 233 131 232 144 C233 154 228 166 222 172 L238 171 C246 156 251 141 251 126 '+cubic_command(WHEEL_RIM[3][::-1])+' Z ') +
         'M79 101 C90 77 110 58 137 52 C164 47 187 55 201 68 C214 80 226 95 226 104 C226 111 218 114 206 113 C183 112 167 103 151 103 C133 103 108 112 88 113 C79 112 76 108 79 101 Z',
         fill='url(#wheel)', fill_rule='evenodd')
    path(wheel, 'M150 103 C133 103 108 112 88 113 C79 112 76 108 79 101', fill='none', stroke='#AEC7DF', stroke_width='3', opacity='0.35', stroke_linecap='round')
    add_chip(logo)

    road = layer(logo, 'road', '03d · Road and trajectory')
    path(road, shoulder_path(), id='road-shoulder', fill='url(#road-blue)')
    path(road, road_path(),
         fill='url(#road-white)')
    # Project actual separated markings on the same road surface.
    validate_road()
    markers=layer(road,'road-markings','03d.1 · Projected lane markings')
    for i,(y0,y1) in enumerate(lane_intervals(),1):
        name='lane-dash-terminal' if y1==ROAD_HORIZON else f'lane-dash-{i}'
        path(markers,marker_path_y(y0,y1),id=name,fill='url(#lane-ink)')

    # Crisp pulse, with a restrained highlight instead of a blurred filter.
    pulse=layer(logo,'pulse','03e · Electronic pulse',fill='none',stroke='url(#pulse-metal)',stroke_width=5.0,stroke_linecap='round',stroke_linejoin='round')
    path(pulse,'M223 193 H247 L257 176.5 265 191 280 148 289 206 299 178 H323')
    circle(pulse,cx=216,cy=193,r=7)
    circle(pulse,cx=331,cy=178,r=8)

    return logo


# Inter Display ExtraBold Italic, outlined once from the approved V12 SVG
# with Inkscape. Embedded paths make generation independent of local fonts.
WORDMARK_OUTLINE = (
    'm -105.96133,0.328125 c 5.14063,0 8.503908,-2.2695312 9.146486,-6.2070312 0.546875,-3.3085938 -1.189'
    '453,-5.2226568 -5.550786,-6.1249998 l -1.75,-0.369141 c -2.24218,-0.464844 -2.98046,-1.080078 -2.802'
    '73,-2.1875 0.21875,-1.271484 1.68164,-2.1875 3.55469,-2.1875 1.96875,0 3.03515,0.998047 2.89844,2.72'
    '0703 h 4.539058 c 0.574219,-4.169922 -2.214844,-6.671875 -7.136718,-6.671875 -4.66211,0 -8.16211,2.4'
    '0625 -8.76367,6.042969 -0.51953,3.103516 1.29883,5.2089844 5.14062,6.015625 l 2.02344,0.4375 c 2.365'
    '23,0.4921875 3.18555,1.1894531 2.99414,2.3242188 -0.21875,1.3535156 -1.77734,2.2558593 -3.86914,2.25'
    '58593 -2.32422,0 -3.56836,-1.1484375 -3.30859,-3.1035156 h -4.67579 c -0.7246,4.4160156 2.02344,7.05'
    '46875 7.56055,7.0546875 z M -93.521484,-16.1875 h 6.001953 L -90.199219,0 h 4.921875 l 2.666016,-16.'
    '1875 h 6.001953 l 0.697266,-4.183594 h -16.91211 z M -76.788671,0 h 15.175781 l 0.683594,-4.1835937 '
    'h -10.253907 l 0.669922,-4.0195313 h 9.47461 l 0.669922,-4.060547 h -9.47461 l 0.642578,-3.923828 h '
    '10.267578 l 0.683594,-4.183594 h -15.162109 z m 17.881248,0 h 15.175781 l 0.683594,-4.1835937 h -10.'
    '253906 l 0.669922,-4.0195313 h 9.474609 l 0.669922,-4.060547 h -9.474609 l 0.642578,-3.923828 h 10.2'
    '67578 l 0.683594,-4.183594 h -15.16211 z m 17.881253,0 h 4.921875 l 1.121093,-6.7675781 h 3.199219 c'
    ' 0.02734,0 0.06836,0 0.109375,0 L -29.459764,0 h 5.017578 l -2.625,-7.7519531 c 2.337891,-1.1074219 '
    '3.910156,-3.1171879 4.347656,-5.7285159 0.697266,-4.224609 -1.845703,-6.890625 -6.5625,-6.890625 h -'
    '8.367187 z m 6.685546,-10.636719 0.94336,-5.701172 h 3.130859 c 1.982422,0 3.035156,1.09375 2.748047'
    ',2.830078 -0.287109,1.722657 -1.722656,2.871094 -3.691406,2.871094 z m 23.965233,-1.039062 h -9.3925'
    '78 l -0.601562,3.6640622 h 9.392578 z M -8.7636735,0 H 0.45117021 C 4.9765608,0 7.7792952,-2.2285156'
    ' 8.3124983,-5.4550781 8.8183577,-8.4765625 7.0957015,-10.417969 4.5664046,-10.664063 v -0.01367 c 2.'
    '3789062,-0.50586 4.2246094,-2.009766 4.59375,-4.22461 0.5195312,-3.199218 -1.6816406,-5.46875 -6.193'
    '3594,-5.46875 h -8.3671875 z m 5.4140625,-3.7734375 0.7792968,-4.7441406 h 3.54101566 c 1.76367184,0'
    ' 2.66601564,0.9160156 2.43359374,2.3652344 -0.2460937,1.4765625 -1.5039062,2.3789062 -3.29492187,2.3'
    '789062 z m 1.3808593,-8.3261715 0.7519532,-4.498047 h 3.2402343 c 1.5585938,0 2.3652344,0.861328 2.1'
    '464844,2.214843 -0.2324219,1.38086 -1.3671875,2.283204 -2.9257812,2.283204 z M 16.254294,0 h 4.77148'
    '4 l 1.203125,-7.2871094 9.570313,-13.0839846 h -5.796875 l -4.060547,5.919922 c -0.50586,0.738281 -0'
    '.984375,1.476563 -1.462891,2.214844 -0.246094,-0.738281 -0.492187,-1.476563 -0.779297,-2.214844 l -2'
    '.214844,-5.919922 H 12.0707 l 5.386719,13.0839846 z m 24.18399,-11.675781 h -9.392578 l -0.601562,3.'
    '6640622 h 9.392578 z M 45.153509,0 h 5.455079 l 4.30664,-10.294922 c 0.355469,-0.861328 0.72461,-1.8'
    '59375 1.175781,-3.048828 0.04102,1.189453 0.08203,2.1875 0.164063,3.048828 L 57.157416,0 h 5.441406 '
    'l 8.818359,-20.371094 H 66.08515 l -3.527344,9.050781 c -0.683593,1.7910161 -1.326172,3.5683599 -1.9'
    '55078,5.3457036 -0.05469,-1.7773437 -0.136719,-3.5546875 -0.259765,-5.3457036 l -0.669922,-9.050781 '
    'h -4.88086 l -3.677734,9.050781 c -0.724609,1.804688 -1.394531,3.5957036 -2.050781,5.3867193 -0.0273'
    '4,-1.7910157 -0.08203,-3.5820313 -0.177735,-5.3867193 L 48.3664,-20.371094 H 43.102728 Z M 78.333594'
    ',-20.371094 H 73.411719 L 70.034765,0 H 74.95664 Z M 78.195318,0 h 4.921875 l 1.121094,-6.7675781 h '
    '3.199219 c 0.02734,0 0.06836,0 0.109375,0 L 89.761725,0 h 5.017578 l -2.625,-7.7519531 c 2.33789,-1.'
    '1074219 3.910156,-3.1171879 4.347656,-5.7285159 0.697266,-4.224609 -1.845703,-6.890625 -6.5625,-6.89'
    '0625 h -8.367187 z m 6.685547,-10.636719 0.94336,-5.701172 h 3.130859 c 1.982422,0 3.035156,1.09375 '
    '2.748047,2.830078 -0.287109,1.722657 -1.722656,2.871094 -3.691406,2.871094 z M 97.211325,0 h 15.1757'
    '85 l 0.68359,-4.1835937 h -10.25391 l 0.66993,-4.0195313 h 9.4746 l 0.66993,-4.060547 h -9.47461 l 0'
    '.64258,-3.923828 h 10.26757 l 0.6836,-4.183594 h -15.16211 z'
)


def add_wordmark(root):
    group = layer(root, 'wordmark', '04 · Wordmark / vector outlines')
    transform = f'translate({TEXT_CENTER_X} {TEXT_BASELINE_Y}) skewX(-10) scale(0.92 1)'
    shadow = path(group, WORDMARK_OUTLINE, id='wordmark-shadow',
                  fill='#08213A', opacity='0.42',
                  transform=f'{transform} translate(0 1.4)')
    text = path(group, WORDMARK_OUTLINE, id='wordmark-text',
                fill='#F4F9FF', stroke='#D8E7F8', stroke_width='0.5',
                paint_order='stroke fill', transform=transform)
    text.set('aria-label', 'STEER-BY-WIRE')
    return group, text, shadow


def add_underline(root):
    c = PALETTE
    group = layer(root, 'underline', '05 · Electronic underline', fill='none', stroke=c['cyan'], stroke_linecap='round', stroke_linejoin='round')
    path(group, 'M16 177 H33', stroke_width='2.6')
    path(group, 'M287 177 H304', stroke_width='2.6')
    main = el(group, 'g', transform=f'translate(0 {UNDERLINE_Y})')
    path(main, 'M41 0 H132 L139 4 H155 M165 4 H181 L188 0 H279', stroke='url(#accent-h)', stroke_width='2.5')
    circle(main, cx='160', cy='4', r='4', stroke='url(#accent-h)', stroke_width='2.4')
    return group


def add_sweep(root):
    c = PALETTE
    sweep = layer(root, 'lower-sweep', '06 · Lower accent', fill='none')
    path(sweep, 'M-2 219 Q160 240 322 217', stroke=c['blue'], stroke_width='4.2', opacity='0.18')
    path(sweep, 'M-2 219 Q160 240 322 217', stroke='url(#accent-h)', stroke_width='2.2', opacity='0.98')
    return sweep


# Color finishes only. Geometry, layer IDs and typography remain those of V11.
# Gradient entries use (offset, color[, opacity]); all colors are sRGB.
THEMES = {
    'premium': {
        'label': 'Premium Automotive',
        'gradients': {
            'bg': [(0,'#0B2B4C'),(.48,'#071E38'),(1,'#030F20')],
            'bg-vignette': [(0,'#031022',0),(.62,'#031022',0),(1,'#020A16',.65)],
            'glow-radial': [(0,'#247DBD',.38),(.42,'#1969A9',.23),(.78,'#1266B0',.07),(1,'#1266B0',0)],
            'wheel': [(0,'#FFFFFF'),(.27,'#F3FAFF'),(.48,'#D6E7F5'),(.53,'#EDF6FD'),(.76,'#E3EFF9'),(1,'#A9C6DE')],
            'gauge-metal': [(0,'#1278CE'),(.18,'#42E8FF'),(.43,'#0ED1F5'),(.72,'#169CDE'),(1,'#2474C5')],
            'road-blue': [(0,'#0878CD'),(.25,'#4CE3FF'),(.52,'#0AC5EB'),(.8,'#198FCE'),(1,'#90E9FF')],
            'road-white': [(0,'#F8FCFF'),(.30,'#C6DAEC'),(.62,'#F7FBFF'),(1,'#BFD5E9')],
            'lane-ink': [(0,'#1A73AD'),(.52,'#0A3C63'),(1,'#081E36')],
            'pulse-metal': [(0,'#227ECB'),(.48,'#5CEBFF'),(.7,'#1AC9ED'),(1,'#2684CE')],
            'accent-h': [(0,'#227BCD'),(.5,'#36DFFF'),(1,'#227BCD')],
            'wordmark-fill': [(0,'#FFFFFF'),(.48,'#F3FAFF'),(1,'#C8DBEB')],
        },
        'hud': ('#20C8EF','#75B5DD'), 'chip': ('#26D6F5','#E7F6FF','#187FC6'),
        'side': '#28D6F3', 'sweep_base': '#176ABF', 'text_stroke': '#D7E8F7',
    },

}


def apply_theme(root, key):
    if key == 'original':
        return
    theme = THEMES[key]
    def by_id(name):
        node = root.find(f".//*[@id='{name}']")
        if node is None:
            raise ValueError(f'Missing theme target: {name}')
        return node
    for name, stops in theme['gradients'].items():
        g = by_id(name)
        for child in list(g):
            if child.tag == f'{{{SVG}}}stop':
                g.remove(child)
        for offset, color, *opacity in stops:
            el(g, 'stop', offset=offset, stop_color=color,
               stop_opacity=opacity[0] if opacity else 1)
    # Widen the existing soft illumination using gradient coordinates, not
    # extra opaque shapes or blur filters. The gradient fades to zero.
    glow = by_id('glow-radial')
    glow.set('cx','50%'); glow.set('cy','46%'); glow.set('r','50%')
    for node in by_id('corners').iter():
        for attr in ('fill','stroke'):
            old = node.get(attr)
            if old in ('#18C9F0','#68A9D6'):
                node.set(attr, theme['hud'][old == '#68A9D6'])
    for node in by_id('chip').iter():
        old = node.get('fill')
        if old in ('#13C9F0', PALETTE['white'], '#117BC5'):
            node.set('fill',theme['chip'][('#13C9F0', PALETTE['white'], '#117BC5').index(old)])
    word = by_id('wordmark-text')
    word.set('fill','url(#wordmark-fill)')
    word.set('stroke',theme['text_stroke'])
    by_id('underline').set('stroke',theme['side'])
    sweep = by_id('lower-sweep')
    for node in sweep:
        if node.get('stroke') == PALETTE['blue']:
            node.set('stroke',theme['sweep_base'])
            node.set('opacity','0.24' if key != 'minimal' else '0.14')


def build_svg():
    root = ET.Element(f'{{{SVG}}}svg', {
        'width': f'{WIDTH}px',
        'height': f'{HEIGHT}px',
        'viewBox': f'0 0 {WIDTH} {HEIGHT}',
        'version': '1.1'
    })
    title = el(root, 'title')
    title.text = 'Steer-by-Wire startup · Premium'
    add_defs(root)
    add_background(root)
    add_corners(root)
    add_logo(root)
    _, text, shadow = add_wordmark(root)
    add_underline(root)
    add_sweep(root)
    apply_theme(root, "premium")
    return root, text, shadow


def write_svg(root, output):
    ET.indent(root, space='  ')
    ET.ElementTree(root).write(output, encoding='utf-8', xml_declaration=True)


# Hide the entire foreground, including the underline and lateral dashes.
FOREGROUND_IDS = ('logo', 'wordmark', 'underline')


def generate(output_dir, force=False):
    output_dir = Path(output_dir)
    full_path = output_dir / 'startup_full.svg'
    background_path = output_dir / 'startup_background.svg'
    existing = [p for p in (full_path, background_path) if p.exists()]
    if existing and not force:
        raise SystemExit('Output already exists; use --force to overwrite: '
                         + ', '.join(map(str, existing)))
    full, _, _ = build_svg()
    background = copy.deepcopy(full)
    for layer_id in FOREGROUND_IDS:
        matches = background.findall(f".//*[@id='{layer_id}']")
        if len(matches) != 1:
            raise ValueError(f'Expected one layer with id={layer_id!r}')
        matches[0].set('style', 'display:none')
    output_dir.mkdir(parents=True, exist_ok=True)
    write_svg(full, full_path)
    write_svg(background, background_path)
    print(full_path)
    print(background_path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output-dir', type=Path, default=Path('output'))
    parser.add_argument('--force', action='store_true', help='Overwrite existing SVGs')
    args = parser.parse_args()
    generate(args.output_dir, args.force)


if __name__ == '__main__':
    main()
