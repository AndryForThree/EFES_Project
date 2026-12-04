"""Lavorazioni di telaio dal documento corrente."""

from pathlib import Path
import runpy

CARTELLA = Path(__file__).resolve().parents[1]
PRODUZIONE = runpy.run_path(str(CARTELLA.parent / 'produzione.py'))


def esporta(doc, destinazione):
    if destinazione is None:
        return
    lavorazioni = []
    abs_obj = doc.getObject('ABS_Principale_Prova')
    if abs_obj is not None:
        lavorazioni.append(('Lastra_ABS', abs_obj.Shape, 1, 'Foratura ABS',
                            'Foratura parziale: attacchi al telaio da definire'))
    for nome in ('Braccio_SX', 'Braccio_DX', 'Tirante', 'Biella_motore', 'Piattina_diametrale_mozzo'):
        obj = doc.getObject(nome)
        if obj is not None:
            lavorazioni.append((nome, obj.Shape, 1, 'Lavorazione piattina EiTech',
                                'Verificare quote e fissaggi reali'))
    distanziali = [o for o in doc.Objects if o.Name.startswith('Debug_Distanziale_')]
    PRODUZIONE['esporta_parti'](CARTELLA / 'output' / 'produzione', destinazione, 'Telaio',
        [(o.Name,o.Shape,1) for o in distanziali], lavorazioni=lavorazioni)
