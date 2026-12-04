"""Phoenix Contact WT-BASE LS HF 4 BK, 3240707.
Quote ufficiali: 19x19x5, foro4.2, fascetta<=4 mm; ABS nero, adesivo e vite.
https://www.phoenixcontact.com/en-us/products/cable-tie-wt-base-ls-hf-4-bk-3240707
Spessori locali, diametro rialzo, raccordi e altezza tunnel sono ricostruzioni.
L'adesivo e incluso nei 5 mm complessivi, non aggiunto all'ingombro.
"""
import FreeCAD as App
import Part

LATO=19.0
ALTEZZA=5.0
FORO=4.2
LARGHEZZA_PASSAGGIO=4.0


def forme():
    V=App.Vector
    adesivo=Part.makeBox(LATO,LATO,.5,V(-LATO/2,-LATO/2,0))
    base=Part.makeBox(LATO,LATO,1,V(-LATO/2,-LATO/2,.5))
    verticali=[e for e in base.Edges if e.BoundBox.ZLength>.99]
    base=base.makeFillet(.8,verticali)
    rialzo=Part.makeCylinder(7,3.5,V(0,0,1.5))
    bordo=[e for e in rialzo.Edges if abs(e.CenterOfMass.z-5)<1e-6]
    rialzo=rialzo.makeFillet(.4,bordo)
    base=base.fuse(rialzo)
    # Due tunnel incrociati: ingresso della fascetta dai quattro lati.
    a=Part.makeBox(20,4,1.5,V(-10,-2,1.5))
    b=Part.makeBox(4,20,1.5,V(-2,-10,1.5))
    base=base.cut(a.fuse(b))
    foro=Part.makeCylinder(FORO/2,5.2,V(0,0,-.1))
    return [('Adesivo',adesivo.cut(foro),(.12,.12,.13)),
            ('Corpo',base.cut(foro).removeSplitter(),(.025,.028,.032))]
