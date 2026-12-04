"""Piattina e spessori per i due attacchi del case interlock."""
import json
from pathlib import Path
import FreeCAD as App
import Part


def genera(doc, accessori, pezzi, aggiungi, vista):
    root=Path(__file__).resolve().parent.parent
    config=json.loads((root/'config/componenti.json').read_text())
    c=next(c for c in config['componenti'] if c['nome']=='Interlock')
    if not c['attivo']: return
    o=doc.getObject('Accessorio_Interlock')
    if o is None: raise ValueError('Generare gli accessori prima del supporto interlock.')
    meta=json.loads(doc.Dati_Sterzo.DatiJSON)
    telaio=meta['telaio'];v=config['libreria'][c['tipo']]
    posa=accessori.posa_su_griglia(c,list(o.RiferimentoIngombro),telaio['passo'],list(o.OrigineGriglia),telaio['segno_y'])
    V=App.Vector
    a,b=[posa.multVec(V(*p)) for p in v['fori_fissaggio']]
    rails=[p for p in telaio['pezzi'] if p['nome'].startswith('Longherone_')]
    rail=min(rails,key=lambda r:abs(r['origine'][0]-a.x))
    dx=rail['origine'][0]-a.x
    passi=round(abs(dx)/10)
    if passi not in (1,2,3) or abs(abs(dx)-passi*10)>1e-5:
        raise ValueError('Il fissaggio interlock richiede 10, 20 o 30 mm fino al longherone.')
    fori=max(3,passi+1)
    verso=1 if dx>0 else -1
    strip,_,col=pezzi.piattina_forata(dict(numero_fori=fori,larghezza=10,spessore=1,diametro_fori=3.5),10)
    if verso<0: strip.rotate(V(),V(0,0,1),180)
    strip.translate(V(rail['origine'][0]-verso*(fori-1)*10,a.y,a.z-1))
    aggiungi(f'Interlock_Piattina{fori}',strip,col)
    base_rail=telaio['base_z']+rail['livello']*telaio['spessore']
    base_angolare=meta['trasmissione']['montaggio']['base']-2
    my=-meta['export']['points']['M'][1]
    if min(abs(b.y-(my-20)),abs(b.y-(my+20)))>1e-5:
        raise ValueError('Il secondo foro interlock non coincide con la fila dell angolare motore.')
    punti=((rail['origine'][0],a.y,base_rail+telaio['spessore'],a.z-1),
           (b.x,b.y,base_angolare+1,b.z))
    for i,(x,y,z0,z1) in enumerate(punti):
        h=z1-z0
        if h<0: raise ValueError('Supporto interlock sotto al suo appoggio: rivedere le quote.')
        if h>1e-6:
            forma=Part.makeCylinder(3.5,h,V(x,y,z0)).cut(Part.makeCylinder(1.7,h,V(x,y,z0)))
            aggiungi('Interlock_Spessore_%d' % i,forma,(.35,.55,.72))
    hw=pezzi.minuteria_m3((12,))
    x,y,z0,z1=punti[0];basso=base_rail;alto=a.z
    if alto-basso+6>12: raise ValueError('Fissaggio piattina interlock richiede una vite oltre M3x12.')
    for i,(tipo,z) in enumerate((('Vite_M3x12',alto+.5),('Rondella_M3',alto),
        ('Rondella_M3',basso-.5),('Dado_M3_Autobloccante',basso-4.5),('Inserto_Nylon_M3',basso-2.1))):
        shape,colore=hw[tipo];shape=shape.copy();shape.translate(V(x,y,z))
        aggiungi('Interlock_Attacco_Telaio_%d' % i,shape,colore)
