# EFES — Specifica SPI dell’uso normale

Comportamento dello STM32 Human Side dopo una calibrazione valida. La calibrazione è in [SteeringSensor_SPI.md](SteeringSensor_SPI.md) e [SteeringSensor_SPI_Wire.md](SteeringSensor_SPI_Wire.md).

## Regole comuni

- Stesse regole sul filo della calibrazione: STM32 master, FPGA slave, mode 0, byte da 8 bit, MSB first, 1.3125 MHz sul primo banco, campi little-endian
- Un byte `00` di attesa dopo la richiesta prima della risposta, `CS` mantenuto basso
- CRC-16/IBM-3740 identico alla calibrazione; esiti `00` OK, `01` In corso, `02` KO, `03` Please resend
- CRC/opcode errato o esito `03` su comando con risposta: fino a 3 ritrasmissioni (4 tentativi totali), poi `Error_Handler()`
- Esito KO dell’FPGA o uso errato della libreria: `Error_Handler()` immediato
- Angoli sul filo: `i32` radianti ×2^16, già corretti, riferiti allo zero e con il verso del volante applicato; lo STM32 converte in deci-gradi
- La libreria sullo STM32 applica le stesse regole di ritrasmissione della calibrazione; le funzioni di calibrazione e `setCalib` non restituiscono valori: o riescono o `Error_Handler()`

## Comandi

### `0A` — `START_READING`

**MOSI** `[0A][CRC]` · **3 B**

**MISO** `[0A][esito:u8][CRC]` · **4 B**

Inizia il campionamento continuo dell’uso normale. L’FPGA risponde **KO** se non ha una calibrazione attiva. Una volta inviato con esito OK, l’FPGA campiona finché: avviene un reset, oppure parte una calibrazione (che ferma da solo il campionamento normale). Dopo una calibrazione riuscita serve un nuovo `START_READING`.

### `0B` — `READ_SAMPLE`

**MOSI** `[0B][CRC]` · **3 B**

**MISO** `[0B][esito:u8][angle_A:i32][angle_B:i32][flags:u8][counter:u8][CRC]` · **14 B**

Restituisce l’ultimo sample disponibile. Con KO o Resend il payload è a zero e il CRC è valido. Se il sample non è ancora stato aggiornato l’FPGA restituisce l’ultimo sample con lo stesso contatore; prima del primo campione risponde con il bit sample valido a zero.

`flags`:

- bit 0: sample valido
- bit 1: canale A valido
- bit 2: canale B valido
- bit 3: implausibilità (calcolata dall’FPGA)
- bit 4–7: riservati, a zero

`counter` cambia a ogni nuovo campione; serve allo STM32 per aggiornare `received_at_ms` e rilevare lo stale.

### `0C` — `READ_PLAUSIBILITY_LIMIT`

**MOSI** `[0C][CRC]` · **3 B**

**MISO** `[0C][esito:u8][limite:u16][CRC]` · **6 B**

Restituisce in deci-gradi la massima differenza angolare ammessa fra canale A e B. È letta una sola volta da `SteeringSensor_init()`, senza richiedere una calibrazione attiva, e usata come fondo scala della barra di deviazione in UI. Con KO o Resend il limite è a zero e il CRC è valido.

## Comportamento dello STM32

- `isInit` e `isCalibrated` sono flag interni della libreria; con `isInit` vero e `isCalibrated` falso sono ammesse solo le funzioni di calibrazione e `setCalib`, altrimenti `Error_Handler()`
- `SteeringSensor_startReading()` è esplicito: App lo chiama dopo un `setCalib` riuscito, appena la calibrazione va in `READY`, e all’Exit di un tentativo fallito se resta attiva una calibrazione precedente
- Dopo `startReading`, `SteeringSensor_process()` invia `READ_SAMPLE` ogni periodo di campionamento (default 1 ms) e aggiorna l’ultimo sample
- La libreria espone un solo sample, l’ultimo ricevuto; App lo legge per puntatore
- `received_at_ms` del sample cambia solo quando cambia il contatore
- Durante la calibrazione non si legge lo stato normale; i comandi di calibrazione fermano il campionamento normale
- Il sample esposto contiene: `valid`, angoli A/B in deci-gradi, validità A/B, implausibilità, limite di deviazione, contatore, `received_at_ms`, `state`
- `state`: `OK`, `CHANNEL_A_INVALID`, `CHANNEL_B_INVALID`, `BOTH_CHANNELS_INVALID`, `PLAUSIBILITY_FAULT`; precedenza: entrambi invalidi, poi A, poi B, poi implausibilità; significativo solo con `valid` vero

## Comportamento di App

- App copia il sample in `Sensor_State` e calcola lo stale a 2,5 periodi di campionamento (`STEERING_SENSOR_STALE_MS`)
- Angolo di sterzo: media di A e B se stato `OK`; con A invalido usa B; con B invalido usa A; con implausibilità o entrambi invalidi non aggiorna
- Fault sensore e stale alzano `APP_FAULT_SENSOR`/`APP_FAULT_SENSOR_STALE`
- Banner alla comparsa di un nuovo fault, una volta per stato, principale `STOP THE VEHICLE IMMEDIATELY`; secondario:
  - “Channel A reading is compromised”
  - “Channel B reading is compromised”
  - “Both channel readings are compromised”
  - “Channel readings are implausible”
  - “Sensor data is stale”
- La comunicazione al Road Side è lasciata a una fase successiva

## Da definire lato FPGA

- Valore numerico del limite di plausibilità
- Frequenza di campionamento interno dell’FPGA (default indicato 1 kHz) e implementazione VHDL dei comandi
