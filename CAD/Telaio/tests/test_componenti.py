"""Configurazione degli assiemi aggiuntivi e sorgenti STEP, senza FreeCAD."""
import ast
import copy
import json
import math
import re
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parent.parent
albero = ast.parse((ROOT/'lib/componenti_cad.py').read_text())
nodo = next(n for n in albero.body if isinstance(n, ast.FunctionDef) and n.name == 'valida_config')
ns = dict(math=math, re=re)
exec(compile(ast.Module(body=[nodo], type_ignores=[]), 'lib/componenti_cad.py', 'exec'), ns)
valida = ns['valida_config']


class Componenti(unittest.TestCase):
    def setUp(self):
        self.config = json.loads((ROOT/'config/componenti.json').read_text())

    def test_tutti_i_modelli_esistono(self):
        valida(self.config, ROOT)
        for v in self.config['libreria'].values():
            sorgente = v['generatore' if 'generatore' in v else 'step']
            self.assertTrue((ROOT/sorgente).is_file(), sorgente)

    def test_assiemi_gia_nelle_schede_non_duplicati(self):
        attivi = {c['tipo'] for c in self.config['componenti'] if c['attivo']}
        for tipo, v in self.config['libreria'].items():
            if 'incluso_in' in v or 'variante_di' in v:
                self.assertNotIn(tipo, attivi)
        self.assertIn('velocita_simulata', attivi)
        self.assertEqual(len(attivi), 6)

    def test_errori_espliciti(self):
        duplicata = copy.deepcopy(self.config)
        duplicata['componenti'].append(copy.deepcopy(duplicata['componenti'][0]))
        with self.assertRaisesRegex(ValueError, 'duplicato'):
            valida(duplicata, ROOT)
        for campo, valore in [('griglia', [float('nan'), 0]), ('quota', float('nan')), ('rotazione', [0, 0])]:
            c = copy.deepcopy(self.config)
            c['componenti'][0][campo] = valore
            with self.assertRaises(ValueError):
                valida(c, ROOT)

    def test_viste_schede_dichiarate_senza_ricerca_alternativa(self):
        config = json.loads((ROOT/'config/schede.json').read_text())
        self.assertEqual(set(config['libreria']), {'HumanSide', 'RoadSide', 'Sensor'})
        for v in config['libreria'].values():
            for k in ('step', 'step_lavoro', 'pcb'):
                self.assertTrue((ROOT/v[k]).is_file(), v[k])


if __name__ == '__main__':
    unittest.main()
