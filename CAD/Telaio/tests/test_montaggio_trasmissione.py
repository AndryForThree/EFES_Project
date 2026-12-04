import ast
import json
import math
from pathlib import Path
import unittest

from montaggio_trasmissione import calcola
from telaio_sterzo import piano_telaio, supporto_motore

CARTELLA = Path(__file__).resolve().parent.parent


class MontaggioTest(unittest.TestCase):
    def setUp(self):
        self.punti = json.loads((CARTELLA/'config/sterzo_cad.json').read_text())['points']
        self.telaio = piano_telaio(self.punti, 10, 20, 1)

    def montaggio(self, punti):
        supporto = supporto_motore(self.telaio, punti['M'], 10, 0)
        return calcola(punti, supporto, 30, 34, 65.1), supporto

    def test_motore_interno_e_q_esatto(self):
        for mx in (30, 160):
            punti = dict(self.punti, M=[mx, 80], Q=[mx-13.82, 53.37])
            posa, supporto = self.montaggio(punti)
            alpha = math.radians(posa['angolo'])
            fase = math.radians(posa['fase_manovella'])+alpha
            self.assertAlmostEqual(mx+posa['raggio_manovella']*math.cos(fase), punti['Q'][0])
            self.assertAlmostEqual(80+posa['raggio_manovella']*math.sin(fase), punti['Q'][1])
            self.assertEqual(math.cos(alpha)>0, mx<95)
            estremi = sorted(mx+math.cos(alpha)*x for x in
                (posa['origine_angolari_x'], posa['origine_angolari_x']+190))
            self.assertAlmostEqual(estremi[0], supporto['angolari'][0]['origine'][0])
            self.assertAlmostEqual(estremi[1], estremi[0]+190)

    def test_impilamento_rondelle_e_vite(self):
        posa, _ = self.montaggio(self.punti)
        self.assertAlmostEqual(posa['base']-2, 26)  # Cima longherone.
        # Tirante, rondella, distanziale, rondella, biella.
        self.assertAlmostEqual(34+1+.5+posa['altezza_distanziale']+.5,
                               posa['quota_biella'])
        self.assertAlmostEqual(posa['quota_biella']+1+.5, posa['quota_disco']-2)
        richiesta = posa['quota_biella']+1-34+6
        self.assertEqual(next(v for v in (12,16,20,30,40,50,60,70,80) if v>=richiesta),70)

    def test_dati_incompatibili_espliciti(self):
        supporto = supporto_motore(self.telaio, self.punti['M'], 10, 0)
        with self.assertRaises(ValueError):
            calcola(self.punti, supporto, 30, 34, 65.1, 2)
        with self.assertRaises(ValueError):
            calcola(dict(self.punti,Q=self.punti['M']), supporto, 30,34,65.1)

    def test_quote_condivise_con_studio(self):
        tree = ast.parse((CARTELLA.parent/'Gruppo_Motore'/'gruppo_motore.py').read_text())
        fun = next(n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name=='parametri')
        scope = {'math': math}
        exec(compile(ast.Module(body=[fun], type_ignores=[]), '<parametri>', 'exec'), scope)
        p = scope['parametri']()
        self.assertAlmostEqual(p['quota_disco'],65.1)
        self.assertEqual(p['gioco_sede_diametrale'],.1)
        self.assertEqual(p['gioco_assiale_sede'],.2)
        with self.assertRaises(ValueError):
            scope['parametri'](opzione_inventata=1)

    def test_parti_rotanti_e_fisse(self):
        tree = ast.parse((CARTELLA/'lib/cinematica_sterzo.py').read_text())
        fun = next(n for n in tree.body if isinstance(n,ast.FunctionDef) and n.name=='gruppo_mobile')
        scope = {}
        exec(compile(ast.Module(body=[fun],type_ignores=[]),'<classificatore>','exec'), scope)
        gruppo = scope['gruppo_mobile']
        for nome in ('Trasmissione_Collare_Superiore', 'Trasmissione_Grano_Giunto_4_1',
                     'Trasmissione_Potenziometro_Albero6_Con_Piatto', 'Fissaggio_disco_20_Vite'):
            self.assertEqual(gruppo(nome),'disco')
        for nome in ('Trasmissione_Torre_Stampata_4_Colonne', 'Trasmissione_Ripiano_Potenziometro',
                     'Trasmissione_Potenziometro_Corpo_Metallico_STIMATO', 'GA25_Corpo'):
            self.assertEqual(gruppo(nome),'fisso')


if __name__ == '__main__':
    unittest.main()
