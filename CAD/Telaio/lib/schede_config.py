"""Coordinate PCB e montaggio tramite fori. Nessuna dipendenza da FreeCAD."""
import json
import math
import re
from pathlib import Path


def leggi_pcb(file):
    # Piccolo lettore S-expression: conserva solo i dati utili al montaggio.
    tokens = iter(re.findall(r'\(|\)|"(?:\\.|[^"\\])*"|[^\s()]+', Path(file).read_text()))

    def gruppo():
        risultato = []
        for t in tokens:
            if t == ')':
                return risultato
            risultato.append(gruppo() if t == '(' else json.loads(t) if t.startswith('"') else t)
        raise ValueError('File KiCad incompleto: '+str(file))

    if next(tokens, None) != '(':
        raise ValueError('File KiCad non valido: '+str(file))
    root = gruppo()
    if root[0] != 'kicad_pcb' or next(tokens, None) is not None:
        raise ValueError('Atteso un PCB KiCad: '+str(file))

    def campo(nodo, nome):
        return next((x[1:] for x in nodo if isinstance(x, list) and x and x[0] == nome), [])

    fori, connettori = {}, {}
    for fp in root:
        if not isinstance(fp, list) or not fp or fp[0] != 'footprint':
            continue
        props = {x[1]: x[2] for x in fp if isinstance(x, list) and x and x[0] == 'property'}
        ref = props.get('Reference', '')
        at = campo(fp, 'at')
        if len(at) < 2:
            raise ValueError('Footprint senza posizione: '+ref)
        x, y = map(float, at[:2])
        angolo = float(at[2]) if len(at) > 2 else 0.0
        if str(fp[1]).startswith('MountingHole:'):
            pads = [p for p in fp if isinstance(p, list) and p and p[0] == 'pad']
            if len(pads) != 1:
                raise ValueError('Mounting hole non supportato: '+ref)
            pad = pads[0]
            drill = campo(pad, 'drill')
            offset = campo(pad, 'at')
            if pad[2] != 'np_thru_hole' or len(drill) != 1 or not offset or any(abs(float(v)) > 1e-8 for v in offset[:2]):
                raise ValueError('Serve un foro circolare NPTH centrato nel footprint: '+ref)
            fori[ref] = dict(x=x, y=y, diametro=float(drill[0]))
        if re.fullmatch(r'J\d+', ref):
            connettori[ref] = dict(x=x, y=y, rotazione=angolo,
                                    lato=campo(fp, 'layer')[0], valore=props.get('Value', ''))
            connettori[ref]['pin']=[dict(numero=p[1],xy=list(map(float,campo(p,'at')[:2])))
                for p in fp if isinstance(p,list) and p and p[0]=='pad' and str(p[1]).isdigit()]
            connettori[ref]['impronta']=fp[1]
            if props.get('Value','').startswith('SBH11-'):
                modelli=[m for m in fp if isinstance(m,list) and m and m[0]=='model']
                if len(modelli)!=1: raise ValueError('Atteso un modello 3D per '+ref)
                modello=modelli[0]
                # I blocchi offset/scale/rotate contengono direttamente (xyz ...).
                def vettore(nome):
                    blocco=campo(modello,nome)
                    return list(map(float,blocco[0][1:])) if blocco else []
                connettori[ref]['modello']=dict(file=modello[1],offset=vettore('offset'),
                                               rotazione=vettore('rotate'),scala=vettore('scale'))

    if not fori:
        raise ValueError('Nessun mounting hole nel PCB: '+str(file))
    return dict(fori=fori, connettori=connettori)


def ruota_xyz(punto, gradi):
    """Rotazione Rz*Ry*Rx, coerente con FreeCAD Rotation(rz, ry, rx)."""
    x, y, z = punto
    rx, ry, rz = map(math.radians, gradi)
    y, z = math.cos(rx)*y-math.sin(rx)*z, math.sin(rx)*y+math.cos(rx)*z
    x, z = math.cos(ry)*x+math.sin(ry)*z, -math.sin(ry)*x+math.cos(ry)*z
    return (math.cos(rz)*x-math.sin(rz)*y, math.sin(rz)*x+math.cos(rz)*y, z)


def monta(scheda, dati_pcb, telaio, origine_step):
    """Calcola una posa rigida XY + Z; tutti i fissaggi devono coincidere esattamente."""
    if 'posa_libera' in scheda:
        if scheda.get('fissaggi'):
            raise ValueError('Scegliere posa_libera oppure fissaggi: '+scheda['nome'])
        p = scheda['posa_libera']
        gx, gy = p['griglia']
        quota, gradi = p['quota_inferiore'], p['rotazione']
        if (len(gradi) != 3 or len(origine_step) != 2
                or not all(math.isfinite(x) for x in (gx, gy, quota, *gradi, *origine_step))):
            raise ValueError('Posa libera non valida: '+scheda['nome'])
        foro = dati_pcb['fori'][p['foro_pcb']]
        x, y = foro['x']-origine_step[0], origine_step[1]-foro['y']
        x, y, z = ruota_xyz((x, y, 0), gradi)
        return dict(traslazione=(gx*telaio['passo']-x, gy*telaio['passo']*telaio.get('segno_y', 1)-y, quota-z),
                    rotazione=gradi[2], rotazione_xyz=gradi, fissaggi=[])
    h, gradi = scheda['altezza_distanziale'], scheda['rotazione']
    if len(origine_step) != 2 or not all(math.isfinite(v) for v in (h, gradi, *origine_step)) or h < 0:
        raise ValueError('Altezza, rotazione o origine STEP non valide: '+scheda['nome'])
    if not scheda['fissaggi']:
        raise ValueError('Specificare almeno un foro di riferimento per '+scheda['nome'])
    pezzi = {p['nome']: p for p in telaio['pezzi']}
    co, si = math.cos(math.radians(gradi)), math.sin(math.radians(gradi))

    def ruota(x, y):
        return co*x-si*y, si*x+co*y

    traslazione = None
    fissaggi = []
    usati_pcb, usati_telaio = set(), set()
    for f in scheda['fissaggi']:
        ref, nome, n = f['foro_pcb'], f['pezzo_telaio'], f['foro_telaio']
        if ref in usati_pcb or (nome, n) in usati_telaio:
            raise ValueError('Fissaggio duplicato: '+scheda['nome']+'/'+ref)
        usati_pcb.add(ref)
        usati_telaio.add((nome, n))
        pcb, p = dati_pcb['fori'][ref], pezzi[nome]
        if type(n) is not int or not 1 <= n <= p['numero_fori']:
            raise ValueError('Numero foro telaio non valido: '+nome)
        a = math.radians(p['angolo'])
        x = p['origine'][0]+(n-1)*telaio['passo']*math.cos(a)
        y = p['origine'][1]+(n-1)*telaio['passo']*math.sin(a)
        z = telaio['base_z']+(p['livello']+1)*telaio['spessore']
        # KiCad usa Y verso il basso; lo STEP usa Y verso l'alto e PCB inferiore Z=0.
        rx, ry = ruota(pcb['x']-origine_step[0], origine_step[1]-pcb['y'])
        t = (x-rx, y-ry, z+h)
        if traslazione is None:
            traslazione = t
        elif math.dist(traslazione, t) > 1e-5:
            raise ValueError('Fissaggio incompatibile: %s/%s su %s foro %d; scarto %.3f mm. Nessuna correzione automatica.' %
                             (scheda['nome'], ref, nome, n, math.dist(traslazione, t)))
        fissaggi.append(dict(foro_pcb=ref, centro=[x, y], z_appoggio=z, altezza=h))
    return dict(traslazione=traslazione, rotazione=gradi, fissaggi=fissaggi)
