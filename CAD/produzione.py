"""Export dei pezzi EFES e aggiornamento della distinta di stampa."""

import csv
import json
from pathlib import Path
from shutil import copyfile
from tempfile import NamedTemporaryFile

RADICE = Path(__file__).resolve().with_name('Produzione')
CAMPI = ('Modulo', 'Pezzo', 'Quantita', 'Lavorazione', 'Stato', 'STEP', 'STL')
CAMPI_JLC3DP = ('Caricamento', 'File', 'Quantita', 'Modulo', 'Pezzo')


def scrivi_csv(path, campi, righe):
    path.parent.mkdir(parents=True, exist_ok=True)
    with NamedTemporaryFile('w', newline='', encoding='utf-8-sig', dir=path.parent, delete=False) as file:
        scrittore = csv.DictWriter(file, fieldnames=campi)
        scrittore.writeheader()
        scrittore.writerows(righe)
    Path(file.name).replace(path)


def copia_atomica(sorgente, destinazione):
    if sorgente.resolve() == destinazione.resolve():
        return
    destinazione.parent.mkdir(parents=True, exist_ok=True)
    with NamedTemporaryFile(dir=destinazione.parent, delete=False) as file:
        tmp = Path(file.name)
    try:
        copyfile(sorgente, tmp)
        tmp.replace(destinazione)
    finally:
        tmp.unlink(missing_ok=True)


def prepara_jlc3dp(radice):
    """Raccoglie gli STEP stampabili in gruppi di upload da 10 file."""
    pacchetto = radice / 'JLC3DP'
    distinta = pacchetto / 'Distinta_Caricamento.csv'
    with (radice / 'Distinta_3D.csv').open(encoding='utf-8-sig', newline='') as file:
        pezzi = list(csv.DictReader(file))
    righe = []
    for posizione, pezzo in enumerate(pezzi):
        assieme, componente = pezzo['Modulo'], pezzo['Pezzo']
        nome = f'{assieme}_{componente[:1].upper()}{componente[1:]}.step'
        gruppo = f'Caricamento_{posizione // 10 + 1:02d}'
        righe.append(dict(Caricamento=gruppo, File=f'STEP/{gruppo}/{nome}',
                          Quantita=pezzo['Quantita'], Modulo=assieme, Pezzo=componente))
    attuali = {riga['File'] for riga in righe}
    if len({Path(nome).name.casefold() for nome in attuali}) != len(pezzi):
        raise ValueError('I nomi dei file JLC3DP devono essere univoci.')

    precedenti = set()
    if distinta.is_file():
        with distinta.open(encoding='utf-8-sig', newline='') as file:
            precedenti = {riga['File'] for riga in csv.DictReader(file)}
    for pezzo, riga in zip(pezzi, righe):
        copia_atomica(radice / pezzo['STEP'], pacchetto / riga['File'])
    for nome in precedenti - attuali:
        vecchio = Path(nome)
        if (len(vecchio.parts) == 3 and vecchio.parts[0] == 'STEP'
                and vecchio.parts[1].startswith('Caricamento_') and vecchio.suffix == '.step'):
            (pacchetto / vecchio).unlink(missing_ok=True)
    scrivi_csv(distinta, CAMPI_JLC3DP, righe)


def pubblica(radice, modulo, pezzi):
    """Ogni voce indica nome, quantità, lavorazione, stato, STEP e STL locale."""
    if radice is None:
        return
    radice = Path(radice).expanduser()
    destinazione = radice / modulo
    destinazione.mkdir(parents=True, exist_ok=True)
    indice = destinazione / 'indice.json'
    precedenti = json.loads(indice.read_text()) if indice.is_file() else []
    righe = []
    for nome, quantita, lavorazione, stato, step, stl in pezzi:
        esportati = []
        for sorgente in (step, stl):
            if sorgente is None:
                esportati.append('')
                continue
            sorgente = Path(sorgente)
            target = destinazione / (nome + sorgente.suffix.lower())
            copia_atomica(sorgente, target)
            esportati.append(target.relative_to(radice).as_posix())
        righe.append(dict(zip(CAMPI, (modulo, nome, quantita, lavorazione, stato, *esportati))))
    with NamedTemporaryFile('w', encoding='utf-8', dir=destinazione, delete=False) as file:
        json.dump(righe, file, indent=2, ensure_ascii=False)
        file.write('\n')
    Path(file.name).replace(indice)
    attuali = {r[k] for r in righe for k in ('STEP', 'STL')}
    for riga in precedenti:
        for campo in ('STEP', 'STL'):
            nome = riga[campo]
            vecchio = radice / nome
            if nome and nome not in attuali and vecchio.parent == destinazione:
                vecchio.unlink(missing_ok=True)
    distinti = [r for f in sorted(radice.glob('*/indice.json')) for r in json.loads(f.read_text())]
    scrivi_csv(radice / 'Distinta_3D.csv', CAMPI, (r for r in distinti if r['Lavorazione'] == 'Stampa 3D'))
    scrivi_csv(radice / 'Indice_Produzione.csv', CAMPI, distinti)
    if radice.resolve() == RADICE or (radice / 'JLC3DP' / 'Distinta_Caricamento.csv').is_file():
        prepara_jlc3dp(radice)


def esporta_parti(cartella, radice, modulo, parti, stato='Verifica montaggio', lavorazioni=()):
    """Genera corpi individuali STEP/STL appoggiati a Z=0 e li pubblica."""
    import FreeCAD as App
    import Mesh
    import MeshPart

    cartella = Path(cartella)
    cartella.mkdir(parents=True, exist_ok=True)
    pezzi = []
    for nome, shape, quantita in parti:
        if not shape.isValid() or len(shape.Solids) != 1:
            raise ValueError(f'{modulo}/{nome}: atteso un singolo solido valido')
        shape = shape.translated(App.Vector(0, 0, -shape.BoundBox.ZMin))
        step, stl = (cartella / (nome + ext) for ext in ('.step', '.stl'))
        shape.exportStep(str(step))
        for lineare, angolare in ((0.045, 0.12), (0.025, 0.09), (0.075, 0.20), (0.10, 0.26)):
            mesh = MeshPart.meshFromShape(Shape=shape, LinearDeflection=lineare,
                                          AngularDeflection=angolare, Relative=False)
            mesh.removeDuplicatedPoints()
            mesh.removeDuplicatedFacets()
            if mesh.isSolid():
                mesh.write(str(stl))
                if Mesh.Mesh(str(stl)).isSolid():
                    break
        else:
            App.Console.PrintWarning(f'{modulo}/{nome}: STL aperto, pubblicato lo STEP.\n')
            stl.unlink(missing_ok=True)
            stl = None
        nota = stato if stl else stato + ' · usare STEP'
        pezzi.append((nome, quantita, 'Stampa 3D', nota, step, stl))
    for nome, shape, quantita, lavorazione, nota in lavorazioni:
        step = cartella / (nome + '.step')
        shape.exportStep(str(step))
        pezzi.append((nome, quantita, lavorazione, nota, step, None))
    pubblica(radice, modulo, pezzi)


if __name__ == '__main__':
    prepara_jlc3dp(RADICE)
