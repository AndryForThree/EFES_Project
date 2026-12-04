"""Generate the EFES interlock rocker enclosure with FreeCAD Python."""

import argparse
import runpy
import os
import sys
from math import cos, pi, sin, sqrt
from pathlib import Path

if __name__ == "__main__" and not getattr(sys.modules.get("FreeCAD"), "GuiUp", False):
    os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

import FreeCAD as App
import MeshPart
import Part


HERE = Path(__file__).resolve().parent
CARTELLA_PRODUZIONE = HERE.parent / 'Produzione'
SWITCH_STEP = HERE.parents[1] / "PCB/CustomLibs/3D/SWITCH_RA1113112R.stp"
V = App.Vector

# Dimensions in mm. E-Switch specifies 19.6 × 13.0 for a 2–3 mm panel.
LENGTH, WIDTH, HEIGHT = 39.0, 18.5, 23.5
WALL, FLOOR, LID = 2.0, 2.0, 2.8
CUTOUT_X, CUTOUT_Y = 19.6, 13.2
CORNER_RADIUS = 3.4
GRID = 10.0
MOUNT_STEPS_X, MOUNT_STEPS_Y = 3, 1
SCREW_HOLE, BOSS_DIAMETER = 3.4, 8.0
HEAD_RECESS_DIAMETER, HEAD_RECESS_DEPTH = 6.6, 2.05
FRAME_THICKNESS, FRAME_HOLE = 1.0, 3.5
SCREW_DIAMETER, SCREW_LENGTH = 3.0, 30.0
SCREW_HEAD_DIAMETER, SCREW_HEAD_HEIGHT = 5.4, 1.95
WASHER_ID, WASHER_OD, WASHER_THICKNESS = 3.2, 7.0, 0.5
NUT_ACROSS_FLATS, NUT_HEIGHT = 5.5, 2.4
CABLE_HOLE, CABLE_NOMINAL = 4.0, 3.0
CABLE_Y = 2.8
TIE_SLOT_WIDTH, TIE_SLOT_HEIGHT = 4.0, 2.3
TIE_BRIDGE_THICKNESS, TIE_BRIDGE_WIDTH = 2.0, 4.6
TIE_CRADLE_DEPTH = 0.85
TIE_X = 14.0

# In the library STEP, the underside of the panel bezel is at Z = 10.6.
BEZEL_Z = 10.6
CLIP_ROOT_X, CLIP_HALF_WIDTH = 9.45, 2.65
SEAM = HEIGHT - LID
BRIDGE_TOP = FLOOR + TIE_SLOT_HEIGHT + TIE_BRIDGE_THICKNESS
CRADLE_RADIUS = ((TIE_BRIDGE_WIDTH / 2) ** 2 + TIE_CRADLE_DEPTH ** 2) / (2 * TIE_CRADLE_DEPTH)
CABLE_Z = BRIDGE_TOP + CABLE_NOMINAL / 2
TERMINAL_DEPTH, TERMINAL_TOLERANCE = 18.5, 1.0
SOLDER_ENVELOPE_X, SOLDER_ENVELOPE_Y = 4.2, 6.5
SOLDER_EXTRA_DEPTH = 1.2


def box(x0, x1, y0, y1, z0, z1):
    return Part.makeBox(x1 - x0, y1 - y0, z1 - z0, V(x0, y0, z0))


def shell_outline(inset, bottom, top):
    x, y = LENGTH / 2 - inset, WIDTH / 2 - inset
    outline = box(-x, x, -y, y, bottom, top)
    vertical_edges = [edge for edge in outline.Edges if edge.BoundBox.ZLength > 0]
    return outline.makeFillet(CORNER_RADIUS - inset, vertical_edges)


def mount_centers():
    return [(side * MOUNT_STEPS_X * GRID / 2, side * MOUNT_STEPS_Y * GRID / 2)
            for side in (-1, 1)]


def hex_prism(x, y, z, across_flats, height):
    radius = across_flats / sqrt(3)
    vertices = [V(x + radius * cos(i * pi / 3), y + radius * sin(i * pi / 3), z)
                for i in range(6)]
    profile = Part.Face(Part.makePolygon(vertices + [vertices[0]]))
    return profile.extrude(V(0, 0, height))


def mounting_hardware():
    # Place the washers against the underside of the nominal frame.
    seat_z = HEIGHT - HEAD_RECESS_DEPTH
    tip_z = seat_z - SCREW_LENGTH
    washer_z = -FRAME_THICKNESS - WASHER_THICKNESS
    nut_z = washer_z - NUT_HEIGHT
    hardware = []
    for x, y in mount_centers():
        # Same cross recess, head and nut as the Debug Interface Module.
        shank = Part.makeCylinder(1.47, SCREW_LENGTH, V(x, y, tip_z))
        head = Part.makeCylinder(SCREW_HEAD_DIAMETER / 2, SCREW_HEAD_HEIGHT, V(x, y, seat_z))
        drive = Part.makeCompound([
            box(x - 1.45, x + 1.45, y - 0.42, y + 0.42, seat_z + 1.05, seat_z + 2.1),
            box(x - 0.42, x + 0.42, y - 1.45, y + 1.45, seat_z + 1.05, seat_z + 2.1),
        ])
        screw = shank.fuse(head).cut(drive).removeSplitter()
        washer = Part.makeCylinder(WASHER_OD / 2, WASHER_THICKNESS, V(x, y, washer_z))
        washer = washer.cut(Part.makeCylinder(WASHER_ID / 2, WASHER_THICKNESS,
                                              V(x, y, washer_z)))
        nut = hex_prism(x, y, nut_z, NUT_ACROSS_FLATS, NUT_HEIGHT)
        nut = nut.cut(Part.makeCylinder(SCREW_DIAMETER / 2, NUT_HEIGHT + 0.3,
                                       V(x, y, nut_z - 0.15)))
        hardware.append((screw, washer, nut))
    return hardware


def build():
    base = shell_outline(0, 0, SEAM)
    base = base.cut(shell_outline(WALL, FLOOR, SEAM + 1))
    switch_opening = box(-CUTOUT_X / 2, CUTOUT_X / 2, -CUTOUT_Y / 2,
                         CUTOUT_Y / 2, SEAM - 1, HEIGHT + 1)
    lid = shell_outline(0, SEAM, HEIGHT).cut(switch_opening)
    cable_spans = []
    for side, (sx, sy) in zip((-1, 1), mount_centers()):
        # The boss overlaps a short web attached to the end wall.
        outer_x = side * (LENGTH / 2 - WALL / 2)
        web = box(*sorted((sx, outer_x)), sy - 1.7, sy + 1.7, FLOOR - 0.2, SEAM)
        boss = Part.makeCylinder(BOSS_DIAMETER / 2, SEAM - FLOOR + 0.2,
                                 V(sx, sy, FLOOR - 0.2))
        bore = Part.makeCylinder(SCREW_HOLE / 2, HEIGHT + 2, V(sx, sy, -1))
        recess = Part.makeCylinder(HEAD_RECESS_DIAMETER / 2, HEAD_RECESS_DEPTH + 1,
                                   V(sx, sy, HEIGHT - HEAD_RECESS_DEPTH))
        base = base.fuse([web, boss]).cut(bore)
        lid = lid.cut([bore, recess])

        cy = -side * CABLE_Y
        tie_x = side * TIE_X
        saddle_start, saddle_end = sorted((outer_x, side * (TIE_X - TIE_SLOT_WIDTH / 2 - 1.4)))
        saddle_y0, saddle_y1 = cy - TIE_BRIDGE_WIDTH / 2, cy + TIE_BRIDGE_WIDTH / 2
        saddle = box(saddle_start, saddle_end, saddle_y0, saddle_y1,
                     FLOOR - 0.2, BRIDGE_TOP + TIE_CRADLE_DEPTH)
        groove = Part.makeCylinder(CRADLE_RADIUS, saddle_end - saddle_start + 0.2,
                                   V(saddle_start - 0.1, cy, BRIDGE_TOP + CRADLE_RADIUS),
                                   V(1, 0, 0))
        tunnel = box(tie_x - TIE_SLOT_WIDTH / 2, tie_x + TIE_SLOT_WIDTH / 2,
                     saddle_y0 - 0.1, saddle_y1 + 0.1, FLOOR, FLOOR + TIE_SLOT_HEIGHT)
        base = base.fuse(saddle.cut(groove)).cut(tunnel)
        end = side * LENGTH / 2
        port_axis = V(-side, 0, 0)
        port = Part.makeCylinder(CABLE_HOLE / 2, WALL + 2, V(end + side, cy, CABLE_Z),
                                 port_axis)
        lead_in = Part.makeCone(CABLE_HOLE / 2 + 0.45, CABLE_HOLE / 2, 0.45,
                                V(end, cy, CABLE_Z), port_axis)
        lead_out = Part.makeCone(CABLE_HOLE / 2 + 0.45, CABLE_HOLE / 2, 0.45,
                                 V(end - side * WALL, cy, CABLE_Z), -port_axis)
        base = base.cut([port, lead_in, lead_out])
        # Keep the wire centered in the cradle, then approach the side of
        # the nearest solder tab at the same Y and Z.
        terminal_x = -7 if side == -1 else 0
        cable_start = V(end + side, cy, CABLE_Z)
        cable_length = abs(end + side - (terminal_x + side * 2.3))
        cable_spans.append(Part.makeCylinder(CABLE_NOMINAL / 2, cable_length,
                                             cable_start, port_axis))

    switch = Part.read(str(SWITCH_STEP))
    switch.translate(V(0, 0, HEIGHT - BEZEL_Z))
    return base.removeSplitter(), lid.removeSplitter(), switch, cable_spans


def check(condition, description):
    if not condition:
        raise ValueError(description)
    print(description)


def clear(first, second):
    return first.common(second).Volume < 1e-5


def verify(base, lid, switch, cable_spans, hardware):
    check(HEAD_RECESS_DEPTH >= SCREW_HEAD_HEIGHT and
          HEAD_RECESS_DIAMETER > SCREW_HEAD_DIAMETER and
          BOSS_DIAMETER > HEAD_RECESS_DIAMETER and LID > HEAD_RECESS_DEPTH,
          "Testa a croce incassata sopra il pilastro della base")
    for name, shape in (("Base", base), ("Coperchio", lid)):
        check(shape.isValid() and len(shape.Solids) == 1, f"{name}: solido valido")
    check(base.cut(shell_outline(0, 0, SEAM)).Volume < 1e-5,
          "Pilastrini contenuti nel profilo esterno del guscio")
    check(switch.isValid() and len(switch.Solids) == 2, "STEP switch valido")
    check(clear(base, lid) and clear(base, switch), "Base libera da switch e coperchio")
    # The STEP contains the clips in their free state. Only their outer ends can
    # intersect the straight sides of the panel opening before elastic deflection.
    under_bezel = box(-11, 11, -8, 8, FLOOR, HEIGHT - 0.001)
    clip_windows = [
        box(x0, x1, -CLIP_HALF_WIDTH - 0.001, CLIP_HALF_WIDTH + 0.001, FLOOR, HEIGHT)
        for x0, x1 in ((-11, -CLIP_ROOT_X), (CLIP_ROOT_X, 11))
    ]
    rigid_under_bezel = switch.common(under_bezel).cut(clip_windows)
    size = rigid_under_bezel.optimalBoundingBox()
    gap_x = CUTOUT_X / 2 - max(-size.XMin, size.XMax)
    gap_y = CUTOUT_Y / 2 - max(-size.YMin, size.YMax)
    check(min(gap_x, gap_y) > 0 and clear(lid.cut(clip_windows), switch),
          f"Passaggio rigido dello switch, giochi per lato X {gap_x:.2f}, Y {gap_y:.2f} mm")
    relaxed_clips = Part.makeCompound([
        box(x0, x1, -CLIP_HALF_WIDTH - 0.001, CLIP_HALF_WIDTH + 0.001, SEAM - 8, SEAM)
        for x0, x1 in ((-11, -CUTOUT_X / 2), (CUTOUT_X / 2, 11))
    ])
    check(len(switch.common(relaxed_clips).Solids) == 2,
          "Entrambe le clip sporgono oltre il bordo sotto il coperchio")
    for lift in (3, 10, 20):
        check(clear(base, switch.translated(V(0, 0, lift))),
              f"Sollevamento del coperchio con switch montato: Z +{lift} mm")
    for side, name, cable in zip((-1, 1), ("ingresso", "uscita"), cable_spans):
        check(clear(base, cable) and clear(switch, cable),
              f"Percorso libero per il cavo {name} Ø{CABLE_NOMINAL:g} mm")
        tie_x, cy = side * TIE_X, -side * CABLE_Y
        tie = box(tie_x - 1.25, tie_x + 1.25,
                  cy - TIE_BRIDGE_WIDTH / 2 - 0.8, cy + TIE_BRIDGE_WIDTH / 2 + 0.8,
                  FLOOR + 0.4, FLOOR + 1.4)
        check(clear(base, tie), f"Passaggio libero per fascetta da 2,5 mm in {name}")
    for screw, washer, nut in hardware:
        check(all(part.isValid() and len(part.Solids) == 1 for part in (screw, washer, nut)),
              "Vite, rondella e dado: solidi validi")
        check(clear(base, screw) and clear(lid, screw) and clear(switch, screw),
              "Vite M3 e testa incassata libere da interferenze")
        check(FRAME_HOLE > SCREW_DIAMETER and WASHER_OD > FRAME_HOLE and
              clear(screw, washer) and clear(screw, nut),
              "Montaggio M3 compatibile con foro nominale del telaio, rondella e dado")
        protrusion = nut.BoundBox.ZMin - screw.BoundBox.ZMin
        check(protrusion >= 1, f"Vite M3: {protrusion:.2f} mm oltre il dado")
    clearance = HEIGHT - TERMINAL_DEPTH - TERMINAL_TOLERANCE - FLOOR
    check(clearance > SOLDER_EXTRA_DEPTH,
          f"Luce sotto le linguette con tolleranza: {clearance:.1f} mm")
    for tab_x in (-7, 0):
        terminal = box(tab_x - SOLDER_ENVELOPE_X / 2, tab_x + SOLDER_ENVELOPE_X / 2,
                       -SOLDER_ENVELOPE_Y / 2, SOLDER_ENVELOPE_Y / 2,
                       FLOOR + clearance - SOLDER_EXTRA_DEPTH, HEIGHT - BEZEL_Z)
        check(clear(base, terminal) and clear(lid, terminal),
              f"Volume libero per saldatura isolata sul terminale X = {tab_x}")


def export(base, lid, switch, hardware, directory):
    import FreeCADGui as Gui

    if not App.GuiUp:
        Gui.showMainWindow()
    import ImportGui

    production = directory / "produzione"
    production.mkdir(parents=True, exist_ok=True)
    doc = App.newDocument("Interlock_Switch")
    root = doc.addObject("App::Part", "Interlock")
    root.Label = "Scatola switch interlock"
    fasteners = root.newObject("App::Part", "Ferramenta")
    fasteners.Label = "Ferramenta telaio Eitech"

    def add_part(group, name, label, shape, color, transparency=0):
        obj = group.newObject("Part::Feature", name)
        obj.Label = label
        obj.Shape = shape
        obj.ViewObject.ShapeColor = color
        obj.ViewObject.Transparency = transparency
        if transparency:
            obj.ViewObject.DisplayMode = "Shaded"

    for name, shape, color, transparency in (
        ("Base", base, (0.14, 0.66, 0.65), 65),
        ("Coperchio", lid, (0.32, 0.79, 0.78), 82),
    ):
        add_part(root, name, name, shape, color, transparency)
        shape.exportStep(str(production / f"{name.lower()}.step"))
        printable = shape.translated(V(0, 0, -shape.BoundBox.ZMin))
        mesh = MeshPart.meshFromShape(Shape=printable, LinearDeflection=0.04,
                                      AngularDeflection=0.12, Relative=False)
        check(mesh.isSolid(), f"{name}: mesh chiusa")
        mesh.write(str(production / f"{name.lower()}.stl"))
    add_part(root, "RA1113112R", "Switch RA1113112R", switch, (0.18, 0.19, 0.21))
    for index, (screw, washer, nut) in enumerate(hardware, start=1):
        add_part(fasteners, f"Vite{index}", f"Vite M3×{SCREW_LENGTH:g} ({index})",
                 screw, (0.67, 0.69, 0.73))
        add_part(fasteners, f"Rondella{index}", f"Rondella piana M3 ({index})",
                 washer, (0.74, 0.76, 0.79))
        add_part(fasteners, f"Dado{index}", f"Dado esagonale M3 ({index})",
                 nut, (0.60, 0.62, 0.65))
    doc.recompute()
    view = Gui.getDocument(doc.Name).activeView()
    view.viewAxonometric()
    view.fitAll()
    assembly = directory / "assieme.step"
    ImportGui.export([root], str(assembly))
    exported = Part.read(str(assembly))
    check(exported.isValid() and len(exported.Solids) == 4 + 3 * len(hardware),
          "STEP assieme valido e completo di ferramenta")
    presentation = assembly.read_bytes()
    check(presentation.count(b"SURFACE_STYLE_TRANSPARENT(") >= 2 and
          b"COLOUR_RGB(" in presentation, "STEP con colori e trasparenze")
    doc.saveAs(str(directory / "assieme.FCStd"))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=HERE)
    parser.add_argument('--cartella-produzione', type=Path, default=CARTELLA_PRODUZIONE)
    args = parser.parse_args(argv)
    base, lid, switch, cable_spans = build()
    hardware = mounting_hardware()
    verify(base, lid, switch, cable_spans, hardware)
    export(base, lid, switch, hardware, args.output)
    produzione = runpy.run_path(str(HERE.parent / 'produzione.py'))
    locale = args.output / 'produzione'
    produzione['pubblica'](args.cartella_produzione, 'Interlock', [
        (nome, 1, 'Stampa 3D', 'Verifica montaggio sul telaio', locale / (nome + '.step'), locale / (nome + '.stl'))
        for nome in ('base', 'coperchio')])


if __name__ == "__main__":
    main([] if App.GuiUp else None)
