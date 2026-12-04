"""Conversione del riferimento, traiettorie e montaggi senza kernel FreeCAD."""
import copy
import json
import math
from pathlib import Path
import unittest

from coordinate_cad import punto_cad, telaio_cad, matrice_cad
from schede_config import monta, ruota_xyz
from telaio_sterzo import piano_telaio, centro_foro

ROOT = Path(__file__).resolve().parent.parent


def applica(m, p):
    return [sum(m[i][j]*p[j] for j in range(3))+m[i][3] for i in range(3)]


def rigido(a, b, angolo):
    c, s = math.cos(angolo), math.sin(angolo)
    return [[c,-s,0,b[0]-c*a[0]+s*a[1]],
            [s,c,0,b[1]-s*a[0]-c*a[1]], [0,0,1,0], [0,0,0,1]]


class CoordinateCAD(unittest.TestCase):
    def test_origine_assi_e_altezza(self):
        self.assertEqual(punto_cad([0,0,0]),[0,0,0])
        self.assertEqual(punto_cad([190,0,30]),[190,0,30])
        self.assertEqual(punto_cad([0,90,30]),[0,-90,30])

    def test_tutte_le_pose_mq_qt_del_simulatore(self):
        dati = json.loads((ROOT/'config/sterzo_cad.json').read_text())
        originale = copy.deepcopy(dati)
        p = dati['points']
        phi0 = dati['motion']['frames'][100]['phi']
        def ang(a,b): return math.atan2(b[1]-a[1],b[0]-a[0])
        for f in dati['motion']['frames']:
            q,t = f['points']['Q'], f['points']['T']
            for a,b,theta,dest in (
                (p['M'],p['M'],f['phi']-phi0,[(p['Q'],q)]),
                (p['Q'],q,ang(q,t)-ang(p['Q'],p['T']),[(p['Q'],q),(p['T'],t)])):
                tr = matrice_cad(rigido(a,b,theta))
                for start,end in dest:
                    risultato = applica(tr,punto_cad([*start,85]))
                    for x,y in zip(risultato,punto_cad([*end,85])):
                        self.assertAlmostEqual(x,y,places=6)
        self.assertEqual(dati,originale)

    def test_foratura_telaio_e_origini_non_mutate(self):
        originale = piano_telaio({'A_SX':[0,0],'A_DX':[190,0]})
        convertito = telaio_cad(originale)
        self.assertEqual(convertito['segno_y'],-1)
        for prima,dopo in zip(originale['pezzi'],convertito['pezzi']):
            for n in range(1,prima['numero_fori']+1):
                a,b = punto_cad(centro_foro(prima,n,10)), centro_foro(dopo,n,10)
                for x,y in zip(a,b): self.assertAlmostEqual(x,y)
        self.assertEqual(originale['pezzi'][1]['origine'][1],190)

    def test_scheda_modello_rigido_e_foro_su_coordinate_simulatore(self):
        telaio = telaio_cad(dict(pezzi=[],passo=10))
        pcb = {'fori':{'H1':dict(x=5,y=7)}}
        for rotazione in ([0,0,0],[0,0,90],[0,180,90]):
            c = dict(nome='Prova',posa_libera=dict(foro_pcb='H1',griglia=[3,8],
                     quota_inferiore=40,rotazione=rotazione))
            posa = monta(c,pcb,telaio,[0,0])
            foro = ruota_xyz([5,-7,0],posa['rotazione_xyz'])
            self.assertEqual(posa['rotazione_xyz'],rotazione)
            for x,y in zip([a+b for a,b in zip(posa['traslazione'],foro)], [30,-80,40]):
                self.assertAlmostEqual(x,y)
