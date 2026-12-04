"""Assiemi aggiuntivi: esterni per il lavoro, modelli completi per il render."""
import importlib.util
import sys
import hashlib
import json
import math
import re
from pathlib import Path
import FreeCAD as App
import FreeCADGui as Gui
import Part
import ImportGui
from PySide import QtWidgets

V = App.Vector


def colora_plastica(materiali, colore):
    """Cambia solo le superfici nere; i materiali della cache rimangono intatti."""
    risultato = []
    for materiale in materiali:
        if max(materiale.DiffuseColor[:3]) < .2:
            nuovo = App.Material()
            nuovo.DiffuseColor = tuple(colore)
            risultato.append(nuovo)
        else:
            risultato.append(materiale)
    return risultato


def selezione_univoca(oggetti, etichetta):
    trovati = [o for o in oggetti if etichetta in (o.Label, o.getLinkedObject(True).Label)]
    if len(trovati) != 1:
        raise ValueError('Parte esterna %r: attesa una corrispondenza, trovate %d.' % (etichetta, len(trovati)))
    return trovati[0]


def raccogli_esterni(documento, parti, sostituzioni=None):
    """Selezione esplicita: nessun riconoscimento per dimensioni o approssimazione a blocchi."""
    oggetti, originali = [], []
    for o in documento.Objects:
        if (not hasattr(o, 'Shape') or o.Shape.isNull()
                or not o.getLinkedObject(True).isDerivedFrom('Part::Feature') or not o.Shape.Faces):
            continue
        forma = o.Shape.copy()
        forma.Placement = o.getGlobalPlacement()
        oggetti.append(o)
        originali.append(forma)
    if not originali:
        raise ValueError('Assieme senza geometria: '+documento.Name)
    b = Part.makeCompound(originali).optimalBoundingBox(False)
    riferimento = [b.XMin, b.YMin, b.ZMin, b.XMax, b.YMax, b.ZMax]
    forme, materiali = [], []
    for p in parti:
        o = selezione_univoca(oggetti, p['etichetta'])
        forma = o.Shape.copy()
        forma.Placement = o.getGlobalPlacement()
        colori = list(o.getLinkedObject(True).ViewObject.ShapeAppearance)
        if sostituzioni is not None and p['etichetta'] in sostituzioni:
            forma = sostituzioni[p['etichetta']].copy()
            forma.Placement = o.getGlobalPlacement()
            colori = [colori[0]]
        if len(colori) == 1:
            colori *= len(forma.Faces)
        if len(colori) != len(forma.Faces):
            raise ValueError('Materiali incoerenti: '+p['etichetta'])
        if 'taglio_sopra' in p:
            ref = selezione_univoca(oggetti, p['taglio_sopra'])
            ref_shape = ref.Shape.copy()
            ref_shape.Placement = ref.getGlobalPlacement()
            z = ref_shape.optimalBoundingBox(False).ZMax
            bb = forma.optimalBoundingBox(False)
            if bb.ZMax <= z:
                raise ValueError('Parte senza volume sopra il riferimento: '+p['etichetta'])
            esterno = Part.makeBox(bb.XLength+2, bb.YLength+2, bb.ZMax-z+1,
                                  V(bb.XMin-1, bb.YMin-1, z))
            forma = forma.common(esterno).removeSplitter()
            if forma.isNull() or not forma.isValid() or not forma.Solids:
                raise ValueError('Taglio esterno non valido: '+p['etichetta'])
            colori = [colori[0]]*len(forma.Faces)
        forme.append(forma)
        materiali.extend(colori)
    risultato = Part.makeCompound(forme)
    App.Console.PrintMessage('Esterni %s: %d -> %d parti; %d -> %d facce.\n' %
        (documento.Label, len(originali), len(forme), sum(len(s.Faces) for s in originali), len(risultato.Faces)))
    return risultato, materiali, riferimento


def posa_su_griglia(c, riferimento, passo, origine_griglia, segno_y=1):
    """XY riferiti a un foro reale; Z al fondo dell'ingombro completo in entrambe le viste."""
    if len(riferimento) != 6:
        raise ValueError('Riferimento di posa non valido.')
    rx, ry, rz = c['rotazione']
    rot = App.Rotation(rz, ry, rx)
    angoli = [rot.multVec(V(x, y, z)) for x in (riferimento[0], riferimento[3])
              for y in (riferimento[1], riferimento[4]) for z in (riferimento[2], riferimento[5])]
    origine = rot.multVec(V(*origine_griglia))
    x, y = origine.x, origine.y
    z = min(v.z for v in angoli)
    return App.Placement(V(c['griglia'][0]*passo-x, c['griglia'][1]*passo*segno_y-y, c['quota']-z), rot)


def valida_config(config, cartella):
    if config['vista_componenti'] not in ('lavoro', 'render'):
        raise ValueError('vista_componenti deve essere lavoro oppure render.')
    nomi = set()
    for c in config['componenti']:
        if not re.fullmatch(r'[A-Za-z][A-Za-z0-9_]*', c['nome']) or c['nome'] in nomi:
            raise ValueError('Nome componente non valido o duplicato: '+c['nome'])
        nomi.add(c['nome'])
        if type(c['attivo']) is not bool:
            raise ValueError('attivo deve essere true oppure false: '+c['nome'])
        if 'colore_plastica' in c and (len(c['colore_plastica']) != 3
                or not all(math.isfinite(v) and 0 <= v <= 1 for v in c['colore_plastica'])):
            raise ValueError('Colore plastica RGB non valido: '+c['nome'])
        gx, gy = c['griglia']
        if (len(c['rotazione']) != 3
                or not all(math.isfinite(v) for v in (gx, gy, c['quota'], *c['rotazione']))):
            raise ValueError('Posa componente non valida: '+c['nome'])
        voce = config['libreria'][c['tipo']]
        if not (cartella/voce['generatore' if 'generatore' in voce else 'step']).is_file():
            raise ValueError('STEP componente mancante: '+c['nome'])
        origine = config['libreria'][c['tipo']].get('origine_griglia')
        if origine is None or len(origine) != 3 or not all(math.isfinite(v) for v in origine):
            raise ValueError('Definire origine_griglia sul foro di fissaggio: '+c['nome'])
        lavoro = config['libreria'][c['tipo']].get('lavoro')
        if lavoro is not None:
            if not (cartella/lavoro['sorgente']).is_file():
                raise ValueError('Sorgente vista lavoro mancante: '+c['nome'])
            if 'geometria' in lavoro:
                for campo in ('generatore','parametri'):
                    if not (cartella/lavoro['geometria'][campo]).is_file():
                        raise ValueError('Sorgente geometria lavoro mancante: '+c['nome']+'/'+campo)
            etichette = [p['etichetta'] for p in lavoro['parti']]
            if not etichette or len(set(etichette)) != len(etichette):
                raise ValueError('Selezione esterni vuota o duplicata: '+c['nome'])


def genera(doc, file_config, importatore, vista=None):
    editor = Gui.getMainWindow().findChild(QtWidgets.QDockWidget, 'EFES_Posizioni')
    if editor is not None and not editor.close():
        raise ValueError('Salvare o scartare le modifiche nel pannello posizioni prima di aggiornare gli accessori.')
    file_config = Path(file_config)
    config = json.loads(file_config.read_text())
    valida_config(config, file_config.parent.parent)
    vista = config['vista_componenti'] if vista is None else vista
    if vista not in ('lavoro', 'render'):
        raise ValueError('Vista componenti non valida.')
    meta = doc.getObject('Dati_Sterzo')
    if meta is None:
        raise ValueError('Eseguire prima Telaio.FCMacro.')
    telaio = json.loads(meta.DatiJSON)['telaio']
    passo = telaio['passo']
    pronti = []
    for c in config['componenti']:
        if not c['attivo']:
            continue
        voce = config['libreria'][c['tipo']]
        lavoro = voce.get('lavoro') if vista == 'lavoro' else None
        sorgente = (file_config.parent.parent/(lavoro['sorgente'] if lavoro else voce['generatore' if 'generatore' in voce else 'step'])).resolve()
        dipendenze = []
        for percorso in voce.get('dipendenze', []):
            file = (file_config.parent.parent/percorso).resolve()
            dipendenze.append((str(file), file.stat().st_size, file.stat().st_mtime_ns))
        if lavoro and 'geometria' in lavoro:
            for campo in ('generatore','parametri'):
                file = (file_config.parent.parent/lavoro['geometria'][campo]).resolve()
                dipendenze.append((str(file),file.stat().st_size,file.stat().st_mtime_ns))
        firma = hashlib.sha256(json.dumps([dipendenze, str(sorgente), sorgente.stat().st_size,
            sorgente.stat().st_mtime_ns, lavoro, voce.get('escludi_cablaggio'), voce.get('spostamenti_parti'),
            vista, Path(__file__).stat().st_mtime_ns,
            Path(importatore.__file__).stat().st_mtime_ns, App.Version()[:3]]).encode()).hexdigest()
        id_file = hashlib.sha256(str(sorgente).encode()).hexdigest()[:12]
        file_cache = file_config.parent.parent/'cache'/'componenti'/(id_file+'_'+vista+'.FCStd')
        caricata = importatore.leggi_cache(file_cache, firma, doc, con_riferimento=True)
        if caricata is None:
            temp = App.openDocument(str(sorgente)) if sorgente.suffix.lower() == '.fcstd' else App.newDocument('Import_Componente_EFES')
            try:
                if sorgente.suffix.lower() == '.py':
                    spec = importlib.util.spec_from_file_location('accessorio_generato',sorgente)
                    generatore = importlib.util.module_from_spec(spec)
                    spec.loader.exec_module(generatore)
                    generatore.genera(temp,semplificato=(vista == 'lavoro'))
                elif sorgente.suffix.lower() == '.fcmacro':
                    ambiente = dict(__file__=str(sorgente), DOCUMENTO_DESTINAZIONE=temp, ESPORTA_STEP=False)
                    exec(compile(sorgente.read_text(), str(sorgente), 'exec'), ambiente)
                elif sorgente.suffix.lower() != '.fcstd':
                    ImportGui.insert(str(sorgente), temp.Name)
                for etichetta, delta in voce.get('spostamenti_parti', {}).items():
                    parte = selezione_univoca(temp.Objects, etichetta)
                    posa = parte.Placement
                    posa.Base += V(*delta)
                    parte.Placement = posa
                temp.recompute()
                riferimento_originale=None
                if voce.get('escludi_cablaggio'):
                    forme=[o.Shape for o in temp.Objects if hasattr(o,'Shape') and not o.Shape.isNull()]
                    bb=Part.makeCompound(forme).optimalBoundingBox(False)
                    riferimento_originale=[bb.XMin,bb.YMin,bb.ZMin,bb.XMax,bb.YMax,bb.ZMax]
                    for etichetta in voce['escludi_cablaggio']:
                        o=selezione_univoca(temp.Objects,etichetta)
                        temp.removeObject(o.Name)
                    temp.recompute()
                if lavoro:
                    sostituzioni = None
                    if 'geometria' in lavoro:
                        g = lavoro['geometria']
                        spec = importlib.util.spec_from_file_location('geometria_lavoro_efes',file_config.parent.parent/g['generatore'])
                        generatore = importlib.util.module_from_spec(spec)
                        sys.modules[spec.name] = generatore
                        try:
                            spec.loader.exec_module(generatore)
                            sostituzioni = generatore.genera_vista_lavoro(file_config.parent.parent/g['parametri'])
                        finally:
                            del sys.modules[spec.name]
                    forma, materiali, riferimento = raccogli_esterni(temp, lavoro['parti'], sostituzioni)
                else:
                    forma, materiali, _ = importatore.raccogli_solidi(temp, richiedi_pcb=False)
                    bb = forma.optimalBoundingBox(False)
                    riferimento = [bb.XMin, bb.YMin, bb.ZMin, bb.XMax, bb.YMax, bb.ZMax]
                if riferimento_originale is not None: riferimento=riferimento_originale
            finally:
                App.closeDocument(temp.Name)
                App.setActiveDocument(doc.Name)
            importatore.salva_cache(file_cache, firma, forma, materiali, doc, riferimento=riferimento)
        else:
            forma, materiali, riferimento = caricata
        forma = forma.copy()
        if 'colore_plastica' in c:
            materiali = colora_plastica(materiali, c['colore_plastica'])
        origine = voce['origine_griglia']
        forma.Placement = posa_su_griglia(c, riferimento, passo, origine, telaio.get('segno_y', 1)).multiply(forma.Placement)
        pronti.append((c, forma, materiali, riferimento, origine))
    doc.openTransaction('Aggiorna accessori')
    try:
        for o in list(doc.Objects):
            if getattr(o, 'GeneratoComponenti', False):
                doc.removeObject(o.Name)

        def marca(o):
            o.addProperty('App::PropertyBool', 'GeneratoComponenti').GeneratoComponenti = True
            return o

        gruppo = marca(doc.addObject('App::DocumentObjectGroup', 'Accessori_da_posizionare'))
        gruppo.Label = 'Accessori - da posizionare'
        for c, forma, materiali, riferimento, origine in pronti:
            o = marca(doc.addObject('Part::Feature', 'Accessorio_'+c['nome']))
            o.Label, o.Shape = c['nome'].replace('_', ' '), forma
            o.ViewObject.ShapeAppearance = materiali
            o.ViewObject.DisplayMode = 'Shaded'
            o.ViewObject.Deviation = .5 if vista == 'lavoro' else .2
            if vista == 'lavoro':
                o.ViewObject.Transparency = 0
            o.addProperty('App::PropertyString', 'GruppoCinematico').GruppoCinematico = 'fisso'
            o.addProperty('App::PropertyBool', 'DaPosizionare').DaPosizionare = True
            o.addProperty('App::PropertyString', 'SorgenteSTEP').SorgenteSTEP = config['libreria'][c['tipo']].get('generatore',config['libreria'][c['tipo']].get('step'))
            o.addProperty('App::PropertyString', 'VistaComponente').VistaComponente = vista
            o.addProperty('App::PropertyFloatList', 'RiferimentoIngombro').RiferimentoIngombro = riferimento
            uscite=config['libreria'][c['tipo']].get('uscite_cavi')
            if uscite is not None:
                o.addProperty('App::PropertyFloatList','UsciteCavi').UsciteCavi=uscite
            o.addProperty('App::PropertyFloatList', 'OrigineGriglia').OrigineGriglia = origine
            o.addProperty('App::PropertyString', 'ConfigurazionePosa').ConfigurazionePosa = json.dumps(c, sort_keys=True)
            gruppo.addObject(o)
        doc.recompute()
        doc.commitTransaction()
    except Exception:
        doc.abortTransaction()
        raise
    App.Console.PrintMessage('Accessori: %d assiemi nella zona di disposizione, non ancora fissati al telaio.\n' % len(pronti))
