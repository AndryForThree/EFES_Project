#!/usr/bin/env python3
"""Generate the Debug Interface Module with FreeCAD's Python and OpenCASCADE."""
import argparse
import runpy
from dataclasses import dataclass
from itertools import product
import json
from math import cos, pi, sin
from pathlib import Path
from types import SimpleNamespace

import FreeCAD as App
import Import
import MeshPart
import Part

HERE = Path(__file__).resolve().parent
CARTELLA_PRODUZIONE = HERE.parent / 'Produzione'
V = App.Vector
GRID = 10.0
# Step datums checked against drawing 11160. Source +Y is the mating direction.
SOCKET_LENGTH = 17.78
SOCKET_DEPTH = 8.50
SOCKET_WIDTH = 6.00
SOCKET_ROW_CENTRE_Z = -0.5635
SOCKET_TAIL = 3.20
# SBH11 D05 straight source datums. The solid represents the connector type
# identified in the photos, rather than a verified part number for this clone.
HEADER_DEPTH = 8.80
HEADER_WIDTH = 20.20
HEADER_BOTTOM = -4.70
HEADER_TOP = 4.40
HEADER_TIP_RECESS = .80
HEADER_CAVITY_DEPTH = 6.40
HEADER_SOURCE_Z = -99.29665
SWITCH_LENGTH = 15.00
SWITCH_DEPTH = 6.00
SWITCH_HEIGHT = 5.25
SWITCH_TRAVEL = 2.00
SWITCH_ACTUATOR = (3.00, 3.00, 4.00)
COLORS = {
    "base": (0.19, 0.25, 0.30),
    "lid": (0.15, 0.25, 0.32),
    "steel": (0.66, 0.70, 0.72),
    "probe": (0.11, 0.43, 0.64),
    "tie": (.46, .51, .55),
    "black": (0.105, 0.125, 0.145),
    "gold": (0.76, 0.60, 0.31),
    "pcb": (0.36, 0.17, 0.12),
    "cyan": (0.18, 0.74, 0.9),
    "green": (0.36, 0.89, 0.54),
}


def box(x0, x1, y0, y1, z0, z1):
    return Part.makeBox(x1 - x0, y1 - y0, z1 - z0, V(x0, y0, z0))


def cylinder(r, length, point, axis=(0, 0, 1)):
    return Part.makeCylinder(r, length, V(*point), V(*axis))


def moved(shape, offset):
    result = shape.copy()
    result.translate(V(*offset))
    return result


def united(shapes):
    first, *rest = shapes
    return (first.fuse(rest) if rest else first).removeSplitter()


def round_box(x0, x1, y0, y1, z0, z1, radius, axis="z"):
    shape = box(x0, x1, y0, y1, z0, z1)
    if not radius:
        return shape
    parallel_edges = [
        edge for edge in shape.Edges
        if abs(getattr(edge.Vertexes[0].Point - edge.Vertexes[-1].Point, axis)) > 1e-6
    ]
    return shape.makeFillet(radius, parallel_edges)


def prism_xy(points, z0, height):
    vertices = [V(x, y, z0) for x, y in points]
    return Part.Face(Part.makePolygon(vertices + vertices[:1])).extrude(V(0, 0, height))


def hex_prism(x, y, z, across_flats, height):
    radius = across_flats / (2 * cos(pi / 6))
    points = [(x + radius * cos(i * pi / 3), y + radius * sin(i * pi / 3)) for i in range(6)]
    return prism_xy(points, z, height)


# Rounded, constant-width strokes for the legends on the printed cover.
LEGEND_GLYPHS = {
    "A": ("02 01 10 21 22", "01 21"),
    "B": ("02 00 10 20 21 01 21 22 02",),
    "C": ("20 10 00 02 12 22",),
    "D": ("02 00 10 21 12 02",),
    "E": ("20 00 02 22", "01 21"),
    "F": ("20 00 02", "01 21"),
    "G": ("20 00 02 22 21 11",),
    "H": ("00 02", "20 22", "01 21"),
    "I": ("00 20", "10 12", "02 22"),
    "M": ("02 00 11 20 22",),
    "N": ("02 00 22 20",),
    "O": ("00 20 22 02 00",),
    "R": ("02 00 20 21 01", "11 22"),
    "T": ("00 20", "10 12"),
    "U": ("00 02 22 20",),
}


def printed_legend(label, cx, cy, z, depth, stroke):
    width, height, spacing = 2.4, 3.9, 1.15
    pitch = width+stroke+spacing
    x0 = cx-((len(label)-1)*pitch+width)/2
    solids = []
    radius = stroke/2
    for i, letter in enumerate(label):
        for path in LEGEND_GLYPHS.get(letter, ()):
            points = [(x0+i*pitch+int(x)*width/2, cy+height/2-int(y)*height/2)
                      for x, y in path.split()]
            strokes = [cylinder(radius, depth, (*point, z)) for point in points]
            for (x1, y1), (x2, y2) in zip(points, points[1:]):
                length = ((x2-x1)**2+(y2-y1)**2)**.5
                if length:
                    dx, dy = (y2-y1)*radius/length, (x1-x2)*radius/length
                    strokes.append(prism_xy([(x1+dx,y1+dy),(x2+dx,y2+dy),
                                             (x2-dx,y2-dy),(x1-dx,y1-dy)], z, depth))
            solids.extend(strokes)
    return united(solids)


@dataclass
class Model:
    p: SimpleNamespace
    e: SimpleNamespace

    def __post_init__(self):
        p, e = self.p, self.e
        self.face = e.mating_x
        self.socket_x = self.face + e.socket_axial_clearance / 2
        self.socket_y = e.mating_y
        self.probe_y = self.socket_y - p.header_offset_y
        self.case_floor = e.probe_support_height
        self.probe_z = self.case_floor + p.body_height/2
        self.socket_z = self.probe_z + p.header_offset_z
        self.header_mouth = self.socket_x + e.shroud_overlap
        self.case_end = self.header_mouth - HEADER_DEPTH
        self.case_start = self.case_end - p.body_length
        self.nose_x = self.case_start
        self.case_top = self.case_floor + p.body_height
        self.cheek_x = self.header_mouth + e.shroud_push_gap
        self.plateau_start = self.case_end - e.probe_support_front_from_header
        self.plateau_end = self.case_end - e.probe_support_rear_from_header
        self.plateau_width = e.probe_support_width
        self.tie_x = self.case_end - e.probe_tie_from_header
        self.switch_top = e.rim_z - e.switch_top_clearance
        self.lid_top = e.rim_z + e.lid_thickness
        self.screw_seat_z = self.lid_top-e.lid_counterbore_depth
        self.act_y = e.switch_y - SWITCH_HEIGHT / 2 + .75 + SWITCH_ACTUATOR[1] / 2
        self.cable_lid_half_width = e.exit_diameter/2 + 1.30
        self.cable_slot_half_width = self.cable_lid_half_width + .25
        self.cable_anchor_rear = e.rear_x-e.wall+.35
        self.cable_anchor_x = self.cable_anchor_rear-e.cable_anchor_length/2
        self.cable_anchor_front = self.cable_anchor_rear-e.cable_anchor_length
        rx, ry = e.rear_lid_screw_centre
        gx, gy = e.mount_grid_steps
        if not all(isinstance(i, int) for i in (gx, gy)) or (gx, gy) == (0, 0):
            raise ValueError("Mounting steps must be distinct integer grid coordinates.")
        self.mounts = [(rx+GRID*gx, ry+GRID*gy), (rx, ry)]
        self.lid_screw_centres = self.mounts
        self.cable_tie_exit_y = e.cable_anchor_width/2+1.25
        self.rear_boss_inner_y = max(ry-e.lid_boss_radius, self.cable_tie_exit_y+.6)
        if self.plateau_start <= self.case_start or self.plateau_end >= self.case_end:
            raise ValueError("Keep both ends of the platform under the blue case.")
        if e.shroud_overlap + e.shroud_push_gap >= HEADER_CAVITY_DEPTH:
            raise ValueError("The mating depth bottoms out in the box header.")
        if self.case_floor - e.floor - e.probe_tie_slot_height < .8:
            raise ValueError("Leave at least 0.8 mm of material above the probe tie tunnel.")
        if e.cable_anchor_height-e.cable_anchor_tunnel_height-e.cable_anchor_saddle_depth < 1.4-1e-6:
            raise ValueError("Leave at least 1.4 mm of material above the cable anchor tunnel.")
        if e.cable_anchor_length-e.cable_anchor_tunnel_width < 2.4:
            raise ValueError("Leave at least 1.2 mm on both sides of the cable tie slot.")
        if e.exit_z+e.exit_diameter/2 > e.rim_z-.8:
            raise ValueError("Leave at least 0.8 mm at the crown of the removable cable opening.")
        self.components = {}

    def add(self, name, shape, color, assembly_group, offset=(0, 0, 0)):
        self.components[name] = (shape, COLORS[color], assembly_group, offset)
        return shape

    def cable_bore(self):
        e = self.e
        return cylinder(e.exit_diameter/2, e.wall+.6,
                        (e.rear_x-e.wall-.4, 0, e.exit_z), (1, 0, 0))

    def base(self):
        p, e = self.p, self.e
        wall, floor = e.wall, e.floor
        y, z, rear = e.half_width, e.rim_z, e.rear_x
        cy, cz = self.probe_y, self.probe_z
        lower = round_box(self.nose_x, rear, -y, y, 0, z, 1.25)
        lower = lower.cut(round_box(self.nose_x+wall, rear-wall, -y+wall, y-wall, floor, z+1, 1.0))
        body_half = p.body_width / 2
        plateau_half = self.plateau_width/2
        solids = [lower, round_box(self.plateau_start, self.plateau_end,
                                   cy-plateau_half, cy+plateau_half, floor-.12, self.case_floor, 1.2)]

        # Insertion from above. Only the blue enclosure bears on the plateau.
        bay_half = e.shroud_slot_width/2
        pull_x = self.case_end-e.shroud_pull_gap
        solids.append(box(pull_x-2.7, pull_x, self.socket_y-bay_half, self.socket_y+bay_half,
                          floor-.12, self.case_floor-.18))
        for side in (-1, 1):
            rail = sorted((self.socket_y+side*bay_half, side*(y-wall+.35)))
            cheek = sorted((self.socket_y+side*e.shroud_cheek_inner_y, side*(y-wall+.35)))
            solids.extend([
                box(pull_x-2.7, self.cheek_x+2.7, *rail, floor-.12, self.case_floor+4.25),
                box(self.cheek_x, self.cheek_x+2.7, *cheek, floor-.12, self.case_floor+5.9),
            ])

        # Cradle for the right-angle selector. Terminals remain open toward -Y.
        sx, sy = e.switch_x, e.switch_y
        left, right = sx - SWITCH_LENGTH / 2, sx + SWITCH_LENGTH / 2
        near, far = sy - SWITCH_HEIGHT / 2, sy + SWITCH_HEIGHT / 2
        seat = self.switch_top - SWITCH_DEPTH
        fit = e.switch_fit_clearance
        solids.extend([
            box(left-1.0, right+1.0, near, far+.5, floor-.15, seat),
            box(left-fit-1.45, left-fit, near-.15, far+.5, floor-.15, seat+3.1),
            box(right+fit, right+fit+1.45, near-.15, far+.5, floor-.15, seat+1.55),
            box(left-1.2, right+1.2, far+fit, max(far+fit+1.35, y-wall+.35), floor-.15, seat+2.4),
            box(left+1.65, left+3.0, near-fit-1.25, near-fit, floor-.15, seat+.9),
            box(right-2.2, right-.6, near-fit-1.25, near-fit, floor-.15, seat+.9),
            # Low bridge joins the two front lugs to the switch supports.
            box(left-.8, right+.8, near-1.65, near+.5, floor-.15, floor+1.6),
        ])

        for index, (x, y_screw) in enumerate(self.lid_screw_centres):
            radius = e.lid_boss_radius
            boss = cylinder(radius, z-floor+.15, (x, y_screw, floor-.15))
            y_lo, y_hi = ((-y, y_screw+2.65) if index == 0
                          else (self.rear_boss_inner_y, y))
            solids.append(boss.common(box(x-radius-.2, x+radius+.2, y_lo, y_hi,
                                          floor-.2, z+.2)))

        anchor_half = e.cable_anchor_width/2
        ax = self.cable_anchor_x
        solids.extend([
            round_box(self.cable_anchor_front, self.cable_anchor_rear,
                      -anchor_half, anchor_half, floor-.15, floor+e.cable_anchor_height, .65),
            box(rear-wall-.65, self.cable_anchor_rear,
                anchor_half-.25, e.rear_lid_screw_centre[1]+.45, floor-.15, floor+e.cable_anchor_height),
        ])
        shape = united(solids)
        tie_half = e.probe_tie_slot_width/2
        cutters = [box(self.tie_x-tie_half, self.tie_x+tie_half,
                       cy-plateau_half-.3, cy+plateau_half+.3,
                       floor, floor+e.probe_tie_slot_height)]
        # Leave a straight path for the USB extension and for the probe with the lid lifted.
        uy, uz = cy+p.usb_offset_y, cz+p.usb_offset_z
        margin = e.usb_mouth_clearance
        cutters.append(box(
            self.nose_x-.2, self.nose_x+wall+.65,
            min(uy-p.extension_shell_width/2, cy-body_half)-margin,
            max(uy+p.extension_shell_width/2, cy+body_half)+margin,
            max(floor, self.case_floor+p.usb_offset_z+3.4-p.extension_shell_height/2-margin),
            z+.2,
        ))
        # Lower semicircle plus open top for dropping in a single bundle.
        cutters.extend([
            self.cable_bore(),
            box(rear-wall-.2, rear+.2, -self.cable_slot_half_width,
                self.cable_slot_half_width, e.exit_z, z+.3),
        ])
        tunnel_half = e.cable_anchor_tunnel_width/2
        # The tie can feed out under the adjacent screw pillar.
        cutters.append(box(ax-tunnel_half, ax+tunnel_half,
                           -anchor_half-.25, self.cable_tie_exit_y,
                           floor, floor+e.cable_anchor_tunnel_height))
        saddle_radius = e.bundle_diameter
        saddle_bottom = floor+e.cable_anchor_height-e.cable_anchor_saddle_depth
        cutters.append(cylinder(saddle_radius, e.cable_anchor_length-.15,
                                (self.cable_anchor_front-.2, 0, saddle_bottom+saddle_radius),
                                (1, 0, 0)))
        for x, yc in self.mounts:
            cutters.append(cylinder(e.eitech_hole_diameter/2, z+.4, (x, yc, -.2)))
        return shape.cut(Part.makeCompound(cutters)).removeSplitter()

    def lid(self, engravings=True):
        e = self.e
        p = self.p
        x0, x1, y = self.nose_x, e.rear_x, e.half_width
        z0, z1 = e.rim_z, self.lid_top
        sx, ay = e.switch_x, self.act_y
        roof = round_box(x0, x1, -y, y, z0, z1, 1.25)
        retaining = [roof]
        retaining.append(box(x1-e.wall+.25, x1-.12, -self.cable_lid_half_width,
                             self.cable_lid_half_width, e.exit_z, z0+.2))
        lid = united(retaining)
        well_bottom = z1-e.switch_well_depth
        lx = self.case_start+p.led_from_usb_shoulder
        ly0 = self.probe_y+p.led_offset_y
        ly1 = ly0+p.led_spacing
        window = e.led_window_margin+p.led_diameter/2
        headroom = e.probe_roof_clearance_half_width
        selector_well = round_box(sx-8.0, sx+8.0, ay-5.15, ay+5.15,
                                  well_bottom, z1+.25, 2.0)
        depth = e.engraving_depth
        self.target_labels = {
            label: printed_legend(label, x, y, z1-depth, depth+.2, e.engraving_stroke_width)
            for label, x, y in (("HUMAN", sx-15, 2.0), ("ROAD", sx+13.85, 2.0),
                                ("DEBUG INTERFACE", (self.face+x1)/2-4, -6.2))
        } if engravings else {}
        self.selector_well = selector_well
        cutouts = [
            self.cable_bore(),
            round_box(x0-.3, sx-9.65, self.probe_y-headroom, self.probe_y+headroom,
                      z0-.2, e.probe_roof_clearance_z, 1.2),
            round_box(lx-window, lx+window, min(ly0, ly1)-window, max(ly0, ly1)+window,
                      z0-.2, z1+.25, .85),
            selector_well,
            round_box(sx-(SWITCH_ACTUATOR[0]+SWITCH_TRAVEL)/2-e.switch_slot_clearance,
                      sx+(SWITCH_ACTUATOR[0]+SWITCH_TRAVEL)/2+e.switch_slot_clearance,
                      ay-SWITCH_ACTUATOR[1]/2-e.switch_slot_clearance,
                      ay+SWITCH_ACTUATOR[1]/2+e.switch_slot_clearance, z0-.1, z1+.25, .35),
            *self.target_labels.values(),
        ]
        for x, yc in self.lid_screw_centres:
            cutouts.append(cylinder(e.lid_counterbore_diameter/2, e.lid_counterbore_depth+.3,
                                    (x, yc, self.screw_seat_z)))
            cutouts.append(cylinder(e.lid_screw_diameter/2, z1-z0+.7,
                                    (x, yc, z0-.15)))
        return lid.cut(Part.makeCompound(cutouts)).removeSplitter()

    def socket(self):
        # Keep the supplier's complete solid, including contact openings and tails.
        shape = Part.read(str(HERE / "vendor/SFH11-PBPC-D05-ST-BK.step"))
        bb = shape.BoundBox
        shape.translate(V(-(bb.XMin+bb.XMax)/2, -bb.YMax, -SOCKET_ROW_CENTRE_Z))
        shape.rotate(V(), V(0, 0, 1), 90)
        shape.translate(V(self.socket_x, self.socket_y, self.socket_z))
        return self.add("SFH11_PBPC_D05_ST_BK", shape, "black", "Sullins", (0, 0, 17))

    def probe(self):
        p = self.p
        x0, x1, y, z = self.case_start, self.case_end, self.probe_y, self.probe_z
        uy, uz = y+p.usb_offset_y, z+p.usb_offset_z
        shell = round_box(x0, x1, y-p.body_width/2, y+p.body_width/2,
                          self.case_floor, self.case_top, p.body_corner_radius, axis="x")
        ux = x0-p.usb_length
        uy0, uy1, uz0, uz1 = uy-p.usb_width/2, uy+p.usb_width/2, uz-p.usb_height/2, uz+p.usb_height/2
        usb = round_box(ux, x0, uy0, uy1, uz0, uz1, .35, axis="x")
        usb = usb.cut(box(ux-.1, x0-1.2, uy0+.35, uy1-.35, uz0+.35, uz1-.35))
        tongue = box(ux+1.0, x0-1.2, uy0+1.0, uy1-1.0, uz0+.38, uz0+1.65)
        sy, sz = self.socket_y, self.socket_z
        reference = Part.read(str(HERE / "vendor/SBH11-PBPC-D05-ST-BK-reference.step"))
        bb = reference.BoundBox
        reference.translate(V(-(bb.XMin+bb.XMax)/2, -bb.YMax, -HEADER_SOURCE_Z))
        reference.rotate(V(), V(0, 0, 1), -90)
        reference.translate(V(self.header_mouth, sy, sz))
        assembled = reference.common(box(x1, self.header_mouth+.05,
                                         sy-11, sy+11, sz-5, sz+5))
        contact_windows = Part.makeCompound([
            box(self.header_mouth-HEADER_CAVITY_DEPTH+.005, self.header_mouth-.2,
                sy+col*2.54-.36, sy+col*2.54+.36,
                sz+row*1.27-.36, sz+row*1.27+.36)
            for col, row in product(range(-2, 3), (-1, 1))
        ])
        pins = assembled.common(contact_windows)
        header = assembled.cut(contact_windows)
        group = "ST-Link clone"
        shift = (-18, -4, 21)
        self.add("ST_Link_case", shell, "probe", group, shift)
        self.add("USB_A_shell", usb, "steel", group, shift)
        self.add("USB_A_tongue", tongue, "black", group, shift)
        self.add("Debug_box_header", header, "black", group, shift)
        self.add("Debug_pins", pins, "gold", group, shift)
        for i, color in enumerate(("cyan", "green")):
            self.add(f"LED_{i+1}", cylinder(p.led_diameter/2, .09,
                     (x0+p.led_from_usb_shoulder, y+p.led_offset_y+i*p.led_spacing,
                      self.case_top)), color, group, shift)
        return Part.makeCompound([s for s, _, g, _ in self.components.values() if g == group])

    def switch(self):
        e = self.e
        x, y, top = e.switch_x, e.switch_y, self.switch_top
        y0, y1 = y-SWITCH_HEIGHT/2, y+SWITCH_HEIGHT/2
        group, shift = "CIT switch", (39, -7, 9)
        shell = round_box(x-7.5, x+7.5, y0+.45, y1, top-6, top, .26)
        backing = box(x-7.23, x+7.23, y0, y0+.45, top-5.82, top-.19)
        self.add("MS4208L4_shell", shell, "steel", group, shift)
        self.add("MS4208L4_base", backing, "pcb", group, shift)
        act = self.actuator(-SWITCH_TRAVEL/2)
        self.add("MS4208L4_actuator", act, "black", group, shift)
        pins = []
        self.switch_ends = {}
        for row, col in product(range(2), range(6)):
            xc, zc = x+(col-2.5)*2, top-(1.75+row*2.50)
            pins.append(box(xc-.25, xc+.25, y0-3.0, y0, zc-.15, zc+.15))
            self.switch_ends[row, col] = (xc, y0-3, zc)
        for side, depth in ((-1, 5.60), (1, 0.0)):
            xc, zc = x+side*6.6, top-.2-depth
            pins.append(box(xc-.625, xc+.625, y0-2.25, y0+.2, zc-.2, zc+.2))
        terminals = self.add("MS4208L4_terminals", Part.makeCompound(pins), "gold", group, shift)
        return Part.makeCompound([shell, backing, terminals]), act

    def actuator(self, dx):
        e = self.e
        ax, ay = e.switch_x+dx, self.act_y
        wx, wy, length = SWITCH_ACTUATOR
        return round_box(ax-wx/2, ax+wx/2, ay-wy/2, ay+wy/2, self.switch_top,
                         self.switch_top+length, .22)

    def fasteners(self):
        e = self.e
        for index, (x, y) in enumerate(self.lid_screw_centres, 1):
            screw = united([
                cylinder(1.47, e.lid_screw_length, (x, y, self.screw_seat_z-e.lid_screw_length)),
                cylinder(2.7, 1.95, (x, y, self.screw_seat_z)),
            ])
            drive = Part.makeCompound([
                box(x-1.45, x+1.45, y-.42, y+.42, self.screw_seat_z+1.05, self.screw_seat_z+2.1),
                box(x-.42, x+.42, y-1.45, y+1.45, self.screw_seat_z+1.05, self.screw_seat_z+2.1),
            ])
            nut_z = -e.mount_stack-2.4
            nut = hex_prism(x, y, nut_z, 5.5, 2.4)
            nut = nut.cut(cylinder(1.50, 2.7, (x, y, nut_z-.15)))
            self.add(f"M3x30_{index}", screw.cut(drive), "steel", "Viteria", (0, 0, 44))
            self.add(f"Dado_M3_{index}", nut, "steel", "Viteria", (0, 0, 9))

        # Envelope of a standard 2.5 mm zip tie, with the head alongside the probe.
        cy = self.probe_y
        b = self.p.body_width/2+.43
        z0, z1 = e.floor+.20, self.case_top+.65
        x0, x1 = self.tie_x-e.tie_width/2, self.tie_x+e.tie_width/2
        band = round_box(x0, x1, cy-b-.65, cy+b+.65, z0, z1, .73, axis="x").cut(
            round_box(x0-.1, x1+.1, cy-b, cy+b, z0+.65, self.case_top+.015, .25, axis="x"))
        head = round_box(self.tie_x-2.1, self.tie_x+2.1, cy+b-.05, cy+b+2.55,
                         self.case_top-3.25, self.case_top-.42, .42)
        self.add("Fascetta_ST_Link_2p5", united([band, head]), "tie", "Fissaggi", (-32, -4, 38))

    def build_solder_clearances(self):
        tail = self.socket_x+SOCKET_DEPTH+SOCKET_TAIL
        self.socket_solder_zones = [
            cylinder(.75, 2.55, (tail-1.2, self.socket_y+col*2.54, self.socket_z+row*1.27),
                     (1, 0, 0))
            for col, row in product(range(-2, 3), (-1, 1))
        ]
        switch_solder_zones = [
            cylinder(.70, 2.35, (x, y+.70, z), (0, -1, 0))
            for x, y, z in self.switch_ends.values()
        ]
        self.solder_zones = Part.makeCompound(self.socket_solder_zones+switch_solder_zones)

    def verify(self, base, lid, socket, probe, switch, act):
        e, p = self.e, self.p
        results = []

        def check(name, shape, obstacles):
            interference = [(label, shape.common(other).Volume) for label, other in obstacles
                            if shape.BoundBox.intersect(other.BoundBox)]
            failures = [(label, round(volume, 5)) for label, volume in interference if volume > .015]
            results.append({"check": name, "pass": not failures, "intersection_mm3": failures})

        def bbox_block(shape, dx=0, dz=0):
            b = shape.BoundBox
            return box(b.XMin+min(0, dx), b.XMax+max(0, dx), b.YMin, b.YMax,
                       b.ZMin+min(0, dz), b.ZMax+max(0, dz))

        def scalar(name, value, lower, upper=1e9):
            results.append({"check": name, "pass": lower-1e-6 <= value <= upper+1e-6,
                            "value_mm": round(value, 3), "acceptable_range_mm":
                                [lower, upper if upper < 1e9 else None]})

        printed = [("base", base), ("coperchio", lid)]
        # Drawing 11160 section A-A shows a spring in each contact throat. In the
        # vendor STEP the fixed representation of both spring faces starts at
        # 2.323 mm behind the entrance. Exempt only that local interface.
        springs = Part.makeCompound([
            box(self.socket_x+2.31, self.socket_x+6.29,
                self.socket_y+col*2.54-.355, self.socket_y+col*2.54+.355,
                self.socket_z+row*1.27-.225, self.socket_z+row*1.27+.225)
            for col, row in product(range(-2, 3), (-1, 1))
        ])
        rigid_socket = socket.cut(springs)
        spring_contact = probe.common(socket).common(springs).Volume
        check("Base ↔ coperchio", base, printed[1:])
        check("Sullins ↔ guscio", socket, printed)
        check("ST-Link inserito ↔ guscio e Sullins", probe, printed + [("Sullins rigido", rigid_socket)])
        check("Corpo e terminali CIT ↔ guscio/Sullins", switch, printed + [("Sullins", socket)])
        for dx in (-1.0, 0.0, 1.0):
            check(f"Selettore a X={dx:+.0f} mm", self.actuator(dx), printed)
        act_sweep = bbox_block(self.actuator(-1), dx=SWITCH_TRAVEL)
        check("Corsa continua del selettore 2 mm", act_sweep, printed)
        bb = act_sweep.BoundBox
        fit = e.switch_fit_clearance
        shifted_slider = box(bb.XMin-fit, bb.XMax+fit, bb.YMin-fit, bb.YMax+fit, bb.ZMin, bb.ZMax)
        check("Intera corsa del selettore anche al limite del gioco laterale", shifted_slider, printed)
        for label, text in self.target_labels.items():
            bb = text.BoundBox
            edge_gap = min(bb.XMin-self.nose_x, e.rear_x-bb.XMax,
                           bb.YMin+e.half_width, e.half_width-bb.YMax)
            scalar(f"Margine incisione {label}",
                   min(edge_gap, text.distToShape(self.selector_well)[0]), .45)

        lift = 12.0
        probe_shapes = [shape for shape, _, group, _ in self.components.values()
                        if group == "ST-Link clone"]
        header = self.components["Debug_box_header"][0]
        uplift = Part.makeCompound([
            bbox_block(shape, dz=lift) for shape in [*probe_shapes, socket, *self.socket_solder_zones]
        ])
        check("Inserimento verticale continuo ST-Link e Sullins già innestati",
              uplift, [("base", base), ("CIT", switch)])
        for stage in (.5, 1.5, 3, 6, 9, 13, 18):
            check(f"Inserimento verticale CIT +{stage:g} mm", moved(switch, (0, 0, stage)),
                  [("base", base), ("Sullins", socket)])
        for stage in (.5, 1.5, 3, 6, 10):
            check(f"Apertura coperchio +{stage:g} mm", moved(lid, (0, 0, stage)),
                  [("base", base), ("CIT", switch), ("attuatore", act), ("Sullins", socket), ("ST-Link", probe)])
        extension_y, extension_z = self.probe_y+p.usb_offset_y, self.probe_z+p.usb_offset_z
        extension_end = self.case_start-p.extension_shell_setback
        extension = box(extension_end-p.extension_shell_length-15, extension_end,
                        extension_y-p.extension_shell_width/2, extension_y+p.extension_shell_width/2,
                        extension_z-p.extension_shell_height/2, extension_z+p.extension_shell_height/2)
        check("Inviluppo spina USB-A femmina e 15 mm di corsa", extension, printed)
        blue_face = self.components["ST_Link_case"][0].BoundBox.XMin
        usb_tip = self.components["USB_A_shell"][0].BoundBox.XMin
        scalar("Scostamento del bordo anteriore dalla scocca blu", abs(lid.BoundBox.XMin-blue_face), 0, .01)
        scalar("Sporgenza USB-A dal corpo della scatola", lid.BoundBox.XMin-usb_tip,
               p.usb_length-.01, p.usb_length+.01)
        for x, y in self.lid_screw_centres:
            driver = cylinder(3.25, 16, (x, y, self.screw_seat_z))
            check(f"Accesso cacciavite ({x:g}, {y:g}) Ø6.5 mm", driver, printed)
        for name, (shape, _, group, _) in self.components.items():
            if group in ("Fissaggi", "Viteria"):
                check(f"{name} ↔ guscio", shape, printed)
            if group == "Viteria":
                check(f"{name} ↔ componenti interni", shape,
                      [("ST-Link", probe), ("Sullins", socket), ("switch", switch),
                       ("fascetta ST-Link", self.components["Fascetta_ST_Link_2p5"][0])])
        check("Inviluppi saldature e termorestringenti Ø1.5/1.4", self.solder_zones, printed)
        for name in ("LED_1", "LED_2"):
            line = bbox_block(self.components[name][0], dz=26)
            check(f"Vista verticale {name}", line, printed)
        guide = cylinder(e.exit_diameter/2-.1, e.wall+2.3,
                         (e.rear_x-e.wall-.3, 0, e.exit_z), (1, 0, 0))
        check("Passaggio circolare unico con coperchio in sede", guide, printed)
        start = self.cable_anchor_front-.4
        bundle = cylinder(e.bundle_diameter/2, e.rear_x+2-start,
                          (start, 0, e.exit_z), (1, 0, 0))
        check("Traiettoria rettilinea del fascio singolo dal supporto all'uscita", bundle,
              printed+[("vite posteriore", self.components["M3x30_2"][0]),
                       ("dado posteriore", self.components["Dado_M3_2"][0])])
        anchor_half = e.cable_anchor_width/2
        band_half = e.tie_width/2
        ax = self.cable_anchor_x
        tie_access = box(ax-band_half, ax+band_half,
                         -anchor_half-1.5, self.cable_tie_exit_y-.15,
                         e.floor+.2, e.floor+1.4)
        check("Passaggio della fascetta opzionale sotto l'appiglio interno", tie_access,
              [("base", base)])
        scalar("Distanza tra l’uscita del tunnel e il pilastro posteriore",
               self.rear_boss_inner_y-self.cable_tie_exit_y, .6)
        scalar("Spazio assiale tra terminali Sullins e switch",
               switch.BoundBox.XMin-socket.BoundBox.XMax, 10.0)
        scalar("Spazio assiale tra switch e appiglio fascetta",
               self.cable_anchor_front-switch.BoundBox.XMax, 10.0)
        scalar("Scarto tra i due spazi ai lati dello switch",
               abs(self.cable_anchor_front+socket.BoundBox.XMax
                   -switch.BoundBox.XMin-switch.BoundBox.XMax), 0, 2.0)

        engagement = e.shroud_overlap - HEADER_TIP_RECESS
        scalar("Ingaggio assiale pin nominale", engagement, p.required_pin_engagement, 6.0)
        scalar("Luce sotto al box header", self.socket_z+HEADER_BOTTOM-e.floor, 1.25)
        scalar("Spessore sopra il tunnel", self.case_floor-e.floor-e.probe_tie_slot_height, .8)
        scalar("Larghezza utile tunnel", e.probe_tie_slot_width, e.tie_width+1)
        scalar("Altezza utile tunnel", e.probe_tie_slot_height, 2.5)
        tie_half = e.tie_width/2
        tie_insert = box(self.tie_x-tie_half, self.tie_x+tie_half,
                         self.probe_y-self.plateau_width/2-1, self.probe_y+self.plateau_width/2+1,
                         e.floor+.25, e.floor+1.15)
        check("Passaggio trasversale della fascetta da 2,5 mm", tie_insert, [("base", base)])
        slack = self.cheek_x-self.header_mouth
        pair = Part.makeCompound([probe, socket, *self.socket_solder_zones])
        check("Gioco assiale della coppia verso la USB prima della battuta",
              moved(pair, (-e.shroud_pull_gap+.02, 0, 0)), printed)
        check("Gioco assiale della coppia verso il Sullins prima della battuta",
              moved(pair, (slack-.02, 0, 0)), printed)
        for label, shape, obstacle, dx in [
            ("Arresto di trazione sulla spalla del box header", header, base, -e.shroud_pull_gap-.15),
            ("Arresto di spinta sul bordo del box header", header, base, slack+.15),
        ]:
            contact = moved(shape, (dx, 0, 0)).common(obstacle).Volume
            results.append({"check": label, "pass": contact > .06,
                            "test_overlap_at_overtravel_mm3": round(contact, 5)})
        scalar("Corsa libera di sollevamento della coppia", lift,
               self.case_floor+5.9-header.BoundBox.ZMin+.6)
        scalar("Luce sopra fascetta e scocca",
               e.probe_roof_clearance_z-(self.case_top+.65), 1.0)
        scalar("Attuatore sopra il fondo della vaschetta",
               self.switch_top+SWITCH_ACTUATOR[2]-(self.lid_top-e.switch_well_depth), .8)
        scalar("Attuatore sotto il piano della cover",
               self.lid_top-self.switch_top-SWITCH_ACTUATOR[2], .1)
        for name, shape in printed:
            results.append({"check": f"{name} BRep chiuso, valido, a solido unico",
                            "pass": shape.isValid() and len(shape.Solids) == 1 and shape.isClosed()})
        for x, y in self.mounts:
            emptiness = cylinder(min(e.eitech_hole_diameter,e.lid_screw_diameter)/2-.03,
                                 self.lid_top+.2, (x, y, -.1))
            check(f"Foro passante coperchio–Eitech ({x:g}, {y:g})", emptiness, printed)
        scalar("Incasso testa vite rispetto alla superficie",
               e.lid_counterbore_depth-1.95, 0)
        scalar("Filetto oltre il dado sotto il telaio",
               e.lid_screw_length-self.screw_seat_z-e.mount_stack-2.4, 1.0)
        return {"passed": all(r["pass"] for r in results), "mounting_centers_mm": self.mounts,
                "mounting_grid_pitch_mm": GRID, "checks": results,
                "interferenza_prevista_contatti_elastici_mm3": round(spring_contact, 5),
                "ingombri_mm": {
                    "base_x_y_z": [round(length, 3) for length in
                                   (base.BoundBox.XLength, base.BoundBox.YLength, base.BoundBox.ZLength)],
                    "altezza_con_coperchio": round(self.lid_top, 3),
                    "alzata_coperchio_campionata": 10,
                    "volume_tolleranza_booleana_mm3": .015,
                }}


def write_meshes(components, output_dir, report):
    for name, (shape, _, _, _) in components.items():
        if name not in ("Base", "Coperchio"):
            continue
        printable = shape.copy()
        if name == "Coperchio":
            printable.rotate(V(), V(1, 0, 0), 180)
        b = printable.BoundBox
        printable.translate(V(-b.XMin, -b.YMin, -b.ZMin))
        mesh = MeshPart.meshFromShape(Shape=printable, LinearDeflection=.040,
                                      AngularDeflection=.12, Relative=False)
        report["checks"].append({"check": f"STL {name} manifold chiuso",
                                 "pass": mesh.isSolid()})
        mesh.write(str(output_dir / "stl" / f"{name.lower()}.stl"))


def genera_vista_lavoro(file_parametri):
    """Coperchio identico nelle aperture; nessuna incisione nella vista del telaio."""
    config = json.loads(Path(file_parametri).read_text())
    model = Model(SimpleNamespace(**config['probe']), SimpleNamespace(**config['enclosure']))
    return {'Coperchio': model.lid(engravings=False)}


def export_cad(model, output_dir):
    doc = App.newDocument("Debug_Interface_Module")
    App.ParamGet("User parameter:BaseApp/Preferences/Mod/Part/STEP").SetBool("ExportCompound", False)
    root = doc.addObject("App::Part", "DebugModule")
    root.Label = "Debug Interface Module"
    groups = {}
    for name, (shape, color, group, _) in model.components.items():
        if group not in groups:
            container = root.newObject("App::Part", f"Group_{len(groups)}")
            container.Label = group
            groups[group] = container
        obj = groups[group].newObject("Part::Feature", name)
        obj.Label = name
        obj.Shape = shape
        if obj.ViewObject is not None:
            obj.ViewObject.ShapeColor = color
            if name in ("Base", "Coperchio"):
                obj.ViewObject.Transparency = 65 if name == "Base" else 82
        if name in ("Base", "Coperchio"):
            shape.exportStep(str(output_dir / "step" / f"{name.lower()}.step"))
    doc.recompute()

    target = output_dir / "step" / "debug_interface_assembly.step"
    exporter = Import
    if App.GuiUp:
        import ImportGui
        exporter = ImportGui
    exporter.export([root], str(target))
    doc.saveAs(str(output_dir / "debug_interface_assembly.FCStd"))
    shape = Part.read(str(target))
    return len(shape.Solids)


def main(arguments=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--parameters", type=Path, default=HERE / "parameters.json")
    parser.add_argument("--output", type=Path, default=HERE / "output")
    parser.add_argument("--gui-colors", action="store_true",
                        help="Use FreeCAD GUI objects for coloured FCStd and STEP")
    parser.add_argument("--no-export", action="store_true", help="Only generate and check geometry")
    parser.add_argument('--cartella-produzione', type=Path, default=CARTELLA_PRODUZIONE)
    args = parser.parse_args(arguments)
    if args.gui_colors and not App.GuiUp:
        import FreeCADGui
        FreeCADGui.showMainWindow()
    config = json.loads(args.parameters.read_text())
    model = Model(SimpleNamespace(**config["probe"]), SimpleNamespace(**config["enclosure"]))
    out = args.output
    out.mkdir(parents=True, exist_ok=True)

    base = model.add("Base", model.base(), "base", "Parti stampate")
    lid = model.add("Coperchio", model.lid(), "lid", "Parti stampate", (0, 0, 32))
    socket = model.socket()
    probe = model.probe()
    switch, actuator = model.switch()
    model.fasteners()
    model.build_solder_clearances()
    report = model.verify(base, lid, socket, probe, switch, actuator)
    if not args.no_export:
        for folder in ("step", "stl"):
            (out / folder).mkdir(exist_ok=True)
        count = export_cad(model, out)
        report["step_assembly_roundtrip_solids"] = count
        expected = sum(len(shape.Solids) for shape, _, _, _ in model.components.values())
        report["checks"].append({"check": "Assieme STEP riletto con tutti i solidi",
                                 "pass": count == expected, "expected": expected, "actual": count})
        write_meshes(model.components, out, report)
    report["passed"] = all(result["pass"] for result in report["checks"])
    (out / "verifiche.json").write_text(json.dumps(report, indent=2, ensure_ascii=False)+"\n")
    for check in report["checks"]:
        if not check["pass"]:
            print(check)
    print(f"{sum(item['pass'] for item in report['checks'])}/{len(report['checks'])} verifiche superate")
    if report['passed'] and not args.no_export:
        produzione = runpy.run_path(str(HERE.parent / 'produzione.py'))
        produzione['pubblica'](args.cartella_produzione, 'Debug', [
            (nome, 1, 'Stampa 3D', 'Verificato nel CAD', out / 'step' / (nome + '.step'),
             out / 'stl' / (nome + '.stl'))
            for nome in ('base', 'coperchio')])
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
