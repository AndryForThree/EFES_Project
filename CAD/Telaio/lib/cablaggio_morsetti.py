"""Morsettiere e ramo motore/interlock: soli ingombri di cavi, nessun circuito."""
import importlib.util
import json
import math
import FreeCAD as App
import Part

V=App.Vector
GRIGIO=(.31,.33,.36)


def morsettiera(doc,mating,scheda,ref):
    cfg=json.loads((mating.ROOT/'config/schede.json').read_text())
    s=next(s for s in cfg['schede'] if s['nome']==scheda)
    v=cfg['libreria'][s['tipo']];regole=mating.modulo('schede_config')
    pcb=regole.leggi_pcb(mating.ROOT/v['pcb']);c=pcb['connettori'][ref]
    if c['impronta']!='EFES:CONN_TAD05-02-1-L-G' or len(c['pin'])!=2:
        raise ValueError('Attesa morsettiera TAD05 a due poli: '+scheda+'/'+ref)
    telaio=json.loads(doc.Dati_Sterzo.DatiJSON)['telaio']
    montaggio=regole.monta(s,pcb,telaio,v['origine_step_kicad'])
    posa=App.Placement(V(*montaggio['traslazione']),App.Rotation(*reversed(montaggio['rotazione_xyz'])))
    ox,oy=v['origine_step_kicad']
    posa=posa.multiply(App.Placement(V(c['x']-ox,oy-c['y'],1.6),App.Rotation(V(0,0,1),c['rotazione'])))
    # Bocche frontali schematiche; passo e posa provengono dal footprint PCB.
    start=[posa.multVec(V(p['xy'][0],3.4,4)) for p in sorted(c['pin'],key=lambda p:int(p['numero']))]
    return record(scheda+'_'+ref,start,posa.Rotation.multVec(V(0,1,0)))


def record(nome,start,out):
    centro=sum(start[1:],start[0])*(1/len(start))+out*10
    x=out.cross(V(0,0,1))
    if x.Length<1e-6: x=V(1,0,0)
    x=x*(1/x.Length)
    return dict(nome=nome,start=start,out=out,centro=centro,x=x,z=out.cross(x))


def prepara(doc,mating):
    human=morsettiera(doc,mating,'HumanSide','J1')
    human['altri_main']=[morsettiera(doc,mating,'RoadSide',ref) for ref in ('J9','J10')]
    road=morsettiera(doc,mating,'RoadSide','J8')
    termini=[doc.getObject('GA25_Terminale_'+str(i)) for i in (1,2)]
    corpo=doc.getObject('GA25_Corpo')
    if corpo is None or any(o is None for o in termini): raise ValueError('Mancano motore e terminali GA25 nel telaio.')
    start=[o.Shape.BoundBox.Center for o in termini]
    out=(start[0]+start[1])*.5-corpo.Shape.BoundBox.Center;out=out*(1/out.Length)
    motore=record('Motore',start,out)
    posa=mating.posa_accessorio(doc,'Interlock')
    file=mating.ROOT.parent/'Interlock_Switch/generate.py'
    spec=importlib.util.spec_from_file_location('scatola_interlock',file)
    scatola=importlib.util.module_from_spec(spec);spec.loader.exec_module(scatola)
    # Entrambi i fili passano dal foro rivolto verso la RoadSide.
    porte=[(posa.multVec(V(segno*scatola.LENGTH/2,-segno*scatola.CABLE_Y,scatola.CABLE_Z)),
            posa.Rotation.multVec(V(segno,0,0))) for segno in (-1,1)]
    centro,out=min(porte,key=lambda p:p[0].y)
    laterale=out.cross(V(0,0,1));laterale=laterale*(.8/laterale.Length)
    switch=record('Interlock',[centro-laterale,centro+laterale],out)
    switch['centro']=centro+out*3
    return human,[road,motore,switch]


def cavi(mating,record,cfg,segmenti,z):
    fascio=mating.modulo('fascio_cavi');d=cfg['diametro_cavetto']
    offset,r=fascio.impacchetta(len(record['start']),d);out=record['out'];centro=record['centro']
    if record['nome']=='Interlock':
        passo=d+.05
        offset=[(-passo/2,0),(passo/2,0)]
    pronti=[]
    for i,(p,(x,y)) in enumerate(zip(record['start'],offset),1):
        fine=centro+record['x']*x+record['z']*y
        if record['nome']=='Interlock':
            colore=(.79,.58,.08)
        else:
            colore=(.65,.015,.015) if i==1 and len(offset)==2 else (.025,.025,.03)
        controllo=min(3,(fine-p).Length/3)
        pronti.append(('Cavetto_'+record['nome']+'_'+str(i),mating.tubo_bezier(
            [p,p+out*controllo,fine-out*controllo,fine],d/2),colore))
    p=fascio.piu_vicino((centro.x,-centro.y),segmenti)
    if record['nome']=='Motore':
        a,b=segmenti[-1][1:];lunghezza=math.dist(a,b)
        u=((a[0]-b[0])/lunghezza,(a[1]-b[1])/lunghezza)
        p=b  # Il motore e la fine della calza, non una derivazione a T.
    fine=V(p[0],-p[1],z);l=min(12,(fine-centro).Length/3)
    controllo=centro+(fine-centro)*.75
    if record['nome']=='Motore': controllo=fine-V(u[0],-u[1],0)*min(6,l)
    ramo=mating.tubo_bezier([centro,centro+out*l,controllo,fine],r)
    return pronti,ramo


def genera(mating,human,altri,cfg,principale,z,innesto,config):
    fascio=mating.modulo('fascio_cavi');percorso=mating.modulo('percorso_calza')
    motore=next(rec for rec in altri if rec['nome']=='Motore')
    xy=[list(innesto),*[list(p) for p in config['punti_dopo_innesto_xy_simulatore']]]
    xy[-1][0]=motore['centro'].x+12  # Si ferma prima della curva che sale al motore.
    segmenti=percorso.raccorda(xy,config['raggio_curve'])
    # Due fili RoadSide-motore e due del circuito interlock.
    r=fascio.diametro_fascio(4,cfg['diametro_cavetto'])/2
    campioni=[]
    for tipo,*p in segmenti:
        if tipo=='linea': edge=Part.makeLine(V(p[0][0],-p[0][1],z),V(p[1][0],-p[1][1],z))
        else: edge=Part.Arc(*[V(x,-y,z) for x,y in p]).toShape()
        passi=1 if tipo=='linea' else max(2,math.ceil(edge.Length/4))
        for k in range(passi+1):
            if campioni and k==0: continue
            t=edge.getParameterByLength(edge.Length*k/passi)
            campioni.append((edge.valueAt(t),edge.tangentAt(t)))
    raggi=[r]*len(campioni)
    raggi[-1]=fascio.diametro_fascio(2,cfg['diametro_cavetto'])/2
    forme=[mating.tubo_anelli(campioni,raggi)];pronti=[]
    for rec in altri:
        singoli,ramo=cavi(mating,rec,cfg,segmenti,z);pronti.extend(singoli);forme.append(ramo)
    pronti.append(('Calza_Motore_Relay',Part.makeCompound(forme),GRIGIO))
    for rec in [human,*human['altri_main']]:
        singoli,ramo=cavi(mating,rec,cfg,principale,z);pronti.extend(singoli)
        pronti.append(('Fascio_'+rec['nome'],ramo,GRIGIO))
    return pronti
