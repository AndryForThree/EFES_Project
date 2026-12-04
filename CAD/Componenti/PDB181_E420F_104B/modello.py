"""Montaggio Bourns PDB181-E420F-104B, quote in mm.

Origine sulla faccia del potenziometro che appoggia al pannello.
Albero verso +Z, linguette posteriori verso -Z, fila verso -Y.
https://www.bourns.com/docs/product-datasheets/pdb18.pdf
"""

import FreeCAD as App
import Part
from math import cos, pi, sin, sqrt

V = App.Vector
DIAMETRO_BOCCOLA = 7.0
LUNGHEZZA_BOCCOLA = 6.5
DIAMETRO_ALBERO = 6.0
LUNGHEZZA_ALBERO = 20.0
LUNGHEZZA_PIATTO = 12.0
QUOTA_PIATTO = 1.5  # Ø6 e spessore residuo 4,5 mm
PROFONDITA_CORPO = 9.5
PROFONDITA_TERMINALI = 12.5
CENTRI_TERMINALI = (-5.0, 0.0, 5.0)
Y_TERMINALI = -8.4
METALLO = (0.72, 0.75, 0.79)


def anello(diametro, foro, altezza, z):
    origine = V(0, 0, z)
    return Part.makeCylinder(diametro / 2, altezza, origine).cut(
        Part.makeCylinder(foro / 2, altezza, origine))


def esagono(chiave, altezza, z):
    raggio = chiave / sqrt(3)
    punti = [V(raggio * cos(i * pi / 3), raggio * sin(i * pi / 3), z)
             for i in range(6)]
    return Part.Face(Part.makePolygon(punti + punti[:1])).extrude(V(0, 0, altezza))


def albero(gioco=0.0, fondo=LUNGHEZZA_BOCCOLA, punta=LUNGHEZZA_ALBERO):
    """Profilo D nominale o maggiorato per la sede della manopola."""
    raggio = DIAMETRO_ALBERO / 2 + gioco
    inizio_piatto = max(fondo, LUNGHEZZA_ALBERO - LUNGHEZZA_PIATTO)
    forma = Part.makeCylinder(raggio, punta - fondo, V(0, 0, fondo))
    taglio = Part.makeBox(8, 4, punta - inizio_piatto + 0.1,
                          V(-4, QUOTA_PIATTO + gioco, inizio_piatto))
    return forma.cut(taglio)


def parti():
    # L'involucro e il fondello mostrano i materiali separati. Dettagli delle
    # stampate, ribattini e filetti interni sono geometrie rappresentative.
    guscio = Part.makeCylinder(8.25, 8.5, V(0, 0, -8.5))
    bordo = Part.makeCylinder(8.5, 0.65, V(0, 0, -8.5))
    guscio = guscio.fuse(bordo).removeSplitter()
    fondello = Part.makeCylinder(8.2, 1, V(0, 0, -PROFONDITA_CORPO))
    linguetta_fondello = Part.makeBox(13.8, 2.4, 1, V(-6.9, -9.5, -PROFONDITA_CORPO))
    fondello = fondello.fuse(linguetta_fondello).removeSplitter()
    pezzi = [
        ('Corpo', guscio, METALLO),
        ('Fondello', fondello, (0.31, 0.21, 0.13)),
        ('Boccola_M7', anello(DIAMETRO_BOCCOLA, 6.05, LUNGHEZZA_BOCCOLA, 0), METALLO),
        ('Albero_D', albero(), (0.81, 0.83, 0.85)),
    ]
    for numero, x in enumerate(CENTRI_TERMINALI, 1):
        piastra = Part.makeBox(2.8, 1.2, 0.55, V(x - 1.4, Y_TERMINALI - 0.6, -10.05))
        lamella = Part.makeBox(2.8, 0.5, 2.45, V(x - 1.4, Y_TERMINALI - 0.25, -12.5))
        occhiello = Part.makeCylinder(0.55, 1.4, V(x, Y_TERMINALI - 0.7, -11.35), V(0, 1, 0))
        pezzi.append((f'Terminale_{numero}', piastra.fuse(lamella).cut(occhiello).removeSplitter(),
                      (0.79, 0.59, 0.27)))
    return pezzi
