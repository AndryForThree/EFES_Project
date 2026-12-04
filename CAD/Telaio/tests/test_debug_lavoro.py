"""Il coperchio di lavoro omette solo le incisioni, non le aperture funzionali."""
import ast
import json
from pathlib import Path
from types import SimpleNamespace
import unittest

ROOT=Path(__file__).resolve().parent.parent
SOURCE=ROOT.parent/'Debug_Interface_Module'/'generate.py'
tree=ast.parse(SOURCE.read_text())
model=next(n for n in tree.body if isinstance(n,ast.ClassDef) and n.name=='Model')


class Shape:
    def __init__(self,tag): self.tag=tag; self.tagli=None
    def cut(self,forme): self.tagli=forme; return self
    def removeSplitter(self): return self


class DebugLavoro(unittest.TestCase):
    def genera(self,incisioni):
        ns={}
        for n in tree.body:
            if isinstance(n,ast.Assign):
                try: ns[n.targets[0].id]=ast.literal_eval(n.value)
                except (ValueError,TypeError,AttributeError): pass
        scritte=[]
        def legend(*args): scritte.append(args); return Shape(('incisione',args))
        ns.update(round_box=lambda *args: Shape(('round_box',args)),
                  box=lambda *args: Shape(('box',args)),
                  cylinder=lambda *args: Shape(('cylinder',args)),
                  printed_legend=legend, united=lambda forme: Shape(('unione',[s.tag for s in forme])),
                  Part=SimpleNamespace(makeCompound=lambda forme:forme))
        funzioni=[n for n in model.body if isinstance(n,ast.FunctionDef) and n.name in ('__post_init__','lid')]
        exec(compile(ast.Module(body=funzioni,type_ignores=[]),str(SOURCE),'exec'),ns)
        config=json.loads(SOURCE.with_name('parameters.json').read_text())
        obj=SimpleNamespace(p=SimpleNamespace(**config['probe']),e=SimpleNamespace(**config['enclosure']),
                            cable_bore=lambda:Shape(('foro_cavo',)))
        ns['__post_init__'](obj)
        forma=ns['lid'](obj,incisioni)
        return forma,scritte

    def test_scritte_omesse_senza_alterare_tetti_aperture_e_viti(self):
        completo,scritte=self.genera(True)
        lavoro,senza=self.genera(False)
        self.assertEqual(len(scritte),3)
        self.assertEqual(senza,[])
        self.assertEqual(completo.tag,lavoro.tag)
        funzionali=[s.tag for s in completo.tagli if s.tag[0]!='incisione']
        self.assertEqual(funzionali,[s.tag for s in lavoro.tagli])

    def test_generatore_configurato_solo_per_vista_lavoro(self):
        config=json.loads((ROOT/'config/componenti.json').read_text())
        debug=config['libreria']['debug_interface']
        self.assertEqual(debug['lavoro']['geometria']['generatore'],'../Debug_Interface_Module/generate.py')
        self.assertTrue((ROOT/debug['lavoro']['geometria']['parametri']).is_file())
        self.assertEqual(debug['step'],'../Debug_Interface_Module/riferimento/assieme.step')
