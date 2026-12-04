"""Lo stesso gruppo motore dello studio, posato sul telaio senza esportazioni."""
from pathlib import Path
import importlib.util
import FreeCAD as App

cartella = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('gruppo_motore_telaio',
    cartella.parent.parent/'Gruppo_Motore'/'gruppo_motore.py')
modello = importlib.util.module_from_spec(spec)
spec.loader.exec_module(modello)
spec_coordinate = importlib.util.spec_from_file_location('coordinate_montaggio', cartella/'coordinate_cad.py')
coordinate = importlib.util.module_from_spec(spec_coordinate)
spec_coordinate.loader.exec_module(coordinate)

ALIAS = dict(Asse_Verticale_4mm='Asse_verticale_D4',
    Disco_Comando_50mm='Manovella_motore',
    Piattina9_Diametrale_Sterzo='Piattina_diametrale_mozzo',
    Grano_Mozzo_Disco='Grano_disco_M3',
    Conica_Verticale_Stimata='Ruota_conica_verticale',
    Conica_Orizzontale_Stimata='Ruota_conica_orizzontale',
    Giunto_Stimato='Giunto_assi_D4', Asse_Orizzontale_4mm='Asse_orizzontale_D4')


def genera(punti, montaggio, supporto, aggiungi, minuteria=True):
    precedente = App.ActiveDocument
    temporaneo = App.newDocument('Costruzione_Gruppo_Motore')
    try:
        risultato = modello.genera(temporaneo,
            origine_angolari_x=montaggio['origine_angolari_x'],
            raggio_manovella=montaggio['raggio_manovella'],
            fase_manovella=-montaggio['fase_manovella'],
            mostra_ferramenta_motore=minuteria)
        posa_simulatore = App.Placement(App.Vector(*punti['M'], montaggio['base']),
                             App.Rotation(App.Vector(0,0,1), montaggio['angolo']))
        # Convertire solo la posa: ogni solido resta quello del progetto separato.
        posa = coordinate.movimento_cad(posa_simulatore)
        for obj in risultato['oggetti']:
            nome = getattr(obj, 'NomeComponente', obj.Name)
            nome_finale = ALIAS.get(nome)
            if nome_finale is None:
                nome_finale = (nome if nome.startswith('GA25_') else
                    nome.replace('Disco_Leva_', 'Fissaggio_disco_', 1) if nome.startswith('Disco_Leva_') else
                    'Trasmissione_'+nome)
            forma = obj.Shape.copy()
            forma.Placement = posa.multiply(forma.Placement)
            aggiungi(nome_finale, forma, tuple(obj.ViewObject.ShapeColor),
                     'Gruppo motore condiviso con CAD/Gruppo_Motore; quote provvisorie come nello studio.',
                     obj.ViewObject.Transparency, gia_in_cad=True)
        quota_asse = risultato['motore']['quota_asse']
        origine = posa_simulatore.multVec(App.Vector(0,0,quota_asse))
        direzione = posa_simulatore.Rotation.multVec(App.Vector(1,0,0))
        giunti = []
        for i, g in enumerate(supporto['giunti']):
            x, y = g['centro']
            locale = posa_simulatore.inverse().multVec(App.Vector(x,y,montaggio['base']))
            sotto_piastra = -55 <= locale.x <= 125
            giunti.append(('Modulo_Telaio_%d' % i, (x,y), montaggio['base']-3,
                           montaggio['base']-(0 if sotto_piastra else 1), False))
        if not supporto['griglia_valida']:
            App.Console.PrintWarning('M fuori griglia: attacchi del gruppo ai longheroni da verificare. Coordinate mantenute.\n')
        return dict(origine_asse=[origine.x,origine.y,origine.z],
            direzione_asse=[direzione.x,direzione.y,direzione.z],
            denti_verticale=22, denti_orizzontale=22, quote_verificate=False,
            montaggio=montaggio, giunti_telaio=giunti)
    finally:
        App.closeDocument(temporaneo.Name)
        if precedente is not None:
            App.setActiveDocument(precedente.Name)
