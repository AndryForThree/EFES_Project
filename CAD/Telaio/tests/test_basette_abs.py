import json
from pathlib import Path
import unittest
import schede_config

ROOT=Path(__file__).resolve().parent.parent


class BasetteABS(unittest.TestCase):
    def test_piano_e_ponte_compatibili_con_human_attuale(self):
        c=json.loads((ROOT/'config/basette_abs.json').read_text())
        w,l=c['lastra']
        self.assertEqual((w,l),(200,200))
        self.assertNotIn('ritaglio_fpga',c)
        self.assertNotIn('fpga',c)
        self.assertEqual(w*l,40000)
        d=json.loads((ROOT/'config/schede.json').read_text());h=next(b for b in d['schede'] if b['nome']=='HumanSide')
        v=d['libreria'][h['tipo']];pcb=schede_config.leggi_pcb(ROOT/v['pcb'])
        m=schede_config.monta(h,pcb,dict(passo=10,segno_y=-1),v['origine_step_kicad'])
        f=pcb['fori']['H3'];ox,oy=v['origine_step_kicad']
        r=schede_config.ruota_xyz((f['x']-ox,oy-f['y'],0),m['rotazione_xyz'])
        hx,hy,hz=[a+b for a,b in zip(r,m['traslazione'])]
        x,y=c['principale']['origine_xy']
        for n in c['ponte_human']['fori_fissaggio_abs']:
            bx=hx+(n-1)*10
            self.assertTrue(x+3<bx<x+w-3)
            self.assertTrue(y+3<-hy<y+l-3)
        self.assertGreater(hz,c['principale']['quota_inferiore']+c['spessore']+1)

    def test_fpga_margine_foratura_e_sensor(self):
        c=json.loads((ROOT/'config/basette_abs.json').read_text())
        x,y=c['principale']['origine_xy'];w,l=c['lastra']
        d=json.loads((ROOT/'config/componenti.json').read_text())
        fp=next(b for b in d['componenti'] if b['nome']=='FPGA')
        origine=d['libreria'][fp['tipo']]['origine_griglia']
        ancora=schede_config.ruota_xyz(origine,fp['rotazione'])
        # Centri dei quattro fori del modello FPGA, distanze 81x44 mm.
        for f in ((0,0,0),(81,0,0),(0,44,0),(81,44,0)):
            punto=schede_config.ruota_xyz(f,fp['rotazione'])
            bx=fp['griglia'][0]*10+punto[0]-ancora[0]
            by=fp['griglia'][1]*10-punto[1]+ancora[1]
            self.assertGreaterEqual(bx-x,4)
            self.assertGreaterEqual(x+w-bx,4)
            self.assertGreaterEqual(by-y,4)
            self.assertGreaterEqual(y+l-by,4)
