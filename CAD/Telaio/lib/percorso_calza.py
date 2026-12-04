"""Una polilinea ortogonale raccordata: rette e archi circolari, nessun autorouting."""
import math


def raccorda(punti,raggio):
    if len(punti)<2 or not math.isfinite(raggio) or raggio<=0:
        raise ValueError('Percorso e raggio calza non validi.')
    if any(len(p)!=2 or not all(math.isfinite(v) for v in p) for p in punti):
        raise ValueError('Coordinate calza non valide.')
    direzioni=[];lunghezze=[]
    for a,b in zip(punti,punti[1:]):
        dx,dy=b[0]-a[0],b[1]-a[1]
        l=math.hypot(dx,dy)
        if l==0 or (abs(dx)>1e-6 and abs(dy)>1e-6):
            raise ValueError('Usare tratti ortogonali di lunghezza positiva.')
        direzioni.append((dx/l,dy/l));lunghezze.append(l)
    for u,v in zip(direzioni,direzioni[1:]):
        if abs(sum(a*b for a,b in zip(u,v)))>1e-6:
            raise ValueError('Ogni svolta deve essere di 90 gradi.')
    for i,l in enumerate(lunghezze):
        richiesto=raggio*((i>0)+(i<len(lunghezze)-1))
        if l<=richiesto:
            raise ValueError('Tratto troppo corto per il raggio di raccordo.')
    risultato=[];inizio=tuple(punti[0])
    for i,p in enumerate(punti[1:-1],1):
        u,v=direzioni[i-1],direzioni[i]
        a=tuple(p[j]-raggio*u[j] for j in (0,1))
        b=tuple(p[j]+raggio*v[j] for j in (0,1))
        c=tuple(a[j]+raggio*v[j] for j in (0,1))
        mezzo=tuple(c[j]+raggio*(u[j]-v[j])/math.sqrt(2) for j in (0,1))
        risultato.extend([('linea',inizio,a),('arco',a,mezzo,b)])
        inizio=b
    risultato.append(('linea',inizio,tuple(punti[-1])))
    return risultato
