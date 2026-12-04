import ast
import json
from pathlib import Path
import unittest

ROOT=Path(__file__).resolve().parent.parent


class SpeakerSorgente(unittest.TestCase):
    def test_telaio_legge_macro_aggiornata_in_lavoro_e_render(self):
        c=json.loads((ROOT/'config/componenti.json').read_text())['libreria']['supporto_speaker']
        self.assertEqual(c['lavoro']['sorgente'],c['generatore'])
        self.assertTrue(c['generatore'].endswith('.FCMacro'))
        for p in (c['generatore'],*c['dipendenze']): self.assertTrue((ROOT/p).is_file())
        t=ast.parse((ROOT/c['generatore']).read_text())
        quote={}
        for n in t.body:
            if isinstance(n,ast.Assign) and isinstance(n.targets[0],ast.Name):
                try: quote[n.targets[0].id]=ast.literal_eval(n.value)
                except (ValueError,TypeError): pass
        self.assertEqual((quote['interasse_fissaggi_x'],quote['interasse_fissaggi_y']),(20,40))
        self.assertEqual(c['origine_griglia'],[-10,-20,0])
        self.assertEqual({tuple(f) for f in c['fori_fissaggio']},
                         {(x,y,0) for x in (-10,10) for y in (-20,20)})

    def test_tutti_i_fissaggi_importati_senza_doppioni(self):
        c=json.loads((ROOT/'config/componenti.json').read_text())['libreria']['supporto_speaker']
        t=ast.parse((ROOT/c['generatore']).read_text())
        f=next(n for n in t.body if isinstance(n,ast.FunctionDef) and n.name=='etichetta_ferramenta')
        ns={};exec(compile(ast.Module(body=[f],type_ignores=[]),'<etichette>','exec'),ns)
        attese=[]
        for gruppo,n,lunghezza in [('Base',4,25),('Cornice',2,16)]:
            for i in range(1,n+1):
                for tipo in ('Vite','Rondella_Testa','Rondella_Dado','Dado'):
                    attese.append(ns['etichetta_ferramenta'](tipo,'%s_%d'%(gruppo,i),lunghezza))
        selezionate=[p['etichetta'] for p in c['lavoro']['parti'] if p.get('commerciale')]
        self.assertEqual(len(selezionate),24)
        self.assertEqual(len(set(selezionate)),24)
        self.assertEqual(set(attese),set(selezionate))
        parti={p['etichetta'] for p in c['lavoro']['parti']}
        self.assertTrue({f'DA STAMPARE - Distanziale ABS {i}' for i in range(1,5)} <= parti)
