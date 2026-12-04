"""Distinta della ferramenta di montaggio per un dimostratore EFES."""

from collections import Counter
from pathlib import Path
import re
import runpy

ROOT = Path(__file__).resolve().parent
SCRIVI = runpy.run_path(str(ROOT / 'produzione.py'))['scrivi_csv']
RONDELLA = 'Rondella piana M3 Ø7 × 0,5 mm'
DADO = 'Dado M3 esagonale h 2,4 mm'
NYLOC = 'Dado M3 autobloccante DIN985'
TESTA_BASSA = 'Vite M3×30 a croce testa bassa Ø5,4 × 1,95 mm'


def materiale_fissaggio(nome, dado, vite='ISO4762'):
    misura = re.search(r'M(2_5|25|3)x(\d+)', nome)
    if misura:
        if misura[1] == '2_5':
            return f'Vite M2,5×{misura[2]} testa Ø4,5 × 2,5 mm'
        m = '3' if misura[1] == '3' else '2,5'
        return f'Vite M{m}×{misura[2]} {vite}'
    if 'Rondella' in nome:
        return 'Rondella piana M2,5' if 'M2_5' in nome else RONDELLA
    if re.search(r'(^|_)Dado(_|$)', nome):
        return dado
    return None


def genera(radice, documenti):
    righe = []

    def aggiungi(modulo, voce, q, nota=''):
        if q:
            righe.append(dict(Modulo=modulo, Categoria='Minuteria', Voce=voce, Quantita=q, Nota=nota))

    def fissaggi(modulo, oggetti, dado, escludi=()):
        contati = Counter(materiale_fissaggio(o.Name, dado) or materiale_fissaggio(o.Label, dado)
                          for o in oggetti if not o.Name.startswith(escludi))
        contati.pop(None, None)
        for voce, q in sorted(contati.items()):
            aggiungi(modulo, voce, q)

    volante = documenti['Volante']
    for voce in volante.getObject('Ferramenta_M3').Distinta:
        q, descrizione = voce.split(' ', 1)
        if 'viti' in descrizione:
            misura = re.search(r'M3x(\d+)', descrizione)[1]
            descrizione = f'Vite M3×{misura} ISO4762'
        elif 'dadi' in descrizione:
            descrizione = NYLOC
        else:
            descrizione = RONDELLA
        aggiungi('Volante', descrizione, int(q))
    finecorsa = volante.getObject('Finecorsa_Regolabili')
    if finecorsa is not None:
        montate = sum(o.Name.startswith('Finecorsa_Battuta_') for o in volante.Objects)
        aggiuntive = max(0, finecorsa.BattuteDaStampare - montate)
        nota = 'Ferramenta per montare entrambe le battute a corsa ridotta'
        aggiungi('Volante', f'Vite M3×{finecorsa.LunghezzaViteBattuta} ISO4762', aggiuntive, nota)
        aggiungi('Volante', NYLOC, aggiuntive, nota)
        aggiungi('Volante', RONDELLA, 2 * aggiuntive, nota)
        aggiungi('Volante', 'Perno liscio Ø3 mm', 1, 'Rimovibile, per lo zero meccanico')
    for nome, voce in (('Cuscinetto_624ZZ', 'Cuscinetto 624ZZ 4×13×5 mm'),
                       ('Albero_4mm', 'Albero Ø4 mm volante')):
        aggiungi('Volante', voce, sum(o.Name.startswith(nome) for o in volante.Objects),
                 'Taglio a misura dal CAD' if nome == 'Albero_4mm' else '')

    motore = documenti['Gruppo_Motore']
    fissaggi('Gruppo motore', motore.Objects, DADO,
             escludi=('Potenziometro_', 'Vite_Taglio_Collare', 'Grano_'))
    for prefisso, voce, nota in (
        ('Grano_Giunto_', 'Grani del giunto flessibile', 'Inclusi nel giunto, quantità modellata'),
        ('Vite_Taglio_Collare_', 'Grano M3×3 per collare', ''),
        ('Grano_Mozzo_Disco', 'Grano M3×4 per disco', ''),
        ('Spessore_Anello_Interno_', 'Spessore assiale tornito', 'Due quote, vedere STEP del gruppo'),
        ('Collare_', 'Collare asse Ø4 mm', 'Include i due collari assiali del castelletto'),
        ('Asse_Orizzontale_', 'Albero Ø4 mm orizzontale', 'Taglio a misura dal CAD'),
        ('Asse_Verticale_', 'Albero Ø4 mm verticale', 'Taglio a misura dal CAD'),
    ):
        aggiungi('Gruppo motore', voce, sum(o.Name.startswith(prefisso) for o in motore.Objects),
                 nota)
    aggiungi('Gruppo motore', 'Cuscinetto 624ZZ 4×13×5 mm',
             sum(o.Name.endswith('_624') for o in motore.Objects), 'Quote sedi da verificare')

    telaio = documenti['Telaio']
    fissaggi('Telaio e montaggio PCB', telaio.Objects, NYLOC,
             escludi=('Trasmissione_', 'Fissaggio_disco_', 'Grano_', 'Accessorio_'))
    if telaio.getObject('Interlock_Attacco_Telaio_0') is not None:
        aggiungi('Fissaggio interlock al telaio', 'Vite M3×12 ISO4762', 1)
        aggiungi('Fissaggio interlock al telaio', RONDELLA, 2)
        aggiungi('Fissaggio interlock al telaio', NYLOC, 1)
    for o in telaio.Objects:
        nome = o.Name
        if m := re.match(r'Distanziale_M2_5_FF_(\d+)_', nome):
            aggiungi('Montaggio PCB', f'Distanziale M2,5 F-F {m[1]} mm', 1)
        elif nome.startswith(('Spessore_', 'Interlock_Spessore_', 'Banana_Spessore_', 'Telaio_Distanziale_', 'Distanziale_giunto_')):
            misura = o.Shape.BoundBox.ZLength
            filettatura = 'M2,5' if nome.startswith('Spessore_') else 'M3'
            if nome.startswith('Distanziale_giunto_'):
                aggiungi('Telaio e montaggio PCB', f'Tubetto giunto T Ø6 foro Ø3,5 × {misura:.2f} mm',
                         1, 'Tagliare e sbavare da tubo di metallo')
            else:
                aggiungi('Telaio e montaggio PCB', f'Spessore {filettatura} h {misura:.2f} mm', 1,
                         'Rondella o spessore a misura')
    for prefisso, voce, nota in (
        ('Asse_ruota_', 'Asse ruota Ø4 mm', 'Lunghezza da misurare sul montaggio'),
        ('Perno_A_', 'Perno di sterzo', 'Ingombro CAD, supporto da chiudere'),
    ):
        aggiungi('Telaio', voce, sum(o.Name.startswith(prefisso) for o in telaio.Objects), nota)

    speaker = documenti['Speaker']
    fissaggi('Speaker', [o for o in speaker.Objects if getattr(o, 'ComponenteCommerciale', False)], NYLOC)

    for o in documenti['Barra_LED'].Objects:
        nome = o.Name
        if nome.startswith(('Vite_', 'Dado_', 'Rondella_')):
            voce = materiale_fissaggio(nome, 'Dado M2,5 ISO4032')
            if nome.startswith('Rondella_'):
                voce = 'Rondella piana M2,5 Ø6 × 0,5 mm'
            aggiungi('Barra LED', voce, 1)

    for modulo in ('Interlock', 'Velocità simulata'):
        aggiungi(modulo, TESTA_BASSA, 2)
        aggiungi(modulo, DADO, 2)
        aggiungi(modulo, RONDELLA, 2)
    if telaio.getObject('Accessorio_Interfaccia_debug') is not None:
        aggiungi('Debug', TESTA_BASSA, 1, 'Scatola al ponte EiTech')
        aggiungi('Debug', TESTA_BASSA.replace('×30', '×40'), 1, 'Scatola al punto di fissaggio diretto')
        aggiungi('Debug', DADO, 2)
        aggiungi('Debug', 'Vite M3×25 ISO4762', 1, 'Ancoraggio del ponte alla lastra ABS')
        aggiungi('Debug', NYLOC, 1, 'Ancoraggio del ponte alla lastra ABS')
        aggiungi('Debug', RONDELLA, 4)

    campi = ('Modulo', 'Categoria', 'Voce', 'Quantita', 'Nota')
    contati = Counter()
    for r in righe:
        contati[r['Modulo'], r['Categoria'], r['Voce'], r['Nota']] += r['Quantita']
    dettaglio = [dict(Modulo=m, Categoria=c, Voce=v, Quantita=q, Nota=n)
                 for (m, c, v, n), q in sorted(contati.items())]
    SCRIVI(radice / 'Distinta_Minuteria_per_modulo.csv', campi, dettaglio)
    totali = Counter()
    note = {}
    for r in righe:
        chiave = (r['Categoria'], r['Voce'])
        totali[chiave] += r['Quantita']
        if r['Nota']:
            note.setdefault(chiave, set()).add(r['Nota'])
    SCRIVI(radice / 'Distinta_Minuteria.csv', ('Categoria', 'Voce', 'Quantita', 'Note'),
           (dict(Categoria=c, Voce=v, Quantita=q, Note=' · '.join(sorted(note.get((c, v), ()))))
            for (c, v), q in sorted(totali.items())))
