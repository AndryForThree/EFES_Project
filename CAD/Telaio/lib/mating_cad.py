"""STEP Sullins originali, saldature/uscite schematiche e raggruppamento comune."""
from pathlib import Path
import importlib.util
import json
import re
import FreeCAD as App
import Part

ROOT=Path(__file__).resolve().parent.parent
V=App.Vector


def modulo(nome):
    spec=importlib.util.spec_from_file_location(nome,ROOT/'lib'/(nome+'.py'))
    m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m


def femmina_standard(n,base):
    file=ROOT.parent/'Componenti/Sullins_SFH11/vendor'/('SFH11-PBPC-D'+n+'-ST-BK.step')
    forma=Part.read(str(file));b=forma.BoundBox
    forma.translate(V(-(b.XMin+b.XMax)/2,-b.YMax,-(b.ZMin+3)))
    forma.rotate(V(),V(0,0,1),180)
    forma.Placement=base.multiply(forma.Placement)
    return forma


def posa_accessorio(doc,nome):
    config=json.loads((ROOT/'config/componenti.json').read_text())
    c=next(c for c in config['componenti'] if c['nome']==nome)
    obj=doc.getObject('Accessorio_'+nome)
    if not c['attivo'] or obj is None or obj.ConfigurazionePosa!=json.dumps(c,sort_keys=True):
        raise ValueError('Aggiornare i componenti prima del cablaggio: '+nome)
    # Usa la stessa funzione di posa dell'importatore, senza ricostruire il CAD.
    regole=modulo('componenti_cad')
    telaio=json.loads(doc.Dati_Sterzo.DatiJSON)['telaio']
    return regole.posa_su_griglia(c,obj.RiferimentoIngombro,telaio['passo'],obj.OrigineGriglia,telaio.get('segno_y',1))


def collega_fpga(doc,sensore,c):
    posa=posa_accessorio(doc,'FPGA');candidati=[]
    # Coordinate locali degli header nel modello A90P. Sceglie 7 colonne contigue
    # vicine al Sensor: riferimento meccanico, nessuna assegnazione elettrica.
    for x,y,n,verticale in ((19,-1.4,23,False),(19,43,23,False),(74,8,12,True)):
        for k in range(n-6):
            cx=x+(1.27 if verticale else (k+3)*2.54)
            cy=y+((k+3)*2.54 if verticale else 1.27)
            centro=posa.multVec(V(cx,cy,-2.54))
            candidati.append(((centro-sensore['centro']).Length,cx,cy,verticale))
    _,x,y,verticale=min(candidati)
    vx=V(0,1,0) if verticale else V(1,0,0)
    vz=V(-1,0,0) if verticale else V(0,1,0)
    base=posa.multiply(App.Placement(V(x,y,-2.54),App.Rotation(vx,V(0,0,-1),vz,'XYZ')))
    pin=[(str(2*i+j+1),base.multVec(V((i-3)*2.54,11.7,z)),(i-3)*2.54,z)
         for i in range(7) for j,z in enumerate((-1.27,1.27))]
    offset,r=modulo('fascio_cavi').impacchetta(14,c['diametro_cavetto'])
    return dict(nome='FPGA_Sensor',pcb='Accessorio_FPGA',modello='SFH11-PBPC-D07-ST-BK',
        femmina=femmina_standard('07',base),pin=pin,offset=offset,raggio=r,
        centro=base.multVec(V(0,11.7+c['raccolta_dietro_terminali'],0)),
        direzione=base.Rotation.multVec(V(0,1,0)),asse_x=base.Rotation.multVec(V(1,0,0)),
        asse_z=base.Rotation.multVec(V(0,0,1)),destinazione='Sensor')


def prepara(doc):
    c=json.loads((ROOT/'config/mating.json').read_text())
    if not c['attivo']: return [],c
    if c['raccolta_dietro_terminali']<=0 or not 0<c['innesto_femmina']<6.4:
        raise ValueError('Distanza raccolta o innesto connettore non validi.')
    config=json.loads((ROOT/'config/schede.json').read_text())
    regole=modulo('schede_config');fascio=modulo('fascio_cavi')
    telaio=json.loads(doc.Dati_Sterzo.DatiJSON)['telaio']
    risultati=[];femmine={};maschi={}
    for scheda in config['schede']:
        if not scheda['attiva'] or scheda['nome'] not in c['schede']: continue
        obj=doc.getObject('PCB_'+scheda['nome'])
        if obj is None or obj.ConfigurazionePosa!=json.dumps(scheda,sort_keys=True):
            raise ValueError('Aggiornare le schede prima del cablaggio: '+scheda['nome'])
        voce=config['libreria'][scheda['tipo']];ox,oy=voce['origine_step_kicad']
        pcb=regole.leggi_pcb(ROOT/voce['pcb'])
        montaggio=regole.monta(scheda,pcb,telaio,voce['origine_step_kicad'])
        posa_scheda=App.Placement(V(*montaggio['traslazione']),App.Rotation(*reversed(montaggio['rotazione_xyz'])))
        for ref,conn in pcb['connettori'].items():
            match=re.fullmatch(r'SBH11-PBPC-D(05|07)-(RA|ST)-BK',conn['valore'])
            if match is None: continue
            n,tipo=match.groups();numero=2*int(n)
            if conn['lato']!='F.Cu' or len(conn['pin'])!=numero:
                raise ValueError('Lato o pin connettore non supportati: '+scheda['nome']+'/'+ref)
            modello=conn['modello']
            if modello['scala']!=[1.,1.,1.]: raise ValueError('Non scalare i modelli Sullins.')
            file=modello['file'].replace('${MY_3D_MODELS}',str(ROOT.parent.parent/'PCB/CustomLibs/3D'))
            file=Path(file)
            if not file.is_file(): raise ValueError('Modello maschio mancante: '+str(file))
            if file not in maschi: maschi[file]=Part.read(str(file))
            bb=maschi[file].BoundBox
            # Datum del produttore: centro file, fronte del box, centro verticale dei pin.
            fronte=V((bb.XMin+bb.XMax)/2,bb.YMax,bb.ZMax-4.4)
            posa_fp=App.Placement(V(conn['x']-ox,oy-conn['y'],1.6),App.Rotation(V(0,0,1),conn['rotazione']))
            posa_modello=App.Placement(V(*modello['offset']),App.Rotation(*[-v for v in reversed(modello['rotazione'])]))
            posa_maschio=posa_scheda.multiply(posa_fp).multiply(posa_modello)
            base=posa_maschio.multiply(App.Placement(fronte-V(0,c['innesto_femmina'],0),App.Rotation()))
            if n not in femmine:
                femmine[n]=femmina_standard(n,App.Placement())
            femmina=femmine[n].copy();femmina.Placement=base.multiply(femmina.Placement)
            dati=[]
            for pin in conn['pin']:
                p=posa_scheda.multiply(posa_fp).multVec(V(pin['xy'][0],-pin['xy'][1],0))
                raw=posa_maschio.inverse().multVec(p)
                dati.append((pin['numero'],raw))
            xs=sorted({round(p.x,5) for _,p in dati})
            if len(xs)!=int(n): raise ValueError('Passo pin discordante: '+ref)
            media_y=sum(p.y for _,p in dati)/numero
            pin=[]
            for nome,p in dati:
                col=min(range(len(xs)),key=lambda i:abs(xs[i]-p.x))
                zpin=(1.27 if p.y<media_y else -1.27) if tipo=='RA' else (1.27 if p.z>fronte.z else -1.27)
                xpin=(col-(int(n)-1)/2)*2.54
                pin.append((nome,base.multVec(V(xpin,11.7,zpin)),xpin,zpin))
            pin.sort(key=lambda p:(p[2],p[3]))
            centro=base.multVec(V(0,11.7+c['raccolta_dietro_terminali'],0))
            uscite,r=fascio.impacchetta(numero,c['diametro_cavetto'])
            risultati.append(dict(nome=scheda['nome']+'_'+ref,pcb='PCB_'+scheda['nome'],modello='SFH11-PBPC-D'+n+'-ST-BK',
                femmina=femmina,pin=pin,centro=centro,offset=uscite,raggio=r,
                direzione=base.Rotation.multVec(V(0,1,0)),asse_x=base.Rotation.multVec(V(1,0,0)),
                asse_z=base.Rotation.multVec(V(0,0,1))))
    collegamento=c['collegamento_fpga']
    nome_sensor=collegamento['scheda']+'_'+collegamento['connettore']
    for m in risultati:
        m['destinazione']='FPGA' if m['nome']==nome_sensor else 'calza'
    sensori=[m for m in risultati if m['destinazione']=='FPGA']
    if len(sensori)!=1:
        raise ValueError('Collegamento FPGA non generato: manca il connettore '+nome_sensor+'. Controllare mating.json e il PCB Sensor.')
    risultati.append(collega_fpga(doc,sensori[0],c))
    velocita=c.get('collegamento_velocita')
    if velocita and doc.getObject('Accessorio_Velocita_simulata') is not None:
        connettore=next((m for m in risultati if m['nome']==velocita['connettore']),None)
        if connettore is None:
            raise ValueError('Connettore RoadSide del potenziometro velocità mancante.')
        pin={p[0]:p for p in connettore['pin']}
        connettore['pin_velocita']=[pin[n] for n in velocita['pin']]
        connettore['pin']=[p for p in connettore['pin'] if p[0] not in velocita['pin']]
        connettore['offset'],connettore['raggio']=fascio.impacchetta(len(connettore['pin']),c['diametro_cavetto'])
    return risultati,c


def tubo_anelli(campioni,raggi):
    """Sezioni circolari con orientamento continuo, unite senza sweep globale."""
    profili=[];asse_x=None
    for (centro,tangente),r in zip(campioni,raggi):
        n=tangente*(1/tangente.Length)
        if asse_x is None:
            ref=V(0,0,1) if abs(n.z)<.9 else V(1,0,0)
            asse_x=ref.cross(n)
        else:
            asse_x=asse_x-n*asse_x.dot(n)
        if asse_x.Length<1e-8: raise ValueError('Orientamento tubo degenere.')
        asse_x=asse_x*(1/asse_x.Length)
        asse_y=n.cross(asse_x)
        profilo=Part.Wire([Part.makeCircle(r)])
        profilo.Placement=App.Placement(centro,App.Rotation(asse_x,asse_y,n,'XYZ'))
        profili.append(profilo)
    forma=Part.makeLoft(profili,True,True)
    if not forma.isValid() or not forma.Solids: raise ValueError('Tubo ad anelli non valido.')
    return forma


def tubo_bezier(poli,raggio):
    # Otto intervalli bastano per la rappresentazione del cablaggio.
    a,b,c,d=poli;campioni=[]
    for i in range(9):
        t=i/8;u=1-t
        centro=a*(u**3)+b*(3*u*u*t)+c*(3*u*t*t)+d*(t**3)
        tangente=(b-a)*(3*u*u)+(c-b)*(6*u*t)+(d-c)*(3*t*t)
        campioni.append((centro,tangente))
    return tubo_anelli(campioni,[raggio]*len(campioni))


def geometrie(montaggi,c,segmenti,z_calza):
    fascio=modulo('fascio_cavi');pronti=[]
    for m in montaggi:
        nome=m['nome'];centro=m['centro'];out=m['direzione']
        pronti.append(('Mating_'+nome,m['femmina'],(.075,.075,.08)))
        fili=[]
        for (pin,start,_,_), (x,z) in zip(m['pin'],m['offset']):
            fine=centro+m['asse_x']*x+m['asse_z']*z
            fili.append(tubo_bezier([start,start+out*3,fine-out*3,fine],c['diametro_cavetto']/2))
        pronti.append(('Cavetti_'+nome,Part.makeCompound(fili),(.26,.43,.58)))
        if m['destinazione']!='calza': continue
        p=fascio.piu_vicino((centro.x,-centro.y),segmenti)
        arrivo=V(p[0],-p[1],z_calza)
        distanza=(arrivo-centro).Length
        if distanza<2*m['raggio']: raise ValueError('Raccolta troppo vicina alla calza: '+nome)
        # Il ramo incontra la calza con una curva, lasciando rettilinee le uscite saldate.
        controllo=centro+out*min(15,distanza/3)
        fine=centro+(arrivo-centro)*.75
        pronti.append(('Fascio_'+nome,tubo_bezier([centro,controllo,fine,arrivo],m['raggio']),(.31,.33,.36)))
    dedicati={m['nome']:m for m in montaggi if m['destinazione']!='calza'}
    if dedicati:
        a=next(m for m in dedicati.values() if m['destinazione']=='FPGA')
        b=dedicati['FPGA_Sensor']
        p,q=a['centro'],b['centro'];l=max(10,(q-p).Length/2)
        pronti.append(('Collegamento_Sensor_FPGA',tubo_bezier(
            [p,p+a['direzione']*l,q+b['direzione']*l,q],a['raggio']),(.31,.33,.36)))
    return pronti


def speaker(doc,c,segmenti,z_calza):
    posa=posa_accessorio(doc,'Speaker_con_supporto')
    # Uscite locali nominali configurate con il supporto speaker.
    obj=doc.getObject('Accessorio_Speaker_con_supporto')
    if len(obj.UsciteCavi)!=6: raise ValueError('Rigenerare il telaio per aggiornare i fili speaker.')
    start=[posa.multVec(V(*obj.UsciteCavi[i:i+3])) for i in (0,3)]
    out=posa.Rotation.multVec(V(0,1,0));asse=posa.Rotation.multVec(V(1,0,0))
    centro=(start[0]+start[1])*.5+out*c['raccolta_dietro_terminali']
    offset,r=modulo('fascio_cavi').impacchetta(2,c['diametro_cavetto'])
    offset=sorted(offset,reverse=True)
    asse_z=posa.Rotation.multVec(V(0,0,1))
    pronti=[]
    for i,(p,(x,z)) in enumerate(zip(start,offset)):
        fine=centro+asse*x+asse_z*z
        pronti.append(('Cavetto_Speaker_'+str(i+1),tubo_bezier(
            [p,p+out*3,fine-out*3,fine],c['diametro_cavetto']/2),
            (.65,.015,.015) if i==0 else (.025,.025,.03)))
    xy=modulo('fascio_cavi').piu_vicino((centro.x,-centro.y),segmenti)
    fine=V(xy[0],-xy[1],z_calza)
    pronti.append(('Fascio_Speaker',tubo_bezier([centro,centro+out*10,
        centro+(fine-centro)*.75,fine],r),(.31,.33,.36)))
    return pronti
