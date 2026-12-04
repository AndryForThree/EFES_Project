"""Salvataggio, rotazioni e riferimenti delle viste di lavoro/render."""
import ast
import json
import math
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from zipfile import ZipFile
import xml.etree.ElementTree as ET
import posizioni_json
from schede_config import monta, ruota_xyz

ROOT = Path(__file__).resolve().parent.parent


class Vettore:
    def __init__(self, x=0, y=0, z=0):
        self.x, self.y, self.z = x, y, z


class Rotazione:
    def __init__(self, rz, ry, rx):
        self.gradi = [rx, ry, rz]
    def multVec(self, v):
        return Vettore(*ruota_xyz((v.x, v.y, v.z), self.gradi))


def funzione(nome, **extra):
    file = ROOT/'lib/componenti_cad.py'
    nodo = next(n for n in ast.parse(file.read_text()).body if isinstance(n, ast.FunctionDef) and n.name == nome)
    ns = dict(V=Vettore, **extra)
    exec(compile(ast.Module(body=[nodo], type_ignores=[]), str(file), 'exec'), ns)
    return ns[nome]


class Posizioni(unittest.TestCase):
    def test_salvataggio_roundtrip(self):
        with TemporaryDirectory() as d:
            p = Path(d)/'posizioni.json'
            p.write_text('{}\n')
            dati = {'nome': 'Scheda', 'griglia': [3.25, -4.5], 'rotazione': [90, 0, 30]}
            testo = posizioni_json.salva(p, dati, '{}\n')
            self.assertEqual(json.loads(p.read_text()), dati)
            self.assertEqual(testo, p.read_text())
            self.assertFalse(list(Path(d).glob('*.tmp')))

    def test_modifiche_esterne_non_sovrascritte(self):
        with TemporaryDirectory() as d:
            p = Path(d)/'posizioni.json'
            p.write_text('{"modificato_fuori": true}')
            with self.assertRaisesRegex(ValueError, 'modificato fuori'):
                posizioni_json.salva(p, {'perso': True}, '{}')
            self.assertEqual(json.loads(p.read_text()), {'modificato_fuori': True})

    def test_nan_non_persistito(self):
        with TemporaryDirectory() as d:
            p = Path(d)/'posizioni.json'
            p.write_text('{}')
            with self.assertRaises(ValueError):
                posizioni_json.salva(p, {'x': float('nan')}, '{}')
            self.assertEqual(p.read_text(), '{}')

    def test_rotazioni_xyz_note(self):
        for gradi, previsto in [([90, 0, 0], (2, -4, 3)), ([0, 90, 0], (4, 3, -2)), ([0, 0, 90], (-3, 2, 4))]:
            for a, b in zip(ruota_xyz((2, 3, 4), gradi), previsto):
                self.assertAlmostEqual(a, b)

    def test_foro_pcb_inclinato_cade_sul_punto_richiesto(self):
        p = {'nome': 'scheda', 'posa_libera': {'foro_pcb': 'H1', 'griglia': [3.25, -4.5],
             'quota_inferiore': 7.5, 'rotazione': [90, 0, 0]}}
        m = monta(p, {'fori': {'H1': {'x': 2, 'y': 3}}}, {'passo': 10}, [0, 0])
        # (2,-3,0) ruotato di +90 gradi su X diventa (2,0,-3).
        previsto = (32.5, -45, 7.5)
        for i, coordinata in enumerate((2, 0, -3)):
            self.assertAlmostEqual(coordinata+m['traslazione'][i], previsto[i])

    def test_ingombro_completo_fissa_il_riferimento_per_entrambe_le_viste(self):
        app = SimpleNamespace(Rotation=Rotazione, Placement=lambda base, rot: (base, rot))
        posa = funzione('posa_su_griglia', App=app)
        rif = [-2, -4, -5, 6, 8, 15]
        c = {'griglia': [3.25, -4.5], 'quota': 7.5, 'rotazione': [90, 0, 30]}
        origine = [1, 2, 3]
        base, rot = posa(c, rif, 10, origine)
        punti = [rot.multVec(Vettore(x, y, z)) for x in (-2, 6) for y in (-4, 8) for z in (-5, 15)]
        foro = rot.multVec(Vettore(*origine))
        self.assertAlmostEqual(foro.x+base.x, 32.5)
        self.assertAlmostEqual(foro.y+base.y, -45)
        self.assertAlmostEqual(min(p.z for p in punti)+base.z, 7.5)

    def test_fori_accessori_allineati_anche_ruotando_a_quarti_di_giro(self):
        app = SimpleNamespace(Rotation=Rotazione, Placement=lambda base, rot: (base, rot))
        posa = funzione('posa_su_griglia', App=app)
        config = json.loads((ROOT/'config/componenti.json').read_text())
        for tipo in ('supporto_speaker', 'interlock', 'debug_interface'):
            voce = config['libreria'][tipo]
            for ry in (0, 180):
                for rz in (0, 90, 180, 270):
                    c = {'griglia': [3, 7], 'quota': 20, 'rotazione': [0, ry, rz]}
                    base, rot = posa(c, [-100, -100, -10, 100, 100, 30], 10, voce['origine_griglia'])
                    for p in voce['fori_fissaggio']:
                        v = rot.multVec(Vettore(*p))
                        for x in (v.x+base.x, v.y+base.y):
                            self.assertAlmostEqual(x/10, round(x/10), msg=tipo)

    def test_origini_ancorate_a_un_foro_del_modello(self):
        config = json.loads((ROOT/'config/componenti.json').read_text())
        for c in config['componenti']:
            voce = config['libreria'][c['tipo']]
            self.assertIn(voce['origine_griglia'], voce['fori_fissaggio'])

    def test_etichette_esterni_esistono_nelle_sorgenti_reali(self):
        import re
        c = json.loads((ROOT/'config/componenti.json').read_text())
        for voce in c['libreria'].values():
            if 'lavoro' not in voce:
                continue
            lavoro = voce['lavoro']
            p = (ROOT/lavoro['sorgente']).resolve()
            if p.suffix == '.FCMacro':
                # Etichette dell'export di riferimento: il generatore conserva gli stessi nomi.
                p = (ROOT/voce['step']).resolve()
            if p.suffix == '.FCStd':
                with ZipFile(p) as z:
                    doc = ET.fromstring(z.read('Document.xml'))
                etichette = [v.find('String').get('value') for v in doc.findall('.//ObjectData/Object/Properties/Property')
                            if v.get('name') == 'Label']
            else:
                etichette = re.findall(r"PRODUCT\('((?:[^']|'')*)'", p.read_text())
            for parte in lavoro['parti']:
                if parte.get('commerciale', False):
                    continue  # Etichette generate dalla macro: verificate in test_speaker_sorgente.
                self.assertEqual(etichette.count(parte['etichetta']), 1, parte['etichetta'])
                if 'taglio_sopra' in parte:
                    self.assertEqual(etichette.count(parte['taglio_sopra']), 1)

    def test_selezione_non_univoca_e_un_errore(self):
        seleziona = funzione('selezione_univoca')
        o = SimpleNamespace(Label='Base')
        o.getLinkedObject = lambda recursive: o
        self.assertIs(seleziona([o], 'Base'), o)
        with self.assertRaises(ValueError):
            seleziona([o, o], 'Base')
        with self.assertRaises(ValueError):
            seleziona([o], 'Manca')


if __name__ == '__main__':
    unittest.main()
