# Generatore grafico: PNG/SVG → C, immagini raw e KiCad

Il comando completo, dalla radice del progetto, è:

```sh
make -C Firmware/Scripts
```

Per rigenerare soltanto immagini, array C e footprint:

```sh
make -C Firmware/Scripts/SymbolsGeneration
```

`generate_assets.py` legge `assets.json` e converte i sorgenti in `source/`.
`generate_kicad.py` converte le varianti della sezione `kicad` in footprint.
Nessuno dei due costruisce il pacchetto Flash: `../prepare_assets.py` raccoglie
immagini e audio e genera catalogo, header degli ID e pacchetto finale.
Vedi [la guida generale](../README.md) per il flusso completo e il formato Flash.

## File da modificare e destinazioni

Mettere PNG/SVG in `source/` ed elencarli nel JSON:

```json
{
  "name": "MY_LOGO",
  "id": 7,
  "file": "source/my_logo.svg",
  "size": [160, 80],
  "output": "bin",
  "format": "rgb565",
  "preview": true
}
```

- `output: "c"`: array e descrittori in `assets_generated.[ch]`, nella memoria interna
- `output: "bin"`: immagine raw e voce nell'indice `assets.json`, per il preparatore Flash
- `output_dir`: cartella degli array C, attualmente `../../EFES_FW_HumanSide/customLibs/ST7789/Assets`
- `binary_output_dir`: cartella delle immagini raw, attualmente `../../ExternalFlash/Images`
- `preview_dir`: anteprime dei pixel effettivamente esportati, dopo la quantizzazione

Percorsi relativi al JSON o assoluti. I nomi sono identificatori C maiuscoli
univoci, senza prefisso. Gli ID sono richiesti solo per `output: "bin"` e devono
essere univoci anche rispetto all'audio. Non cambiare né riutilizzare un ID.
`enabled: false` esclude un'immagine esterna ma conserva il suo ID nell'indice
per generare l'enum; il sorgente non viene letto. Il preparatore verifica gli ID.

Gli indici, i binari, gli array C e i footprint sono generati: modificare sempre
sorgenti e JSON. Quando si disabilita o rimuove un'immagine esterna, il generatore
elimina solo i vecchi binari elencati nel proprio indice, preservando gli altri file.

## Dimensioni e conversione

PNG RGB/RGBA e SVG seguono la stessa conversione in memoria. Gli SVG vengono
rasterizzati direttamente alle dimensioni richieste con CairoSVG, senza PNG
intermedi su disco. Usare SVG autosufficienti con viewBox e scritte in tracciati.

`size` accetta un lato oppure `[larghezza, altezza]`: proporzioni mantenute e
immagine centrata in un riquadro di quelle dimensioni. Senza `size` rimangono
le dimensioni intrinseche del sorgente. Non c'è scaling nel renderer C.
Per creare più misure, aggiungere voci con nomi e ID diversi ma stesso sorgente.

```sh
cd Firmware/Scripts/SymbolsGeneration
.venv/bin/python generate_assets.py --size 72
.venv/bin/python generate_assets.py --config /percorso/assets.json
```

`--size` prevale sul JSON. `--output` e `--binary-output` cambiano le cartelle
degli array C e dei raw per quella esecuzione. Per il flusso completo impostare
le destinazioni nel JSON, così il preparatore trova automaticamente l'indice.
Questi comandi parziali non aggiornano il pacchetto finale né l'header degli ID esterni.

## Formati

`output` e `format` sono indipendenti. Default: `c` e `palette4_alpha4`.

| Formato | Codifica |
| --- | --- |
| palette4_alpha4 | 16 colori RGB565 per immagine; un byte per pixel, indice nel nibble alto e alpha a 16 livelli nel basso |
| rgb565 | Due byte per pixel, MSB prima, senza trasparenza; composizione sul `background` del JSON, nero se omesso |

La quantizzazione a palette usa median-cut senza dithering; Lanczos conserva le
semitrasparenze nel resize. Ogni palette occupa 32 byte. Nei raw, la palette RGB565
è MSB prima, seguita dai pixel indice/alpha; gli RGB565 contengono solo pixel.
Non ci sono intestazioni per immagine: dimensioni e formato sono nell'indice generato.

Gli array C a palette usano il registro `Assets` e `ST7789_DrawAsset` esistenti.
Gli eventuali array C RGB565 usano il registro separato `RGB565Assets`:
non sono `GraphicAsset` e non si passano a `ST7789_DrawAsset`. I byte sono già
in ordine SPI; rispettare il contratto di `ST7789_DrawImage` o ricomporre i colori
come `(data[2*i] << 8) | data[2*i+1]` per le API che richiedono valori RGB565 nativi.

Preparazione Python e test: vedi [la guida generale](../README.md).

## Logo SBW importato

Dal pacchetto `SteerByWire_Logo_Final.zip` sono conservati solo quattro file
in `source/SBW/`, rinominati senza alterarne i contenuti:

| Sorgente | Originale nel pacchetto | Uso |
| --- | --- | --- |
| `symbol.png` | `01_simbolo_colore_trasparente.png` | Simbolo colorato |
| `logo.png` | `03_logo_completo_verticale_trasparente.png` | Logo con scritta |
| `startup.png` | `06_splash_screen_320x240.png` | Splash completa |
| `pcb.svg` | `10_pcb_monocromatico_vettoriale.svg` | Tutta la geometria KiCad |

Le immagini a colori fornite sono raster; lo SVG è esclusivamente la versione
monocromatica per PCB. Sono due rappresentazioni approvate distinte, non un
unico master vettoriale a colori. Non sono stati ritracciati né ridisegnati.
Sono omessi riferimenti, immagini su bianco, anteprime ingrandite e copie
monocromatiche duplicate. La scritta è già dentro logo e splash: non serve
un font aggiuntivo. La variante KiCad senza scritta è un ritaglio dello
stesso `pcb.svg`, definito in `assets.json`, non un secondo SVG.

Preparazione una tantum dopo un clone:

```sh
cd Firmware/Scripts/SymbolsGeneration
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements.txt
```

Poi, dalla radice del progetto, un solo comando:

```sh
make -C Firmware/Scripts
```

Il Makefile sceglie `.venv` se presente. La configurazione esistente aggiunge:

| Asset nel pacchetto | Pixel | Formato | Byte dei dati |
| --- | --- | --- | --- |
| `SBW_SYMBOL_64` | 64×64 | palette4_alpha4 | 4128 |
| `SBW_SYMBOL_96` | 96×96 | palette4_alpha4 | 9248 |
| `SBW_LOGO` | 240×180 | rgb565, fondo bianco | 86400 |
| `SBW_STARTUP` | 320×240 | rgb565 | 153600 |

I dati intermedi sono in `Firmware/ExternalFlash/Images/`; il preparatore
li raccoglie con gli audio in `Firmware/ExternalFlash/assets.bin`. Sono esclusi dal registro C: nessuna nuova
immagine viene collegata al firmware o mostrata automaticamente all'avvio.
Le icone C precedenti continuano a essere generate come prima.
Le voci con `preview: true` producono PNG dei pixel effettivamente esportati
in `generated/preview/`, dopo la quantizzazione. Il simbolo mantiene le
proporzioni in un riquadro quadrato trasparente; lo spazio dipinto può quindi
essere inferiore alla misura del riquadro. Le dimensioni si cambiano nel JSON.

### Versioni KiCad

Lo stesso comando chiama `generate_kicad.py` se nel JSON è presente `kicad`.
I footprint vengono generati nella libreria esistente `PCB/CustomLibs/EFES_Footprints.pretty`:

- `SBW_Logo_20mm`, `SBW_Logo_30mm`, `SBW_Logo_40mm`: logo e scritta.
- `SBW_Symbol_8mm`, `SBW_Symbol_12mm`, `SBW_Symbol_16mm`: solo simbolo.
- `PoliTO_Logo_20mm`, `PoliTO_Logo_30mm`, `PoliTO_Logo_40mm`: stemma con scritta.
- `PoliTO_Symbol_12mm`, `PoliTO_Symbol_16mm`, `PoliTO_Symbol_20mm`: solo stemma.

Le due varianti PoliTO usano un solo master: `source/PolitoLogo.svg`,
estratto dallo [SVG del sito ufficiale PoliTO](https://www.polito.it/themes/custom/polito_customizations/polito_logo_desktop.svg).
È stato omesso il gruppo separato della tagline “International University”;
i tracciati dello stemma e della scritta sono conservati senza ridisegno.
La versione solo stemma usa `crop` nel JSON. I precedenti PNG PoliTO sono stati
rimossi: l'unico sorgente per entrambe le versioni è lo SVG ufficiale.

Il campo `source` di ciascuna variante sostituisce quello generale della
sezione `kicad`. Le curve SVG vengono suddivise adattivamente in segmenti
con tolleranza di 0.02 unità SVG, conservando i fori secondo la regola di
riempimento del file. Non si passa attraverso una bitmap. Per eventuali
sorgenti PNG resta disponibile il ricalco della sagoma alpha (soglia 128,
fondo trasparente), con semplificazione entro 0.35 pixel: la qualità dipende
dalla risoluzione originale. I colori vengono appiattiti in un solo layer.
I dettagli architettonici dello stemma possono comunque essere troppo sottili
nelle misure piccole: controllare le regole di serigrafia del produttore.

Le misure indicano la larghezza della geometria dipinta, centrata sull'origine.
I footprint contengono poligoni riempiti su F.SilkS, senza pad; i fori sono
conservati mediante decomposizione in poligoni senza fori. Non esistono versioni
“nere” e “bianche”: in KiCad il colore dipende dalla visualizzazione del layer.
Per il retro si può capovolgere il footprint nell'editor.
L'anteprima comparativa è `generated/preview/Logos_KiCad.png`, con scala grafica
comune per tutte le misure. Non costituisce un render verificato da KiCad.

Il convertitore interpreta tracciati SVG con segmenti e curve, poligoni,
gruppi e semplici classi di stile, con riempimento nonzero oppure evenodd.
Trasformazioni, stroke, trasparenze, testo e immagini embedded sono rifiutati:
esportarli come tracciati riempiti senza trasformazioni prima della conversione.
Nessuna forma del logo è definita nel Python. La libreria è derivata: non
modificarne i file a mano. L'anteprima usa supersampling e antialiasing;
questo filtro riguarda solo il PNG di consultazione, non i footprint.

Non sono stati modificati i PCB o le tabelle delle librerie. Per provarli,
aggiungere questa `.pretty` alle librerie footprint di progetto e posizionare
le varianti desiderate. Se in seguito cambia il sorgente, rigenerare e usare
**Update Footprints from Library** su tutte le PCB interessate: i footprint
già posizionati contengono copie embedded.

KiCad CLI/editor non è disponibile nell'ambiente di generazione. I test
verificano geometria, dimensioni e conservazione dei fori, ma restano apertura
nel KiCad 10 del progetto, controllo DRC e Gerber prima della fabbricazione.
Controllare soprattutto chip, separazioni della strada e scritta nelle misure
piccole, con le regole del produttore, e la distanza dalle aperture soldermask.

## Disegno e rotazione

Dopo avere generato il PNG dell'esempio, la chiamata è:

```c
ST7789_DrawAsset(19, 48, ASSET_STEERING_WHEEL, angle_deci_deg, UI_BACKGROUND);
```

Il lato del riquadro è max(larghezza, altezza), con centro fisso. Il riquadro
deve stare sul display. L'angolo è in decimi di grado, positivo in senso orario;
zero disegna l'asset non ruotato. Rotazione inversa con filtro bilineare RGB565 sui quattro pixel vicini.
Ogni campione viene mescolato con background usando il suo alpha prima
dell'interpolazione; fuori immagine si usa background. Anche a rotazione zero
le semitrasparenze ammorbidiscono i bordi. Seno e coseno sono calcolati una volta per richiesta; nei blocchi
si usano moltiplicazioni intere e letture della palette.

Trasparenza e pixel fuori dall'immagine diventano il colore background passato
alla funzione. Non preservano disegni preesistenti sotto l'asset: il riquadro è
opaco e può così cancellare la posa precedente su uno sfondo uniforme.
Il trasferimento rimane RGB565: il formato a 8 bit riduce la Flash rispetto
a RGB565 con alpha separato, non i byte sul bus SPI. I vecchi asset a 4 bpp
devono essere rigenerati: il renderer usa solo il nuovo formato.

Per il volante, preparare un PNG quadrato con corona e razze dentro il cerchio
inscritto, lasciando trasparenti gli angoli. Il riquadro non si allarga ruotando:
gli angoli di un'immagine rettangolare piena possono venire tagliati.
La Home usa DrawAsset per il volante e per le icone statiche. La vecchia
primitiva geometrica rimane disponibile, senza selezione automatica tra le due.

Come le altre primitive: una richiesta alla volta, controllare OK/BUSY e
continuare a chiamare ST7789_Process a ogni giro del main. Nessun framebuffer,
allocazione dinamica o preparazione pixel nell'ISR.
