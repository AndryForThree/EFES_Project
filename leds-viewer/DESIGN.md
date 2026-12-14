# LED Human Side — note di design

Appunti presi durante la definizione delle animazioni. Servono per portare il
comportamento in C senza doverlo reinventare.

## Hardware

- 2× 74HC595D cascati su SPI1: U9 = byte basso (bit 0-7), U8 = byte alto (bit 8-15)
- SIN = `PERIPH_SPI_MOSI`, SCK = `PERIPH_SPI_CLK`, RCLK = PB6, OE comune = PB9 / TIM17_CH1
- 16× BSS138 low-side, 1k in serie al gate, 10k di pulldown
- LED da 3V3, catodo → 56R (verde) o 91R (giallo/rosso) → drain
- Nessuna lettura di ritorno: lo stato è quello dell'ultimo frame latchato

Conseguenze da rispettare:

- **Il dimming è globale**: l'OE è unico sui due 595, quindi la luminosità agisce
  su tutti e 16 i LED insieme. Non esiste dimming per singolo LED
- **Il colore è fissato dall'hardware**, l'app non lo può cambiare
- Ogni cambio frame costa un trasferimento su SPI1, condiviso col display:
  le animazioni devono avere un periodo applicativo (40-50 ms per passo è
  abbondante), non aggiornare ad ogni giro del superloop
- Una sola frequenza PWM: `LEDS_PWM_FREQUENCY_HZ` = 1000, non è un parametro di animazione

## Mapping bit → LED

| bit | net | LED | colore | posizione |
|---|---|---|---|---|
| 0-7 | `SpeedStrip_0..7` | LED5, 9, 12, 17, 6, 10, 13, 18 | verde×4, giallo×2, rosso×2 | barra sinistra→destra |
| 8 | `Ready` | LED3 | verde | fila alta, x≈43.6 |
| 9 | `Activity` | LED7 | giallo | fila alta, x≈49.5 |
| 10 | `Fault` | LED11 | rosso | fila alta, x≈55.3 |
| 11 | `Alive` | LED15 | verde | fila alta, x≈61.4 |
| 12-15 | `Spare_0..3` | LED4, 8, 14, 16 | verde | fila bassa, sotto la spia corrispondente |

Fuori dal registro: LED1 (5 V) e LED2 (3V3) sono indicatori di alimentazione
sempre accesi, `Board_LED` (PC6) è un GPIO di debug.

## Driver esistente

[customLibs/LEDS/LEDS.c](../Firmware/EFES_FW_HumanSide/customLibs/LEDS/LEDS.c),
driver generico, non conosce il significato dei bit:

- `LEDS_write(frame)`, `LEDS_set_brightness(percent)`
- arbitraggio di SPI1 con il display tramite `LEDS_spi_busy` / `LEDS_needs_process`
- latenza di un frame per volta, latch al deselect

Il driver non fa pacing: `LED_HumanSide` compone il frame e chiama `LEDS_process`
al suo ritmo.

## Animazione di avvio — CONFERMATA

Tutto si accende insieme, si muove solo la luminosità.

| fase | durata | luminosità |
|---|---|---|
| fade-in | 700 ms | 0 → 100% |
| pulse ×3 | 700 ms ciascuno | 100 → 70 → 100, lineare |
| tenuta | 250 ms | 100% |
| fade-out | 700 ms | 100 → 0% |
| fine | — | frame 0, luminosità riportata al default |

Durata totale 3.75 s, ricavata dalle define (non scritta a mano).

Define nel `.c` di LED_HumanSide:

```c
#define LED_HUMAN_STARTUP_FADE_IN_MS       700
#define LED_HUMAN_STARTUP_PULSE_HALF_MS    350   // durata di una salita o discesa
#define LED_HUMAN_STARTUP_PULSE_COUNT      3
#define LED_HUMAN_STARTUP_PULSE_MIN_PCT    70    // DC a cui scende il pulse
#define LED_HUMAN_STARTUP_HOLD_MS          250
#define LED_HUMAN_STARTUP_FADE_OUT_MS      700
```

Il pulse è lineare: scende da 100 a 70 in mezza pulsazione e risale, senza
floating point e senza tabelle

Scelte confermate:

1. "velocità PWM" = durata del fade, non frequenza (la frequenza resta 1 kHz)
2. profondità del pulse espressa come **DC di arrivo** (70 = scende al 70%)
3. 3 pulsazioni (durata totale 3.75 s)
4. tenuta al massimo di 250 ms tra ultimo pulse e fade-out, la teniamo

Alla fine l'animazione deve restituire il controllo all'app e ripristinare la
luminosità di default, altrimenti tutto resta spento.

## Animazioni Parking (barra)

### Parking F1

Pattern alternato che cambia ogni fase (1.6 s = 8 flip da 200 ms):

| fase | mask | acceso |
|---|---|---|
| 0 | 0xAA / 0x55 | LED dispari / pari |
| 1 | 0xCC / 0x33 | 1,2,5,6 / 3,4,7,8 |
| 2 | 0xF0 / 0x0F | 1-4 / 5-8 |
| 3 | 0x81 / 0x7E | solo le estremità / i 6 centrali |

### Parking wave

La coppia centrale si apre fino a tutta la barra accesa, poi si spengono i LED
centrali fino a lasciare solo gli estremi, poi il ciclo si inverte.
140 ms per passo, 12 passi (1.68 s):

| passo | mask | acceso |
|---|---|---|
| 1 | 0x18 | 3-4 |
| 2 | 0x3C | 2-5 |
| 3 | 0x7E | 1-6 |
| 4 | 0xFF | tutti |
| 5 | 0xE7 | spenti 3-4 |
| 6 | 0xC3 | spenti 2-5 |
| 7 | 0x81 | solo gli estremi |
| 8-12 | 0xC3, 0xE7, 0xFF, 0x7E, 0x3C | ciclo inverso |

Entrambe toccano solo il byte basso, quindi si possono combinare con le spie.

## Barra velocità (guida)

Un segmento ogni 25 km/h, 8 segmenti fino a 200 km/h. I colori fisici danno
già la scala: 4 verdi (0-100), 2 gialli (100-150), 2 rossi (150-200).

Sopra `SPEED_WARN_KMH` = 150 i rossi accesi lampeggiano a `SPEED_FLASH_MS` = 130 ms.
Lampeggiano solo i rossi già accesi, così non si apree un buco nella barra:
a 165 lampeggia solo il primo rosso, a 200 lampeggiano tutti e due.

Due varianti da confrontare: rossi simultanei e rossi alternati.

Parametri: `SPEED_SEGMENT_KMH`, `SPEED_WARN_KMH`, `SPEED_FLASH_MS`, `SPEED_RED_MASK`.

## Guasto

I due LED esterni di ogni lato accesi fissi (`0xC3`): bit 0, 1, 6, 7. Il LED
FAULT resta l'allarme. Nessun codice sulla barra: i dettagli dei fault
(sensore, road, CAN, attuatore) sono sulla pagina del display.

Regola di priorità: con un fault attivo la barra mostra il pattern di guasto,
non la velocità. Un colpo d'occhio, come nei sistemi automotive veri.

## Significato delle animazioni

- **F1 = in attesa**: la richiesta è stata ricevuta ma il sistema non è ancora
  operativo. Candidati: calibrazione in corso, richiesta di guida non ancora
  soddisfatta (`actuator_ready` / `can_online`)
- **Wave = riposo**: lo stato PARK tranquillo
- **Guasto = barra con i 4 LED esterni fissi + FAULT acceso**. Fisso, non
  ciclico: si legge in un'occhiata e non duplica il FAULT con un'animazione
  ambigua. Il dettaglio di quale guasto è resta sul display

## Punti ancora aperti

- wave in park continua o solo come transizione di ingresso (conflitto con ALIVE
  che già indica "sono vivo")
- significato delle 4 spie (READY / ACT / FAULT / ALIVE): eventi o riflesso di `Operating_State`
- ruolo degli spare
- comportamento della barra fuori dal parking (legata alla velocità? isteresi?)
- dove vive la logica: `App.c` o modulo dedicato
- riepilogo: le animazioni sono state validate solo nel viewer, manca la prova su banco

## Implementazione C

`customLibs/LEDS/` è il driver generico: `LEDS_write(uint16_t)` con 16 bit,
`LEDS_set_brightness`, `LEDS_process`, `LEDS_spi_busy`, `LEDS_needs_process`.
Non conosce il significato dei bit.

`customLibs/LED_HumanSide/` è il livello applicativo (`LED_HumanSide.c/.h`):

- `LED_HumanSide_setStrip(animation, percent)` — barra: OFF, FILL, WAVE, F1, FAULT
- `LED_HumanSide_setLed(led, animation, period_ms)` — spie: OFF, ON, BLINK
- `LED_HumanSide_setBrightness(percent)` — massimo di luminosità, le animazioni
  possono solo scendere sotto
- `LED_HumanSide_startup()` — scena che prende tutto e restituisce il
  controllo alla fine, senza bisogno di segnalarlo all'App

Riapplicare la stessa configurazione non fa ripartire la fase; cambiare
animazione o periodo sì, e il blink parte sempre acceso.

## Strumento di lavoro

[leds-viewer/index.html](index.html) — single file, nessuna dipendenza.
Riproduce il layout reale (coordinate dal PCB) e implementa le stesse chiamate
del driver (`set`, `setBar`, `setStatus`, `setBrightness`), così il porting in C
è quasi copia-incolla. C'è il bottone Riavvia e lo slider di luminosità globale.
