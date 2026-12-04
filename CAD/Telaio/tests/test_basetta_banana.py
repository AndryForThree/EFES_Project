import ast
import json
from pathlib import Path
import unittest

ROOT=Path(__file__).resolve().parent.parent


class BasettaBanana(unittest.TestCase):
    def test_luce_posteriore_griglia_e_sede(self):
        tree=ast.parse((ROOT.parent/'Supporto_Banana/supporto_banana.py').read_text())
        f=next(n for n in tree.body if isinstance(n,ast.FunctionDef) and n.name=='quote')
        ns={};exec(compile(ast.Module(body=[f],type_ignores=[]),'<quote>','exec'),ns)
        p=ns['quote']()
        self.assertGreater(p['altezza']-p['profondita_posteriore'],5)
        self.assertGreater(p['foro_banana'],7.54)
        self.assertGreater(p['piani_banana'],6.35)
        self.assertLess(p['piani_banana'],7.54)
        self.assertEqual((p['fissaggi'][1]-p['fissaggi'][0])%10,0)
        self.assertEqual(p['pannello'],(38.,22.,2.5))
        self.assertEqual(p['fissaggi'],(-20.,20.))
        self.assertGreater(p['centri_banana'][1]-p['centri_banana'][0],11.2)
        # Il dado esagonale (chiave 11) non deve toccare la parete laterale.
        self.assertLess(p['centri_banana'][1]+11/(3**.5),p['pannello'][0]/2-3)

    def test_un_assieme_sostituisce_i_due_connettori(self):
        d=json.loads((ROOT/'config/componenti.json').read_text())
        c=[c for c in d['componenti'] if c['tipo'] in ('banana_09740','basetta_banana')]
        self.assertEqual(len(c),1)
        self.assertEqual(c[0]['tipo'],'basetta_banana')
        self.assertTrue((ROOT/d['libreria'][c[0]['tipo']]['generatore']).is_file())
