"""Generatore condiviso della basetta GA25; quote preliminari come nell'esempio originale."""
from pathlib import Path
import importlib.util
import math
import FreeCAD as App
import Part


def genera(doc, parametri=None):
    parametri = {} if parametri is None else parametri
    # Per vedere le due estremita della corsa, usare -5 oppure +5 e rieseguire.
    spostamento_slitta = parametri.get('spostamento_slitta', 0.0)
    corsa_utile = parametri.get('corsa_utile', 10.0)
    alleggerisci = parametri.get('alleggerisci', True)
    spessore_tetto_base = parametri.get('spessore_tetto_base', 4.0) # Materiale continuo sotto il piano di scorrimento.
    # Giochi TOTALI rispetto al dado M3 nominale: 0.05 mm per faccia dell'esagono.
    gioco_chiave_dado = parametri.get('gioco_chiave_dado', 0.10)
    gioco_altezza_dado = parametri.get('gioco_altezza_dado', 0.20)
    gioco_radiale_culle = parametri.get('gioco_radiale_culle', 0.10)
    sovrapposizione_culla_parete = parametri.get('sovrapposizione_culla_parete', 0.6) # Giunzione piena, senza il precedente spazio da 3 mm.
    raggio_angoli_piastrine = parametri.get('raggio_angoli_piastrine', 2.0)
    raggio_bordi = parametri.get('raggio_bordi', 0.4)
    raggio_raccordi_piede = parametri.get('raggio_raccordi_piede', 1.2)
    mostra_motore = parametri.get('mostra_motore', True)
    mostra_ferramenta = parametri.get('mostra_ferramenta', True)
    mostra_piastra = parametri.get('mostra_piastra', True)
    trasparenza_base = parametri.get('trasparenza_base', 55)
    trasparenza_slitta = parametri.get('trasparenza_slitta', 25)
    passaggi_fascette = parametri.get('passaggi_fascette',True)
    larghezza_fascetta = float(parametri.get('larghezza_fascetta',2.5))
    spessore_fascetta = float(parametri.get('spessore_fascetta',1.0))

    cartella = Path(__file__).resolve().parent
    V = App.Vector
    spec = importlib.util.spec_from_file_location('pezzi_motore', cartella.parent/'Telaio/lib/libreria_pezzi.py')
    pezzi = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(pezzi)

    rialzo_base = float(parametri.get('rialzo_base', 0.0))
    if rialzo_base < 0:
        raise ValueError('Il rialzo della base non puo essere negativo.')
    altezza_base = 7.0+rialzo_base
    spessore_supporto = float(parametri.get('spessore_supporto_inferiore',1.0))
    vite_fissa = next(l for l in (10,12,16,20,30) if l >= 8.9+rialzo_base+spessore_supporto-1)
    gioco_verticale = .2
    spessore_slitta = 3.0
    z_slitta = altezza_base+gioco_verticale
    z_sopra_slitta = z_slitta+spessore_slitta
    quota_asse = z_sopra_slitta+13.5
    foro_m3 = 3.4
    quota_dado = 1.5+rialzo_base
    altezza_dado = 2.4
    chiave_dado = 5.5
    chiave_tasca = chiave_dado+gioco_chiave_dado
    z_tasca = quota_dado-gioco_altezza_dado/2
    h_tasca = altezza_dado+gioco_altezza_dado
    posizioni_bloccaggio = [(x, y) for x in (15, 35) for y in (-18, 18)]
    if not -corsa_utile/2 <= spostamento_slitta <= corsa_utile/2:
        raise ValueError('spostamento_slitta deve essere tra -5 e +5 mm.')
    if not 0 < sovrapposizione_culla_parete < 3:
        raise ValueError('La culla deve sovrapporsi alla parete senza attraversarne la faccia frontale.')

    oggetti = []
    raccordi_eseguiti = []


    def aggiungi(nome, forma, colore, trasparenza=0):
        forma = forma.removeSplitter()
        if not forma.isValid() or not forma.Solids:
            raise ValueError('Geometria non valida: '+nome)
        o = doc.addObject('Part::Feature', nome)
        o.Label = nome.replace('_', ' ')
        o.Shape = forma
        o.ViewObject.ShapeColor = colore
        o.ViewObject.Transparency = trasparenza
        o.ViewObject.DisplayMode = 'Flat Lines'
        oggetti.append(o)
        return o


    def esagono(x, y, z, chiave, h):
        r = chiave/math.sqrt(3)
        p = [V(x+r*math.cos(math.pi/6+i*math.pi/3),
               y+r*math.sin(math.pi/6+i*math.pi/3), z) for i in range(6)]
        return Part.Face(Part.makePolygon(p+[p[0]])).extrude(V(0, 0, h))


    def raccorda(forma, raggio, bordi, descrizione):
        if not bordi:
            raise ValueError('Nessuno spigolo per il raccordo: '+descrizione)
        nuova = forma.makeFillet(raggio, bordi)
        if not nuova.isValid() or len(nuova.Solids) != len(forma.Solids):
            raise ValueError('Raccordo non valido: '+descrizione)
        raccordi_eseguiti.append(descrizione)
        return nuova


    def piastrina(lunghezza, larghezza, altezza, x, y, z):
        forma = Part.makeBox(lunghezza, larghezza, altezza, V(x, y, z))
        verticali = [e for e in forma.Edges if e.BoundBox.ZLength > altezza-.001]
        forma = raccorda(forma, raggio_angoli_piastrine, verticali, 'Angoli piastrina')
        contorno = [e for e in forma.Edges if e.BoundBox.ZLength < 1e-6]
        return raccorda(forma, raggio_bordi, contorno, 'Bordi piastrina')


    def vuoto_arrotondato(x0, x1, y0, y1, z, h, raccordo_tetto=False):
        forma = Part.makeBox(x1-x0, y1-y0, h, V(x0, y0, z))
        bordi = [e for e in forma.Edges if e.BoundBox.ZLength > h-.001]
        forma = raccorda(forma, 2, bordi, 'Angoli tasca alleggerimento')
        if raccordo_tetto:
            bordi = [e for e in forma.Edges if e.BoundBox.ZLength < 1e-6
                     and abs(e.BoundBox.ZMin-(z+h)) < 1e-6]
            forma = raccorda(forma, .6, bordi, 'Raccordo interno tetto tasca')
        return forma


    def culla_motore(x, lunghezza, raggio):
        forma = Part.makeBox(lunghezza, 28, quota_asse-z_sopra_slitta, V(x, -14, z_sopra_slitta))
        verticali = [e for e in forma.Edges if e.BoundBox.ZLength > quota_asse-z_sopra_slitta-.001]
        forma = raccorda(forma, .8, verticali, 'Angoli culla')
        forma = forma.cut(Part.makeCylinder(raggio, lunghezza+.2, V(x-.1, 0, quota_asse), V(1, 0, 0)))
        bordi = []
        for e in forma.Edges:
            b = e.BoundBox
            arco_sede = hasattr(e.Curve, 'Radius') and abs(e.Curve.Radius-raggio) < 1e-6
            lato_superiore = b.YLength < 1e-6 and b.ZLength < 1e-6 and abs(b.ZMin-quota_asse) < 1e-6 and b.XLength > 5
            if arco_sede or lato_superiore:
                bordi.append(e)
        return raccorda(forma, .3, bordi, 'Bordi superiori e imbocchi culla')


    def raccordo_piede(x, verso, y0, lunghezza):
        # Raccordo concavo costruito per estrusione: aggiunge materiale alla radice.
        r = raggio_raccordi_piede
        xmin = x if verso > 0 else x-r
        blocco = Part.makeBox(r, lunghezza, r, V(xmin, y0, z_sopra_slitta))
        vuoto = Part.makeCylinder(r, lunghezza+.2,
            V(x+verso*r, y0-.1, z_sopra_slitta+r), V(0, 1, 0))
        return blocco.cut(vuoto)


    def rinforzo_diagonale(y):
        punti = [V(-12, y, z_sopra_slitta), V(-2.8, y, z_sopra_slitta),
                 V(-2.8, y, quota_asse+6)]
        forma = Part.Face(Part.makePolygon(punti+[punti[0]])).extrude(V(0, 3, 0))
        # Arrotonda i vertici del triangolo lungo lo spessore del rinforzo.
        bordi = [e for e in forma.Edges if e.BoundBox.YLength > 2.999
                 and e.BoundBox.XLength < 1e-6 and e.BoundBox.ZLength < 1e-6]
        return raccorda(forma, .6, bordi, 'Vertici rinforzo diagonale')


    def asola(x, y, z, h):
        r, c = foro_m3/2, corsa_utile/2
        return Part.makeBox(2*c, 2*r, h, V(x-c, y-r, z)).fuse(
            Part.makeCylinder(r, h, V(x-c, y, z))).fuse(
            Part.makeCylinder(r, h, V(x+c, y, z)))


    def rondella(x, y, z):
        return Part.makeCylinder(3.5, .5, V(x, y, z)).cut(
            Part.makeCylinder(1.6, .5, V(x, y, z)))


    def vite(x, y, sotto_testa, lunghezza):
        # Vite verticale con testa sopra e gambo rivolto verso il basso.
        gambo = Part.makeCylinder(1.5, lunghezza, V(x, y, sotto_testa-lunghezza))
        testa = Part.makeCylinder(2.75, 3, V(x, y, sotto_testa))
        brugola = esagono(x, y, sotto_testa+1.5, 2.5, 1.6)
        return gambo.fuse(testa.cut(brugola))


    # Piastra di riferimento 9x5: centri su griglia 10 mm, spessore indicativo 1 mm.
    if mostra_piastra:
        piastra = Part.makeBox(90, 50, 1, V(-25, -25, -1))
        for x in range(-20, 61, 10):
            for y in range(-20, 21, 10):
                piastra = piastra.cut(Part.makeCylinder(1.75, 1.2, V(x, y, -1.1)))
        aggiungi('Riferimento_Piastra_9x5', piastra, (.66, .69, .72), 65)

    # Base 78x50: spazio ai rinforzi anteriori, entro la piastra 9x5.
    # I quattro fissaggi alla piastra restano (0/50, +/-20).
    base = piastrina(78, 50, altezza_base, -18, -25, 0)
    fissaggi_base = [(x, y) for x in (0, 50) for y in (-20, 20)]
    for x, y in fissaggi_base:
        base = base.cut(Part.makeCylinder(foro_m3/2, altezza_base+.2, V(x, y, -.1)))
        # Testa e rondella incassate a filo: la slitta passa sopra.
        base = base.cut(Part.makeCylinder(3.6, 3.6, V(x, y, 3.5+rialzo_base)))

    # Quattro sedi indipendenti, inserimento laterale e tetto da 3 mm.
    for x, y in posizioni_bloccaggio:
        base = base.cut(Part.makeCylinder(foro_m3/2, altezza_base+.2, V(x, y, -.1)))
        base = base.cut(esagono(x, y, z_tasca, chiave_tasca, h_tasca))
        base = base.cut(Part.makeBox(chiave_tasca, 8, h_tasca,
            V(x-chiave_tasca/2, -26 if y < 0 else 18, z_tasca)))
    volume_base_prima = base.Volume
    if alleggerisci:
        # Tre tasche aperte sotto; due traverse piene da 6 mm a X=15 e X=35.
        # Fasce laterali da 14 mm: dadi, canali e viti della piastra restano circondati da pieno.
        profondita = altezza_base-spessore_tetto_base
        if profondita <= .6 or spessore_tetto_base < 3:
            raise ValueError('Alleggerimento base: conservare almeno 3 mm di tetto e profondita oltre 0.6 mm.')
        for x0, x1 in ((-14, 12), (18, 32), (38, 56)):
            base = base.cut(vuoto_arrotondato(x0, x1, -11, 11, -.5, profondita+.5, True))
        base = base.removeSplitter()
        if not base.isValid() or len(base.Solids) != 1:
            raise ValueError('La base alleggerita deve rimanere un unico solido valido.')
    volume_tolto_base = volume_base_prima-base.Volume
    obj_base = aggiungi('Base_fissa_arancione', base, (.95, .43, .08), trasparenza_base)
    obj_base.addProperty('App::PropertyString', 'Montaggio').Montaggio = '4 M3x%d passanti alla piastra; 4 normali dadi M3 intrappolati, inseriti lateralmente.' % vite_fissa
    obj_base.addProperty('App::PropertyString', 'SediDadi').SediDadi = 'Chiave %.2f mm, gioco totale %.2f mm; altezza sede %.2f mm.' % (chiave_tasca, gioco_chiave_dado, h_tasca)

    # Slitta 68x44, allungata solo davanti per appoggiare i due rinforzi.
    slitta = piastrina(68, 44, spessore_slitta, -13, -22, z_slitta)
    for x, y in posizioni_bloccaggio:
        slitta = slitta.cut(asola(x, y, z_slitta-.1, spessore_slitta+.2))
    bordo_asole = []
    for e in slitta.Edges:
        b = e.BoundBox
        if b.ZLength > 1e-6:
            continue
        for x, y in posizioni_bloccaggio:
            if (b.XMin >= x-corsa_utile/2-foro_m3/2-1e-6
                    and b.XMax <= x+corsa_utile/2+foro_m3/2+1e-6
                    and b.YMin >= y-foro_m3/2-1e-6 and b.YMax <= y+foro_m3/2+1e-6):
                bordo_asole.append(e)
                break
    slitta = raccorda(slitta, .25, bordo_asole, 'Imbocchi quattro asole')
    volume_piano_prima = slitta.Volume
    if alleggerisci:
        # Finestra aperta tra le culle, lontana dai piedi e dalle quattro asole.
        slitta = slitta.cut(vuoto_arrotondato(21, 30, -9, 9, z_slitta-.5, spessore_slitta+1))
        bordi = [e for e in slitta.Edges if e.BoundBox.ZLength < 1e-6
                 and e.BoundBox.XMin >= 21-1e-6 and e.BoundBox.XMax <= 30+1e-6
                 and e.BoundBox.YMin >= -9-1e-6 and e.BoundBox.YMax <= 9+1e-6]
        slitta = raccorda(slitta, .25, bordi, 'Imbocchi finestra tra le culle')
    volume_tolto_slitta = volume_piano_prima-slitta.Volume

    # Parete frontale, irrigidita da due triangoli sul lato opposto al motore.
    parete = Part.makeBox(3, 30, quota_asse-z_sopra_slitta+8, V(-3, -15, z_sopra_slitta))
    verticali = [e for e in parete.Edges if e.BoundBox.ZLength > quota_asse-z_sopra_slitta+7.999]
    parete = raccorda(parete, .8, verticali, 'Angoli parete frontale')
    superiori = [e for e in parete.Edges if e.BoundBox.ZLength < 1e-6 and abs(e.BoundBox.ZMin-(quota_asse+8)) < 1e-6]
    parete = raccorda(parete, raggio_bordi, superiori, 'Bordo superiore parete')
    parete = parete.cut(Part.makeCylinder(4.25, 3.2, V(-3.1, 0, quota_asse), V(1, 0, 0)))
    for y in (-8.5, 8.5):
        parete = parete.cut(Part.makeCylinder(1.6, 3.2, V(-3.1, y, quota_asse), V(1, 0, 0)))
    # La prima culla arriva alla parete e vi entra di 0.6 mm per una fusione solida.
    # L'estremita posteriore resta a X=18: asole e accessi alle viti non cambiano.
    culla_anteriore = culla_motore(-sovrapposizione_culla_parete,
                                 18+sovrapposizione_culla_parete, 12.5+gioco_radiale_culle)
    culla_posteriore = culla_motore(34, 15, 12.2+gioco_radiale_culle)
    slitta = slitta.fuse(parete).fuse(culla_anteriore).fuse(culla_posteriore)
    for y in (-15, 12):
        slitta = slitta.fuse(rinforzo_diagonale(y))
    # Raccordi alle radici esposte; la radice anteriore ora e interna alla parete.
    for x, verso in ((18, 1), (34, -1), (49, 1)):
        slitta = slitta.fuse(raccordo_piede(x, verso, -14, 28))
    # Libera il volume del motore anche dai raccordi aggiunti ai piedi.
    slitta = slitta.cut(Part.makeCylinder(12.5+gioco_radiale_culle, 21,
                                        V(0, 0, quota_asse), V(1, 0, 0)))
    slitta = slitta.cut(Part.makeCylinder(12.2+gioco_radiale_culle, 32,
                                        V(21, 0, quota_asse), V(1, 0, 0)))
    if passaggi_fascette:
        # Fascetta interamente nella slitta mobile: la corsa non ne cambia il serraggio.
        # Centri sfalsati dalle asole M3 anche agli estremi della corsa (+/-5).
        larghezza_passaggio = larghezza_fascetta+1.0
        altezza_passaggio = spessore_fascetta+.6
        z_passaggio = z_slitta+1.1
        centri_fascette = (4.0,46.0)
        if min(larghezza_fascetta,spessore_fascetta)<=0:
            raise ValueError('Le dimensioni della fascetta devono essere positive.')
        if larghezza_passaggio>3.8 or altezza_passaggio>1.7:
            raise ValueError('Passaggi previsti per fascette fino a 2.8 x 1.1 mm; allargare la slitta per misure maggiori.')
        # Al centro della culla anteriore rimangono almeno 1.1 mm sotto e 1.1 sopra.
        if quota_asse-(12.5+gioco_radiale_culle)-(z_passaggio+altezza_passaggio)<1.1-1e-6:
            raise ValueError('Il passaggio fascetta assottiglia troppo il fondo della culla.')
        # Sezione YZ: arco circolare sotto il motore e uscite tangenti nei fianchi.
        # L'estradosso al centro resta alla profondita del precedente tunnel.
        r_esterno = quota_asse-z_passaggio
        r_interno = r_esterno-altezza_passaggio
        raggio_passaggio = (r_esterno+r_interno)/2
        angolo = math.radians(65)
        # Tutta la sezione finale deve superare il fianco Y=14, con 0.5 mm di margine.
        estensione = (14.5-r_interno*math.sin(angolo))/math.cos(angolo)
        for x in centri_fascette:
            x0 = x-larghezza_passaggio/2
            def punto(raggio,theta):
                return V(x0,raggio*math.sin(theta),quota_asse-raggio*math.cos(theta))
            oe,od = punto(r_esterno,-angolo),punto(r_esterno,angolo)
            ie,id = punto(r_interno,-angolo),punto(r_interno,angolo)
            tangente_d = V(0,math.cos(angolo),math.sin(angolo))*estensione
            tangente_s = V(0,-math.cos(angolo),math.sin(angolo))*estensione
            oe_f,od_f = oe+tangente_s,od+tangente_d
            ie_f,id_f = ie+tangente_s,id+tangente_d
            bordi = [
                Part.Arc(oe,punto(r_esterno,0),od).toShape(),
                Part.makeLine(od,od_f), Part.makeLine(od_f,id_f), Part.makeLine(id_f,id),
                Part.Arc(id,punto(r_interno,0),ie).toShape(),
                Part.makeLine(ie,ie_f), Part.makeLine(ie_f,oe_f), Part.makeLine(oe_f,oe)]
            passaggio = Part.Face(Part.Wire(bordi)).extrude(V(larghezza_passaggio,0,0))
            if not passaggio.isValid() or len(passaggio.Solids)!=1:
                raise ValueError('Passaggio curvo fascetta non valido a X=%.1f.' % x)
            slitta = slitta.cut(passaggio)
    slitta = slitta.removeSplitter()
    if not slitta.isValid() or len(slitta.Solids) != 1:
        raise ValueError('La slitta rinforzata deve essere un unico solido valido.')
    slitta.translate(V(spostamento_slitta, 0, 0))
    obj_slitta = aggiungi('Slitta_motore_blu', slitta, (.12, .43, .83), trasparenza_slitta)
    obj_slitta.addProperty('App::PropertyLength', 'CorsaUtile').CorsaUtile = corsa_utile
    obj_slitta.addProperty('App::PropertyString', 'Regolazione').Regolazione = 'Allentare le quattro viti superiori M3x10, traslare +/-5 mm, riserrare.'
    obj_slitta.addProperty('App::PropertyString', 'Rinforzi').Rinforzi = 'Culla anteriore continua con la parete, culla posteriore, due triangoli esterni, raccordi R1.2 alle radici esposte.'
    obj_slitta.addProperty('App::PropertyString', 'Fascette').Fascette = (
        '2 fascette %.1f x %.1f mm; passaggio curvo %.1f x %.1f, raggio medio %.1f; uscite nei fianchi, X locali 4 e 46.' %
        (larghezza_fascetta,spessore_fascetta,larghezza_fascetta+1,spessore_fascetta+.6,raggio_passaggio)
        if passaggi_fascette else 'Passaggi fascette disattivati.')

    metallo = (.74, .76, .79)
    if mostra_ferramenta:
        for i, (x, y) in enumerate(fissaggi_base, 1):
            aggiungi('Vite_base_%d_M3x%d' % (i,vite_fissa), vite(x, y, 4+rialzo_base, vite_fissa), metallo)
            aggiungi('Rondella_base_%d_sopra' % i, rondella(x, y, 3.5+rialzo_base), metallo)
            aggiungi('Rondella_base_%d_sotto' % i, rondella(x, y, -spessore_supporto-.5), metallo)
            z_dado_base = -spessore_supporto-2.9
            aggiungi('Dado_base_%d_M3' % i, esagono(x, y, z_dado_base, 5.5, 2.4).cut(
                Part.makeCylinder(1.5, 2.4, V(x, y, z_dado_base))), metallo)
        for i, (x, y) in enumerate(posizioni_bloccaggio, 1):
            aggiungi('Dado_intrappolato_%d_M3' % i, esagono(x, y, quota_dado, chiave_dado, altezza_dado).cut(
                Part.makeCylinder(1.5, altezza_dado, V(x, y, quota_dado))), (.36, .73, .48))
            aggiungi('Rondella_regolazione_%d' % i, rondella(x, y, z_sopra_slitta), metallo)
            aggiungi('Vite_regolazione_%d_M3x10' % i, vite(x, y, z_sopra_slitta+.5, 10), metallo)
        for i, y in enumerate((-8.5, 8.5), 1):
            v = vite(0, 0, 0, 6)
            v.Placement = App.Placement(V(spostamento_slitta-3, y, quota_asse),
                                         App.Rotation(V(0, 0, -1), V(1, 0, 0)))
            aggiungi('Vite_frontale_%d_M3x6' % i, v, metallo)

    if mostra_motore:
        rot = App.Rotation(V(0, 0, 1), V(-1, 0, 0))
        for nome, (forma, colore) in pezzi.componenti_ga25({}).items():
            forma.Placement = App.Placement(V(spostamento_slitta, 0, quota_asse), rot).multiply(forma.Placement)
            aggiungi('GA25_'+nome, forma, colore)

    # Controlli delle quote della prova; filetti illustrativi, non modellati.
    assert abs(corsa_utile+foro_m3-13.4) < 1e-6
    assert z_sopra_slitta+.5-10 > 0  # Viti regolazione non raggiungono la piastra.
    assert z_sopra_slitta+.5-10 < quota_dado
    assert altezza_base-(z_tasca+h_tasca) >= 3-1e-6
    assert 35-15-(corsa_utile+foro_m3) >= 6
    assert 18-3.5-14 >= .5  # Rondelle esterne alla culla su tutta la corsa.
    assert 12-(8.5+2.75) >= .75  # Teste e utensile delle viti frontali liberi dai triangoli.
    assert -13-corsa_utile/2 >= -18 and 55+corsa_utile/2 <= 60
    assert 18-chiave_tasca/math.sqrt(3)-11 >= 3  # Pieno fra tasche inferiori e sedi dadi.
    assert 21-(18+raggio_raccordi_piede) >= 1.5
    assert (34-raggio_raccordi_piede)-30 >= 2
    doc.recompute()
    App.Console.PrintMessage('ESEMPIO: base 78x50, slitta 68x44; corsa 10 mm, asole 13.4x3.4.\n')
    App.Console.PrintMessage('Culla anteriore unita alla parete, culla posteriore e due rinforzi esterni; raccordi applicati: %d operazioni.\n' % len(raccordi_eseguiti))
    App.Console.PrintMessage('4 asole e 4 dadi intrappolati: sedi chiave %.2f mm, gioco totale %.2f mm.\n' % (chiave_tasca, gioco_chiave_dado))
    App.Console.PrintMessage('4 M3x%d, 4 M3x10, 2 M3x6, 8 dadi M3, 12 rondelle M3. Quote da verificare prima di stampare.\n' % vite_fissa)
    App.Console.PrintMessage('Altezza asse %.1f mm sopra la piastra: accoppiamento alle coniche da integrare in seguito.\n' % quota_asse)
    volume_tolto = volume_tolto_base+volume_tolto_slitta
    volume_finale = obj_base.Shape.Volume+obj_slitta.Shape.Volume
    App.Console.PrintMessage('Alleggerimento geometrico: %.2f cm3 rimossi, %.1f%% del volume dei due pezzi prima delle tasche.\n' %
        (volume_tolto/1000, 100*volume_tolto/(volume_finale+volume_tolto)))
    return dict(oggetti=oggetti, base=obj_base, slitta=obj_slitta, quota_asse=quota_asse,
                asse_motore=[-1, 0, 0], faccia_riduttore=[spostamento_slitta, 0, quota_asse],
                attacchi_base=[list(p)+[0] for p in fissaggi_base],
                ingombro_base=[-18, -25, 0, 60, 25, altezza_base],
                stampati=[obj_base, obj_slitta])
