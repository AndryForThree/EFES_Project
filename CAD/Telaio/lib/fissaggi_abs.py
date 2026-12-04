"""Minuteria fra accessori, ponte HumanSide e lastra ABS."""
import json
import math
from pathlib import Path
import FreeCAD as App
import Part


def genera(doc, accessori, pezzi, aggiungi, principale, config_abs, hx, hy):
    root=Path(__file__).resolve().parent.parent
    config=json.loads((root/'config/componenti.json').read_text())
    x,y=config_abs['principale']['origine_xy'];w,l=config_abs['lastra']
    z=config_abs['principale']['quota_inferiore'];s=config_abs['spessore'];V=App.Vector
    attacchi=[]
    for i,n in enumerate(config_abs['ponte_human']['fori_fissaggio_abs']):
        attacchi.append(('Ponte_Human_ABS_%d'%i,hx+(n-1)*10,hy,z+s+1))
    for c in config['componenti']:
        if c['attivo'] and c['tipo'] in ('supporto_speaker', 'debug_interface'):
            obj=doc.getObject('Accessorio_'+c['nome'])
            if obj is None:
                raise ValueError('Generare gli accessori prima dei fissaggi ABS.')
            voce=config['libreria'][c['tipo']]
            posa=accessori.posa_su_griglia(c,obj.RiferimentoIngombro,10,obj.OrigineGriglia,-1)
            fori=[posa.multVec(V(*p)) for p in voce['fori_fissaggio']]
            if c['tipo']=='debug_interface':
                diretto, esterno = fori
                angolo = 140
                r = math.radians(angolo)
                ancora = esterno + V(20*math.cos(r),20*math.sin(r),0)
                ponte,_,colore=pezzi.piattina_forata(dict(numero_fori=3,larghezza=10,
                    spessore=1,diametro_fori=3.5),10)
                ponte.rotate(V(),V(0,0,1),angolo)
                ponte.translate(esterno-V(0,0,1))
                aggiungi('Debug_Ponte_Piattina3',ponte,colore)
                for nome, punto, altezza in (('Diretto',diretto,diretto.z-z-s),
                                             ('Ponte',ancora,ancora.z-z-s-1)):
                    p=V(punto.x,punto.y,z+s)
                    forma=Part.makeCylinder(3.5,altezza,p).cut(Part.makeCylinder(1.7,altezza,p))
                    aggiungi('Debug_Distanziale_'+nome,forma,(.35,.55,.72))
                fori=[diretto,ancora]
            for p in fori:
                if not (x+3<=p.x<=x+w-3 and -y-l+3<=p.y<=-y-3):
                    raise ValueError('Attacco ABS fuori lastra: '+c['nome'])
                principale=principale.cut(Part.makeCylinder(1.7,s+2,V(p.x,p.y,z-1)))
        if c['tipo']!='basetta_banana' or not c['attivo']: continue
        o=doc.getObject('Accessorio_'+c['nome'])
        if o is None: raise ValueError('Generare i banana prima dei fissaggi ABS.')
        v=config['libreria'][c['tipo']]
        posa=accessori.posa_su_griglia(c,list(o.RiferimentoIngombro),10,list(o.OrigineGriglia),-1)
        for i,p in enumerate(v['fori_fissaggio']):
            b=posa.multVec(V(*p))
            if not (x+3<=b.x<=x+w-3 and -y-l+3<=b.y<=-y-3):
                raise ValueError('Attacco banana fuori dalla lastra ABS.')
            if b.z<z+s: raise ValueError('Basetta banana interseca la lastra ABS.')
            gap=b.z-z-s
            if gap>1e-6:
                dist=Part.makeCylinder(3.5,gap,V(b.x,b.y,z+s)).cut(Part.makeCylinder(1.7,gap,V(b.x,b.y,z+s)))
                aggiungi('Banana_Spessore_ABS_%d'%i,dist,(.35,.55,.72))
            principale=principale.cut(Part.makeCylinder(1.7,s+2,V(b.x,b.y,z-1)))
            attacchi.append(('Banana_ABS_%d'%i,b.x,b.y,b.z+3))
    lunghezze=(12,16,20,25,30,40);hw=pezzi.minuteria_m3(lunghezze)
    for nome,cx,cy,alto in attacchi:
        lunghezza=next((v for v in lunghezze if v>=alto-z+6),None)
        if lunghezza is None: raise ValueError('Vite troppo lunga: '+nome)
        for i,(tipo,quota) in enumerate((('Vite_M3x%d'%lunghezza,alto+.5),('Rondella_M3',alto),
            ('Rondella_M3',z-.5),('Dado_M3_Autobloccante',z-4.5),('Inserto_Nylon_M3',z-2.1))):
            forma,colore=hw[tipo];forma=forma.copy();forma.translate(V(cx,cy,quota))
            aggiungi(nome+'_'+tipo+'_%d'%i,forma,colore)
        App.Console.PrintMessage('%s: M3x%d, due rondelle e dado autobloccante.\n'%(nome,lunghezza))
    return principale
