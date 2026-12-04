"""Percorso dedicato dei tre conduttori fra J11 e il Bourns PDB181."""

import importlib.util
import math
import FreeCAD as App
import Part

V = App.Vector


def genera(doc, mating, connettore, config):
    spec = importlib.util.spec_from_file_location(
        'scatola_velocita', mating.ROOT.parent / 'Velocita_Simulata/generate.py')
    scatola = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(scatola)
    posa = mating.posa_accessorio(doc, 'Velocita_simulata')
    uscita = posa.multVec(V(0, -scatola.WIDTH / 2, scatola.CABLE_Z))
    pin = connettore['pin_velocita']
    centro_pin = sum((p for _, p, _, _ in pin), V()) * (1 / len(pin))
    direzione = connettore['direzione']
    imbocco = centro_pin + direzione * 6 + V(0, 12, 0)
    # Passa all'esterno del telaio, poi fra la calza motore e il bordo RoadSide.
    ingresso = uscita + V(14, 0, 15)
    punti = [(ingresso.x, ingresso.y), (205, uscita.y), (205, -119),
             (imbocco.x, -119), (imbocco.x, imbocco.y)]
    segmenti = mating.modulo('percorso_calza').raccorda(punti, 8)
    campioni = []
    for tipo, *punti_segmento in segmenti:
        punti_3d = [V(x, y, ingresso.z) for x, y in punti_segmento]
        if tipo == 'linea':
            edge = Part.makeLine(*punti_3d)
            passi = 1
        else:
            edge = Part.Arc(*punti_3d).toShape()
            passi = math.ceil(edge.Length / 2)
        for i in range(1 if campioni else 0, passi + 1):
            t = edge.getParameterByLength(edge.Length * i / passi)
            campioni.append((edge.valueAt(t), edge.tangentAt(t)))

    diametro = config['diametro_cavetto']
    raggio = 2.15
    guaina = mating.tubo_anelli(campioni, [raggio] * len(campioni))
    salita = mating.tubo_bezier([uscita, uscita + V(6, 0, 0),
                                  ingresso - V(5, 0, 0), ingresso], raggio)
    fine = campioni[-1][0]
    asse_fili = posa.Rotation.multVec(V(1, 0, 0))
    fuori = posa.Rotation.multVec(V(0, -1, 0))
    interni = []
    for i, t in enumerate(scatola.pot.CENTRI_TERMINALI):
        p = posa.multVec(V(t, scatola.pot.Y_TERMINALI - 0.5, scatola.POT_Z - 11.35))
        bordo = uscita + asse_fili * ((i - 1) * diametro)
        q = bordo - fuori * (scatola.WALL + 0.7)
        interni.append(mating.tubo_bezier([p, p + fuori, q - fuori, q], diametro / 2))
        interni.append(Part.makeCylinder(diametro / 2, (bordo - q).Length, q, fuori))
    risultato = [('Cavo_Velocita_Simulata', Part.makeCompound([salita, guaina, *interni]), (.31, .33, .36))]
    terminali = enumerate(zip(pin, (
        (.08, .08, .09), (.54, .24, .69), (.69, .04, .03),
    )), 1)
    # I tre fili seguono l'ordine trasversale dei contatti durante la curva.
    terminali = sorted(terminali, key=lambda terminale: terminale[1][0][1].y)
    controlli = ((9, 7), (8, 5), (6, 4))
    for posizione, ((i, ((_, p, _, _), colore)), (uscente, entrante)) in enumerate(zip(terminali, controlli)):
        q = fine + V((posizione - 1) * (diametro + 0.05), 0, 0)
        filo = mating.tubo_bezier([q, q + V(0, -uscente, 0), p + direzione * entrante, p], diametro / 2)
        risultato.append((f'Velocita_J11_Terminale_{i}', filo, colore))
    return risultato
