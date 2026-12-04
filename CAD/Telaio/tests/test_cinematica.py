"""Test della cinematica e della scansione con algebra rigida, senza kernel CAD."""
import ast
import copy
import importlib.util
import json
import math
from pathlib import Path
import sys
import types
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parent.parent


class Vector:
    def __init__(self,*v): self.x,self.y,self.z = v or (0,0,0)
    def __sub__(self,b): return Vector(self.x-b.x,self.y-b.y,self.z-b.z)
    def __add__(self,b): return Vector(self.x+b.x,self.y+b.y,self.z+b.z)
    def __mul__(self,s): return Vector(self.x*s,self.y*s,self.z*s)
    @property
    def Length(self): return math.sqrt(self.x*self.x+self.y*self.y+self.z*self.z)


class Matrix:
    def __init__(self,values=None):
        for i in range(4):
            for j in range(4): setattr(self,'A%d%d'%(i+1,j+1),values[i][j] if values else int(i==j))
    @property
    def values(self): return [[getattr(self,'A%d%d'%(i+1,j+1)) for j in range(4)] for i in range(4)]


def mul(a,b): return [[sum(a[i][k]*b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


class Rotation:
    def __init__(self,axis=None,deg=0):
        axis=axis or Vector(0,0,1)
        t=math.radians(deg); c,s=math.cos(t),math.sin(t)
        x,y,z=axis.x,axis.y,axis.z
        self.m=[[c+x*x*(1-c),x*y*(1-c)-z*s,x*z*(1-c)+y*s,0],
                [y*x*(1-c)+z*s,c+y*y*(1-c),y*z*(1-c)-x*s,0],
                [z*x*(1-c)-y*s,z*y*(1-c)+x*s,c+z*z*(1-c),0],[0,0,0,1]]
    def multVec(self,v): return Vector(*[sum(self.m[i][j]*a for j,a in enumerate((v.x,v.y,v.z))) for i in range(3)])


class Placement:
    def __init__(self,a=None,r=None):
        if isinstance(a,Placement): self.m=copy.deepcopy(a.m)
        elif isinstance(a,Matrix): self.m=a.values
        else:
            self.m=copy.deepcopy(r.m) if r else Matrix().values
            if a:
                for i,v in enumerate((a.x,a.y,a.z)): self.m[i][3]=v
    def multiply(self,b): return Placement(Matrix(mul(self.m,b.m)))
    def inverse(self):
        r=[[self.m[j][i] for j in range(3)] for i in range(3)]
        rows=[r[i]+[-sum(r[i][j]*self.m[j][3] for j in range(3))] for i in range(3)]
        return Placement(Matrix(rows+[[0,0,0,1]]))
    def toMatrix(self): return Matrix(self.m)
    def multVec(self,v): return Vector(*self.point([v.x,v.y,v.z]))
    @property
    def Rotation(self):
        return types.SimpleNamespace(multVec=lambda v:Vector(*[sum(self.m[i][j]*a for j,a in enumerate((v.x,v.y,v.z))) for i in range(3)]))
    def point(self,p): return [sum(self.m[i][j]*p[j] for j in range(3))+self.m[i][3] for i in range(3)]


APP = types.SimpleNamespace(Vector=Vector,Matrix=Matrix,Placement=Placement,Rotation=Rotation)
spec=importlib.util.spec_from_file_location('coordinate_test',ROOT/'lib/coordinate_cad.py')
coordinate=importlib.util.module_from_spec(spec); spec.loader.exec_module(coordinate)
tree=ast.parse((ROOT/'lib/cinematica_sterzo.py').read_text())
names={'Movimento','VerificaInterferenze','rigido','direzione','valida_esportazione','gruppo_mobile'}
scope=dict(App=APP,V=Vector,coordinate=coordinate,json=json,math=math,VOLUME_MINIMO=.001,
           CONTATTI_PREVISTI={frozenset(('Ruota_conica_verticale','Ruota_conica_orizzontale'))})
exec(compile(ast.Module(body=[n for n in tree.body if isinstance(n,(ast.FunctionDef,ast.ClassDef)) and n.name in names],type_ignores=[]),'<cinematica>','exec'),scope)


class Doc:
    def __init__(self,objects): self.Objects=objects
    def getObject(self,n): return next((o for o in self.Objects if o.Name==n),None)
    def recompute(self): pass


class CinematicaTest(unittest.TestCase):
    def setUp(self):
        self.data=json.loads((ROOT/'config/sterzo_cad.json').read_text())
        self.m=self.data['points']['M']
        self.meta=types.SimpleNamespace(Name='Dati_Sterzo',Revisione='test',DatiJSON=json.dumps(dict(
            export=self.data,riferimento_cad='X,-Y,Z',trasmissione=dict(origine_asse=[*self.m,58],
            direzione_asse=[1,0,0],denti_verticale=22,denti_orizzontale=22))))
        self.objects=[self.meta]
        for name,group,point in [('Braccio_SX','ruota_SX','B_SX'),('Braccio_DX','ruota_DX','B_DX'),
                                 ('Tirante','tirante','T'),('Biella_motore','biella','Q'),
                                 ('Manovella_motore','disco','Q'),('GA25_Albero_D4','motore',None)]:
            p=self.data['points'][point] if point else self.m
            self.objects.append(types.SimpleNamespace(Name=name,GruppoCinematico=group,
                Placement=Placement(Vector(p[0],-p[1],58))))
        self.doc=Doc(self.objects)
        self.moto=scope['Movimento'](self.doc)

    def test_201_pose_reali_e_ripristino_senza_deriva(self):
        originale=copy.deepcopy([o.Placement.m for o in self.objects[1:]])
        with patch.dict(sys.modules,FreeCAD=APP):
            for i,f in enumerate(self.data['motion']['frames']):
                self.moto.applica(i)
                for o,punto in zip(self.objects[1:6],('B_SX','B_DX','T','Q','Q')):
                    q=f['points'][punto]
                    for a,b in zip(o.Placement.point([0,0,0]),[q[0],-q[1],58]): self.assertAlmostEqual(a,b,places=6)
                # L'asse orizzontale ruota ma il suo centro non trasla.
                for a,b in zip(self.objects[-1].Placement.point([0,0,0]),[self.m[0],-self.m[1],58]): self.assertAlmostEqual(a,b)
                delta=f['phi']-self.moto.zero['phi']
                radiale=self.objects[-1].Placement.point([0,1,0])
                self.assertAlmostEqual(radiale[1],-self.m[1]+math.cos(delta))
                self.assertAlmostEqual(radiale[2],58+math.sin(delta))
            self.moto.applica(20); prima=copy.deepcopy(self.objects[-1].Placement.m)
            self.moto.applica(180); self.moto.applica(20)
            self.assertEqual(prima,self.objects[-1].Placement.m)
            self.moto.ripristina()
        self.assertEqual(originale,[o.Placement.m for o in self.objects[1:]])

    def test_errori_e_rigenerazione(self):
        for i in (-1,201,1.5):
            with self.assertRaises(ValueError): self.moto.applica(i)
        self.meta.Revisione='nuova'
        with self.assertRaises(ValueError): self.moto.applica(100)

    def test_geometria_non_valida_non_viene_animata(self):
        dati=copy.deepcopy(self.data)
        dati['motion']['frames'][1]['points']['Q'][0]+=1
        with self.assertRaises(ValueError): scope['valida_esportazione'](dati)


    def test_angoli_scorrelati_dalla_geometria_rifiutati(self):
        dati=copy.deepcopy(self.data)
        dati['motion']['frames'][15]['phi']+=.1
        with self.assertRaises(ValueError): scope['valida_esportazione'](dati)


class Shape:
    chiamate=0
    def __init__(self,x):
        self.BoundBox=types.SimpleNamespace(XMin=x,XMax=x+1,YMin=0,YMax=1,ZMin=0,ZMax=1)
    def isNull(self): return False
    def isValid(self): return True
    def common(self,b):
        Shape.chiamate+=1
        return types.SimpleNamespace(isValid=lambda:True,Volume=max(0,min(self.BoundBox.XMax,b.BoundBox.XMax)-max(self.BoundBox.XMin,b.BoundBox.XMin)))


class InterferenzeTest(unittest.TestCase):
    def test_movimento_cache_e_contatti_previsti(self):
        objects=[types.SimpleNamespace(Name=n,GruppoCinematico=g,Shape=Shape(x)) for n,g,x in (
            ('Fisso1','fisso',0),('Fisso2','fisso',.5),('Biella','biella',5),
            ('Ruota_conica_verticale','disco',10),('Ruota_conica_orizzontale','motore',10))]
        v=scope['VerificaInterferenze'](Doc(objects))
        risultati=v.controlla()
        self.assertEqual([(a,b) for a,b,_ in risultati],[('Fisso1','Fisso2')])
        n=Shape.chiamate
        self.assertEqual(v.controlla(),[])
        self.assertEqual(n,Shape.chiamate)
        objects[2].Shape=Shape(.2)
        self.assertEqual(len(v.controlla()),2)
        self.assertEqual(v.controlla(),[])

    def test_contatto_elettrico_limitato_al_mating(self):
        pcb=types.SimpleNamespace(Name='PCB_Prova',GruppoCinematico='fisso',Shape=Shape(0))
        fem=types.SimpleNamespace(Name='Mating_Prova_J1',GruppoCinematico='fisso',Shape=Shape(.2),
                                 InnestatoSu='PCB_Prova',VolumeContattoElettricoMax=1.25)
        self.assertEqual(scope['VerificaInterferenze'](Doc([pcb,fem])).controlla(),[])
        fem.VolumeContattoElettricoMax=.5
        self.assertEqual(len(scope['VerificaInterferenze'](Doc([pcb,fem])).controlla()),1)
        fem.InnestatoSu='PCB_Altra'
        fem.VolumeContattoElettricoMax=1.25
        self.assertEqual(len(scope['VerificaInterferenze'](Doc([pcb,fem])).controlla()),1)
