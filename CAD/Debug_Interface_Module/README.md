# Debug Interface Module · EFES Steer-by-Wire

Il modulo ospita lo ST-Link V2 nella parte anteriore del guscio e instrada l'interfaccia SWD verso **HUMAN** oppure **ROAD** tramite uno slide switch 4PDT. Un coperchio unico chiude sia il vano dello ST-Link sia quello del selettore e dei cablaggi saldati. Il fronte del guscio arriva a filo della scocca blu sul lato USB e il coperchio prevede una finestra per i LED. L'ingombro della base è **101,70 × 35,00 mm** e il coperchio arriva a **21,90 mm** dal piano del telaio, esclusi la testa delle viti, il connettore USB e i cablaggi uscenti.

## File

- [Produzione e istruzioni](produzione/ISTRUZIONI.md)
- [Assieme FreeCAD](riferimento/assieme.FCStd) e [STEP di riferimento](riferimento/assieme.step)
- [Generatore](generate.py), [parametri](parameters.json) e [fonti](FONTI.md)

## Montaggio

1. Stampa la base sul suo fondo e il coperchio con il lato delle scritte sul piatto. Gli STL sono già orientati e traslati a Z=0. Controlla nell'anteprima dello slicer i ponti sopra i passaggi per fascette da 5 mm e 3,8 mm, le sedi dei dadi e l'incavo dell'attuatore. Tutte le scritte hanno caratteri alti 4,95 mm, tratti da 1,05 mm e incisione profonda 1,10 mm.
2. Prepara due viti passanti M3×30 e due dadi M3. I dadi si montano sotto la griglia. La lunghezza delle viti assume 2 mm complessivi di griglia e rondella.
3. Identifica i pin e pre-salda i fili a banco. Isola ciascuna saldatura con termorestringente. Cala lo switch dall'alto nella sua sede, con piano d'appoggio continuo sotto tutto il corpo. Innesta il Sullins sullo ST-Link mentre tieni entrambi in mano, con la chiave della femmina verso l'alto.
4. Raccogli i fili in un solo fascio, posalo dall'alto nella gola posteriore e avvolgilo con una fascetta passata sotto l'appiglio centrale. Una volta chiuso il coperchio, la gola forma un foro da **Ø10 mm**. Lascia un po' di gioco fra l'appiglio e le saldature dello switch. Prevedi anche un'ansa di servizio nei fili verso il Sullins per sollevare la coppia innestata di almeno **12 mm**.
5. Allinea i due fori del modulo alla griglia Eitech. I centri in XY sono `(17,30; −10,65)` e `(97,30; 9,35)`. La distanza è di otto passi in X e due in Y.
6. Passa una fascetta in nylon da **2,5 mm** nel tunnel. Cala dall'alto lo ST-Link già innestato al Sullins. La scocca blu poggia sul rialzo e il box nero entra tra le battute. Lascia la testa della fascetta di lato e stringi quanto basta per trattenere la scocca. Fissa insieme coperchio e base alla griglia con **due viti M3×30 passanti** con teste incassate in sedi Ø6,6 mm profonde 2,05 mm e dadi sotto al telaio e collega la prolunga.
7. Per estrarre lo ST-Link, stacca la prolunga, apri il coperchio e taglia la fascetta. Solleva insieme lo ST-Link e il Sullins finché il box è libero dalla sede. Afferra i due connettori e separali.

## Verifica meccanica

| Verifica CAD nominale | Risultato |
| --- | --- |
| Inserimento e rimozione | Verificata la corsa verticale continua di **12 mm** per ST-Link e Sullins già innestati, compresi gli inviluppi dei terminali isolati. Per l'estrazione si apre il coperchio e si taglia la fascetta. |
| Innesto nel Sullins | **4,10 mm** nominali nel modello accoppiato. Entrambi i connettori possono seguire insieme il piccolo gioco assiale nella sede. Il modello verifica il raccordo rigido pin per pin. |
| Contatti elastici del Sullins | Lo STEP rappresenta le molle in posizione fissa. Le punte dei pin attraversano in totale **0,717 mm³** di quella sola zona delimitata dal modello. La sezione A-A del costruttore e il maschio Sullins abbinato documentano l'interfaccia a molla per pin quadrati da 0,64 mm. Serve una prova di innesto con il clone. [Disegno femmina 11160](https://drawings-pdf.s3.amazonaws.com/11160.pdf) · [Disegno maschio 11091](https://drawings-pdf.s3.amazonaws.com/11091.pdf) |
| Accesso USB, LED e attuatore | Passano l'inviluppo della spina femmina da **20 × 12 mm** con **15 mm** aggiuntivi di corsa e le due visuali verticali dei LED attraverso la finestra superiore. La leva compie **2 mm** di corsa continua e resta **0,35 mm** sotto il piano superiore del coperchio. La sede del corpo ha **0,45 mm** di gioco per lato in pianta e il passaggio della leva misura **6,8 × 4,8 mm**. La corsa è verificata anche al limite del gioco in pianta. |
| Manutenzione | Controllati inserimento dall'alto dello switch e della coppia ST-Link–Sullins, apertura del coperchio fino a **10 mm** a intervalli, accesso verticale del cacciavite e passaggio delle viti fino al telaio. |
| Rialzo, fascetta e battute | Piano d'appoggio largo **15 mm** a quota Z **8 mm**. Il tunnel da **5 × 3,5 mm** passa sotto il rialzo. La sede da **23 × 9,7 mm** ha una battuta bassa in trazione e due spalle in spinta. Il centro resta libero per il Sullins. |
| Fissaggi e passaggio cavi | Due fori passanti condivisi da coperchio, base e telaio. Foro posteriore unico da **Ø10 mm** e sella da **10,4 × 6,5 mm** integrata nella parete. La vite posteriore è sopra il lato della sella. Il tunnel da **3,8 × 2,5 mm** sbocca prima del pilastro passante. |
| Cablaggio interno | Verificati **14,10 mm** fra i terminali del Sullins e il corpo dello switch, **14,65 mm** fra switch e appiglio e il libero passaggio di un fascio nominale Ø6 mm. Verificato lo spazio per le saldature isolate fino a Ø1,50 mm al Sullins e Ø1,40 mm al CIT. |
| Fabbricazione | Base e coperchio sono ciascuno un BRep valido a solido unico e hanno STL chiusi. Il generatore riapre lo STEP completo e verifica il numero di solidi. |

Verifica sul pezzo la posizione dello scalino nero e l'innesto con la femmina. I giochi nominali prima delle battute sono **0,45 mm** per lato con il box da **8,8 mm**. Il vano anteriore arriva internamente a Z **18,5 mm**. Il CAD verifica il contatto geometrico sulle battute. La resistenza sotto carico, la posizione effettiva di emissione dei LED e l'instradamento finale vanno provati sul montaggio reale.

## Cablaggio SWD

Per ciascun polo, porta il segnale dal clone al **C** del MS4208L4 e i due contatti laterali ai rispettivi target. Verifica col multimetro quali contatti chiudono per le posizioni **HUMAN** e **ROAD**, vista la rotazione dello switch nel modulo. Dal disegno CIT i quattro gruppi sono `1–C–2`, `3–C–4`, `5–C–6`, `7–C–8`. I terminali 9 e 10 appartengono alla carcassa dello switch. [Disegno e schema CIT MS4208](https://www.citrelay.com/wp-content/uploads/2025/05/Switch-MS4208.pdf)

| Segnale | Collegamento proposto | Human, PCB J7 | Road, PCB J14 |
| --- | --- | --- | --- |
| SWDIO | Polo 1, `1–C–2` | 8 | 5 |
| SWCLK | Polo 2, `3–C–4` | 6 | 3 |
| NRST | Polo 3, `5–C–6`, se il clone gestisce il reset STM32 | 4 | 1 |
| VTref | Polo 4, `7–C–8`, solo se l'uscita 3V3 sul target va a un ingresso VTref verificato sul clone | 7 | 7 |
| GND | Derivazione comune diretta ai tre dispositivi | 3 o 9 | 2 o 6 |

I riferimenti e i numeri sono quelli dei footprint e delle reti nelle revisioni PCB locali. Verifica serigrafia, orientamento e continuità sulle schede effettivamente montate. Identifica separatamente i pin del clone guardando il lato di innesto. Se un pin del clone eroga 3,3 V o 5 V, lascialo isolato. Alimenta ciascuna scheda dalla sua fonte. Verifica continuità selettiva e isolamento dei due rami a circuito spento. Cambia target con la sessione SWD chiusa e la USB scollegata. [PCB Human](../../PCB/PCB_HumanSide/PCB_HumanSide.kicad_pcb) · [PCB Road](../../PCB/PCB_RoadSide/PCB_RoadSide.kicad_pcb) · [Riferimento SWD ST](https://www.st.com/content/st_com/en/technical-documents/an5373-getting-started-with-stm32u5-mcu-hardware-development-stmicroelectronics_asset/chunk-007-topic-an5373-an5611-swd-pin-assigt.html)

## Rigenerazione

Il sorgente usa le API Python di FreeCAD e OpenCASCADE. È stato eseguito con **FreeCAD 1.1.4**. Il file FCStd contiene la geometria risultante e la struttura dell'assieme. Modifica `parameters.json` e rigenera per propagare le quote e rieseguire le verifiche. Gli assi hanno X lungo l'innesto dello ST-Link, Y trasversale al telaio e Z verticale. La vite anteriore è posizionata tramite `mount_grid_steps` a partire dalla vite posteriore.

Con il Python del pacchetto FreeCAD, usando la directory `usr` dell'AppImage estratta o il percorso equivalente dell'installazione:

```sh
efes_freecad=/percorso/alla/squashfs-root/usr
env PYTHONHOME="$efes_freecad" PYTHONPATH="$efes_freecad/lib:$efes_freecad/Mod" \
  "$efes_freecad/bin/python" generate.py --output /tmp/efes-debug-build
```

`--gui-colors` salva anche i colori nei documenti FreeCAD e nello STEP con un'installazione dotata di Qt. `--no-export --output /tmp/efes-debug-check` esegue soltanto i controlli nominali. Il generatore restituisce 1 se una verifica fallisce.
