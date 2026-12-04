"""Genera il comando velocità EFES, l'assieme e i solidi per la stampa."""

import argparse
import runpy
import importlib.util
from math import cos, pi, sin
from pathlib import Path

import FreeCAD as App
import Part

HERE = Path(__file__).resolve().parent
CARTELLA_PRODUZIONE = HERE.parent / 'Produzione'
POT_SOURCE = HERE.parent / 'Componenti/PDB181_E420F_104B/modello.py'
spec = importlib.util.spec_from_file_location('pdb181_e420f_104b', POT_SOURCE)
pot = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pot)
V = App.Vector

LENGTH, WIDTH, HEIGHT = 49.0, 24.0, 23.5
WALL, FLOOR, LID = 2.0, 2.0, 2.8
SEAM = HEIGHT - LID
CORNER_RADIUS = 3.6
MOUNTS = ((-20.0, -2.5), (20.0, -2.5))
RECESS_DEPTH = 2.05
POT_Z = SEAM
KNOB_BOTTOM = POT_Z + 7.65
KNOB_TOP = KNOB_BOTTOM + 15.0
KNOB_RADIUS = 10.5
CABLE_Z = 7.7
RAIL_THICKNESS = 1.0
SCREW_LENGTH = 30.0


def box(x0, x1, y0, y1, z0, z1):
    return Part.makeBox(x1 - x0, y1 - y0, z1 - z0, V(x0, y0, z0))


def outline(inset, z0, z1):
    x, y = LENGTH / 2 - inset, WIDTH / 2 - inset
    block = box(-x, x, -y, y, z0, z1)
    uprights = [edge for edge in block.Edges if edge.BoundBox.ZLength > 0]
    return block.makeFillet(CORNER_RADIUS - inset, uprights)


def build_case():
    base = outline(0, 0, SEAM).cut(outline(WALL, FLOOR, SEAM + 1))
    lid = outline(0, SEAM, HEIGHT)
    rim = outline(WALL + 0.25, SEAM - 1.5, SEAM + 0.2).cut(
        outline(WALL + 1.25, SEAM - 1.6, SEAM + 0.3))
    lid = lid.fuse(rim)
    for x, y in MOUNTS:
        pillar = Part.makeCylinder(4.25, SEAM - FLOOR + 0.2, V(x, y, FLOOR - 0.2))
        end = LENGTH / 2 - WALL / 2
        x0, x1 = sorted((x, end if x > 0 else -end))
        web = box(x0, x1, y - 1.75, y + 1.75, FLOOR - 0.2, SEAM)
        drill = Part.makeCylinder(1.7, HEIGHT + 2, V(x, y, -1))
        recess = Part.makeCylinder(3.3, RECESS_DEPTH + 0.1, V(x, y, HEIGHT - RECESS_DEPTH))
        base = base.fuse([pillar, web]).cut(drill)
        # Clear the web as the rim lowers into the base.
        gap = box(x0 - 4.65, x1 + 4.65, y - 4.65, y + 4.65, SEAM - 1.6, SEAM)
        lid = lid.cut([gap, drill, recess])

    # Outward-facing cable port. A tunnel under the saddle takes a 2.5 mm tie.
    port_radius = 2.5
    tunnel_top = FLOOR + 2.15
    if CABLE_Z - port_radius - tunnel_top < 1.0:
        raise ValueError('Lasciare almeno 1 mm tra il foro del cavo e il tunnel della fascetta')
    # Keep the saddle below the clearance envelope for the soldered terminals.
    saddle = box(-3, 3, -WIDTH / 2 + 1, -5.8, FLOOR - 0.2, 6.0)
    tunnel = box(-3.1, 3.1, -10.5, -7, FLOOR, tunnel_top)
    groove = Part.makeCylinder(2.3, 7.4, V(0, -13.1, CABLE_Z), V(0, 1, 0))
    port = Part.makeCylinder(port_radius, WALL + 2, V(0, -WIDTH / 2 - 1, CABLE_Z), V(0, 1, 0))
    entry = Part.makeCone(2.95, port_radius, 0.45, V(0, -WIDTH / 2, CABLE_Z), V(0, 1, 0))
    base = base.fuse(saddle.cut(groove)).cut([tunnel, port, entry])
    # La base appoggia sugli angolari. Il canale passa sopra la piattina
    # dello switch e gli incavi laterali liberano la minuteria del longherone.
    nervatura = box(-16.5, -3.5, -11.5, 11.5, 1.7, 3.6)
    passaggio_piattina = box(-15.3, -4.7, -13, 13, -0.1, 1.9)
    BULLONI_LONGHERONE = ((-20, 3.9), (-10, 5.4), (20, 3.9))
    sedi = [Part.makeCylinder(3.8, altezza + 0.1, V(x, -12.5, -0.1))
            for x, altezza in BULLONI_LONGHERONE]
    base = base.fuse(nervatura).cut([passaggio_piattina, *sedi])
    lid = lid.cut(Part.makeCylinder(3.7, LID + 0.2, V(0, 0, SEAM - 0.1)))
    return base.removeSplitter(), lid.removeSplitter()


def build_knob():
    knob = Part.makeCylinder(KNOB_RADIUS, KNOB_TOP - KNOB_BOTTOM, V(0, 0, KNOB_BOTTOM))
    rings = [edge for edge in knob.Edges if edge.BoundBox.ZLength < 1e-5]
    knob = knob.makeFillet(1.0, rings)
    grips = []
    for i in range(20):
        angle = i * 2 * pi / 20
        center = V(11.25 * cos(angle), 11.25 * sin(angle), KNOB_BOTTOM + 1.1)
        grips.append(Part.makeCylinder(1.18, 12.8, center))
    socket = pot.albero(gioco=0.12, fondo=KNOB_BOTTOM - POT_Z - 0.1,
                        punta=pot.LUNGHEZZA_ALBERO + 0.7)
    socket.translate(V(0, 0, POT_Z))
    marker = box(-0.65, 0.65, 4.8, 8.6, KNOB_TOP - 0.65, KNOB_TOP + 0.1)
    return knob.cut([*grips, socket, marker]).removeSplitter()


def fastener(x, y, seat, underside, length):
    screw = Part.makeCylinder(1.47, length, V(x, y, seat - length))
    head = Part.makeCylinder(2.7, 1.95, V(x, y, seat))
    drive = box(x - 1.45, x + 1.45, y - 0.42, y + 0.42, seat + 1.05, seat + 2.1)
    cross = box(x - 0.42, x + 0.42, y - 1.45, y + 1.45, seat + 1.05, seat + 2.1)
    screw = screw.fuse(head).cut([drive, cross]).removeSplitter()
    ring = pot.anello(7, 3.2, 0.5, underside - 0.5).translated(V(x, y, 0))
    z = underside - 0.5 - 2.4
    thread_clearance = Part.makeCylinder(1.52, 2.4, V(0, 0, z))
    nut = pot.esagono(5.5, 2.4, z).cut(thread_clearance).translated(V(x, y, 0))
    return screw, ring, nut


def hardware():
    washer = pot.anello(12, 7.15, 0.55, HEIGHT)
    nut = pot.esagono(10, 2.25, HEIGHT + 0.55).cut(
        Part.makeCylinder(3.53, 2.35, V(0, 0, HEIGHT + 0.5)))
    items = [('Rondella_M7', washer, pot.METALLO), ('Dado_M7', nut, pot.METALLO)]
    for i, (x, y) in enumerate(MOUNTS, 1):
        shapes = fastener(x, y, HEIGHT - RECESS_DEPTH, -RAIL_THICKNESS, SCREW_LENGTH)
        for name, shape in zip(('Vite_M3x30', 'Rondella_M3', 'Dado_M3'), shapes):
            items.append((f'{name}_{i}', shape, pot.METALLO))
    return items


def verify(printables, component, fasteners):
    from itertools import combinations

    items = [*printables, *component, *fasteners]
    for name, shape, _ in items:
        if not shape.isValid() or len(shape.Solids) != 1:
            raise ValueError(f'Solido non valido: {name}')
    for (name, one, _), (other, two, _) in combinations(items, 2):
        overlap = one.common(two).Volume
        if overlap > 1e-5:
            raise ValueError(f'Interferenza fra {name} e {other}: {overlap:.3f} mm³')
    base = printables[0][1]
    # Check clearance for the outgoing jacket and the tie through its tunnel.
    cable = Part.makeCylinder(2, 8.5, V(0, -15, CABLE_Z), V(0, 1, 0))
    tie = box(-3.25, 3.25, -10.0, -7.5, FLOOR + 0.25, FLOOR + 1.35)
    if base.common(cable).Volume > 1e-5 or base.common(tie).Volume > 1e-5:
        raise ValueError('Passaggio per il cavo o per la fascetta ostruito')
    for x in pot.CENTRI_TERMINALI:
        solder = box(x - 1.8, x + 1.8, pot.Y_TERMINALI - 1.6, pot.Y_TERMINALI + 1.6,
                     POT_Z - pot.PROFONDITA_TERMINALI - 2.0, POT_Z - pot.PROFONDITA_CORPO)
        if base.common(solder).Volume > 1e-5:
            raise ValueError('Spazio insufficiente per guaina e saldatura')


def genera(doc, semplificato=False):
    base, lid = build_case()
    printables = [
        ('Base', base, (0.14, 0.66, 0.65)),
        ('Coperchio', lid, (0.32, 0.79, 0.78)),
        ('Manopola', build_knob(), (0.17, 0.19, 0.20)),
    ]
    component = [(name, shape.translated(V(0, 0, POT_Z)), color)
                 for name, shape, color in pot.parti()]
    fasteners = hardware()
    if not semplificato:
        verify(printables, component, fasteners)
    for group_name, label, parts in (
        ('Scatola_velocita_simulata', 'Scatola velocità simulata', printables),
        ('PDB181_E420F_104B', 'Bourns PDB181-E420F-104B', component),
        ('Ferramenta', 'Ferramenta', fasteners),
    ):
        group = doc.addObject('App::DocumentObjectGroup', group_name)
        group.Label = label
        for name, shape, color in parts:
            obj = doc.addObject('Part::Feature', name)
            obj.Shape = shape
            group.addObject(obj)
            obj.ViewObject.ShapeColor = color
            if name in ('Base', 'Coperchio') and not semplificato:
                obj.ViewObject.Transparency = 55 if name == 'Base' else 35
    doc.recompute()
    return printables


def main(argv=None):
    import FreeCADGui as Gui

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=HERE)
    parser.add_argument('--cartella-produzione', type=Path, default=CARTELLA_PRODUZIONE)
    args = parser.parse_args(argv)
    directory = args.output
    if not App.GuiUp:
        Gui.showMainWindow()
    import ImportGui
    import MeshPart
    production = directory / 'produzione'
    production.mkdir(parents=True, exist_ok=True)
    doc = App.newDocument('Velocita_Simulata')
    printables = genera(doc)
    for name, shape, _ in printables:
        printable = shape.copy()
        if name == 'Coperchio':
            printable.rotate(V(), V(1, 0, 0), 180)
        printable.translate(V(0, 0, -printable.BoundBox.ZMin))
        mesh = MeshPart.meshFromShape(Shape=printable, LinearDeflection=0.045,
                                      AngularDeflection=0.12, Relative=False)
        if not mesh.isSolid():
            raise ValueError(f'Mesh aperta: {name}')
        mesh.write(str(production / f'{name.lower()}.stl'))
        printable.exportStep(str(production / f'{name.lower()}.step'))
    solids = [obj for obj in doc.Objects if obj.isDerivedFrom('Part::Feature')]
    assembly = directory / 'assieme.step'
    ImportGui.export(solids, str(assembly))
    exported = Part.read(str(assembly))
    if not exported.isValid() or len(exported.Solids) != len(solids):
        raise ValueError('STEP dell’assieme incompleto')
    Gui.activeDocument().activeView().viewAxonometric()
    Gui.activeDocument().activeView().fitAll()
    doc.saveAs(str(directory / 'assieme.FCStd'))

    reusable = Part.makeCompound([shape for _, shape, _ in pot.parti()])
    reusable.exportStep(str(directory / 'PDB181-E420F-104B.step'))
    produzione = runpy.run_path(str(HERE.parent / 'produzione.py'))
    locale = directory / 'produzione'
    produzione['pubblica'](args.cartella_produzione, 'Velocita_Simulata', [
        (nome, 1, 'Stampa 3D', 'Verifica montaggio e cablaggio', locale / (nome + '.step'), locale / (nome + '.stl'))
        for nome in ('base', 'coperchio', 'manopola')])


if __name__ == '__main__':
    main()
