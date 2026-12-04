"""Prova di disposizione: una lastra ABS intera e una piattina HumanSide."""
from pathlib import Path
import importlib.util
import json
import FreeCAD as App
import Part

ROOT=Path(__file__).resolve().parent.parent


def carica(nome):
    s=importlib.util.spec_from_file_location(nome,ROOT/'lib'/(nome+'.py'))
    m=importlib.util.module_from_spec(s);s.loader.exec_module(m);return m


def genera(doc, vista='lavoro', mostra_ferramenta=False):
    if vista not in ('lavoro','render'): raise ValueError('Vista montaggio non valida.')
    c=json.loads((ROOT/'config/basette_abs.json').read_text())
    for o in list(doc.Objects):
        if getattr(o,'GeneratoBasetteABS',False): doc.removeObject(o.Name)
    if not c['attivo']: return
    V=App.Vector
    w,l=c['lastra'];s=c['spessore']
    if not (w>0 and l>0 and s>0): raise ValueError('Dimensioni ABS non valide.')
    x,y=c['principale']['origine_xy'];z=c['principale']['quota_inferiore']
    principale=Part.makeBox(w,l,s,V(x,-y-l,z))
    schede=json.loads((ROOT/'config/schede.json').read_text())
    human=next(b for b in schede['schede'] if b['nome']=='HumanSide')
    voce=schede['libreria'][human['tipo']]
    regole=carica('schede_config');pezzi=carica('libreria_pezzi')
    telaio=json.loads(doc.Dati_Sterzo.DatiJSON)['telaio']
    pcb=regole.leggi_pcb(ROOT/voce['pcb'])
    posa=regole.monta(human,pcb,telaio,voce['origine_step_kicad'])
    gradi=posa['rotazione_xyz']
    foro=pcb['fori']['H3'];ox,oy=voce['origine_step_kicad']
    punto=regole.ruota_xyz((foro['x']-ox,oy-foro['y'],0),gradi)
    hx,hy,hz=[a+b for a,b in zip(punto,posa['traslazione'])]
    piattina,_,colore=pezzi.piattina_forata(dict(numero_fori=c['ponte_human']['numero_fori'],
        larghezza=10,spessore=1,diametro_fori=3.5),10)
    piattina.translate(V(hx,hy,z+s))
    for n in c['ponte_human']['fori_fissaggio_abs']:
        bx=hx+(n-1)*10
        foro=Part.makeCylinder(1.7,s+2,V(bx,hy,z-1))
        if principale.common(foro).Volume<.001:
            raise ValueError('Attacco piattina HumanSide fuori ABS: rivedere la prova in basette_abs.json.')
        principale=principale.cut(foro)
    def aggiungi(nome,forma,colore):
        if not forma.isValid() or not forma.Solids: raise ValueError('Forma ABS non valida: '+nome)
        o=doc.addObject('Part::Feature',nome);o.Shape=forma
        o.addProperty('App::PropertyBool','GeneratoBasetteABS').GeneratoBasetteABS=True
        o.addProperty('App::PropertyString','GruppoCinematico').GruppoCinematico='fisso'
        o.addProperty('App::PropertyString','Nota').Nota='Prova di disposizione; attacchi al telaio e restanti fissaggi da definire.'
        o.ViewObject.ShapeColor=colore;o.ViewObject.DisplayMode='Shaded'
    montaggi=[]
    for scheda in schede['schede']:
        if not scheda['attiva']: continue
        v=schede['libreria'][scheda['tipo']]
        dati=regole.leggi_pcb(ROOT/v['pcb'])
        m=regole.monta(scheda,dati,telaio,v['origine_step_kicad'])
        for ref,f in dati['fori'].items():
            ox,oy=v['origine_step_kicad']
            p0=regole.ruota_xyz((f['x']-ox,oy-f['y'],0),m['rotazione_xyz'])
            centro=[a+b for a,b in zip(p0,m['traslazione'])]
            montaggi.append((scheda['nome']+'_'+ref,centro,1.6,
                scheda['nome']=='HumanSide' and ref=='H3'))
    accessori=json.loads((ROOT/'config/componenti.json').read_text())
    for componente in accessori['componenti']:
        if componente['nome']!='FPGA' or not componente['attivo']: continue
        obj=doc.getObject('Accessorio_FPGA')
        if obj is None: raise ValueError('Generare gli accessori prima dei fissaggi FPGA.')
        regole_accessori=carica('componenti_cad')
        posa_fpga=regole_accessori.posa_su_griglia(componente,list(obj.RiferimentoIngombro),
            telaio['passo'],list(obj.OrigineGriglia),telaio['segno_y'])
        for i,(fx,fy) in enumerate(((0,0),(81,0),(0,44),(81,44))):
            a=posa_fpga.multVec(V(fx,fy,0));b=posa_fpga.multVec(V(fx,fy,1.6))
            if abs(a.z-b.z)<1.5: raise ValueError('Montaggio PCB inclinato non previsto sui distanziali verticali.')
            montaggi.append(('FPGA_H%d' % (i+1),[a.x,a.y,min(a.z,b.z)],1.6,False))
    scorta=c['distanziali_schede']
    scelta=carica('distanziali_schede')
    disponibili={int(h):n for h,n in scorta['disponibili'].items()}
    distinta={}
    for nome,(cx,cy,quota),spessore_pcb,ponte in montaggi:
        fondo=z+s+(1 if ponte else 0)
        basso=z+s if ponte else z
        altezza=quota-fondo
        if altezza<=0: raise ValueError('Nessuna luce per distanziale: '+nome)
        if not ponte:
            if not (x+3<=cx<=x+w-3 and -y-l+3<=cy<=-y-3):
                raise ValueError('Foro scheda fuori ABS: '+nome)
            principale=principale.cut(Part.makeCylinder(1.7,s+2,V(cx,cy,z-1)))
        corpo,shim=scelta.scegli(altezza,disponibili)
        distinta[corpo]=distinta.get(corpo,0)+1
        if distinta[corpo]>disponibili[corpo]:
            raise ValueError('Distanziali F-F M2.5 da %d mm insufficienti.' % corpo)
        raggio=scorta['diametro_esterno_indicativo']/2
        dist=Part.makeCylinder(raggio,corpo,V(cx,cy,fondo+shim)).cut(
            Part.makeCylinder(1.25,corpo,V(cx,cy,fondo+shim)))
        aggiungi('Distanziale_M2_5_FF_%d_%s' % (corpo,nome),dist,(.88,.88,.82))
        if shim>1e-6:
            spessore=Part.makeCylinder(3.5,shim,V(cx,cy,fondo)).cut(
                Part.makeCylinder(1.4,shim,V(cx,cy,fondo)))
            aggiungi('Spessore_'+nome,spessore,(.35,.55,.72))
        if vista=='render' or mostra_ferramenta:
            lung_sopra,lung_sotto=scelta.viti_ff(corpo,spessore_pcb+.5,fondo-basso+shim+.5)
            for lato,lunghezza,faccia,verso in (
                ('Sopra',lung_sopra,quota+spessore_pcb,1),('Sotto',lung_sotto,basso,-1)):
                rondella=Part.makeCylinder(2.5,.5).cut(Part.makeCylinder(1.35,.5))
                rondella.Placement=App.Placement(V(cx,cy,faccia),App.Rotation(V(0,0,1),V(0,0,verso)))
                vite=Part.makeCylinder(1.25,lunghezza,V(0,0,-lunghezza)).fuse(Part.makeCylinder(2.25,2.5))
                vite=vite.cut(Part.makeBox(3,.6,.8,V(-1.5,-.3,1.8)))
                vite.Placement=App.Placement(V(cx,cy,faccia+verso*.5),App.Rotation(V(0,0,1),V(0,0,verso)))
                aggiungi(nome+'_Rondella_M2_5_'+lato,rondella,(.72,.74,.77))
                aggiungi(nome+'_Vite_M2_5x%d_' % lunghezza+lato,vite,(.72,.74,.77))
        App.Console.PrintMessage('%s: M2.5 F-F %d mm + spessore %.2f mm.\n' % (nome,corpo,shim))
    principale=carica('fissaggi_abs').genera(doc,carica('componenti_cad'),pezzi,aggiungi,principale,c,hx,hy)
    aggiungi('ABS_Principale_Prova',principale,(.64,.70,.78))
    aggiungi('Ponte_HumanSide_Piattina%d_Prova' % c['ponte_human']['numero_fori'],piattina,colore)
    App.Console.PrintMessage('Distanziali schede: '+', '.join('%d F-F M2.5 da %d mm' % (n,l) for l,n in sorted(distinta.items()))+'. Due viti per punto nel render; lunghezze nominali, scorta reale da confermare.\n')
    carica('montaggio_interlock').genera(doc,carica('componenti_cad'),pezzi,aggiungi,vista)
    carica('cablaggio_cad').genera(doc)
    doc.recompute()
    App.Console.PrintMessage('Prova ABS: lastra intera200x200; piattina11 sotto H3 HumanSide. Spessore ABS assunto3 mm. Attacchi della lastra al telaio ancora da definire.\n')
