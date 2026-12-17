# EFES firmware — Road Side

Questo documento raccoglie le decisioni già chiuse per il firmware Road Side.
Tutto ciò che non è elencato qui (controllo motore, soglie, dettagli interni
dello sweep, comportamento LED) va ancora definito in altre chat.

## Librerie condivise

Le librerie usate da entrambe le schede stanno in `Firmware/`, non vanno
duplicate in `EFES_FW_RoadSide`:

- `Firmware/customLibs/ADC/` (`EFES_ADC.h`, `ADC.c`)
- `Firmware/customLibs/CAN/` (`CAN.h`, `CAN.c`)
- `Firmware/customLibs/PWM/` (`PWM.h`, `PWM.c`)
- `Firmware/CAN_Protocol/` (`CAN_Protocol.h`, `CAN_Protocol.c`)

`Firmware/customLibs/DAC/` esiste ma il Road Side non lo usa.

Per integrare le librerie nel CMake del Road Side seguire il
`CMakeLists.txt` HumanSide: aggiungere i sorgenti condivisi e gli include
path relativi a `../customLibs/...` e `../CAN_Protocol`.

Le librerie specifiche del Road Side stanno in `EFES_FW_RoadSide/customLibs/`
(oggi `DRV8874/`). Il codice applicativo va tenuto separato dalle librerie,
come lato Human Side.

## Stile

Seguire `Firmware/AGENTS.md`. In particolare:

- tab per i rientri, graffa di apertura sulla stessa riga della firma
- `*` attaccato al tipo, `if`/`else` invece del ternario, `i++`
- commenti nuovi in inglese, brevi, senza punto finale
- controlli dei parametri all'inizio delle funzioni pubbliche, `Error_Handler()`
  con una condizione per riga e commenti allineati
- aprire i `.h` con nome della libreria, autore e breve uso
- mantenere la separazione tra libreria e applicazione (modello `SteeringSensor`
  / `ActuatorCalib` lato Human Side)

## Hardware e configurazione attuale

Da `EFES_FW_RoadSide.ioc` e `DRV8874.h`:

- STM32G431 a 168 MHz (attenzione: Human Side gira a 84 MHz)
- FDCAN1: PA11 RX, PA12 TX; `CAN_Standby` su PB3; 250 kbit/s come Human Side
- ADC1 injected, 3 rank: posizione motore (rank 1, ch5, PB14), velocità
  (rank 2, ch11, PB12), VREFINT (rank 3); trigger da TIM2 a 1 kHz
- ADC2 injected, 2 rank: IPROPI DRV8874 (rank 1, ch3, PA6), 12 V motore
  (rank 2, ch1, PA0); trigger da TIM4 a 100 Hz
- DRV8874: TIM3 CH2 VREF, CH3 EN/IN1, CH4 PH/IN2; PMODE PA4, nSleep PB11,
  nFault PA2 (EXTI2)
- LED: `LED_FAULT` PB4, `LED_ALIVE` PB6, `LED_MOTOR_ENABLE` PB7,
  `Board_LED` PC6
- interlock: `INTERLOCK_RELAY_CMD` PB5 (in realtà input `INTERLOCK_State`)
- USART1 PA9/PA10 presente ma non usato

Il driver `customLibs/DRV8874` espone `init/close/wake/sleep`,
`setControlMode`, `setCurrentLimit_mA`, `setDutyCycle`, `forward/reverse/
brake/coast`, `readCurrent_mA`, `faultIRQHandler`, `isFaultActive`,
`resetFault`. Usa la libreria PWM condivisa e `hadc2` canale 3 per IPROPI.

## Allineamenti librerie condivise (fatti per il Road Side)

- `CAN.h`: standby pin preso dal label CubeMX `CAN_Standby` (PB3 sul Road Side);
  capacità messaggi 8.
- `CAN.c`: `CAN_SIMULATE` configurabile (default 1 lato Human Side, 0 sul Road
  Side via CMake).
- Velocità CAN: Road Side portata a 250 kbit/s per allinearsi alla Human Side.
- `CAN_Protocol.h/.c`: aggiunte le funzioni simmetriche mancanti e i due
  messaggi settings; Road Feedback esteso a 7 byte.
- `EFES_ADC.h`: `main.c` Road Side allineato alla firma `ADC_init(handle,
  reference_rank)` con VREFINT su ADC1 rank 3.
- `DRV8874.c`: rimosso il minimo VREF (500 mV) per permettere il limite di
  corrente fino a 0.

## Protocollo CAN

Layout e ID sono definiti in `CAN_Protocol.h`.

| ID | Messaggio | Direzione | Lunghezza | Periodicità |
| --- | --- | --- | --- | --- |
| `0x100` | Steering Request | Human → Road | 3 byte | 100 Hz |
| `0x110` | Road Feedback | Road → Human | 5 byte | 100 Hz |
| `0x120` | HUMAN_CALIB | Human → Road | 1 byte | a evento |
| `0x130` | ROAD_CALIB | Road → Human | 5 byte | a evento; 100 Hz durante sweep |
| `0x140` | HUMAN_SET_CALIB | Human → Road | 2 byte | 100 ms finché `need_calib` |
| `0x150` | HUMAN_SETTINGS | Human → Road | 8 byte | al cambio / finché `need_settings` |
| `0x151` | HUMAN_CALIB_SETTINGS | Human → Road | 4 byte | al cambio / finché `need_settings` |

### Steering Request (`0x100`)

- byte 0-1: `target_angle_deci_deg`, int16 little-endian, decimi di grado,
  positivo = destra
- byte 2 bit 0: `request_valid`; bit riservati a 0

L'Human Side trasmette sempre a 100 Hz, anche con `request_valid` falso. Il
Road Side segue il target quando valido, altrimenti manda il motore in Coast.
L'assenza prolungata di richieste è rilevabile dal Road Side con un timeout
(valore e azione esatta da definire).

### Road Feedback (`0x110`)

- byte 0-1: `actual_angle_deci_deg`, int16 little-endian, decimi di grado,
  positivo = destra
- byte 2-3: `vehicle_speed_kmh`, uint16 little-endian
- byte 5-6: `motor_voltage_decivolt`, uint16 little-endian
- byte 4:
  - bit 0 `actuator_fault`: il Road Side non riesce a seguire la richiesta
  - bit 1 `interlock_ok`: interlock chiuso
  - bit 2 `speed_valid`: lettura velocità valida
  - bit 3 `need_calib`: il Road Side non ha una calibrazione valida
  - bit 4 `position_valid`: lettura posizione plausibile
  - bit 5 `need_settings`: il Road Side non ha ancora un settings di controllo valido
  - bit 6 `motor_supply_low`: tensione motore sotto soglia (diagnosi 12 V)
  - bit 7 riservato a 0

Va trasmesso a 100 Hz; l'Human Side considera il Road Side non rispondente
oltre 25 ms senza feedback.

Semantica di `need_calib`:

- il Road Side parte con `need_calib` vero e non può mai uscire da Coast senza
  una calibrazione valida
- entrando in una nuova calibrazione la calibrazione precedente è persa e
  `need_calib` torna vero
- diventa falso solo quando la nuova calibrazione viene applicata (Exit dopo
  sweep riuscito) oppure quando arriva una calibrazione valida con
  `HUMAN_SET_CALIB`
- con `need_calib` vero i dati che dipendono dalla calibrazione non sono
  affidabili e l'Human Side non li guarda; i flag di errore restano invece
  significativi

### HUMAN_CALIB (`0x120`)

1 byte di flag, evento:

- bit 0 `isCalibActive`
- bit 1 `requestStepRX`
- bit 2 `requestStepLX`
- bit 3 `isZeroConfirmed`
- bit 4 `startSteerSweep`
- bit 5-7 riservati a 0

Ogni frame è un evento: il Road Side reagisce al bit presente e risponde con
un `ROAD_CALIB` con lo stato corrente.

### ROAD_CALIB (`0x130`)

- byte 0 flag:
  - bit 0 `isCalib`: Road Side in modalità calibrazione
  - bit 1 `isZeroConfirmed`: conferma dello zero
  - bit 2 `steerSweepActive`: sweep automatico in corso
  - bit 3 `stepConfirmed`: conferma del passo
  - bit 4-7 riservati a 0
- byte 1-2: posizione potenziometro ADC grezza 12 bit, little-endian
- byte 3-4: zero ADC grezzo 12 bit, little-endian

A evento fuori dallo sweep; a 100 Hz durante lo sweep. La posizione è sempre
presente, così l'Human Side aggiorna lo slider anche durante lo sweep. A fine
sweep il Road Side restituisce anche lo zero catturato.

### HUMAN_SET_CALIB (`0x140`)

- byte 0-1: `zero_adc`, uint16 little-endian, valore ADC grezzo 12 bit

L'Human Side lo invia subito e ripete ogni 100 ms finché `need_calib` resta
vero, purché non sia in calibrazione e abbia uno zero salvato. Il Road Side
applica lo zero e abbassa `need_calib` quando la calibrazione è valida; ignora
il messaggio mentre è in modalità calibrazione.

### HUMAN_SETTINGS (`0x150`)

8 byte, campi bit-packed (bit 0 = bit 0 del byte 0):

- bit 0-9: `p` (uint, 0..1000 permille/deg)
- bit 10-23: `i` (uint, 0..10000 permille/(deg·s))
- bit 24-29: `d` (uint, 0..50 permille/(deg/s))
- bit 30-36: `window` (uint, 1..100 campioni media derivata)
- bit 37-48: `current_limit_mA` (uint, 0..3000 mA)
- bit 49-56: `supply_min_decivolt` (uint, 50..150 => 5.0..15.0 V)

### HUMAN_CALIB_SETTINGS (`0x151`)

4 byte:

- byte 0-1: `max_road_deci_deg`, uint16 little-endian (range sweep, 50..450 deci-deg)
- byte 2-3: `step_duration_ms`, uint16 little-endian (durata passo calibrazione)

## Calibrazione Road Side

### Ingresso e uscita

- Si parte da `Settings → Calibration → Road Side`, solo in PARK, con conferma
  OK/CANCEL come per Steering Wheel.
- L'Human Side invia `isCalibActive = 1`; il Road Side entra in modalità
  calibrazione: non segue più lo Steering Request, motore in Coast, risponde
  con `isCalib = 1`, e invalida la calibrazione precedente (`need_calib` vero).
- Dalla pagina di calibrazione non si esce prima di finire.
- Exit: l'Human Side mette `isCalibActive = 0`; il Road Side esce dalla
  modalità calibrazione appena lo vede.
- Retry: nessun comando dedicato; `isCalibActive` resta 1 e l'Human Side torna
  alla centratura. Il Road Side resta in modalità calibrazione con l'ultimo
  zero; `isZeroConfirmed` ricattura lo zero sulla posizione attuale e
  `startSteerSweep` fa ripartire lo sweep.

### Centratura

- L'operatore muove il motore a piccoli passi con LEFT/RIGHT.
- Una pressione = un passo; con long press l'Human Side invia un passo ogni
  100 ms.
- Ogni passo è una richiesta Human con feedback Road: l'Human Side invia
  `requestStepRX` o `requestStepLX`, il Road Side esegue il passo e risponde
  con `stepConfirmed`; l'Human Side non invia il passo successivo finché non
  arriva la conferma.
- La posizione assoluta del potenziometro arriva sempre in `ROAD_CALIB`.
- La grandezza del passo e il modo in cui il Road Side esegue il movimento
  sono dettagli interni del Road Side.

### Conferma zero e sweep

- OK conferma: l'Human Side invia `isZeroConfirmed = 1` e aspetta
  `isZeroConfirmed = 1` dal Road Side. Il Road Side cattura la posizione
  corrente come zero e risponde.
- Poi l'Human Side invia `startSteerSweep = 1`.
- Il Road Side esegue lo sweep automatico centro → destra → sinistra → centro
  e risponde con `steerSweepActive = 1` finché dura, poi `0`.
- Non si considera un timeout/stallo dello sweep: ci sono i limiti di corrente
  del driver. Fault motore, interlock aperto e posizione non plausibile sono
  i fallimenti: nessun campo di fallimento dedicato in `ROAD_CALIB`, si usano
  i flag del Road Feedback normale.
- Durante lo sweep i tasti DX/SX e OK sono ignorati.
- A fine sweep riuscito il Road Side mette in `ROAD_CALIB` anche lo zero ADC
  catturato.

### Risultato, Exit e persistenza

- A fine sweep l'Human Side mostra Exit / Retry; il risultato lo giudica
  l'operatore guardando il movimento.
- Exit dopo sweep riuscito: il nuovo zero diventa la calibrazione attiva, il
  Road Side lo applica e `need_calib` torna falso; l'Human Side lo salva.
- Se qualcosa fallisce dopo la conferma dello zero (es. durante lo sweep),
  lo zero non viene né applicato né salvato, `need_calib` resta vero e serve
  una nuova calibrazione. L'Human Side salva nel RingBuffer lo stato di
  calibrazione non valida.
- Non si salva nulla all'ingresso in calibrazione: un reset a metà procedura
  può far ricomparire la calibrazione precedente (accettato).
- Durante la calibrazione il Road Feedback continua normalmente.
- Durante la calibrazione l'Human Side sopprime solo i banner legati ai fault
  Road Side (`actuator_fault`, `interlock_ok`, `position_valid`); restano
  attivi il banner CAN stale e quello della tensione di ingresso.
- Perdita di un evento: nessuna gestione dedicata. La FSM Human Side non
  avanza finché non arriva la risposta; un guasto CAN generale viene già
  mostrato dal banner Human Side.

### Dettagli di movimento (punto 5)

- Brake in calibrazione ogni volta che il motore non si muove (attese
  comprese), Coast fuori dalla calibrazione quando fermo, PWM del controllo
  quando ci si muove. Il driver resta IN/IN con PWM OFF = Coast; l'App comanda
  `brake()`/`coast()` esplicitamente.
- Passo di centratura: impulso a duty pieno per una durata T ms in anello
  aperto, poi Brake; nessun `MotorControl`. La durata T è configurabile
  dall'Human Side (slider a passi di 1 ms) e salvata nei settings.
  `requestStepRX` = destra, `requestStepLX` = sinistra.
- Sweep: il Road Side genera gli angoli target e li passa a `MotorControl`
  (quindi il controllo è attivo durante lo sweep). Range = massimo angolo
  ruota dai settings (`steering_max_road_deci_deg`). Rampa centro → destra →
  sinistra → centro in ~5 s (≈1.25 s per tratta), poi 0.2 s di tenuta a
  centro prima di dichiarare fine. `steerSweepActive` = 1 durante, 0 alla fine.
- Fallimento sweep: lo sweep si interrompe, `steerSweepActive` torna 0 e resta
  visibile il flag che l'ha causato (`actuator_fault`, `interlock_ok` falso,
  `position_valid` falso); nessun campo di fallimento dedicato in `ROAD_CALIB`.
  La Human Side gestisce retry/exit e sopprime i banner in calibrazione.
- `need_settings` è un gate anche per la calibrazione: senza settings il Road
  Side non esegue la calibrazione; nessun campo aggiuntivo nel protocollo.

## Diagnosi alimentazione motore (12 V)

- `ADC_12V_Motor_scaled` (PA0, ADC2_IN1): partitore 84.5 kΩ / 10 kΩ (rapporto
  9.45) sul rail `12V_Protected_Motor`, stesso della Human Side.
- Campionamento ADC2 (IPROPI ch3 + 12 V ch1) a 100 Hz, trigger da **TIM4**
  configurato nel `.ioc` come ADC1.
- Soglia di undertensione motore: setting Human Side (default 9 V), passato nel
  messaggio settings.
- La tensione motore viene inviata alla Human Side nel Road Feedback a 100 Hz
  in deci-volt (serve estendere il messaggio: oggi è 5 byte) perché possa
  mostrarla in UI.
- Flag `motor_supply_low` nel Road Feedback (bit 6): **latchato** con lo stesso
  reset degli altri latch (`request_valid` falso, non in calibrazione,
  condizione rientrata). Non alza `actuator_fault`, che resta solo per i guasti
  dell'attuatore. La Human Side lo gestisce come errore/banner; soppresso in
  calibrazione come gli altri flag. Forza Coast.

## LED e interlock hardware

- LED attivo = pin alto (catodo via BSS138). `Board_LED` (PC6) inutilizzato;
  LED4/LED5 blu = indicatori rail 3V3/5V, non comandati.
- `INTERLOCK_RELAY_CMD` (PB5) è in realtà l'**input** dello stato interlock
  (`INTERLOCK_State`, alto = chiuso); il relè è comandato tutto in hardware.
- `LED_ALIVE` (PB6, verde): lampeggia sempre, periodo 1 s.
- `LED_FAULT` (PB4, rosso): acceso se il Road Side non è in grado di
  funzionare: `actuator_fault` latchato, interlock aperto, `position_valid`
  falso. Non include `need_calib` né `need_settings`.
- `LED_MOTOR_ENABLE` (PB7, giallo): acceso quando il motore può essere
  attivamente controllato: per l'intera calibrazione e in funzionamento normale
  quando il controllo è attivo (`request_valid` vero, `need_calib` falso,
  nessun timeout, nessun fault); spento altrimenti.
- La logica dei LED è raggruppata in un unico punto ed è solo uno snapshot
  dello stato attuale.

## Catena sensori e loop di controllo

- Loop di controllo a 1 kHz: TIM2 triggera ADC1 (1 kHz) e al campione nuovo
  (flag `controlUpdateNeeded`) gira un passo di `MotorControl` nel main loop.
- Posizione: potenziometro 1:1 col motore, milligradi `int32_t`, positivo =
  destra (segno da verificare a banco). Calcolo esatto della frazione `f` per
  inversione del partitore pull-down (nessuna linearizzazione), poi
  `theta = (f - f_zero) * TRAVEL_DEG * sign`. Tutti i valori del circuito in
  `#define`.
- Velocità: km/h interi, 0..180, mappatura lineare in mV tra le soglie derivate
  dal range reale con margine percentuale (5%) e saturazione fuori.
- Validità (posizione e velocità): falso sotto 150 mV (open-circuit),
  nessun controllo alto, falso finché non arriva il primo campione.
- Nessun filtro software: basta il filtro hardware.
- IPROPI fuori dal controllo: solo logging/safety check.
- La curva cinematica motore↔ruota (LUT dal simulatore, 201 punti) sta fuori
  dal loop: target ruota (saturo a ±45°) → mappa inversa → angolo motore;
  angolo motore misurato → mappa diretta → `actual_angle`.
- Il loop lavora in angolo motore (la posizione del motore è la variabile
  controllata naturalmente).

## Funzionamento normale — comportamento atteso

- Closed-loop sul target ricevuto in Steering Request; quando
  `request_valid` è falso il motore va in Coast.
- Senza calibrazione valida (`need_calib` vero) il Road Side resta in Coast.
- Stato sicuro globale: **Coast**. In calibrazione, quando non ci si muove, il
  motore va in Brake.
- Timeout Steering Request: 25 ms (2.5 periodi), azzerato a ogni frame
  ricevuto. Scaduto → Coast.
- `motorControl` riceve un flag di attivo: quando non è attivo azzera subito
  lo stato interno.
- Quattro componenti del comando motore: Coast, Brake (solo calibrazione),
  uscita di `motorControl`. Un solo punto (l'App) sceglie.
- La posizione arriva dal potenziometro tramite ADC; `position_valid` è vero
  quando la lettura è plausibile ed è usato sia in funzionamento normale sia
  in calibrazione.
- La velocità simulata arriva dal potenziometro; `speed_valid` riflette la
  validità della lettura.
- L'interlock hardware disabilita il comando del motore indipendentemente dal
  firmware; `interlock_ok` riporta lo stato. Il pin `INTERLOCK_State` alto =
  interlock chiuso, letto a ogni tick a 1 kHz (da verificare a banco).
- `position_valid`: campione presente e `voltage_mV >= 150`, falso finché non
  arriva il primo campione, nessun controllo alto (stessa logica per
  `speed_valid`).
- `actuator_fault` (guasto DRV8874/attuatore): nFAULT su EXTI2, solo protezioni
  hardware (OCP fissa ~10 A con retry automatico 2 ms; UVLO; CPUV; TSD; il
  chopping ITRIP da VREF non abbassa nFAULT). Il fault viene **latchato** in
  firmware: l'ISR dell'EXTI2 (fronte di discesa) alza il flag, che comanda
  Coast. Rilascio del latch: Steering Request con `request_valid` falso, non in
  calibrazione, e nFAULT di nuovo alto (letto dal pin); se nFAULT resta basso
  il latch resta. Con il latch attivo il motore è in Coast.
- Il Road Side non riceve il motivo di `request_valid` falso: decide solo in
  base al flag.

## Controllo motore (punto 3b, decisioni chiuse)

- PID classico sull'errore, loop 1 kHz, calcolo in float, uscita duty in
  permille int16 (−1000..+1000). Errore = target − posizione in milligradi.
- Coefficienti: P [permille/°], I [permille/(°·s)], D [permille/(°/s)].
- Derivata sull'errore, media mobile su N campioni (default 10 = 10 ms).
- Saturazione ±1000; anti-windup: integrale non aggiornato se il comando
  satura nella stessa direzione dell'errore; integrale limitato a ±1000.
- Default: P 200, I 0, D 4, N 10. Range: P 0..1000, I 0..10000, D 0..50,
  N 1..100. Limite di corrente 0..3000 mA (default 3000).
- Limite di corrente hardware sul DRV8874 (VREF), da settings Human Side con
  saturazione locale. 0 = motore bloccato elettricamente, 3 A = protezione
  (stallo 2,2 A). Va rimosso il minimo VREF (500 mV) nella libreria DRV8874
  per poter scendere a 0.
- Nessuna rampa sul riferimento, nessuna logica di stallo.
- Libreria: `customLibs/MotorControl/` (MotorControl_init/setParameters/
  reset/update). Non conosce ADC/DRV8874/CAN/scheduling.
- Documento di dettaglio: `/home/andrea/.copilot/session-state/
  aaed1893-960e-4730-a167-b6187cc80267/files/controllo-motore-design.md`.

### Semantica di `need_settings`

- Vero al reset: il Road Side resta in Coast finché non riceve un settings
  valido (gate unico, vale anche per la calibrazione).
- Diventa falso al primo settings valido e resta falso (nessun timeout).
- Settings valido ma con valori fuori range: saturati ai range del Road Side
  (che coincidono con quelli Human Side), poi applicati. Settings con formato
  non valido: ignorato, restano i valori precedenti e `need_settings` non
  cambia.
- L'Human Side manda i settings come primo messaggio dell'init, li rimanda
  ogni 100 ms finché `need_settings` vero, e per READY li tratta come
  `need_calib`.

## Tabella cinematica generata

La tabella motore↔ruota sta in `customLibs/Kinematics/Kinematics_generated.[ch]`
(file generati, esclusi da Git) e si rigenera dal progetto dello steering
simulator con `Firmware/Scripts/KinematicsGeneration/generate_kinematics.py`.
Vedi il README dello script per i dettagli.

## Punti aperti

- **Lato Human Side** (in altre chat): invio di `HUMAN_SETTINGS` e
  `HUMAN_CALIB_SETTINGS`, decodifica dei byte aggiuntivi del Road Feedback
  (tensione motore, `motor_supply_low`, `need_settings`), gestione banner
  `motor_supply_low`, slider durata passo. La libreria `CAN_Protocol` e' gia'
  aggiornata con encode/decode.
- **Verifica a banco**: segni `POSITION_SIGN`/`MOTOR_SIGN`, corsa potenziometro
  `POSITION_POT_TRAVEL_DEG`, taratura PID e limite corrente.
- **IPROPI**: lettura/logging da aggiungere quando serve (non entra nel
  controllo).
