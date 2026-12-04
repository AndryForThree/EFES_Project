"""Basetta aperta per due 09740 lunghi; quote banana riprese dal modello esistente."""
from pathlib import Path
import math
import FreeCAD as App
import Part

V=App.Vector


def quote():
    return dict(pannello=(38.,22.,2.5),altezza=25.,centri_banana=(-7.5,7.5),
                fissaggi=(-20.,20.),foro_montaggio=3.4,
                foro_banana=7.74,piani_banana=6.55,profondita_posteriore=18.55)


def struttura(p):
    lx, ly, t = p['pannello']
    h = p['altezza']
    montante, piede = 3.0, 3.0
    sotto_pannello = h - t
    base = Part.makeBox(lx, ly, t, V(-lx / 2, -ly / 2, sotto_pannello))
    for segno in (-1,1):
        x = lx / 2 - montante if segno > 0 else -lx / 2
        base = base.fuse(Part.makeBox(montante, ly, sotto_pannello + 0.2, V(x, -ly / 2, 0)))
        x_piede = x if segno > 0 else x - 5
        appoggio = Part.makeBox(8, 10, piede, V(x_piede, -5, 0))
        spigoli = [e for e in appoggio.Edges if e.BoundBox.ZLength > piede - 0.01]
        base = base.fuse(appoggio.makeFillet(2, spigoli))
    base = base.removeSplitter()

    def vicino(a, b):
        return abs(a - b) < 1e-5

    def raccorda(forma, raggio, seleziona):
        return forma.makeFillet(raggio, [e for e in forma.Edges if seleziona(e.BoundBox)])

    # Prima le giunzioni portanti, poi gli spigoli a vista. I fori si
    # ricavano sul solido raccordato così resta libero l'accesso verticale.
    base = raccorda(base, 1.9, lambda b: vicino(b.ZMin, sotto_pannello)
                    and vicino(b.YLength, ly) and vicino(abs(b.XMin), lx / 2 - montante))
    base = raccorda(base, 2.0, lambda b: vicino(b.ZMin, piede)
                    and vicino(b.YLength, 10) and vicino(abs(b.XMin), lx / 2))
    base = raccorda(base, 1.25, lambda b: vicino(b.ZLength, h) and vicino(abs(b.XMin), lx / 2))
    return raccorda(base, 0.7, lambda b: vicino(b.ZMin, h) and vicino(b.ZLength, 0))


def genera(doc, semplificato=False):
    p=quote(); h=p['altezza']; t=p['pannello'][2]
    base = struttura(p)
    for x in p['fissaggi']:
        base=base.cut(Part.makeCylinder(p['foro_montaggio']/2,3.4,V(x,0,-.2)))
        # Invito aperto per testa M3 e accesso verticale della brugola.
        base=base.cut(Part.makeCylinder(3.1,h-2.8,V(x,0,3)))
    for x in p['centri_banana']:
        # Due piani impediscono alla boccola di ruotare durante il serraggio.
        foro=Part.makeCylinder(p['foro_banana']/2,t+.4,V(x,0,h-t-.2)).common(
            Part.makeBox(10,p['piani_banana'],t+.4,V(x-5,-p['piani_banana']/2,h-t-.2)))
        base=base.cut(foro)
    if not semplificato:
        import Draft
        font=Path('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf')
        if not font.is_file():
            raise ValueError('Font richiesto per le scritte: '+str(font))
        for x,testo in zip(p['centri_banana'],('GND','12V')):
            obj=Draft.makeShapeString(String=testo,FontFile=str(font),Size=2.3,Tracking=0)
            doc.recompute()
            scritta=obj.Shape.copy(); bb=scritta.BoundBox
            scritta.translate(V(x-(bb.XMin+bb.XMax)/2,7-bb.YMin,h-.4))
            base=base.cut(scritta.extrude(V(0,0,.6)))
            doc.removeObject(obj.Name)
    oggetti=[]
    def aggiungi(nome,forma,colore):
        if not forma.isValid() or not forma.Solids:
            raise ValueError('Forma non valida: '+nome)
        o=doc.addObject('Part::Feature',nome);o.Shape=forma
        o.ViewObject.ShapeColor=colore;o.ViewObject.DisplayMode='Shaded'
        oggetti.append(o)
    aggiungi('Basetta_Banana',base.removeSplitter(),(.22,.30,.36))
    for x,colore,nome in zip(p['centri_banana'],((.025,.028,.035),(.8,.025,.02)),('GND','12V')):
        # Nessun filetto o zigrinatura: stessi ingombri del riferimento 09740.
        boccola=Part.makeCylinder(3.77,12.2,V(x,0,h-12.2)).common(
            Part.makeBox(10,6.35,12.4,V(x-5,-3.175,h-12.3)))
        aggiungi('Banana_'+nome+'_Isolante',Part.makeCylinder(5.46,4.86,V(x,0,h)).fuse(boccola),colore)
        cap=Part.makeCylinder(5.6,17,V(x,0,h+8.45)).cut(
            Part.makeCylinder(2.45,17.2,V(x,0,h+8.35)))
        aggiungi('Banana_'+nome+'_Manopola',cap,colore)
        metallo=Part.makeCylinder(2.4,20.59,V(x,0,h+4.86)).cut(
            Part.makeCylinder(2,13.2,V(x,0,h+12.45)))
        metallo=metallo.fuse(Part.makeCylinder(2.845/2,23.41,V(x,0,h-18.55)))
        aggiungi('Banana_'+nome+'_Contatto',metallo,(.76,.78,.81))
        if not semplificato:
            rondella=Part.makeCylinder(5.8,1,V(x,0,h-t-1)).cut(
                Part.makeCylinder(3.87,1.2,V(x,0,h-t-1.1)))
            r=11/math.sqrt(3)
            pts=[V(x+r*math.cos(i*math.pi/3),r*math.sin(i*math.pi/3),h-t-3.5) for i in range(6)]
            dado=Part.Face(Part.makePolygon(pts+[pts[0]])).extrude(V(0,0,2.5)).cut(
                Part.makeCylinder(3.87,2.7,V(x,0,h-t-3.6)))
            aggiungi('Banana_'+nome+'_Fissaggio',rondella.fuse(dado),(.67,.69,.72))
            for i,zz in enumerate((h-18.05,h-15.1)):
                r=2.5/math.cos(math.pi/6)
                pts=[V(x+r*math.cos(k*math.pi/3),r*math.sin(k*math.pi/3),zz) for k in range(6)]
                dado=Part.Face(Part.makePolygon(pts+[pts[0]])).extrude(V(0,0,2.45)).cut(
                    Part.makeCylinder(2.845/2,2.65,V(x,0,zz-.1)))
                aggiungi('Banana_'+nome+'_Dado_4_40_%d'%i,dado,(.67,.69,.72))

    return oggetti
