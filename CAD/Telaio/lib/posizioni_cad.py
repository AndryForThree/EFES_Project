"""Pannello per spostare schede libere e accessori senza ricreare le geometrie."""
import copy
import importlib.util
import json
from pathlib import Path
import FreeCAD as App
import FreeCADGui as Gui
import Part
from PySide import QtCore, QtWidgets

ROOT = Path(__file__).resolve().parent.parent
V = App.Vector


def modulo(nome):
    spec = importlib.util.spec_from_file_location(nome, ROOT/'lib'/(nome+'.py'))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


class Pannello(QtWidgets.QDockWidget):
    def __init__(self, doc, parent):
        super().__init__('Posizioni nel telaio', parent)
        self.setObjectName('EFES_Posizioni')
        self.setAttribute(QtCore.Qt.WA_DeleteOnClose, True)
        self.doc = doc
        self.revisione = doc.Dati_Sterzo.Revisione
        self.telaio = json.loads(doc.Dati_Sterzo.DatiJSON)['telaio']
        self.regole, self.accessori, self.json = modulo('schede_config'), modulo('componenti_cad'), modulo('posizioni_json')
        self.files = {'schede': ROOT/'config/schede.json', 'componenti': ROOT/'config/componenti.json'}
        self.testi = {k: p.read_text() for k, p in self.files.items()}
        self.dati = {k: json.loads(t) for k, t in self.testi.items()}
        self.pcb = {k: self.regole.leggi_pcb(ROOT/v['pcb']) for k, v in self.dati['schede']['libreria'].items()}
        self.dirty, self.loading, self.selezione = set(), True, None
        self.timer = QtCore.QTimer(self)
        self.timer.setSingleShot(True)
        self.timer.timeout.connect(self.applica)
        self.timer_save = QtCore.QTimer(self)
        self.timer_save.setSingleShot(True)
        self.timer_save.timeout.connect(self.salva)
        contenuto = QtWidgets.QWidget()
        layout = QtWidgets.QVBoxLayout(contenuto)
        self.scelta = QtWidgets.QComboBox()
        for tipo, chiave in (('schede', 'attiva'), ('componenti', 'attivo')):
            for i, c in enumerate(self.dati[tipo][tipo]):
                if c[chiave]:
                    self.scelta.addItem(c['nome']+' ('+tipo+')', (tipo, i))
        layout.addWidget(self.scelta)
        self.stato = QtWidgets.QLabel()
        self.stato.setWordWrap(True)
        layout.addWidget(self.stato)
        self.libera = QtWidgets.QPushButton('Passa a posizione libera (rimuove i fissaggi)')
        layout.addWidget(self.libera)
        self.foro = QtWidgets.QComboBox()
        form = QtWidgets.QFormLayout()
        form.addRow('Riferimento posizione', self.foro)
        self.campi = {}
        for nome in ('X', 'Y', 'Z', 'Rx', 'Ry', 'Rz'):
            w = QtWidgets.QDoubleSpinBox()
            w.setRange(-10000 if len(nome) == 1 else -360, 10000 if len(nome) == 1 else 360)
            w.setDecimals(2)
            w.setSingleStep(10 if nome in ('X', 'Y') else 1 if nome == 'Z' else 90)
            w.setSuffix(' mm' if len(nome) == 1 else ' °')
            w.setKeyboardTracking(False)
            w.valueChanged.connect(self.modificato)
            self.campi[nome] = w
            form.addRow(nome, w)
        layout.addLayout(form)
        nota = QtWidgets.QLabel('Schede: X/Y/Z posizionano il foro scelto. Accessori: X/Y posizionano il foro di fissaggio, Z resta il punto più basso. Coordinate X/Y come nel simulatore (Y verso il retro). Passo frecce X/Y: 10 mm; puoi digitare valori più fini.')
        nota.setWordWrap(True)
        layout.addWidget(nota)
        self.auto = QtWidgets.QCheckBox('Salva automaticamente nei JSON')
        self.auto.setChecked(True)
        layout.addWidget(self.auto)
        salva = QtWidgets.QPushButton('Salva JSON adesso')
        layout.addWidget(salva)
        scarta = QtWidgets.QPushButton('Chiudi senza salvare le modifiche in attesa')
        layout.addWidget(scarta)
        self.esito = QtWidgets.QLabel()
        self.esito.setWordWrap(True)
        layout.addWidget(self.esito)
        layout.addStretch()
        self.setWidget(contenuto)
        self.scelta.currentIndexChanged.connect(self.carica)
        self.foro.currentIndexChanged.connect(self.modificato)
        self.libera.clicked.connect(self.sblocca)
        self.auto.toggled.connect(lambda checked: self.salva() if checked and self.dirty else None)
        salva.clicked.connect(self.salva)
        scarta.clicked.connect(self.scarta)
        self.carica()

    def corrente(self):
        tipo, i = self.selezione
        return tipo, i, self.dati[tipo][tipo][i]

    def oggetto(self, tipo, c):
        o = self.doc.getObject(('PCB_' if tipo == 'schede' else 'Accessorio_')+c['nome'])
        if o is None or not hasattr(o, 'ConfigurazionePosa'):
            raise ValueError('Rigenerare una volta con Telaio.FCMacro aggiornato prima di usare il pannello.')
        if tipo == 'componenti' and not hasattr(o, 'OrigineGriglia'):
            raise ValueError('Rigenerare gli accessori con Componenti.FCMacro per usare i riferimenti sui fori.')
        if o.ConfigurazionePosa != json.dumps(c, sort_keys=True):
            raise ValueError('Posa CAD e JSON discordanti: rigenerare il CAD prima di continuare.')
        return o

    def posa_scheda(self, c):
        voce = self.dati['schede']['libreria'][c['tipo']]
        m = self.regole.monta(c, self.pcb[c['tipo']], self.telaio, voce['origine_step_kicad'])
        rot = (App.Rotation(*reversed(m['rotazione_xyz'])) if 'rotazione_xyz' in m
               else App.Rotation(V(0, 0, 1), m['rotazione']))
        return App.Placement(V(*m['traslazione']), rot), m

    def carica(self, *_):
        if self.timer.isActive() and self.selezione is not None:
            self.timer.stop()
            self.applica()
        self.timer.stop()
        self.selezione = self.scelta.currentData()
        self.loading = True
        try:
            tipo, _, c = self.corrente()
            self.oggetto(tipo, c)
            vincolata = tipo == 'schede' and 'posa_libera' not in c
            self.libera.setVisible(vincolata)
            self.foro.clear()
            self.foro.setEnabled(tipo == 'schede' and not vincolata)
            if tipo == 'schede':
                self.foro.addItems(list(self.pcb[c['tipo']]['fori']))
                ref = c['fissaggi'][0]['foro_pcb'] if vincolata else c['posa_libera']['foro_pcb']
                self.foro.setCurrentText(ref)
                if vincolata:
                    p, _ = self.posa_scheda(c)
                    v = self.dati['schede']['libreria'][c['tipo']]['origine_step_kicad']
                    f = self.pcb[c['tipo']]['fori'][ref]
                    xyz = p.multVec(V(f['x']-v[0], v[1]-f['y'], 0))
                    valori = [xyz.x, xyz.y*self.telaio.get('segno_y', 1), xyz.z, 0, 0, c['rotazione']]
                else:
                    p = c['posa_libera']
                    valori = [p['griglia'][0]*self.telaio['passo'], p['griglia'][1]*self.telaio['passo'], p['quota_inferiore'], *p['rotazione']]
            else:
                self.foro.addItem('Foro di fissaggio / asse pannello')
                valori = [c['griglia'][0]*self.telaio['passo'], c['griglia'][1]*self.telaio['passo'], c['quota'], *c['rotazione']]
            for w, v in zip(self.campi.values(), valori):
                w.setValue(v)
                w.setEnabled(not vincolata)
            self.stato.setText('Scheda vincolata ai fori: sbloccarla per spostarla liberamente. I distanziali saranno rimossi.' if vincolata else 'Posizione libera, modificabile in diretta.')
            self.esito.setText('Modifica i selettori per aggiornare il CAD senza importare nuovamente i modelli.')
        except Exception as e:
            self.errore(e)
        finally:
            self.loading = False

    def modificato(self, *_):
        if not self.loading:
            self.timer.start(60)

    def sblocca(self):
        tipo, i, c = self.corrente()
        nuovo = copy.deepcopy(c)
        nuovo.pop('fissaggi')
        nuovo.pop('rotazione')
        nuovo.pop('altezza_distanziale')
        nuovo['posa_libera'] = self.leggi_posa()
        if self.aggiorna(tipo, i, nuovo):
            self.carica()

    def leggi_posa(self):
        v = [w.value() for w in self.campi.values()]
        return dict(foro_pcb=self.foro.currentText(), griglia=[v[0]/self.telaio['passo'], v[1]/self.telaio['passo']],
                    quota_inferiore=v[2], rotazione=v[3:])

    def applica(self):
        tipo, i, c = self.corrente()
        nuovo = copy.deepcopy(c)
        if tipo == 'schede':
            if 'posa_libera' not in c:
                return
            nuovo['posa_libera'] = self.leggi_posa()
        else:
            p = self.leggi_posa()
            nuovo.update(griglia=p['griglia'], quota=p['quota_inferiore'], rotazione=p['rotazione'])
        self.aggiorna(tipo, i, nuovo)

    def aggiorna(self, tipo, i, nuovo):
        aperta = False
        try:
            if self.doc.Dati_Sterzo.Revisione != self.revisione:
                raise ValueError('Telaio rigenerato: chiudere e riaprire il pannello posizioni.')
            vecchio = self.dati[tipo][tipo][i]
            o = self.oggetto(tipo, vecchio)
            if tipo == 'schede':
                prima, _ = self.posa_scheda(vecchio)
                dopo, montaggio = self.posa_scheda(nuovo)
            else:
                self.accessori.valida_config(dict(self.dati[tipo], componenti=[nuovo]), ROOT)
                prima = self.accessori.posa_su_griglia(vecchio, list(o.RiferimentoIngombro), self.telaio['passo'], list(o.OrigineGriglia), self.telaio.get('segno_y', 1))
                dopo = self.accessori.posa_su_griglia(nuovo, list(o.RiferimentoIngombro), self.telaio['passo'], list(o.OrigineGriglia), self.telaio.get('segno_y', 1))
            self.doc.openTransaction('Sposta '+nuovo['nome'])
            aperta = True
            o.Placement = dopo.multiply(prima.inverse()).multiply(o.Placement)
            o.ConfigurazionePosa = json.dumps(nuovo, sort_keys=True)
            if tipo == 'schede':
                if 'posa_libera' in nuovo:
                    for d in list(self.doc.Objects):
                        if getattr(d, 'GeneratoSchede', False) and d.Name.startswith('Distanziale_'+nuovo['nome']+'_'):
                            self.doc.removeObject(d.Name)
                meta = self.doc.Dati_Schede
                dati = json.loads(meta.DatiJSON)
                dati[nuovo['nome']]['posa'] = montaggio
                meta.DatiJSON = json.dumps(dati)
            self.doc.recompute()
            self.doc.commitTransaction()
            aperta = False
            self.dati[tipo][tipo][i] = nuovo
            self.dirty.add(tipo)
            self.esito.setText('CAD aggiornato; salvataggio JSON in attesa.')
            if self.auto.isChecked():
                self.timer_save.start(400)
            return True
        except Exception as e:
            if aperta:
                self.doc.abortTransaction()
            self.errore(e)
            return False

    def salva(self):
        try:
            if self.timer.isActive():
                self.timer.stop()
                self.applica()
            for tipo in list(self.dirty):
                self.testi[tipo] = self.json.salva(self.files[tipo], self.dati[tipo], self.testi[tipo])
                self.dirty.remove(tipo)
            self.esito.setText('Posizioni salvate nei JSON.')
            return True
        except Exception as e:
            self.errore(e)
            return False

    def errore(self, e):
        self.esito.setText('Errore: '+str(e))
        App.Console.PrintError(str(e)+'\n')

    def closeEvent(self, event):
        if self.timer.isActive():
            self.timer.stop()
            self.applica()
        self.timer_save.stop()
        if self.dirty and not self.salva():
            event.ignore()
            return
        event.accept()

    def scarta(self):
        self.timer.stop()
        self.timer_save.stop()
        self.dirty.clear()
        App.Console.PrintWarning('Modifiche non salvate scartate. Rigenerare il CAD per rileggere le posizioni dai JSON.\n')
        self.close()
