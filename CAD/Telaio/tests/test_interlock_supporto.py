import json
from pathlib import Path
import unittest
import schede_config
import telaio_sterzo

ROOT=Path(__file__).resolve().parent.parent


class InterlockSupporto(unittest.TestCase):
    def test_ferramenta_dello_switch_importata_una_sola_volta(self):
        d=json.loads((ROOT/'config/componenti.json').read_text())
        parti=d['libreria']['interlock']['lavoro']['parti']
        for i in (1,2):
            for nome in ('Vite M3×30 (%d)'%i,'Rondella piana M3 (%d)'%i,'Dado esagonale M3 (%d)'%i):
                self.assertEqual(sum(p['etichetta']==nome for p in parti),1)

    def test_piattina_e_secondo_appoggio_su_griglia(self):
        d=json.loads((ROOT/'config/componenti.json').read_text())
        c=next(c for c in d['componenti'] if c['nome']=='Interlock')
        v=d['libreria'][c['tipo']];anchor=schede_config.ruota_xyz(v['origine_griglia'],c['rotazione'])
        pts=[]
        for p in v['fori_fissaggio']:
            q=schede_config.ruota_xyz(p,c['rotazione'])
            pts.append((c['griglia'][0]*10+q[0]-anchor[0],-c['griglia'][1]*10+q[1]-anchor[1]))
        sim=json.loads((ROOT/'config/sterzo_cad.json').read_text())
        telaio=telaio_sterzo.piano_telaio(sim['points'])
        rails=[p for p in telaio['pezzi'] if p['nome'].startswith('Longherone_')]
        self.assertAlmostEqual(min(abs(p['origine'][0]-pts[0][0]) for p in rails),30)
        my=-sim['points']['M'][1]
        self.assertAlmostEqual(min(abs(pts[1][1]-(my-20)),abs(pts[1][1]-(my+20))),0)
