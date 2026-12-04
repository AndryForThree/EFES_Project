import json
import math
from pathlib import Path
import unittest
from percorso_calza import raccorda

ROOT=Path(__file__).resolve().parent.parent


def distanza(a,b): return math.dist(a,b)


class CalzaTest(unittest.TestCase):
    def setUp(self):
        self.c=json.loads((ROOT/'config/calze.json').read_text())
        self.segmenti=raccorda(self.c['punti_xy_simulatore'],self.c['raggio_curve'])

    def test_due_curve_continuita_e_tangenza(self):
        self.assertEqual([s[0] for s in self.segmenti],['linea','arco','linea','arco','linea'])
        for a,b in zip(self.segmenti,self.segmenti[1:]): self.assertEqual(a[-1],b[1])
        for i in (1,3):
            arco=self.segmenti[i];a,m,b=arco[1:]
            precedente=self.segmenti[i-1]
            u=tuple((a[j]-precedente[1][j])/distanza(a,precedente[1]) for j in (0,1))
            seguente=self.segmenti[i+1]
            v=tuple((seguente[-1][j]-b[j])/distanza(seguente[-1],b) for j in (0,1))
            r=self.c['raggio_curve'];centro=tuple(a[j]+r*v[j] for j in (0,1))
            for p in (a,m,b): self.assertAlmostEqual(distanza(p,centro),r)
            self.assertAlmostEqual(sum(u[j]*(a[j]-centro[j]) for j in (0,1)),0)
            self.assertAlmostEqual(sum(v[j]*(b[j]-centro[j]) for j in (0,1)),0)

    def test_fermacavi_su_rette_e_interamente_su_abs(self):
        c=json.loads((ROOT/'config/basette_abs.json').read_text())
        x,y=c['principale']['origine_xy'];w,l=c['lastra']
        for p in self.c['fermacavi_xy_simulatore']:
            self.assertTrue(x+9.5<=p[0]<=x+w-9.5)
            self.assertTrue(y+9.5<=p[1]<=y+l-9.5)
            self.assertTrue(any(abs(distanza(a,p)+distanza(p,b)-distanza(a,b))<1e-6
                for tipo,a,*resto in self.segmenti if tipo=='linea' for b in resto))

    def test_percorsi_errati_rifiutati(self):
        for pts,r in (([[0,0],[1,1]],1),([[0,0],[20,0],[40,0]],2),
                      ([[0,0],[5,0],[5,20]],6),([[0,0],[20,0]],float('nan'))):
            with self.assertRaises(ValueError): raccorda(pts,r)

    def test_corridoio_tra_schede_e_sopra_sensor(self):
        # Configurazione attuale: Human termina a X45, Sensor inizia a X75 e Y205.
        for p in self.c['fermacavi_xy_simulatore'][:3]:
            self.assertGreater(p[0]-9.5,45)
            self.assertLess(p[0]+9.5,75)
        for p in self.c['fermacavi_xy_simulatore'][3:]:
            self.assertLess(p[1]+9.5,205)
