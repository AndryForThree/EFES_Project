"""Impacchettamento dei cavetti e innesto geometrico nel percorso della calza."""
import math


def diametro_fascio(numero,diametro):
    """Stima visiva: ingombro dei fili, margine di impacchettamento e guaina."""
    if type(numero) is not int or numero<1 or diametro<=0 or not math.isfinite(diametro):
        raise ValueError('Numero o diametro cavetti non valido.')
    return 1.5*diametro*math.sqrt(numero)+.4


def impacchetta(numero,diametro):
    if type(numero) is not int or numero<1 or diametro<=0 or not math.isfinite(diametro):
        raise ValueError('Numero o diametro cavetti non valido.')
    passo=diametro+.05
    punti=[((i+j/2)*passo,j*math.sqrt(3)/2*passo) for i in range(-numero,numero+1) for j in range(-numero,numero+1)]
    punti.sort(key=lambda p:(p[0]**2+p[1]**2,p[1],p[0]));punti=punti[:numero]
    mx=sum(p[0] for p in punti)/numero;my=sum(p[1] for p in punti)/numero
    punti=sorted((x-mx,y-my) for x,y in punti)
    raggio=diametro_fascio(numero,diametro)/2
    return punti,raggio


def piu_vicino(punto,segmenti):
    candidati=[]
    for tipo,*p in segmenti:
        a,b=p[0],p[-1]
        if tipo=='linea':
            v=(b[0]-a[0],b[1]-a[1]);l2=sum(x*x for x in v)
            t=max(0,min(1,sum((punto[j]-a[j])*v[j] for j in (0,1))/l2))
            candidati.append(tuple(a[j]+t*v[j] for j in (0,1)))
        else:
            m=p[1]
            d=2*(a[0]*(m[1]-b[1])+m[0]*(b[1]-a[1])+b[0]*(a[1]-m[1]))
            if abs(d)<1e-10: raise ValueError('Arco calza degenere.')
            aa=sum(v*v for v in a);mm=sum(v*v for v in m);bb=sum(v*v for v in b)
            c=((aa*(m[1]-b[1])+mm*(b[1]-a[1])+bb*(a[1]-m[1]))/d,
               (aa*(b[0]-m[0])+mm*(a[0]-b[0])+bb*(m[0]-a[0]))/d)
            start=math.atan2(a[1]-c[1],a[0]-c[0]);end=math.atan2(b[1]-c[1],b[0]-c[0])
            delta=math.atan2(math.sin(end-start),math.cos(end-start))
            theta=math.atan2(punto[1]-c[1],punto[0]-c[0])
            t=math.atan2(math.sin(theta-start),math.cos(theta-start))/delta
            if 0<=t<=1:
                r=math.dist(a,c);candidati.append((c[0]+r*math.cos(theta),c[1]+r*math.sin(theta)))
            candidati.extend((a,b))
    return min(candidati,key=lambda p:math.dist(p,punto[:2]))


def carichi_tratti(innesti,sorgenti):
    """Ogni ramo raggiunge direttamente la sorgente piu vicina lungo la calza."""
    if not sorgenti: raise ValueError('Manca la sorgente della calza.')
    collegamenti=[(min(sorgenti,key=lambda s:abs(s-t)),t,n) for t,n in innesti]
    limiti=sorted({t for a,b,n in collegamenti for t in (a,b)})
    return [(a,b,sum(n for u,v,n in collegamenti if min(u,v)<(a+b)/2<max(u,v)))
            for a,b in zip(limiti,limiti[1:]) if b-a>1e-6]
