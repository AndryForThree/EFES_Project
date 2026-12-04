"""Posa del gruppo motore e impilamento del giunto sul tirante (millimetri)."""
import math


def calcola(punti, supporto, quota_ruote, quota_tirante, quota_disco_locale, spessore=1):
    m, q = punti['M'], punti['Q']
    angolo = supporto['angolo_motore']+90
    if angolo not in (0, 180) or spessore != 1:
        raise ValueError('Il gruppo motore richiede piastrine da 1 mm e motore trasversale al telaio.')
    raggio = math.dist(m, q)
    if raggio <= 0:
        raise ValueError('M e Q devono essere distinti.')
    verso = 1 if angolo == 0 else -1
    x0 = supporto['angolari'][0]['origine'][0]
    origine_angolari = x0-m[0] if verso == 1 else m[0]-x0-190
    base = quota_ruote-2  # Angolare sotto le piastre, appoggiato sul longherone.
    disco = base+quota_disco_locale
    biella = disco-2-.5-spessore  # Biella sotto la piattina diametrale.
    distanziale = biella-(quota_tirante+spessore+.5)-.5
    if distanziale <= 0:
        raise ValueError('Biella troppo bassa per il giunto rialzato T.')
    return dict(angolo=angolo, base=base, origine_angolari_x=origine_angolari,
                raggio_manovella=raggio,
                fase_manovella=math.degrees(math.atan2(q[1]-m[1], q[0]-m[0]))-angolo,
                quota_disco=disco, quota_biella=biella,
                cima_giunto_q=disco if raggio < 25-1.75 else disco-1,
                altezza_distanziale=distanziale)
