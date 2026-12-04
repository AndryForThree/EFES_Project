"""Pose dal simulatore e intersezioni volumetriche della posa corrente. Nessun solver duplicato."""
import importlib.util
from pathlib import Path
import json
import math
import FreeCAD as App
import FreeCADGui as Gui
from PySide import QtCore, QtWidgets

spec_coordinate = importlib.util.spec_from_file_location('coordinate_cad', Path(__file__).resolve().parent/'coordinate_cad.py')
coordinate = importlib.util.module_from_spec(spec_coordinate)
spec_coordinate.loader.exec_module(coordinate)
V = App.Vector
VOLUME_MINIMO = 0.001  # mm^3, soglia numerica dell'intersezione; non tolleranza di montaggio.
# Contatti intenzionali del modello: ingranamento e collare interno all'albero motore.
CONTATTI_PREVISTI = {
    frozenset(('Ruota_conica_verticale', 'Ruota_conica_orizzontale')),
    frozenset(('GA25_Collare', 'GA25_Albero_D4')),
}


def gruppo_mobile(nome):
    for lato in ('SX', 'DX'):
        if nome in ('Braccio_'+lato, 'Portaruota_'+lato, 'Asse_ruota_'+lato,
                    'Pneumatico_'+lato, 'Mozzo_ruota_'+lato) or nome.startswith('B_'+lato+'_'):
            return 'ruota_'+lato
    if nome in ('Tirante', 'Distanziale_giunto_mobile_T') or nome.startswith('T_'):
        return 'tirante'
    if nome == 'Biella_motore':
        return 'biella'
    if nome in ('Manovella_motore', 'Piattina_diametrale_mozzo', 'Asse_verticale_D4',
                'Grano_disco_M3', 'Ruota_conica_verticale') or nome.startswith(('Q_', 'Fissaggio_disco_',
                    'Trasmissione_Collare_', 'Trasmissione_Spessore_Anello_Interno_',
                    'Trasmissione_Vite_Taglio_Collare_', 'Trasmissione_Grano_Giunto_',
                    'Trasmissione_Giunto_Flessibile_', 'Trasmissione_Potenziometro_Albero6_')):
        return 'disco'
    if nome in ('GA25_Albero_D4', 'Giunto_assi_D4', 'Asse_orizzontale_D4',
                'Ruota_conica_orizzontale'):
        return 'motore'
    return 'fisso'


def valida_esportazione(data):
    if data.get('version') != 2:
        raise ValueError('Serve il JSON v2: nel simulatore usare Salva > Meccanismo FreeCAD e riesportare.')
    motion = data['motion']
    frames = motion['frames']
    if len(frames) != 201 or motion['neutral_index'] != 100:
        raise ValueError('Cinematica: richieste le 201 pose con posa centrale all\'indice 100.')
    p = data['points']
    zero = frames[100]
    if abs(zero['steering']) > 1e-12:
        raise ValueError('La posa centrale non corrisponde a zero gradi.')
    for nome, punto in zero['points'].items():
        if math.dist(p[nome], punto) > 1e-6:
            raise ValueError('Geometria CAD e posa centrale discordanti: '+nome)
    lunghezze = [(a, b, math.dist(p[a], p[b])) for a, b in
                 (('A_SX', 'B_SX'), ('A_DX', 'B_DX'), ('B_SX', 'B_DX'), ('M', 'Q'), ('Q', 'T'))]
    precedente = -math.inf
    for f in frames:
        numeri = [f[k] for k in ('steering', 'phi', 'theta_left', 'theta_right')]
        numeri += [x for punto in f['points'].values() for x in punto]
        if not all(math.isfinite(x) for x in numeri) or f['steering'] <= precedente:
            raise ValueError('Pose non finite o non ordinate.')
        precedente = f['steering']
        punti = dict(p, **f['points'])
        for a, b, l in lunghezze:
            if abs(math.dist(punti[a], punti[b])-l) > 1e-6:
                raise ValueError('La posa altera un interasse: '+a+'-'+b)
        for a,b,k in (('A_SX','B_SX','theta_left'),('A_DX','B_DX','theta_right'),('M','Q','phi')):
            def angolo(origine, fine):
                return math.atan2(fine[1]-origine[1],fine[0]-origine[0])
            delta = angolo(punti[a],punti[b])-angolo(p[a],p[b])-(f[k]-zero[k])
            if abs(math.atan2(math.sin(delta),math.cos(delta))) > 1e-6:
                raise ValueError('Rotazione discordante dai punti esportati: '+k)
    return frames


def rigido(orig, dest, angolo):
    rot = App.Rotation(V(0, 0, 1), math.degrees(angolo))
    a, b = V(*orig, 0), V(*dest, 0)
    return App.Placement(b-rot.multVec(a), rot)


def direzione(a, b):
    return math.atan2(b[1]-a[1], b[0]-a[0])


class Movimento:
    def __init__(self, doc):
        self.doc = doc
        dati = doc.getObject('Dati_Sterzo')
        if dati is None:
            raise ValueError('Eseguire prima Telaio.FCMacro con il JSON v2.')
        self.revisione = dati.Revisione
        self.meta = json.loads(dati.DatiJSON)
        if self.meta['riferimento_cad'] != 'X,-Y,Z':
            raise ValueError('Rigenerare il telaio con Telaio.FCMacro aggiornato.')
        self.frames = valida_esportazione(self.meta['export'])
        self.p = self.meta['export']['points']
        self.zero = self.frames[100]
        self.drive = self.meta['trasmissione']
        self.originali = {}
        for o in doc.Objects:
            if hasattr(o, 'GruppoCinematico') and o.GruppoCinematico != 'fisso':
                self.originali[o.Name] = (o.GruppoCinematico, App.Placement(o.Placement))
        if not self.originali:
            raise ValueError('Il documento non contiene componenti cinematici.')
        if any(g == 'motore' for g, _ in self.originali.values()) and self.drive is None:
            raise ValueError('Asse orizzontale e numero denti mancanti nei dati CAD.')
        self.indice = 100

    def valida_documento(self):
        dati = self.doc.getObject('Dati_Sterzo')
        if dati is None or dati.Revisione != self.revisione:
            raise ValueError('CAD rigenerato: chiudere e riaprire la macro movimento.')
        if any(self.doc.getObject(n) is None for n in self.originali):
            raise ValueError('Un componente mobile e stato eliminato: rigenerare il CAD.')

    def applica(self, indice):
        self.valida_documento()
        if not isinstance(indice, int) or not 0 <= indice < len(self.frames):
            raise ValueError('Indice posa fuori dall\'intervallo esportato.')
        f, z, p = self.frames[indice], self.zero, self.p
        punti = f['points']
        trasf = {
            'ruota_SX': rigido(p['A_SX'], p['A_SX'], f['theta_left']-z['theta_left']),
            'ruota_DX': rigido(p['A_DX'], p['A_DX'], f['theta_right']-z['theta_right']),
            'tirante': rigido(p['B_SX'], punti['B_SX'], direzione(punti['B_SX'], punti['B_DX'])-direzione(p['B_SX'], p['B_DX'])),
            'biella': rigido(p['Q'], punti['Q'], direzione(punti['Q'], punti['T'])-direzione(p['Q'], p['T'])),
            'disco': rigido(p['M'], p['M'], f['phi']-z['phi']),
        }
        if self.drive is not None:
            d = self.drive
            rapporto = d['denti_verticale']/d['denti_orizzontale']
            if rapporto <= 0:
                raise ValueError('Numero denti non valido.')
            origine, asse = V(*d['origine_asse']), V(*d['direzione_asse'])
            r = App.Rotation(asse, -math.degrees(f['phi']-z['phi'])*rapporto)
            trasf['motore'] = App.Placement(origine-r.multVec(origine), r)
        trasf = {g: coordinate.movimento_cad(t) for g, t in trasf.items()}
        pose = {n: trasf[g].multiply(base) for n, (g, base) in self.originali.items()}
        for n, posa in pose.items():
            self.doc.getObject(n).Placement = posa
        self.doc.recompute()
        self.indice = indice

    def ripristina(self):
        self.valida_documento()
        for n, (_, posa) in self.originali.items():
            self.doc.getObject(n).Placement = posa
        self.doc.recompute()


class VerificaInterferenze:
    """Una coppia gia trovata non viene ricalcolata; contatti rigidi verificati una volta."""
    def __init__(self, doc):
        schede, sterzo = doc.getObject('Dati_Schede'), doc.getObject('Dati_Sterzo')
        if schede is not None and (sterzo is None or schede.RevisioneSterzo != sterzo.Revisione):
            raise ValueError('Schede riferite a un telaio precedente: eseguire Schede.FCMacro.')
        self.oggetti = [o for o in doc.Objects if hasattr(o, 'Shape') and not o.Shape.isNull()]
        self.semplificate = any(getattr(o, 'DettaglioScheda', '') == 'ingombri' for o in self.oggetti)
        for o in self.oggetti:
            if not o.Shape.isValid():
                raise ValueError('Geometria non valida: '+o.Name)
        self.coppie = []
        for i, a in enumerate(self.oggetti):
            for b in self.oggetti[i+1:]:
                if frozenset((a.Name, b.Name)) in CONTATTI_PREVISTI:
                    continue
                ga, gb = getattr(a, 'GruppoCinematico', 'fisso'), getattr(b, 'GruppoCinematico', 'fisso')
                self.coppie.append((a, b, ga == gb))
        self.trovate = set()
        self.prima = True

    def controlla(self):
        risultati = []
        forme = {o.Name: (o.Shape, o.Shape.BoundBox) for o in self.oggetti}
        for a, b, solidale in self.coppie:
            chiave = (a.Name, b.Name)
            if chiave in self.trovate or (solidale and not self.prima):
                continue
            sa, ba = forme[a.Name]
            sb, bb = forme[b.Name]
            if (min(ba.XMax, bb.XMax)-max(ba.XMin, bb.XMin) <= 0 or
                min(ba.YMax, bb.YMax)-max(ba.YMin, bb.YMin) <= 0 or
                min(ba.ZMax, bb.ZMax)-max(ba.ZMin, bb.ZMin) <= 0):
                continue
            comune = sa.common(sb)
            if not comune.isValid():
                raise ValueError('Intersezione non calcolabile: %s / %s' % chiave)
            contatto_elettrico=any(
                getattr(o,'InnestatoSu','')==altro.Name and comune.Volume<=o.VolumeContattoElettricoMax
                for o,altro in ((a,b),(b,a)))
            if comune.Volume > VOLUME_MINIMO and not contatto_elettrico:
                self.trovate.add(chiave)
                risultati.append((*chiave, comune.Volume))
        self.prima = False
        return risultati


class Pannello(QtWidgets.QDockWidget):
    def __init__(self, doc, parent):
        super().__init__('Sterzo: movimento e interferenze', parent)
        self.setObjectName('EFES_Sterzo_Movimento')
        self.setAttribute(QtCore.Qt.WA_DeleteOnClose, True)
        self.moto = Movimento(doc)
        self.colori = {}
        self.direzione = 1
        self.chiuso = False
        self.scansione = None
        self.prossima_posa = 0
        self.timer = QtCore.QTimer(self)
        self.timer.setInterval(50)
        self.timer.timeout.connect(self.avanza)
        self.timer_scan = QtCore.QTimer(self)
        self.timer_scan.setInterval(1)
        self.timer_scan.timeout.connect(self.passo_scansione)
        contenuto = QtWidgets.QWidget()
        lay = QtWidgets.QVBoxLayout(contenuto)
        lay.addWidget(QtWidgets.QLabel('Motore → coniche → disco → biella → sterzo.\nTrascina lo slider o avvia il movimento.'))
        self.slider = QtWidgets.QSlider(QtCore.Qt.Horizontal)
        self.slider.setRange(0, len(self.moto.frames)-1)
        self.slider.setValue(100)
        lay.addWidget(self.slider)
        self.angolo = QtWidgets.QLabel()
        lay.addWidget(self.angolo)
        self.play = QtWidgets.QPushButton('Avvia / pausa')
        lay.addWidget(self.play)
        self.zero = QtWidgets.QPushButton('Posizione centrale')
        lay.addWidget(self.zero)
        self.check = QtWidgets.QPushButton('Controlla questa posa')
        lay.addWidget(self.check)
        self.scan = QtWidgets.QPushButton('Controlla tutto il movimento')
        lay.addWidget(self.scan)
        self.progresso = QtWidgets.QProgressBar()
        self.progresso.setRange(0, len(self.moto.frames))
        self.progresso.setValue(0)
        lay.addWidget(self.progresso)
        self.stato = QtWidgets.QLabel('201 pose discrete; intersezioni oltre 0,001 mm³.\nConiche indicative: ingranamento escluso dal controllo.\nRiproduzione dimostrativa, non una simulazione di velocità o sforzi.')
        self.stato.setWordWrap(True)
        lay.addWidget(self.stato)
        self.lista = QtWidgets.QListWidget()
        lay.addWidget(self.lista)
        self.setWidget(contenuto)
        self.slider.valueChanged.connect(self.sposta)
        self.play.clicked.connect(self.avvio)
        self.zero.clicked.connect(self.centra)
        self.check.clicked.connect(self.controlla)
        self.scan.clicked.connect(self.avvio_scansione)
        self.lista.itemDoubleClicked.connect(self.seleziona)
        self.aggiorna_angoli()
        App.addDocumentObserver(self)

    def aggiorna_angoli(self):
        f = self.moto.frames[self.moto.indice]
        delta = f['phi']-self.moto.zero['phi']
        drive = self.moto.drive
        rapporto = drive['denti_verticale']/drive['denti_orizzontale'] if drive is not None else 1
        self.angolo.setText('Asse motore: %+.1f° · disco: %+.1f°\nRuota SX: %+.1f° · DX: %+.1f°' % (
            math.degrees(-delta*rapporto), math.degrees(delta),
            math.degrees(f['theta_left']-self.moto.zero['theta_left']),
            math.degrees(f['theta_right']-self.moto.zero['theta_right'])))

    def comandi(self, attivi):
        for w in (self.slider, self.play, self.zero, self.check):
            w.setEnabled(attivi)
        self.scan.setText('Controlla tutto il movimento' if attivi else 'Interrompi controllo')

    def errore(self, exc):
        self.timer.stop()
        self.timer_scan.stop()
        self.scansione = None
        self.comandi(False)
        self.scan.setEnabled(False)
        self.stato.setText('ERRORE: '+str(exc))
        App.Console.PrintError('Sterzo: '+str(exc)+'\n')

    def pulisci_colori(self):
        for n, (colore, spessore, modalita) in self.colori.items():
            o = self.moto.doc.getObject(n)
            if o is not None:
                o.ViewObject.LineColor = colore
                o.ViewObject.LineWidth = spessore
                o.ViewObject.DisplayMode = modalita
        self.colori.clear()

    def evidenzia(self, nomi):
        for n in nomi:
            o = self.moto.doc.getObject(n)
            if n not in self.colori:
                self.colori[n] = (o.ViewObject.LineColor, o.ViewObject.LineWidth, o.ViewObject.DisplayMode)
            o.ViewObject.LineColor = (1.0, 0.1, 0.05)
            o.ViewObject.LineWidth = 3
            o.ViewObject.DisplayMode = 'Flat Lines'

    def sposta(self, indice):
        try:
            self.pulisci_colori()
            self.lista.clear()
            self.moto.applica(indice)
            self.aggiorna_angoli()
            self.stato.setText('Posa aggiornata. Controlla questa posa o tutto il movimento.')
        except Exception as exc:
            self.errore(exc)

    def centra(self):
        self.timer.stop()
        self.slider.setValue(100)

    def avvio(self):
        if self.timer.isActive():
            self.timer.stop()
        else:
            self.timer.start()

    def avanza(self):
        attuale = self.slider.value()
        if (attuale == self.slider.maximum() and self.direzione == 1) or (attuale == 0 and self.direzione == -1):
            self.direzione *= -1
        self.slider.setValue(attuale+self.direzione)

    def aggiungi_risultati(self, risultati, indice):
        for a, b, volume in risultati:
            item = QtWidgets.QListWidgetItem('Posa %d · %s / %s · %.4f mm³' % (indice,a,b,volume))
            item.setData(QtCore.Qt.UserRole, (indice,a,b))
            self.lista.addItem(item)

    def controlla(self):
        self.timer.stop()
        self.pulisci_colori()
        self.lista.clear()
        try:
            self.moto.valida_documento()
            verifica = VerificaInterferenze(self.moto.doc)
            risultati = verifica.controlla()
            self.aggiungi_risultati(risultati,self.moto.indice)
            for a,b,_ in risultati:
                self.evidenzia((a,b))
            self.stato.setText('%d coppie in interferenza. Doppio clic per selezionare.%s' %
                (len(risultati), ' Schede semplificate: controllo sugli ingombri.' if verifica.semplificate else ''))
        except Exception as exc:
            self.errore(exc)

    def avvio_scansione(self):
        if self.scansione is not None:
            self.fine_scansione(interrotta=True)
            return
        self.timer.stop()
        self.pulisci_colori()
        self.lista.clear()
        try:
            self.moto.valida_documento()
            self.scansione = VerificaInterferenze(self.moto.doc)
            self.prossima_posa = 0
            self.progresso.setValue(0)
            self.comandi(False)
            self.timer_scan.start()
        except Exception as exc:
            self.errore(exc)

    def passo_scansione(self):
        try:
            i = self.prossima_posa
            self.moto.applica(i)
            self.slider.blockSignals(True)
            self.slider.setValue(i)
            self.slider.blockSignals(False)
            self.aggiorna_angoli()
            self.aggiungi_risultati(self.scansione.controlla(),i)
            self.prossima_posa += 1
            self.progresso.setValue(self.prossima_posa)
            self.stato.setText('Controllate %d/%d pose; %d coppie trovate. Puoi interrompere tra una posa e la successiva.' %
                (self.prossima_posa,len(self.moto.frames),self.lista.count()))
            if self.prossima_posa == len(self.moto.frames):
                self.fine_scansione()
        except Exception as exc:
            self.errore(exc)

    def fine_scansione(self, interrotta=False):
        self.timer_scan.stop()
        semplificate = self.scansione.semplificate
        self.scansione = None
        self.comandi(True)
        self.stato.setText('%s: %d/%d pose, %d coppie. Prima posa rilevata per ogni coppia; doppio clic per rivederla.%s' % (
            'Interrotto' if interrotta else 'Completato', self.prossima_posa,len(self.moto.frames),self.lista.count(),
            ' Schede semplificate: controllo sugli ingombri.' if semplificate else ''))

    def seleziona(self, item):
        if self.scansione is not None:
            return
        self.timer.stop()
        try:
            indice,a,b = item.data(QtCore.Qt.UserRole)
            self.pulisci_colori()
            self.moto.applica(indice)
            self.slider.blockSignals(True)
            self.slider.setValue(indice)
            self.slider.blockSignals(False)
            self.aggiorna_angoli()
            self.evidenzia((a,b))
            Gui.Selection.clearSelection()
            for n in (a,b):
                Gui.Selection.addSelection(self.moto.doc.Name,n)
        except Exception as exc:
            self.errore(exc)

    def slotDeletedDocument(self, doc):
        if doc.Name == self.moto.doc.Name:
            self.chiuso = True
            self.timer.stop()
            self.timer_scan.stop()
            self.close()

    def closeEvent(self, event):
        self.timer.stop()
        self.timer_scan.stop()
        App.removeDocumentObserver(self)
        if not self.chiuso:
            try:
                self.pulisci_colori()
                self.moto.ripristina()
            except ValueError as exc:
                App.Console.PrintError('Sterzo: '+str(exc)+'\n')
        self.chiuso = True
        event.accept()
