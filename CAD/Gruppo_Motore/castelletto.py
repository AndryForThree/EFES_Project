"""Torre stampata a quattro colonne: solo cilindri, anelli e bracci rettilinei."""
import math
from collections import Counter
import FreeCAD as App
import Part

V = App.Vector
METALLO = (.70, .73, .77)
STAMPA = (.18, .52, .76)


def genera(doc, pezzi, aggiungi, p):
    viti = Counter()
    trasparenza = p['trasparenza']
    def posa(nome, forma, origine, normale=(0, 0, 1), colore=METALLO,rotazione=None):
        forma = forma.copy()
        rotazione = App.Rotation(V(0,0,1),V(*normale)) if rotazione is None else rotazione
        forma.Placement = App.Placement(V(*origine),rotazione)
        return aggiungi(nome, forma, colore)

    def anello(re, ri, h):
        return Part.makeCylinder(re, h).cut(Part.makeCylinder(ri, h+.2, V(0, 0, -.1)))

    def esagono(chiave, h):
        r = chiave/math.sqrt(3)
        punti = [V(r*math.cos(i*math.pi/3), r*math.sin(i*math.pi/3), 0) for i in range(6)]
        return Part.Face(Part.makePolygon(punti+[punti[0]])).extrude(V(0, 0, h))

    def bullone(nome, faccia, normale, spessore):
        # Faccia esterna del pacco; normale verso testa. Dadi normali, h 2.4 mm.
        minimo = spessore+1+2.4+1  # Due rondelle e almeno 1 mm oltre il dado.
        lunghezza = next((l for l in (12, 16, 20, 30) if l >= minimo), None)
        if lunghezza is None:
            raise ValueError('Pacco troppo alto per le viti previste: '+nome)
        viti[lunghezza] += 1
        origine, n = V(*faccia), V(*normale)
        def locale(etichetta, forma, z):
            o = origine+n*z
            posa(nome+'_'+etichetta, forma, (o.x, o.y, o.z), normale)
        vite = Part.makeCylinder(1.5, lunghezza, V(0, 0, -lunghezza)).fuse(
            Part.makeCylinder(2.75, 3))
        vite = vite.cut(esagono(2.5, 1.5).translated(V(0, 0, 1.6)))
        locale('M3x%d' % lunghezza, vite, .5)
        locale('Rondella_Testa', anello(3.5, 1.6, .5), 0)
        locale('Rondella_Dado', anello(3.5, 1.6, .5), -spessore-.5)
        locale('Dado', esagono(5.5, 2.4).cut(Part.makeCylinder(1.5, 2.5)), -spessore-2.9)


    z_basso, z_alto = p['quota_inferiore'], p['quota_superiore']
    h = p['spessore_cuscinetto']
    gioco_assiale = p['gioco_assiale_sede']
    r_anelli,r_colonne,r_bordi = p['raccordo_anelli'],p['raccordo_colonne'],p['raccordo_bordi']
    operazioni_raccordo = []
    if min(r_anelli,r_colonne,r_bordi) < 0:
        raise ValueError('I raggi dei raccordi devono essere non negativi.')
    apertura = p['apertura_spallamenti']/2
    sede = (p['diametro_cuscinetto']+p['gioco_sede'])/2
    z_disco = p['quota_disco']
    raggio_manovella = p['raggio_manovella']
    fase_manovella = p['fase_manovella']
    rot_manovella = App.Rotation(V(0,0,1),fase_manovella)
    if not math.isfinite(raggio_manovella) or raggio_manovella<=0 or not math.isfinite(fase_manovella):
        raise ValueError('Raggio e fase della manovella non validi.')
    z_giunto, l_giunto = p['quota_giunto'], p['lunghezza_giunto']
    fine_asse = z_giunto+l_giunto/2-.5
    inizio_albero_pot = z_giunto+l_giunto/2+.5
    inizio_filetto = inizio_albero_pot+p['albero_pot']
    corpo_z = inizio_filetto+7
    piano_pot = corpo_z-4  # Ripiano 3 mm e rondella 1 mm.
    colonne = [(x, y) for x in p['colonne_x'] for y in p['colonne_y']]
    if p['lato_colonne_corte'] not in (-1,1):
        raise ValueError('lato_colonne_corte deve essere +1 oppure -1.')
    y_corto = max(p['colonne_y']) if p['lato_colonne_corte']==1 else min(p['colonne_y'])
    y_intero = min(p['colonne_y']) if p['lato_colonne_corte']==1 else max(p['colonne_y'])
    r_col = p['diametro_colonne']/2
    altezza_collare = p['altezza_collari']
    r_collare = p['diametro_collari']/2
    interfaccia = z_alto-4
    if len(colonne) != 4 or len(set(colonne)) != 4:
        raise ValueError('Servono due coordinate X e due Y distinte per le quattro colonne.')
    if any(abs(y) < 30 or abs(x/10-round(x/10)) > 1e-6 for x,y in colonne):
        raise ValueError('Piedi: X sulla griglia 10 mm, colonne Y esterne almeno a +/-30 mm.')
    if not r_collare < apertura < p['diametro_cuscinetto']/2:
        raise ValueError('Verificare i diametri degli spallamenti dei cuscinetti.')
    if min(math.hypot(x,y)-r_col for x,y in colonne) <= 26:
        raise ValueError('Le colonne devono lasciare almeno 1 mm al disco D50.')
    if z_disco-2 < z_alto+h+gioco_assiale/2+2+.5+3+1.5-1e-6:
        raise ValueError('Lasciare almeno 1.5 mm fra piattina e teste delle viti del cuscinetto.')
    if z_giunto < z_disco+p['altezza_mozzo_disco']+1:
        raise ValueError('Il giunto deve restare sopra il mozzo del disco capovolto.')
    if piano_pot <= z_giunto+l_giunto:
        raise ValueError('Il giunto non deve entrare nel ripiano del potenziometro.')

    def raccorda(forma,raggio,spigoli,nome):
        if raggio == 0:
            return forma
        if not spigoli:
            raise ValueError('Spigoli non trovati per '+nome)
        try:
            nuova = forma.makeFillet(raggio,spigoli)
        except Exception as exc:
            raise ValueError('Raccordo %s, R%.2f: %s' % (nome,raggio,exc)) from exc
        if not nuova.isValid() or len(nuova.Solids)!=1:
            raise ValueError('Raccordo non valido: %s, R%.2f' % (nome,raggio))
        operazioni_raccordo.append(nome)
        return nuova

    def angoli_verticali(forma,altezza,raggio,nome):
        spigoli = [e for e in forma.Edges if abs(e.BoundBox.ZLength-altezza)<1e-6
                    and e.BoundBox.XLength<1e-6 and e.BoundBox.YLength<1e-6]
        return raccorda(forma,raggio,spigoli,nome)

    def cilindro_bordi(raggio,altezza,posizione,nome):
        forma = Part.makeCylinder(raggio,altezza,V(*posizione))
        circolari = [e for e in forma.Edges if isinstance(e.Curve,Part.Circle)]
        return raccorda(forma,r_bordi,circolari,nome)

    def radice_colonna(x,y,z,verso,impronta):
        # Raccordo concavo circolare esatto: cilindro meno toro, ritagliato
        # sull'appoggio. Non dipende dagli indici degli spigoli dopo le unioni.
        if r_colonne == 0:
            return None
        z_min = z if verso>0 else z-r_colonne
        z_toro = z+r_colonne if verso>0 else z-r_colonne
        forma = Part.makeCylinder(r_col+r_colonne,r_colonne,V(x,y,z_min)).cut(
            Part.makeTorus(r_col+r_colonne,r_colonne,V(x,y,z_toro)))
        forma = forma.common(impronta)
        if not forma.isValid() or not forma.Solids:
            raise ValueError('Raccordo radice colonna non valido a %s,%s,%s' % (x,y,z))
        operazioni_raccordo.append('radice colonna')
        return forma

    def profilo_portante(centro_r,altezza,z,attacchi,nome):
        spessore = min(4,altezza)
        # Prima un profilo a spessore costante, come nella torre volante:
        # evita che il raccordo finisca sul gradino del bossaggio centrale.
        forme = [Part.makeCylinder(centro_r,spessore,V(0,0,z))]
        for x,y in attacchi:
            forme.append(braccio(x,y,z,spessore))
        forma = forme[0].multiFuse(forme[1:]).removeSplitter()
        if not forma.isValid():
            raise ValueError('Profilo pieno non valido: '+nome)
        # Stesso criterio del Supporto Volante: spigoli verticali agli innesti
        # anello/bracci, prima di fori, sedi cuscinetti e montanti.
        innesti = [e for e in forma.Edges if abs(e.BoundBox.ZLength-spessore)<1e-5
                   and abs(e.Length-spessore)<1e-5
                   and abs(math.hypot(e.CenterOfMass.x,e.CenterOfMass.y)-centro_r)<1e-4]
        if r_anelli>0 and len(innesti)!=2*len(attacchi):
            raise ValueError('Innesti anello/bracci non riconosciuti: '+nome)
        forma = raccorda(forma,r_anelli,innesti,nome+' radici bracci')
        perimetri = [e for e in forma.Edges if e.BoundBox.ZLength<1e-6]
        forma = raccorda(forma,r_bordi,perimetri,nome+' bordi esterni')
        if altezza>spessore:
            sovrapposizione = max(2*r_bordi,.1)
            boss = cilindro_bordi(centro_r,altezza-spessore+sovrapposizione,
                (0,0,z+spessore-sovrapposizione),nome+' bossaggio centrale')
            forma = forma.fuse(boss)
            if not forma.isValid():
                raise ValueError('Bossaggio raccordato non valido: '+nome)
        return forma

    def braccio(x, y, z, spessore, larghezza=8):
        forma = Part.makeBox(math.hypot(x,y), larghezza, spessore, V(0,-larghezza/2,z))
        forma.rotate(V(), V(0,0,1), math.degrees(math.atan2(y,x)))
        return forma

    def diagonale_con_testa(a,foro,z_piano):
        # UN solo profilo estruso: l'asta inclinata diventa direttamente la testa.
        # Nessun accoppiamento fra solidi che si toccano solo lungo uno spigolo.
        ax,ay,az = a
        fx,fy = foro
        d = math.hypot(fx-ax,fy-ay)
        ux,uy = (fx-ax)/d,(fy-ay)/d
        collo = d-10  # Foro 10 mm dopo l'inizio della testa, 5 mm prima della punta.
        if collo<=0 or z_piano-4<=az+4:
            raise ValueError('Spazio insufficiente per la diagonale continua con testa piatta.')
        def punto(s,z):
            return V(ax+ux*s+uy*4,ay+uy*s-ux*4,z)
        sezione = [(0,az+4),(collo,z_piano),(d+5,z_piano),
                   (d+5,z_piano-4),(collo,z_piano-4),(0,az-4)]
        punti = [punto(s,z) for s,z in sezione]
        asta = Part.Face(Part.makePolygon(punti+[punti[0]])).extrude(V(-uy*8,ux*8,0))
        if not asta.isValid() or len(asta.Solids)!=1:
            raise ValueError('Profilo diagonale/testa non valido.')
        # Due soli raccordi al cambio di pendenza; le facce di serraggio restano piane.
        centri = [V(ax+ux*collo,ay+uy*collo,z) for z in (z_piano,z_piano-4)]
        spigoli = [e for e in asta.Edges if abs(e.Length-8)<1e-5 and
                   any((e.CenterOfMass-c).Length<1e-5 for c in centri)]
        if r_colonne>0 and len(spigoli)!=2:
            raise ValueError('Raccordi del collo della diagonale non riconosciuti.')
        asta = raccorda(asta,r_colonne,spigoli,'collo diagonale continua')
        # La linguetta del coperchio coincide con la testa, non la supera a sbalzo.
        coperchio = Part.makeBox(15,8,3,V(0,-4,z_piano))
        coperchio = angoli_verticali(coperchio,3,r_colonne,'punta piano pot')
        coperchio.rotate(V(),V(0,0,1),math.degrees(math.atan2(uy,ux)))
        coperchio.translate(V(ax+ux*collo,ay+uy*collo,0))
        return asta,coperchio

    # Una torre unica: gambe, piedini, piano inferiore e piano superiore.
    # Il ripiano del potenziometro resta separato per inserire asse e disco dall'alto.
    pieni_torre = []
    tagli_finali = []
    pieni_superiori = []
    tagli_superiori = []

    def unisci(forme, nome):
        forma = forme[0].multiFuse(forme[1:]) if len(forme)>1 else forme[0]
        if not forma.isValid():
            raise ValueError('Torre non valida dopo unione: '+nome)
        return forma

    def sottrai(forma, utensile, nome):
        nuova = forma.cut(utensile)
        if not nuova.isValid():
            raise ValueError('Torre non valida dopo taglio: '+nome)
        return nuova
    quota_scavalco = 8.6  # Longheroni: ali alte fino a Z=8, luce verticale 0.6 mm.
    bordo_scarico_longherone = 26.5
    appoggio_metallico_z = -2.0  # Piattina e ala piana: 1 mm ciascuna.
    cima_piedi = quota_scavalco+4
    x_min, x_max = min(p['colonne_x'])-10, max(p['colonne_x'])+10
    fissaggi = p['viti_pattini_x']
    if (len(set(fissaggi)) < 2 or any(abs(x/10-round(x/10)) > 1e-6 or
            not x_min+5 <= x <= x_max-5 for x in fissaggi)):
        raise ValueError('Pattini: almeno due fissaggi distinti sulla griglia, dentro il pattino.')
    for sy in (-1,1):
        # Pattino continuo lungo X, con ala di appoggio interna e colonna esterna.
        # La cava per l'ala metallica sara sottratta insieme agli altri tagli finali.
        bordo_esterno = max(abs(y) for y in p['colonne_y'])+r_col+1
        pattino = Part.makeBox(x_max-x_min,bordo_esterno-16,cima_piedi,
                               V(x_min,16 if sy>0 else -bordo_esterno,0))
        pattino = angoli_verticali(pattino,cima_piedi,r_colonne,'angoli pattino')
        pieni_torre.append(pattino)
        # La luce rettangolare è aperta in alto e confluisce nello scarico del
        # longherone. Il piede Ø9 scende fino allo spallamento a z_basso.
        inizio_luce = 15.0
        altezza_luce = cima_piedi+1-z_basso
        luce_coperchio = Part.makeBox(10.0, bordo_scarico_longherone-inizio_luce,
            altezza_luce, V(-5, inizio_luce if sy>0 else -bordo_scarico_longherone, z_basso))
        luce_coperchio = angoli_verticali(luce_coperchio,altezza_luce,0.5,'angoli scarico coperchio basso')
        tagli_finali.append(('scarico rettangolare coperchio basso %s' % sy, luce_coperchio))
        for x in fissaggi:
            foro_y = sy*20
            # Evitare che foro e sede coperchio lascino un setto troppo sottile.
            if abs(x) < 5+1.7+1:
                raise ValueError('Fissaggio pattino troppo vicino al coperchio basso.')
            tagli_finali.append(('foro pattino %s,%s' % (x,sy),
                Part.makeCylinder(1.7,cima_piedi+.2,V(x,foro_y,-.1))))
            bullone('Pattino_%s_%s' % (x,sy),(x,foro_y,appoggio_metallico_z),
                    (0,0,-1),cima_piedi-appoggio_metallico_z)
    for x, y in colonne:
        # Troncone basso e troncone alto separati dal ripiano del secondo cuscinetto.
        pieni_torre.append(Part.makeCylinder(r_col,interfaccia,V(x,y,0)))
        impronta = Part.makeBox(x_max-x_min,bordo_esterno-16,r_colonne+.1,
            V(x_min,16 if y>0 else -bordo_esterno,cima_piedi))
        radice = radice_colonna(x,y,cima_piedi,1,impronta)
        if radice is not None:
            pieni_torre.append(radice)
        # Sul fianco aperto il pilastro termina ESATTAMENTE sul piano alto
        # del ripiano (interfaccia+4), senza monconi o raccordi sopra quel piano.
        if y != y_corto:
            inizio_colonna_alta = interfaccia+3.5
            gamba = Part.makeCylinder(r_col,piano_pot-inizio_colonna_alta,V(x,y,inizio_colonna_alta))
            bordo_top = [e for e in gamba.Edges if e.BoundBox.ZLength<1e-6
                         and abs(e.CenterOfMass.z-piano_pot)<1e-5]
            pieni_superiori.append(raccorda(gamba,r_bordi,bordo_top,'bordo colonna'))
            radice = radice_colonna(x,y,interfaccia+4,1,
                                   braccio(x,y,interfaccia+4,r_colonne+.1))
            if radice is not None:
                k = 1-10/math.hypot(x,y)
                radice = radice.cut(Part.makeCylinder(4.2,r_colonne+.2,
                    V(x*k,y*k,interfaccia+3.9)))
                pieni_superiori.append(radice)
        pieni_superiori.append(Part.makeCylinder(r_col,4,V(x,y,interfaccia)))
        # Vite sul braccio radiale GIA presente nel secondo livello.
        # Il pilastro offre solo l'appoggio rettilineo sotto quel braccio.
        r = math.hypot(x,y)
        vite_x,vite_y = x*(1-10/r),y*(1-10/r)
        appoggio = Part.makeBox(15,8,4,V(0,-4,interfaccia-4))
        appoggio = angoli_verticali(appoggio,4,r_colonne,'angoli appoggio radiale')
        appoggio.rotate(V(),V(0,0,1),math.degrees(math.atan2(-y,-x)))
        appoggio.translate(V(x,y,0))
        pieni_torre.append(appoggio)
        impronta = appoggio.copy()
        impronta.translate(V(0,0,-r_colonne))
        radice = radice_colonna(x,y,interfaccia-4,-1,impronta)
        if radice is not None:
            radice = radice.cut(Part.makeCylinder(4.2,r_colonne+.2,
                V(vite_x,vite_y,interfaccia-4-r_colonne-.1)))
            pieni_torre.append(radice)
        tagli_finali.append(('foro appoggio radiale %s,%s' % (x,y),
            Part.makeCylinder(1.7,4.2,V(vite_x,vite_y,interfaccia-4.1))))
        tagli_superiori.append(('foro braccio radiale %s,%s' % (x,y),
            Part.makeCylinder(1.7,4.2,V(vite_x,vite_y,interfaccia-.1))))
        bullone('Giunzione_Secondo_Livello_%s_%s' % (x,y),
                (vite_x,vite_y,interfaccia+4),(0,0,1),8)

    # Il piano pot e' un anello compatto, sorretto dietro dai due montanti e
    # davanti da due diagonali che convergono vicino all'anello, non ai vecchi angoli.
    arrivo_y = math.copysign(p['appoggi_pot_oltre_centro'],y_corto)
    partenza_z = z_alto+h+3+p['rialzo_partenza_diagonali']
    if p['appoggi_pot_oltre_centro'] < 0 or math.hypot(18,arrivo_y) >= 26:
        raise ValueError('Gli appoggi delle diagonali devono restare collegati all anello del pot.')
    if p['rialzo_partenza_diagonali'] < 0 or partenza_z >= piano_pot-4:
        raise ValueError('La partenza delle diagonali deve restare sotto il loro punto di arrivo.')
    attacchi_pot = [(x,y_intero) for x in p['colonne_x']]+[(-18,arrivo_y),(18,arrivo_y)]
    fori_pot = []
    linguette_coperchio = []
    for x in (-18,18):
        retro_x = min(p['colonne_x']) if x<0 else max(p['colonne_x'])
        pieni_superiori.append(cilindro_bordi(r_col+r_colonne,8,(retro_x,y_intero,partenza_z-4),
                                             'rinforzo innesto diagonale'))
        asta,coperchio = diagonale_con_testa((retro_x,y_intero,partenza_z),(x,arrivo_y),piano_pot)
        pieni_superiori.append(asta)
        linguette_coperchio.append(coperchio)
        fori_pot.append((x,arrivo_y))
        tagli_superiori.append(('foro testa diagonale '+str(x),
            Part.makeCylinder(1.7,4.2,V(x,arrivo_y,piano_pot-4.1))))
    # Ai due montanti posteriori resta il semplice appoggio radiale usato sotto.
    for x in p['colonne_x']:
        y = y_intero
        k = 1-10/math.hypot(x,y)
        fx,fy = x*k,y*k
        appoggio = Part.makeBox(15,8,4,V(0,-4,piano_pot-4))
        appoggio = angoli_verticali(appoggio,4,r_colonne,'angoli appoggio pot')
        appoggio.rotate(V(),V(0,0,1),math.degrees(math.atan2(-y,-x)))
        appoggio.translate(V(x,y,0))
        pieni_superiori.append(appoggio)
        impronta = appoggio.copy()
        impronta.translate(V(0,0,-r_colonne))
        radice = radice_colonna(x,y,piano_pot-4,-1,impronta)
        if radice is not None:
            radice = radice.cut(Part.makeCylinder(4.2,r_colonne+.2,
                V(fx,fy,piano_pot-4-r_colonne-.1)))
            pieni_superiori.append(radice)
        fori_pot.append((fx,fy))
        tagli_superiori.append(('foro appoggio pot %s,%s' % (x,y),
            Part.makeCylinder(1.7,4.2,V(fx,fy,piano_pot-4.1))))

    for alto, z in ((False,z_basso),(True,z_alto)):
        nome = 'Cuscinetto_Alto' if alto else 'Cuscinetto_Basso'
        fondo = z-4 if alto else 0
        piano_sede = z-gioco_assiale/2 if alto else z
        cima = piano_sede+h+gioco_assiale
        corpi = [profilo_portante(10,cima-fondo,fondo,colonne,nome)]
        cap = cilindro_bordi(10,2,(0,0,cima),nome+' bordo coperchio')
        tagli_corpo = tagli_superiori if alto else tagli_finali
        if not alto:
            # Due bracci diritti e due piedi: niente tasche per dadi nel supporto basso.
            base_orecchie = Part.makeBox(9,40,z_basso,V(-4.5,-20,0))
            corpi.append(angoli_verticali(base_orecchie,z_basso,r_bordi,'angoli base cuscinetto basso'))
            ponte_cap = Part.makeBox(9,40,2,V(-4.5,-20,cima))
            ponte_cap = angoli_verticali(ponte_cap,2,r_bordi,'angoli coperchio basso')
            cap = cap.fuse(ponte_cap)
        for y in ((-12,12) if alto else (-20,20)):
            if alto:
                corpi.append(Part.makeCylinder(5,cima-fondo,V(0,y,fondo)))
                cap = cap.fuse(cilindro_bordi(5,2,(0,y,cima),nome+' orecchia'))
                pacco = cima+2-fondo
            else:
                corpi.append(Part.makeCylinder(4.5,z_basso,V(0,y,0)))
                cap = cap.fuse(cilindro_bordi(4.5,cima+2-z_basso,(0,y,z_basso),nome+' piede coperchio'))
                # Vite passante dalla testa sopra il coperchio al dado sotto
                # tutta la carpenteria, senza tasca nel pattino stampato.
                pacco = cima+2-appoggio_metallico_z
            tagli_corpo.append((nome+' foro coperchio '+str(y),
                Part.makeCylinder(1.7,cima-fondo+2.2,V(0,y,fondo-.1))))
            cap = cap.cut(Part.makeCylinder(1.7,cima+2-fondo+.2,V(0,y,fondo-.1)))
            bullone(nome+'_Coperchio_'+str(y),(0,y,cima+2),(0,0,1),pacco)
        tagli_corpo.append((nome+' sede cuscinetto',
            Part.makeCylinder(sede,cima-piano_sede+.1,V(0,0,piano_sede))))
        if not alto:
            labbro = anello(sede-.1,apertura,gioco_assiale).translated(V(0,0,z+h))
            cap = cap.fuse(labbro)
        cap = cap.cut(Part.makeCylinder(apertura,cima-fondo+2.2,V(0,0,fondo-.1)))
        (pieni_superiori if alto else pieni_torre).extend(corpi)
        aggiungi(nome+'_Coperchio',cap.removeSplitter(),(.95,.5,.15),trasparenza)
        posa(nome+'_624',anello(p['diametro_cuscinetto']/2,2,h),(0,0,z))
    # Un solo corpo pieno, poi ogni vuoto UNA volta. Nessuna rifinitura topologica
    # removeSplitter sulla torre: non serve per questo studio di geometria semplice.
    torre = unisci(pieni_torre,'colonne, piedi e ripiani')
    torre = sottrai(torre,Part.makeCylinder(apertura,piano_pot+.2,V(0,0,-.1)),
                    'passaggio centrale')
    # Scarichi continui per le ali verticali: 0.5 mm ai lati e 0.6 mm sopra.
    # Rimuovono anche l'eventuale bordo delle colonne e dei bracci inferiori.
    for sy in (-1,1):
        scarico = Part.makeBox(max(p['colonne_x'])-min(p['colonne_x'])+20,
            2,quota_scavalco+.1,V(min(p['colonne_x'])-10,
                                 bordo_scarico_longherone-2 if sy>0 else -bordo_scarico_longherone,-.1))
        torre = sottrai(torre,scarico,'scarico longherone '+str(sy))
    for nome,taglio in tagli_finali:
        torre = sottrai(torre,taglio,nome)
    if len(torre.Solids) != 1:
        raise ValueError('La torre deve essere un unico solido: controllare colonne e bracci.')
    aggiungi('Torre_Stampata_4_Colonne',torre,STAMPA,trasparenza)
    superiore = unisci(pieni_superiori,'secondo livello e colonne alte')
    superiore = sottrai(superiore,Part.makeCylinder(apertura,piano_pot+.2,V(0,0,-.1)),
                        'passaggio asse livello smontabile')
    for nome,taglio in tagli_superiori:
        superiore = sottrai(superiore,taglio,nome)
    if len(superiore.Solids) != 1:
        raise ValueError('Il secondo livello smontabile deve essere un solo solido.')
    aggiungi('Secondo_Livello_Smontabile',superiore,(.27,.56,.77),trasparenza)

    # Anello compatto e due soli bracci verso i montanti posteriori.
    ripiano = profilo_portante(22,3,piano_pot,[(x,y) for x,y in attacchi_pot if y==y_intero],
                                'ripiano potenziometro')
    for x,y in attacchi_pot:
        if y == y_intero:
            ripiano = ripiano.fuse(cilindro_bordi(r_col,3,(x,y,piano_pot),'bordo appoggio pot'))
    for linguetta in linguette_coperchio:
        ripiano = ripiano.fuse(linguetta)
    for x,y in fori_pot:
        ripiano = ripiano.cut(Part.makeCylinder(1.7,3.2,V(x,y,piano_pot-.1)))
        bullone('Ripiano_Pot_%s_%s' % (x,y),(x,y,piano_pot+3),(0,0,1),7)
    ripiano = ripiano.cut(Part.makeCylinder((p['filetto_pot']+1)/2,3.2,V(0,0,piano_pot-.1)))
    aggiungi('Ripiano_Potenziometro',ripiano.removeSplitter(),(.22,.65,.48),trasparenza)

    # Distanziali e collari localizzano assialmente il solo cuscinetto inferiore.
    for nome,z,altezza in (('Inferiore',-2,z_basso+1.95),('Superiore',z_basso+h,2+gioco_assiale+.5)):
        posa('Spessore_Anello_Interno_'+nome,anello(3,2.05,altezza),(0,0,z))
    for nome,z in (('Inferiore',-2-altezza_collare),('Superiore',z_basso+h+2+gioco_assiale+.5)):
        collare = anello(r_collare,2.05,altezza_collare).cut(
            Part.makeCylinder(1.5,r_collare+1,V(0,0,altezza_collare/2),V(1,0,0)))
        posa('Collare_'+nome,collare,(0,0,z),colore=(.08,.085,.095))
        grano = Part.makeCylinder(1.5,3,V(r_collare-3,0,z+altezza_collare/2),V(1,0,0))
        grano = grano.cut(Part.makeBox(.7,.55,3.2,V(r_collare-.5,-.275,z+altezza_collare/2-1.6)))
        aggiungi('Vite_Taglio_Collare_'+nome,grano,METALLO)
    disco,_,colore = pezzi.disco_forato_mozzo(dict(raggio=25,spessore=1,
        diametro_mozzo=12,altezza_mozzo=p['altezza_mozzo_disco'],foratura_circolare=True),10)
    if raggio_manovella < 25-1.75:
        # Foro Q teorico, come nel telaio precedente: mai spostare il punto del simulatore.
        disco = disco.cut(Part.makeCylinder(1.75,1.2,V(raggio_manovella,0,-.1)))
    posa('Disco_Comando_50mm',disco,(0,0,z_disco),colore=colore,
         rotazione=rot_manovella.multiply(App.Rotation(V(1,0,0),180)))
    leva,_,_ = pezzi.piattina_diametrale(dict(fori_prima=2,
        fori_dopo=max(6,math.ceil(raggio_manovella/10))),10)
    leva = leva.cut(Part.makeCylinder(1.75,1.2,V(raggio_manovella,0,-.1)))
    leva.rotate(V(),V(0,0,1),fase_manovella)
    leva.translate(V(0,0,z_disco-2))
    aggiungi('Piattina9_Diametrale_Sterzo',leva,METALLO)
    for x in (-20,20):
        c = rot_manovella.multVec(V(x,0,z_disco-2))
        bullone('Disco_Leva_'+str(x),(c.x,c.y,c.z),(0,0,-1),2)
    c = rot_manovella.multVec(V(2,0,z_disco+5))
    n = rot_manovella.multVec(V(1,0,0))
    posa('Grano_Mozzo_Disco',Part.makeCylinder(1.5,4),(c.x,c.y,c.z),(n.x,n.y,n.z))

    # Giunto fotografato: D20 x 25, gole esterne cosmetiche (non dentatura/elica funzionale).
    d = p['diametro_giunto']
    giunto = Part.makeCylinder(d/2,l_giunto)
    giunto = giunto.cut(Part.makeCylinder(2,l_giunto/2+.1,V(0,0,-.1)))
    giunto = giunto.cut(Part.makeCylinder(3,l_giunto/2+.1,V(0,0,l_giunto/2)))
    for i in range(5):
        giunto = giunto.cut(anello(d/2+.1,d/2-.45,.35).translated(V(0,0,8+i*2)))
    for zz in (4,l_giunto-4):
        for n in (V(1,0,0),V(0,1,0)):
            giunto = giunto.cut(Part.makeCylinder(1.5,d/2+1,V(0,0,zz),n))
            punto = V(0,0,z_giunto+zz)+n*(d/2-3)
            posa('Grano_Giunto_%s_%s' % (zz,n.x),Part.makeCylinder(1.5,3),
                 (punto.x,punto.y,punto.z),(n.x,n.y,n.z),(.07,.07,.08))
    posa('Giunto_Flessibile_4_6_20x25',giunto,(0,0,z_giunto))
    inizio_asse = -3-altezza_collare
    posa('Asse_Verticale_4mm',Part.makeCylinder(2,fine_asse-inizio_asse),(0,0,inizio_asse))

    # Potenziometro da pannello: dettagli riconoscibili; quote corpo/filetto NON verificate.
    albero = Part.makeCylinder(3,p['albero_pot']).cut(
        Part.makeBox(2,8,p['albero_pot']+.2,V(2.5,-4,-.1)))
    posa('Potenziometro_Albero6_Con_Piatto',albero,(0,0,inizio_albero_pot))
    boccola = anello(p['filetto_pot']/2,3.05,7)
    # Tre gole leggere suggeriscono il filetto senza modellare un'elica.
    for zz in (1,3,5):
        boccola = boccola.cut(anello(p['filetto_pot']/2+.1,p['filetto_pot']/2-.2,.35).translated(V(0,0,zz)))
    posa('Potenziometro_Boccola_Filettata_STIMATA',boccola,(0,0,inizio_filetto))
    posa('Potenziometro_Rondella_STIMATA',anello(7,p['filetto_pot']/2+.2,1),(0,0,piano_pot+3))
    posa('Potenziometro_Dado_STIMATO',esagono(12,2.5).cut(
        Part.makeCylinder(p['filetto_pot']/2,2.6)),(0,0,piano_pot-3))
    r = p['diametro_pot']/2
    posa('Potenziometro_Corpo_Metallico_STIMATO',Part.makeCylinder(r,p['altezza_pot']-3),
         (0,0,corpo_z),colore=(.66,.68,.71))
    posa('Potenziometro_Fondello_Isolante_STIMATO',Part.makeCylinder(r,3),
         (0,0,corpo_z+p['altezza_pot']-3),colore=(.28,.12,.07))
    for i in (-1,0,1):
        linguetta = Part.makeBox(2,8,.7,V(i*5-1,r-2,corpo_z+p['altezza_pot']-2))
        linguetta = linguetta.cut(Part.makeCylinder(.65,1,V(i*5,r+4,corpo_z+p['altezza_pot']-2.1)))
        aggiungi('Potenziometro_Terminale_'+str(i),linguetta,(.76,.65,.39))
        posa('Potenziometro_Ribattino_'+str(i),Part.makeCylinder(.9,.4),
             (i*5,r-1,corpo_z+p['altezza_pot']),colore=(.75,.73,.64))
    App.Console.PrintMessage('Raccordi struttura: %d operazioni, R anelli %.2f, R radici %.2f, R bordi %.2f mm.\n' %
        (len(operazioni_raccordo),r_anelli,r_colonne,r_bordi))
    return dict(pezzi='Base; secondo livello smontabile, 2 colonne posteriori e 2 diagonali; ripiano pot; 2 coperchi; 1 piattina9',
        viti=', '.join('%d M3x%d' % (n,l) for l,n in sorted(viti.items()))+
             '; %d dadi M3; %d rondelle M3' % (sum(viti.values()),2*sum(viti.values())),
        attacco_sterzo=[raggio_manovella*math.cos(math.radians(fase_manovella)),
                       raggio_manovella*math.sin(math.radians(fase_manovella)),z_disco-1],
        altezza=corpo_z+p['altezza_pot'],quota_ripiano=piano_pot)
