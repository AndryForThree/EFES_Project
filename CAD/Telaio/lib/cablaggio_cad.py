"""Calza principale, rami con raccolta dei cavetti e collegamento dedicato FPGA."""
from pathlib import Path
import importlib.util
import json
import math
import FreeCAD as App
import Part

ROOT=Path(__file__).resolve().parent.parent


def carica(nome,file):
    spec=importlib.util.spec_from_file_location(nome,file)
    m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m


def genera(doc):
    c=json.loads((ROOT/'config/calze.json').read_text())
    precedenti=[o for o in doc.Objects if getattr(o,'GeneratoCalze',False)]
    for o in precedenti:
        if hasattr(o.ViewObject,'Deviation'):
            o.ViewObject.Deviation=.5
            o.ViewObject.AngularDeflection=28.5
    if not c['attivo']:
        for o in precedenti: doc.removeObject(o.Name)
        return
    abs_config=json.loads((ROOT/'config/basette_abs.json').read_text())
    if not abs_config['attivo']: raise ValueError('La calza richiede la lastra ABS attiva.')
    mating=carica('mating_cad',ROOT/'lib/mating_cad.py')
    montaggi,cfg_mating=mating.prepara(doc)
    fascio=carica('fascio_cavi',ROOT/'lib/fascio_cavi.py')
    speaker_attivo=doc.getObject('Accessorio_Speaker_con_supporto') is not None
    extra=c['ramo_motore_relay']['attivo']
    if extra:
        morsetti=carica('cablaggio_morsetti',ROOT/'lib/cablaggio_morsetti.py')
        human,accessori=morsetti.prepara(doc,mating)
    numero_cavi=sum(len(m['pin']) for m in montaggi if m['destinazione']=='calza' and m['pcb']!='PCB_'+c['scheda_origine'])+(2 if speaker_attivo else 0)+(6 if extra else 0)
    r=c['diametro_calza']/2
    if numero_cavi:
        r_min=fascio.diametro_fascio(numero_cavi,cfg_mating['diametro_cavetto'])/2
        r=max(r,r_min)
    if not math.isfinite(r) or r<=0 or c['raggio_curve']<=r:
        raise ValueError('Diametro o raggio curva calza non validi.')
    percorso=carica('percorso_calza',ROOT/'lib/percorso_calza.py')
    clip=carica('phoenix_3240707',ROOT.parent/'Componenti/Phoenix_3240707/phoenix_3240707.py')
    segmenti=percorso.raccorda(c['punti_xy_simulatore'],c['raggio_curve'])
    z_abs=abs_config['principale']['quota_inferiore']+abs_config['spessore']
    z=z_abs+clip.ALTEZZA+r
    V=App.Vector
    def punto(p): return V(p[0],-p[1],z)
    edges=[]
    for tipo,*p in segmenti:
        edges.append(Part.makeLine(punto(p[0]),punto(p[1])) if tipo=='linea' else
                     Part.Arc(punto(p[0]),punto(p[1]),punto(p[2])).toShape())
    wire=Part.Wire(edges)
    # Innesti proiettati sull'asse: il tubo termina all'ultimo ramo utilizzato.
    def ascissa(p):
        xy=fascio.piu_vicino((p.x,-p.y),segmenti)
        q=punto(xy);offset=0.;candidati=[]
        for edge in edges:
            distanza,coppie,_=edge.distToShape(Part.Vertex(q))
            parametro=edge.Curve.parameter(coppie[0][0])
            parametro=max(edge.FirstParameter,min(edge.LastParameter,parametro))
            tratto=edge.Curve.toShape(edge.FirstParameter,parametro).Length if parametro>edge.FirstParameter+1e-9 else 0.
            candidati.append((distanza,offset+tratto));offset+=edge.Length
        return min(candidati)[1]
    sorgenti=[ascissa(m['centro']) for m in montaggi
              if m['destinazione']=='calza' and m['pcb']=='PCB_'+c['scheda_origine']]
    innesti=[(ascissa(m['centro']),len(m['pin'])) for m in montaggi
             if m['destinazione']=='calza' and m['pcb']!='PCB_'+c['scheda_origine']]
    rami=mating.geometrie(montaggi,cfg_mating,segmenti,z)
    if any('pin_velocita' in m for m in montaggi):
        velocita=carica('cablaggio_velocita',ROOT/'lib/cablaggio_velocita.py')
        connettore=next(m for m in montaggi if 'pin_velocita' in m)
        rami.extend(velocita.genera(doc,mating,connettore,cfg_mating))
    if speaker_attivo:
        rami_speaker=mating.speaker(doc,cfg_mating,segmenti,z)
        rami.extend(rami_speaker)
        # Il ramo speaker finisce nel punto della calza gia scelto dal generatore.
        posa=mating.posa_accessorio(doc,'Speaker_con_supporto')
        uscite=doc.getObject('Accessorio_Speaker_con_supporto').UsciteCavi
        centro=posa.multVec(V((uscite[0]+uscite[3])/2,uscite[1]+cfg_mating['raccolta_dietro_terminali'],uscite[2]))
        innesti.append((ascissa(centro),2))
    if extra:
        punti=[m['centro'] for m in montaggi if m['destinazione']=='calza' and m['pcb']!='PCB_'+c['scheda_origine']]
        if speaker_attivo: punti.append(centro)
        ultimo=max(punti,key=ascissa)
        innesto=fascio.piu_vicino((ultimo.x,-ultimo.y),segmenti)
        innesti.append((ascissa(ultimo),2))
        for rec in [human,*human['altri_main']]:
            innesti.append((ascissa(rec['centro']),len(rec['start'])))
        rami.extend(morsetti.genera(mating,human,accessori,cfg_mating,segmenti,z,innesto,c['ramo_motore_relay']))
    sezioni=fascio.carichi_tratti(innesti,sorgenti)
    sezioni=[(a,b,n) for a,b,n in sezioni if n]
    if not sezioni: raise ValueError('Calza senza collegamenti utilizzati.')
    inizio,fine=sezioni[0][0],sezioni[-1][1]
    def campione(t):
        offset=0.
        for edge in edges:
            if t<=offset+edge.Length+1e-7:
                par=edge.getParameterByLength(max(0,min(edge.Length,t-offset)))
                return edge.valueAt(par),edge.tangentAt(par)
            offset+=edge.Length
        raise ValueError('Punto fuori asse calza.')
    def taglio(a,b):
        ritagli=[];offset=0.
        for edge in edges:
            u,v=max(a-offset,0),min(b-offset,edge.Length)
            if v-u>1e-6:
                ritagli.append(edge.Curve.toShape(edge.getParameterByLength(u),edge.getParameterByLength(v)))
            offset+=edge.Length
        return Part.Wire(ritagli)
    asse=taglio(inizio,fine)
    # Tratti a diametro costante, raccordati con brevi transizioni coniche.
    # Evita l'interpolazione globale dei profili lungo tutte le curve della calza.
    raggi=[max(c['diametro_calza']/2,fascio.diametro_fascio(n,cfg_mating['diametro_cavetto'])/2)
           for a,b,n in sezioni]
    margini=[min(2,(b-a)/4,(sezioni[i+1][1]-sezioni[i+1][0])/4)
             for i,(a,b,n) in enumerate(sezioni[:-1])]
    pezzi_calza=[];precedente=None
    for i,((a,b,n),raggio) in enumerate(zip(sezioni,raggi)):
        a+=margini[i-1] if i else 0
        b-=margini[i] if i<len(margini) else 0
        campioni=[]
        for edge in taglio(a,b).Edges:
            passi=1 if isinstance(edge.Curve,Part.Line) else max(2,math.ceil(edge.Length/4))
            for k in range(passi+1):
                if campioni and k==0: continue
                par=edge.getParameterByLength(edge.Length*k/passi)
                campioni.append((edge.valueAt(par),edge.tangentAt(par)))
        if precedente is not None:
            ultimo,r_precedente=precedente
            pezzi_calza.append(mating.tubo_anelli([ultimo,campioni[0]],[r_precedente,raggio]))
        pezzi_calza.append(mating.tubo_anelli(campioni,[raggio]*len(campioni)))
        precedente=(campioni[-1],raggio)
    for i,pezzo in enumerate(pezzi_calza,1):
        if not pezzo.isValid() or not pezzo.Solids:
            raise ValueError('Tratto calza non valido: '+str(i))
    tubo=Part.makeCompound(pezzi_calza)
    pronti=[('Calza_Human_Sensor',tubo,(.31,.33,.36))]
    numero_fermacavi=0
    x0,y0=abs_config['principale']['origine_xy'];w,l=abs_config['lastra']
    for i,p in enumerate(c['fermacavi_xy_simulatore'],1):
        t=ascissa(punto(p))
        if t<inizio-1e-5 or t>fine+1e-5: continue
        if not (x0+9.5<=p[0]<=x0+w-9.5 and y0+9.5<=p[1]<=y0+l-9.5):
            raise ValueError('Fermacavo %d fuori ABS.' % i)
        su_retta=False
        for tipo,*q in segmenti:
            if tipo!='linea': continue
            a,b=q
            lunghezza=math.dist(a,b)
            if abs(math.dist(a,p)+math.dist(p,b)-lunghezza)<1e-5: su_retta=True
        if not su_retta: raise ValueError('Fermacavo %d non su un tratto rettilineo della calza.' % i)
        numero_fermacavi+=1
        for nome,forma,colore in clip.forme():
            forma.translate(V(p[0],-p[1],z_abs))
            pronti.append(('Fermacavo3240707_%d_%s'%(i,nome),forma,colore))
    # Una sola geometria logica per tronco e rami: niente contatti fittizi fra fasci.
    pronti[0]=('Calza_Human_Sensor',Part.makeCompound([tubo]+[s for n,s,col in rami if n.startswith('Fascio_')]),(.31,.33,.36))
    pronti.extend((n,s,col) for n,s,col in rami if not n.startswith('Fascio_'))
    innesti={'Mating_'+m['nome']:m['pcb'] for m in montaggi}
    dedicati={'Mating_FPGA_Sensor','Cavetti_FPGA_Sensor','Collegamento_Sensor_FPGA'} if cfg_mating['attivo'] else set()
    if not dedicati.issubset({n for n,_,_ in pronti}):
        raise ValueError('Cablaggio incompleto: manca il collegamento Sensor-FPGA.')
    for nome,forma,colore in pronti:
        if not forma.isValid() or not forma.Solids: raise ValueError('Geometria calza non valida: '+nome)
    for o in precedenti: doc.removeObject(o.Name)
    gruppo=doc.addObject('App::DocumentObjectGroup','Cablaggio')
    gruppo.addProperty('App::PropertyBool','GeneratoCalze').GeneratoCalze=True
    gruppo.Label='Cablaggio EFES'
    gruppo.addProperty('App::PropertyString','SezioniCalza').SezioniCalza=json.dumps([{'da_mm':round(a-inizio,1),'a_mm':round(b-inizio,1),'cavi':n,'diametro_mm':round(max(c['diametro_calza'],fascio.diametro_fascio(n,cfg_mating['diametro_cavetto'])),2)} for a,b,n in sezioni])
    gruppo.addProperty('App::PropertyInteger','CaviCalzaPrincipale').CaviCalzaPrincipale=numero_cavi
    gruppo.addProperty('App::PropertyLength','DiametroCalzaPrincipale').DiametroCalzaPrincipale=2*r
    gruppo.addProperty('App::PropertyString','RegolaDiametro').RegolaDiametro='D = 1.5 * diametro filo * sqrt(N) + 0.4 mm; minimo da calze.json. Stima visiva, non distinta elettrica.'
    gruppo_fpga=None
    if dedicati:
        gruppo_fpga=doc.addObject('App::DocumentObjectGroup','Cablaggio_Sensor_FPGA')
        gruppo_fpga.Label='Sensor J3 → FPGA (connettori e cavo)'
        gruppo_fpga.addProperty('App::PropertyBool','GeneratoCalze').GeneratoCalze=True
        gruppo.addObject(gruppo_fpga)
    for nome,forma,colore in pronti:
        o=doc.addObject('Part::Feature',nome);o.Shape=forma
        o.addProperty('App::PropertyBool','GeneratoCalze').GeneratoCalze=True
        o.addProperty('App::PropertyString','GruppoCinematico').GruppoCinematico='fisso'
        o.addProperty('App::PropertyString','Nota').Nota=('Mating: STEP Sullins originali, innesto4.9 mm. Cavetti e fasci: inviluppi geometrici, non simulazione flessibile. Fermacavi19x19x5 ufficiali, interni stimati.')
        if nome=='Mating_FPGA_Sensor':
            o.Nota+=" FPGA: posizione illustrativa su 14 pin vicini, senza assegnazione elettrica. Il guscio SFH11 puo interferire con i pin adiacenti dell'header lungo; tali interferenze restano segnalate."
        o.ViewObject.ShapeColor=colore;o.ViewObject.DisplayMode='Shaded'
        o.ViewObject.Deviation=.5
        o.ViewObject.AngularDeflection=28.5
        if nome in innesti:
            o.addProperty('App::PropertyString','InnestatoSu').InnestatoSu=innesti[nome]
            # Contatto dei pin elastici nei modelli originali: 0.67..1.05 mm3,
            # verificato con OpenCASCADE; collisioni oltre 1.25 restano segnalate.
            o.addProperty('App::PropertyFloat','VolumeContattoElettricoMax').VolumeContattoElettricoMax=1.25
        if nome in dedicati:
            o.Label={'Mating_FPGA_Sensor':'FPGA — Connettore femmina Sensor',
                     'Cavetti_FPGA_Sensor':'FPGA — 14 cavetti verso Sensor',
                     'Collegamento_Sensor_FPGA':'Sensor ↔ FPGA — Fascio dedicato'}[nome]
            gruppo_fpga.addObject(o)
        else:
            gruppo.addObject(o)
        o.ViewObject.Visibility=True
    doc.recompute()
    if dedicati:
        App.Console.PrintMessage('Sensor J3 → FPGA: connettore femmina, 14 cavetti e fascio dedicato generati nel gruppo Cablaggio_Sensor_FPGA.\n')
    App.Console.PrintMessage('Calza Human-Sensor: diametro%.1f, lunghezza asse%.1f mm, %d basi adesive3240707.\n'%(2*r,asse.Length,numero_fermacavi))

    totale_pin=sum(len(m['pin'])+len(m.get('pin_velocita', ())) for m in montaggi)
    App.Console.PrintMessage('Mating: %d connettori, %d cavetti da%.2f mm; raccolta %.1f mm dietro i terminali.\n'%(len(montaggi),totale_pin,cfg_mating['diametro_cavetto'],cfg_mating['raccolta_dietro_terminali']))
