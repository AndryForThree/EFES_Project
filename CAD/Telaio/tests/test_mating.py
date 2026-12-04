import hashlib
import json
import math
from pathlib import Path
import unittest
import schede_config
from fascio_cavi import impacchetta,piu_vicino,diametro_fascio,carichi_tratti
from percorso_calza import raccorda

ROOT=Path(__file__).resolve().parent.parent


class MatingTest(unittest.TestCase):
    def test_step_sullins_integri(self):
        vendor=ROOT.parent/'Componenti/Sullins_SFH11/vendor'
        d=json.loads((vendor/'fonti.json').read_text())
        for n in ('05','07'):
            dati=(vendor/d[n]['step']).read_bytes()
            self.assertEqual(hashlib.sha256(dati).hexdigest(),d[n]['sha256'])
            self.assertIn(b'SULLINS',dati)
        self.assertTrue((vendor/'11160.pdf').is_file())

    def test_sei_connettori_68_pin_modelli_e_diametri(self):
        d=json.loads((ROOT/'config/schede.json').read_text());numero=0;connettori=0
        for v in d['libreria'].values():
            pcb=schede_config.leggi_pcb(ROOT/v['pcb'])
            for c in pcb['connettori'].values():
                if not c['valore'].startswith('SBH11-'):continue
                self.assertIn(c['valore'].split('-')[2],('D05','D07'))
                self.assertEqual(c['modello']['scala'],[1,1,1])
                count=2*int(c['valore'].split('-')[2][1:])
                self.assertEqual(len(c['pin']),count)
                self.assertEqual({int(p['numero']) for p in c['pin']},set(range(1,count+1)))
                numero+=count;connettori+=1
        self.assertEqual((connettori,numero),(6,68))

    def test_cavi_non_si_sovrappongono_alla_raccolta(self):
        for n in (10,14,68):
            pts,r=impacchetta(n,1.35)
            for i,p in enumerate(pts):
                self.assertLess(math.hypot(*p)+1.35/2,r)
                for q in pts[i+1:]: self.assertGreaterEqual(math.dist(p,q),1.35)
            self.assertAlmostEqual(sum(x for x,y in pts),0)
            self.assertAlmostEqual(sum(y for x,y in pts),0)
        self.assertGreater(impacchetta(68,1.35)[1]*2,6)

    def test_giunzione_su_calza_reale(self):
        segmenti=raccorda([[0,0],[40,0],[40,40]],10)
        self.assertEqual(piu_vicino((15,-10),segmenti),(15,0))
        self.assertEqual(piu_vicino((50,25),segmenti),(40,25))
        p=piu_vicino((40,0),segmenti)
        self.assertAlmostEqual(math.dist(p,(30,10)),10)

    def test_formula_diametro_e_margine(self):
        ultimo=0
        for n in range(1,80):
            d=diametro_fascio(n,1.35)
            self.assertAlmostEqual(d,1.5*1.35*math.sqrt(n)+.4)
            self.assertGreater(d,ultimo);ultimo=d
            pts,r=impacchetta(n,1.35)
            self.assertAlmostEqual(2*r,d)
            self.assertTrue(all(math.hypot(*p)+1.35/2<r for p in pts))
        for n,d in ((0,1.35),(-1,1.35),(1,0),(1,float('nan'))):
            with self.assertRaises(ValueError): diametro_fascio(n,d)

    def test_speaker_fili_originali_sostituiti_in_entrambe_le_viste(self):
        c=json.loads((ROOT/'config/componenti.json').read_text())
        v=c['libreria']['supporto_speaker']
        self.assertEqual(len(v['uscite_cavi']),6)
        self.assertEqual(len(v['escludi_cablaggio']),4)
        self.assertFalse(set(v['escludi_cablaggio']) & {p['etichetta'] for p in v['lavoro']['parti']})

    def test_numero_cavi_per_tratto_senza_contare_due_volte_gli_estremi(self):
        self.assertEqual(carichi_tratti([(40,10),(80,2),(100,10),(100,10)],[0,0]),
                         [(0,40,32),(40,80,22),(80,100,20)])
        self.assertEqual(carichi_tratti([(20,2),(80,4)],[0,100]),
                         [(0,20,2),(20,80,0),(80,100,4)])
        with self.assertRaises(ValueError): carichi_tratti([(20,2)],[])

    def test_morsettiere_del_cablaggio(self):
        c=json.loads((ROOT/'config/schede.json').read_text())
        for scheda,ref in (('HumanSide','J1'),('RoadSide','J8'),('RoadSide','J9'),('RoadSide','J10')):
            pcb=schede_config.leggi_pcb(ROOT/c['libreria'][scheda]['pcb'])
            morsetto=pcb['connettori'][ref]
            self.assertEqual(morsetto['impronta'],'EFES:CONN_TAD05-02-1-L-G')
            self.assertEqual([p['numero'] for p in morsetto['pin']],['1','2'])
            self.assertAlmostEqual(math.dist(*[p['xy'] for p in morsetto['pin']]),3.5)
