# Preparazione degli asset

Dalla radice del progetto:

```sh
make -C Firmware/Scripts
```

Il comando esegue il generatore grafico, il generatore audio e infine prepara
**un solo file da caricare nella Flash esterna**: `Firmware/ExternalFlash/assets.bin`.
Non programma la scheda. Python viene preso dall'ambiente
`SymbolsGeneration/.venv`, se presente; si può scegliere con `make ... PY=/percorso/python`.

Preparazione una tantum:

```sh
python3 -m venv Firmware/Scripts/SymbolsGeneration/.venv
Firmware/Scripts/SymbolsGeneration/.venv/bin/python -m pip install -r Firmware/Scripts/SymbolsGeneration/requirements.txt
```

## File da modificare

| Contenuto | Sorgenti e configurazione modificabili |
| --- | --- |
| Immagini e logo PCB | PNG/SVG in `SymbolsGeneration/source/`; elenco, ID, pixel, formato, destinazione e varianti KiCad in `SymbolsGeneration/assets.json` |
| Audio registrato | WAV in `AudioGeneration/source/`; elenco e ID in `AudioGeneration/audio.json` |
| Audio sintetizzato | Voci, frequenze, guadagni e durata in `AudioGeneration/audio.json` |
| Destinazioni del pacchetto | `flash.json`: percorsi dei due JSON, cartella finale, header C e capacità Flash |
| Font interni | Font in `FontGeneration/baseFonts/` e configurazione `FontGeneration/fonts.json`; generatore indipendente |

Non serve modificare gli script per aggiungere un'immagine o un WAV.
Tutti i percorsi nei JSON sono relativi al JSON che li contiene.
I file in `Firmware/ExternalFlash/`, gli header/array generati e i footprint
sono output: modificarne i sorgenti e rigenerare, senza correggere gli output a mano.

## Responsabilità e output

```text
SymbolsGeneration/source/ + assets.json
    → generate_assets.py → immagini raw + indice, array C interni, footprint KiCad

AudioGeneration/source/ + audio.json
    → generate_audio.py → audio PCM raw + indice

I due indici generati + i binari
    → prepare_assets.py → assets.bin + assets_catalog.json + flash_assets_generated.h
```

| Destinazione | Contenuto |
| --- | --- |
| `Firmware/ExternalFlash/Images/` | Binari delle singole immagini e indice `assets.json`, usati dal preparatore |
| `Firmware/ExternalFlash/Audio/` | PCM dei singoli audio e indice `assets.json`, usati dal preparatore |
| `Firmware/ExternalFlash/assets.bin` | Pacchetto finale con immagini e audio; è l'unico file da trasferire |
| `Firmware/ExternalFlash/assets_catalog.json` | Catalogo finale leggibile sul PC, non va scritto sulla Flash |
| `Firmware/EFES_FW_HumanSide/customLibs/ST7789/Assets/` | Array C delle immagini interne e header comune `flash_assets_generated.h` |
| `PCB/CustomLibs/EFES_Footprints.pretty/` | Footprint generati |
| `SymbolsGeneration/generated/preview/` | Anteprime grafiche |

I generatori non assegnano indirizzi Flash e non costruiscono il pacchetto.
`prepare_assets.py` li esegue e legge i loro indici; solo questo script assegna
gli offset e genera il catalogo e l'enum comune. Se un generatore fallisce,
il pacchetto precedente non viene aggiornato. Dopo aver modificato un sorgente,
completare sempre il comando principale prima di usare gli output.

Per eseguire un solo livello:

```sh
# Solo immagini, array C e KiCad
make -C Firmware/Scripts/SymbolsGeneration
# Solo audio
python3 Firmware/Scripts/AudioGeneration/generate_audio.py
# Solo confezionamento degli ultimi output già generati
Firmware/Scripts/SymbolsGeneration/.venv/bin/python Firmware/Scripts/prepare_assets.py --pack-only
# Font interni, separati dal pacchetto Flash
Firmware/Scripts/SymbolsGeneration/.venv/bin/python Firmware/Scripts/FontGeneration/generate_font.py
```

## Aggiungere, sostituire o escludere asset

Per un'immagine esterna, aggiungere una voce al JSON grafico:

```json
{
  "name": "MY_LOGO",
  "id": 7,
  "file": "source/my_logo.svg",
  "size": [160, 80],
  "output": "bin",
  "format": "rgb565"
}
```

Per un audio, aggiungere una voce ad `AudioGeneration/audio.json`:

```json
{
  "name": "MY_SOUND",
  "id": 8,
  "file": "source/my_sound.wav"
}
```

Gli audio devono essere WAV PCM mono a 16 bit, 24000 Hz. Altri formati vengono
rifiutati, senza ricampionamenti impliciti. Il generatore elimina il contenitore WAV,
lasciando soltanto i campioni. I beep sintetizzati dalla libreria Music restano nel C.

Gli ID degli asset esterni sono univoci **tra immagini e audio**, da 1 a 255;
zero è riservato. Non cambiare né riutilizzare ID già assegnati.
Gli attuali ID 1–4 sono immagini, 5 è lo startup audio, 6 è il WAV di errore.
Per sostituire un disegno o un audio conservare nome e ID.
Con `"enabled": false` la voce resta nell'enum ma viene esclusa dal pacchetto;
il sorgente non deve necessariamente esistere. Rimuovere la voce elimina anche il nome C.
Un ID ancora definito può quindi essere richiesto e risultare assente nella Flash.

Le immagini con `"output": "c"` restano nella memoria interna: nessun ID del
catalogo esterno è necessario. I loro enum e descrittori esistenti non cambiano.
La destinazione è indipendente dal formato grafico.

## Formato del pacchetto

```text
[uint32_t: numero di asset attivi]
[catalogo: 20 byte per asset, ordinato per ID]
[dati contigui di immagini e audio]
```

| Offset nella voce | Campo | Tipo |
| --- | --- | --- |
| 0 | id | uint32_t |
| 4 | offset | uint32_t |
| 8 | length | uint32_t |
| 12 | width | uint16_t |
| 14 | height | uint16_t |
| 16 | format | uint32_t |

Conteggio e campi multibyte del catalogo sono little-endian, senza padding.
Gli offset sono relativi all'inizio del pacchetto. `length` comprende soltanto
i dati dell'asset, senza intestazioni individuali:

| format | Dati |
| --- | --- |
| 1 = palette4_alpha4 | Palette di 16 RGB565, 32 byte MSB prima, poi `width * height` byte indice/alpha |
| 2 = rgb565 | `width * height * 2` byte di pixel RGB565, MSB prima |
| 3 = pcm_s16le_mono_24000 | Campioni mono con segno a 16 bit little-endian, 24000 Hz; `width = height = 0`, campioni = `length / 2` |

Il pacchetto vuoto contiene quattro byte zero. Non ci sono versioni, firme,
CRC o allineamenti aggiuntivi. Il preparatore controlla ID, formati, dimensioni,
lunghezze e capacità della Flash prima di scrivere il pacchetto finale.
FlashManager legge le voci direttamente nell'array di `FlashAsset`. La compilazione
verifica la dimensione degli enum e la posizione dei campi. Per usare questo formato
serve rigenerare e ricaricare il pacchetto sulla Flash.

## Stato dell'integrazione

Questo flusso prepara i dati sul PC. Il lettore del catalogo e delle porzioni
di asset è in [FlashManager](../EFES_FW_HumanSide/customLibs/FLASH/README.md),
sopra il driver W25Q32 condiviso. Non è ancora attivato nel firmware:
prima bisogna caricare il pacchetto e adattare Music e Display.
Il caricatore UART resta da realizzare e dovrà verificare i dati rileggendoli
dopo la scrittura.

La Music attuale legge ancora lo startup dall'indirizzo fisso `0x003D000C`:
**non legge ancora questo pacchetto**. Il nuovo flusso non genera più lo slot EFMA
legato a quell'indirizzo. Quando integreremo il catalogo, Music ricaverà posizione
e numero di campioni dall'ID, mentre il display userà formato e dimensioni.
Il WAV di errore è preparato come asset, ma non sostituisce automaticamente il beep del firmware.

Test di FlashManager, pacchetto, audio, immagini e geometrie KiCad:

```sh
make -C Firmware/Scripts check
```
