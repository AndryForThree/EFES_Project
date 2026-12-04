"""Il gruppo dello studio deve essere montato, mai riflesso nel telaio."""
import ast
import copy
import math
from pathlib import Path
import types
import sys
import unittest
from unittest.mock import patch
from test_cinematica import APP, Placement, Vector, coordinate

ROOT=Path(__file__).resolve().parent.parent


class Shape:
    def __init__(self,centro):
        self.Placement=Placement(Vector(*centro))
    def copy(self): return copy.deepcopy(self)


class GruppoRigido(unittest.TestCase):
    def test_colonne_identiche_allo_studio_e_attacco_q(self):
        tree=ast.parse((ROOT/'lib/trasmissione_sterzo.py').read_text())
        fun=next(n for n in tree.body if isinstance(n,ast.FunctionDef) and n.name=='genera')
        aliases=next(n for n in tree.body if isinstance(n,ast.Assign) and getattr(n.targets[0],'id',None)=='ALIAS')
        for alpha in (0,180):
            originali=[types.SimpleNamespace(Name='Colonna_'+str(i),NomeComponente='Colonna_'+str(i),
                Shape=Shape(c),ViewObject=types.SimpleNamespace(ShapeColor=(.2,.3,.4),Transparency=0))
                for i,c in enumerate(((-30,-30,12),(30,-30,12),(-30,30,12),(30,30,12)))]
            opzioni={}
            def genera(doc,**kwargs):
                opzioni.update(kwargs)
                return dict(oggetti=originali,motore=dict(quota_asse=29.7))
            temporaneo=types.SimpleNamespace(Name='temp')
            chiusi=[]
            app=types.SimpleNamespace(**vars(APP),ActiveDocument=None,newDocument=lambda n:temporaneo,
                                      closeDocument=lambda n:chiusi.append(n))
            scope=dict(App=app,coordinate=coordinate,modello=types.SimpleNamespace(genera=genera))
            exec(compile(ast.Module(body=[aliases,fun],type_ignores=[]),'<montaggio>','exec'),scope)
            risultati=[]
            punti=dict(M=[30,80],Q=[16,54])
            fase=math.degrees(math.atan2(-26,-14))-alpha
            montaggio=dict(base=28,angolo=alpha,origine_angolari_x=-30,
                           raggio_manovella=math.hypot(14,26),fase_manovella=fase)
            with patch.dict(sys.modules,FreeCAD=APP):
                scope['genera'](punti,montaggio,dict(giunti=[],griglia_valida=True),
                    lambda *a,**k:risultati.append((a,k)))
            co,si=math.cos(math.radians(-alpha)),math.sin(math.radians(-alpha))
            for originale,(args,kwargs) in zip(originali,risultati):
                self.assertTrue(kwargs['gia_in_cad'])
                x,y,z=originale.Shape.Placement.point([0,0,0])
                posizione=args[1].Placement.point([0,0,0])
                for a,b in zip(posizione,[30+co*x-si*y,-80+si*x+co*y,28+z]):
                    self.assertAlmostEqual(a,b)
                # Il frame locale resta destrorso: nessuno scambio delle colonne +/-Y.
                r=args[1].Placement.m
                det=(r[0][0]*(r[1][1]*r[2][2]-r[1][2]*r[2][1])
                    -r[0][1]*(r[1][0]*r[2][2]-r[1][2]*r[2][0])
                    +r[0][2]*(r[1][0]*r[2][1]-r[1][1]*r[2][0]))
                self.assertAlmostEqual(det,1)
            phase=math.radians(opzioni['fase_manovella']-alpha)
            self.assertAlmostEqual(30+montaggio['raggio_manovella']*math.cos(phase),punti['Q'][0])
            self.assertAlmostEqual(-80+montaggio['raggio_manovella']*math.sin(phase),-punti['Q'][1])
            self.assertEqual(chiusi,['temp'])
