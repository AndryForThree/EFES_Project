"""Generatore unico del gruppo motore, condiviso da studio e telaio."""
from pathlib import Path
from types import SimpleNamespace
import importlib.util
import math
import FreeCAD as App
import Part


def importa(nome, percorso):
    spec = importlib.util.spec_from_file_location(nome, percorso)
    modulo = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(modulo)
    return modulo


def parametri(**opzioni):
    origine_angolari_x = opzioni.get('origine_angolari_x', -50.0)
    raggio_manovella = opzioni.get('raggio_manovella', 60.0)
    fase_manovella = opzioni.get('fase_manovella', 180.0)
    spostamento_slitta = opzioni.get('spostamento_slitta', 0.0)
    passaggi_fascette = opzioni.get('passaggi_fascette', True)
    larghezza_fascetta = opzioni.get('larghezza_fascetta', 2.5)
    spessore_fascetta = opzioni.get('spessore_fascetta', 1.0)
    diametro_conica = opzioni.get('diametro_conica', 20.0)
    altezza_dentatura = opzioni.get('altezza_dentatura', 5.0)
    altezza_mozzo = opzioni.get('altezza_mozzo', 10.0)
    diametro_mozzo = opzioni.get('diametro_mozzo', 10.0)
    offset_conica_orizzontale = opzioni.get('offset_conica_orizzontale', 10.0)
    offset_conica_verticale = opzioni.get('offset_conica_verticale', 10.0)
    regolazione_conica_verticale = opzioni.get('regolazione_conica_verticale', 0.0)
    spessore_cuscinetto = opzioni.get('spessore_cuscinetto', 5.0)
    gioco_assiale_sede = opzioni.get('gioco_assiale_sede', 0.2)
    quota_cuscinetto_inferiore = opzioni.get('quota_cuscinetto_inferiore', 1.5)
    altezza_collari = opzioni.get('altezza_collari', 8.0)
    diametro_collari = opzioni.get('diametro_collari', 11.0)
    cima_collare = quota_cuscinetto_inferiore + spessore_cuscinetto + gioco_assiale_sede + 2 + 0.5 + altezza_collari
    rialzo_base_motore = max(0, math.ceil(cima_collare + 2 + diametro_conica / 2 - 23.7))
    quota_cuscinetto_superiore = math.ceil(23.7 + rialzo_base_motore + offset_conica_verticale + regolazione_conica_verticale + altezza_mozzo + 1)
    altezza_mozzo_disco = opzioni.get('altezza_mozzo_disco', 10.0)
    luce_ruota_supporto = opzioni.get('luce_ruota_supporto', 6.0)
    quota_disco = quota_cuscinetto_superiore + spessore_cuscinetto + gioco_assiale_sede / 2 + 2 + luce_ruota_supporto + 1
    lunghezza_pattini = opzioni.get('lunghezza_pattini', 80.0)
    colonne_x = (-(lunghezza_pattini - 20) / 2, (lunghezza_pattini - 20) / 2)
    viti_pattini_x = opzioni.get('viti_pattini_x', (-30.0, -10.0, 10.0, 30.0))
    fronte_motore = lunghezza_pattini / 2 + 20.0
    colonne_y = opzioni.get('colonne_y', (-30.0, 30.0))
    lato_colonne_corte = opzioni.get('lato_colonne_corte', 1)
    rialzo_partenza_diagonali = opzioni.get('rialzo_partenza_diagonali', 15.0)
    appoggi_pot_oltre_centro = opzioni.get('appoggi_pot_oltre_centro', 12.0)
    diametro_colonne = opzioni.get('diametro_colonne', 10.0)
    if max(colonne_x) + 10 > fronte_motore - 19:
        raise ValueError('Il pattino entra nella basetta motore: riposizionare colonne o motore.')
    lunghezza_giunto_4_6 = opzioni.get('lunghezza_giunto_4_6', 25.0)
    diametro_giunto_4_6 = opzioni.get('diametro_giunto_4_6', 20.0)
    quota_giunto_4_6 = quota_disco + altezza_mozzo_disco + 1.0
    diametro_corpo_potenziometro = opzioni.get('diametro_corpo_potenziometro', 24.0)
    altezza_corpo_potenziometro = opzioni.get('altezza_corpo_potenziometro', 12.0)
    diametro_filetto_potenziometro = opzioni.get('diametro_filetto_potenziometro', 9.0)
    lunghezza_albero_potenziometro = opzioni.get('lunghezza_albero_potenziometro', 15.0)
    diametro_cuscinetto = opzioni.get('diametro_cuscinetto', 13.0)
    gioco_sede_diametrale = opzioni.get('gioco_sede_diametrale', 0.1)
    diametro_apertura_spallamenti = opzioni.get('diametro_apertura_spallamenti', 11.4)
    mostra_ferramenta_motore = opzioni.get('mostra_ferramenta_motore', True)
    trasparenza_supporti = opzioni.get('trasparenza_supporti', 55)
    raggio_raccordo_anelli = opzioni.get('raggio_raccordo_anelli', 1.8)
    raggio_raccordo_colonne = opzioni.get('raggio_raccordo_colonne', 1.3)
    raggio_bordi_esterni = opzioni.get('raggio_bordi_esterni', 0.4)
    if not 4 < diametro_mozzo < diametro_conica:
        raise ValueError('Coniche: il mozzo deve superare il foro D4 ed essere minore della dentatura.')
    if quota_cuscinetto_superiore - quota_cuscinetto_inferiore < 25:
        raise ValueError('Lasciare almeno 25 mm fra i cuscinetti.')
    if abs(regolazione_conica_verticale) > 5:
        raise ValueError('Per questo studio la regolazione verticale e limitata a +/-5 mm.')
    sconosciute = set(opzioni)-{'lunghezza_albero_potenziometro', 'altezza_mozzo_disco', 'altezza_corpo_potenziometro', 'diametro_cuscinetto', 'offset_conica_verticale', 'trasparenza_supporti', 'lunghezza_pattini', 'altezza_collari', 'mostra_ferramenta_motore', 'luce_ruota_supporto', 'fase_manovella', 'appoggi_pot_oltre_centro', 'regolazione_conica_verticale', 'altezza_dentatura', 'diametro_colonne', 'diametro_corpo_potenziometro', 'colonne_y', 'spessore_fascetta', 'raggio_raccordo_colonne', 'offset_conica_orizzontale', 'diametro_mozzo', 'raggio_bordi_esterni', 'diametro_conica', 'diametro_giunto_4_6', 'altezza_mozzo', 'origine_angolari_x', 'gioco_assiale_sede', 'diametro_filetto_potenziometro', 'lunghezza_giunto_4_6', 'spostamento_slitta', 'lato_colonne_corte', 'diametro_apertura_spallamenti', 'diametro_collari', 'larghezza_fascetta', 'viti_pattini_x', 'raggio_raccordo_anelli', 'spessore_cuscinetto', 'rialzo_partenza_diagonali', 'quota_cuscinetto_inferiore', 'raggio_manovella', 'passaggi_fascette', 'gioco_sede_diametrale'}
    if sconosciute:
        raise ValueError('Parametri gruppo motore sconosciuti: '+', '.join(sorted(sconosciute)))
    return {
        'origine_angolari_x': origine_angolari_x,
        'raggio_manovella': raggio_manovella,
        'fase_manovella': fase_manovella,
        'spostamento_slitta': spostamento_slitta,
        'passaggi_fascette': passaggi_fascette,
        'larghezza_fascetta': larghezza_fascetta,
        'spessore_fascetta': spessore_fascetta,
        'diametro_conica': diametro_conica,
        'altezza_dentatura': altezza_dentatura,
        'altezza_mozzo': altezza_mozzo,
        'diametro_mozzo': diametro_mozzo,
        'offset_conica_orizzontale': offset_conica_orizzontale,
        'offset_conica_verticale': offset_conica_verticale,
        'regolazione_conica_verticale': regolazione_conica_verticale,
        'spessore_cuscinetto': spessore_cuscinetto,
        'gioco_assiale_sede': gioco_assiale_sede,
        'quota_cuscinetto_inferiore': quota_cuscinetto_inferiore,
        'altezza_collari': altezza_collari,
        'diametro_collari': diametro_collari,
        'cima_collare': cima_collare,
        'rialzo_base_motore': rialzo_base_motore,
        'quota_cuscinetto_superiore': quota_cuscinetto_superiore,
        'altezza_mozzo_disco': altezza_mozzo_disco,
        'luce_ruota_supporto': luce_ruota_supporto,
        'quota_disco': quota_disco,
        'lunghezza_pattini': lunghezza_pattini,
        'colonne_x': colonne_x,
        'viti_pattini_x': viti_pattini_x,
        'fronte_motore': fronte_motore,
        'colonne_y': colonne_y,
        'lato_colonne_corte': lato_colonne_corte,
        'rialzo_partenza_diagonali': rialzo_partenza_diagonali,
        'appoggi_pot_oltre_centro': appoggi_pot_oltre_centro,
        'diametro_colonne': diametro_colonne,
        'lunghezza_giunto_4_6': lunghezza_giunto_4_6,
        'diametro_giunto_4_6': diametro_giunto_4_6,
        'quota_giunto_4_6': quota_giunto_4_6,
        'diametro_corpo_potenziometro': diametro_corpo_potenziometro,
        'altezza_corpo_potenziometro': altezza_corpo_potenziometro,
        'diametro_filetto_potenziometro': diametro_filetto_potenziometro,
        'lunghezza_albero_potenziometro': lunghezza_albero_potenziometro,
        'diametro_cuscinetto': diametro_cuscinetto,
        'gioco_sede_diametrale': gioco_sede_diametrale,
        'diametro_apertura_spallamenti': diametro_apertura_spallamenti,
        'mostra_ferramenta_motore': mostra_ferramenta_motore,
        'trasparenza_supporti': trasparenza_supporti,
        'raggio_raccordo_anelli': raggio_raccordo_anelli,
        'raggio_raccordo_colonne': raggio_raccordo_colonne,
        'raggio_bordi_esterni': raggio_bordi_esterni}


def genera(doc, **opzioni):
    p = SimpleNamespace(**parametri(**opzioni))
    cartella = Path(__file__).resolve().parent
    slitta = importa('slitta_gruppo', cartella.parent/'Supporto_Motore/motore_slitta.py')
    pezzi = importa('pezzi_gruppo', cartella.parent/'Telaio/lib/libreria_pezzi.py')
    V = App.Vector
    oggetti = []
    def aggiungi(nome, forma, colore, trasparenza=0):
        if not forma.isValid() or not forma.Solids:
            raise ValueError('Forma non valida: '+nome)
        o = doc.addObject('Part::Feature', nome)
        o.Shape = forma
        o.addProperty('App::PropertyString','NomeComponente').NomeComponente = nome
        o.ViewObject.ShapeColor = colore
        o.ViewObject.Transparency = trasparenza
        oggetti.append(o)
        return o
    motore = slitta.genera(doc, dict(mostra_piastra=False, mostra_ferramenta=p.mostra_ferramenta_motore, spostamento_slitta=p.spostamento_slitta, rialzo_base=p.rialzo_base_motore, spessore_supporto_inferiore=2.0, passaggi_fascette=p.passaggi_fascette, larghezza_fascetta=p.larghezza_fascetta, spessore_fascetta=p.spessore_fascetta))
    for o in motore['oggetti']:
        o.Placement.Base = o.Placement.Base + V(p.fronte_motore, 0, 0)
        oggetti.append(o)
    z_motore = motore['quota_asse']
    fine_mozzo_conica = z_motore + p.offset_conica_verticale + p.regolazione_conica_verticale + p.altezza_mozzo
    if fine_mozzo_conica + 1 > p.quota_cuscinetto_superiore:
        raise ValueError('Mozzo conica troppo alto: abbassarlo o alzare il cuscinetto superiore.')
    for i, x in enumerate((-50, 40)):
        forma, _, colore = pezzi.piastra_forata(dict(colonne=9, righe=5), 10)
        forma.translate(V(x, -20, -1))
        if i == 0:
            forma = forma.cut(Part.makeCylinder(3.3, 1.2, V(0, 0, -1.1)))
        aggiungi('Piastra_9x5_%d' % (i + 1), forma, colore)
    for lato in (-1, 1):
        forma, _, colore = pezzi.longherone_angolare(dict(numero_fori=20, lato=lato, parete_esterna=True), 10)
        forma.translate(V(p.origine_angolari_x, lato * 20, -2))
        aggiungi('Angolare_%s' % ('SX' if lato < 0 else 'DX'), forma, colore)
    
    def conica(nome, origine, asse):
        r = p.diametro_conica / 2
        forma = Part.makeCone(r, r * 0.5, p.altezza_dentatura)
        for i in range(22):
            cava = Part.makeBox(r, 0.65, p.altezza_dentatura + 0.2, V(r * 0.65, -0.325, -0.1))
            cava.rotate(V(), V(0, 0, 1), i * 360 / 22)
            forma = forma.cut(cava)
        forma = forma.fuse(Part.makeCylinder(p.diametro_mozzo / 2, p.altezza_mozzo, V(0, 0, -p.altezza_mozzo)))
        forma = forma.cut(Part.makeCylinder(2, p.altezza_mozzo + p.altezza_dentatura + 0.2, V(0, 0, -p.altezza_mozzo - 0.1)))
        forma = forma.cut(Part.makeCylinder(2, p.diametro_mozzo / 2 + 1, V(0, 0, -p.altezza_mozzo / 2), V(0, -1, 0)))
        forma.Placement = App.Placement(V(*origine), App.Rotation(V(0, 0, 1), V(*asse)))
        aggiungi(nome, forma, (0.055, 0.055, 0.06))
    conica('Conica_Verticale_Stimata', (0, 0, z_motore + p.offset_conica_verticale + p.regolazione_conica_verticale), (0, 0, -1))
    conica('Conica_Orizzontale_Stimata', (p.offset_conica_orizzontale + p.spostamento_slitta, 0, z_motore), (-1, 0, 0))
    giunto, _, colore = pezzi.giunto_assi(dict(lunghezza=20, diametro=10), 10)
    giunto.Placement = App.Placement(V(p.fronte_motore - 20 + p.spostamento_slitta, 0, z_motore), App.Rotation(V(0, 0, 1), V(1, 0, 0)))
    aggiungi('Giunto_Stimato', giunto, colore)
    inizio_alberino = p.offset_conica_orizzontale - p.altezza_dentatura
    fine_alberino = p.fronte_motore - 11.5 - 1.0
    lunghezza_alberino = fine_alberino - inizio_alberino
    if lunghezza_alberino <= 0:
        raise ValueError('Non c e spazio per l alberino tra conica e motore.')
    aggiungi('Asse_Orizzontale_4mm', Part.makeCylinder(2, lunghezza_alberino, V(inizio_alberino + p.spostamento_slitta, 0, z_motore), V(1, 0, 0)), (0.72, 0.74, 0.77))
    castelletto = importa('castelletto_gruppo', cartella / 'castelletto.py')
    dati_torre = castelletto.genera(doc, pezzi, aggiungi, dict(quota_inferiore=p.quota_cuscinetto_inferiore, raggio_manovella=p.raggio_manovella, fase_manovella=p.fase_manovella, altezza_collari=p.altezza_collari, diametro_collari=p.diametro_collari, quota_superiore=p.quota_cuscinetto_superiore, diametro_cuscinetto=p.diametro_cuscinetto, spessore_cuscinetto=p.spessore_cuscinetto, gioco_sede=p.gioco_sede_diametrale, gioco_assiale_sede=p.gioco_assiale_sede, raccordo_anelli=p.raggio_raccordo_anelli, raccordo_colonne=p.raggio_raccordo_colonne, raccordo_bordi=p.raggio_bordi_esterni, apertura_spallamenti=p.diametro_apertura_spallamenti, quota_disco=p.quota_disco, altezza_mozzo_disco=p.altezza_mozzo_disco, colonne_x=p.colonne_x, colonne_y=p.colonne_y, diametro_colonne=p.diametro_colonne, lato_colonne_corte=p.lato_colonne_corte, rialzo_partenza_diagonali=p.rialzo_partenza_diagonali, appoggi_pot_oltre_centro=p.appoggi_pot_oltre_centro, viti_pattini_x=p.viti_pattini_x, quota_giunto=p.quota_giunto_4_6, lunghezza_giunto=p.lunghezza_giunto_4_6, diametro_giunto=p.diametro_giunto_4_6, diametro_pot=p.diametro_corpo_potenziometro, altezza_pot=p.altezza_corpo_potenziometro, filetto_pot=p.diametro_filetto_potenziometro, albero_pot=p.lunghezza_albero_potenziometro, trasparenza=p.trasparenza_supporti))
    return dict(oggetti=oggetti, motore=motore, dati_torre=dati_torre, parametri=vars(p), lunghezza_alberino=lunghezza_alberino)
