"""Origine A_SX condivisa; simulatore Y retro -> FreeCAD Y negativo, Z alto."""
import copy


def punto_cad(punto):
    return [v if i != 1 else -v for i, v in enumerate(punto)]


def telaio_cad(telaio):
    risultato = copy.deepcopy(telaio)
    risultato['segno_y'] = -1
    for pezzo in risultato['pezzi']:
        pezzo['origine'] = punto_cad(pezzo['origine'])
        pezzo['angolo'] = -pezzo['angolo']
    return risultato


def matrice_cad(valori):
    """S*T*S: converte uno spostamento rigido, senza riflettere il pezzo."""
    segni = (1, -1, 1, 1)
    return [[valori[i][j]*segni[i]*segni[j] for j in range(4)] for i in range(4)]


def movimento_cad(posa):
    import FreeCAD as App
    m = posa.toMatrix()
    valori = [[getattr(m, 'A%d%d' % (i+1,j+1)) for j in range(4)] for i in range(4)]
    risultato = App.Matrix()
    for i, riga in enumerate(matrice_cad(valori)):
        for j, valore in enumerate(riga):
            setattr(risultato, 'A%d%d' % (i+1,j+1), valore)
    return App.Placement(risultato)


def forma_cad(forma):
    import FreeCAD as App
    specchio = App.Matrix()
    specchio.A22 = -1
    # Trasformazione isometrica: conserva cerchi e cilindri del modello meccanico.
    risultato = forma.copy()
    risultato.transformShape(specchio, True)
    return risultato
