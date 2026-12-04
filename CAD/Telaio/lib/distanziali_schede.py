"""Scelta dei distanziali M2.5 F-F realmente disponibili; quote in mm."""


def scegli(altezza, disponibilita):
    ammessi=[h for h in disponibilita if h<=altezza+1e-6]
    if not ammessi:
        raise ValueError('Luce insufficiente per i distanziali disponibili: %.2f mm.' % altezza)
    corpo=max(ammessi)
    spessore=max(0.,altezza-corpo)
    if spessore>2:
        raise ValueError('Servono altri distanziali o una nuova quota: luce %.2f mm.' % altezza)
    return corpo,spessore


def viti_ff(corpo, pacco_sopra, pacco_sotto):
    """Due viti M2.5 indipendenti, ingaggio >=2.5 mm, luce interna >=0.5 mm."""
    lunghezze=(6,8,10,12)
    sopra=next((l for l in lunghezze if l-pacco_sopra>=2.5-1e-6),None)
    sotto=next((l for l in lunghezze if l-pacco_sotto>=2.5-1e-6),None)
    if sopra is None or sotto is None or sopra-pacco_sopra+sotto-pacco_sotto>corpo-.5+1e-6:
        raise ValueError('Le due viti arrivano a contatto o non hanno ingaggio sufficiente nel distanziale.')
    return sopra,sotto
