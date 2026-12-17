# Gestione dei fault — Human Side

Questo documento riassume i fault gestiti dallo STM32 Human Side, come vengono rilevati e cosa provocano nel sistema.

## Principio

L'App calcola in un unico punto un insieme di fault, uno per condizione. Ogni fault:

- alza il proprio bit nel bitmask dei fault e ha un livello: errore o warning;
- quando il bit passa da 0 a 1 mostra il proprio banner e fa partire il suono del livello;
- quando il bit torna a 0 il fault è rientrato; se si ripresenta il banner viene mostrato di nuovo;
- se più fault salgono insieme i banner vengono accodati con gli errori prima dei warning, in ordine di gravità.

I banner hanno due gravità:

- **errore**: bordo rosso lampeggiante, titolo **STOP THE VEHICLE IMMEDIATELY**, sotto la descrizione del singolo caso e suono d'errore;
- **warning**: bordo giallo lampeggiante, titolo **STOP FOR SERVICE SOON**, sotto la descrizione del singolo caso e suono di warning.

Lo Steering Request verso il Road Side contiene solo `target_angle_deci_deg` e `request_valid`. Il Road Side segue il target quando `request_valid` è vero, altrimenti manda il motore in Coast. Il motivo per cui la richiesta non è valida non viene trasmesso: resta visibile sull'Human Side con banner e indicatori.

## Tabella dei fault

| Fault | Livello | Rilevazione | Richiesta CAN | Testo del banner | Indicatori e altre azioni |
| --- | --- | --- | --- | --- | --- |
| Canale A non valido | Warning | Flag `channel_a_valid` falso dal campione del sensore | Valida, angolo dal canale B | Channel A reading is compromised | Home SENSORS croce; pagina Sensor grafico non valido |
| Canale B non valido | Warning | Flag `channel_b_valid` falso dal campione del sensore | Valida, angolo dal canale A | Channel B reading is compromised | Home SENSORS croce; pagina Sensor grafico non valido |
| Entrambi i canali non validi | Errore | Entrambi i flag falsi dal campione | Non valida | Both channel readings are compromised | Home SENSORS croce; angolo volante non aggiornato |
| Plausibility fault | Errore | Flag `plausibility_fault` vero dal campione | Non valida | Channel readings are implausible | Home SENSORS croce; angolo volante non aggiornato |
| Sensore stale | Errore | Nessun campione nuovo entro 2.5 periodi di campionamento | Non valida | Steering wheel angle is not updating | Home SENSORS croce; pagina Steering non mostra il valore |
| Road Side non risponde | Errore | Nessun Road Feedback entro 2.5 periodi di trasmissione (25 ms) | Sempre trasmessa, anche valida | Road Side is not responding, road wheels are not steered | Home CAN croce; Home ROAD ECU croce; pagina Steering STALE |
| Actuator fault | Errore | Bit `actuator_fault` vero o `position_valid` falso nel Road Feedback | Sempre trasmessa, anche valida | Steering actuator fault, road wheels cannot be moved | Home ROAD ECU croce; pagina Steering FAULT |
| Interlock aperto | Errore | Bit `interlock_ok` falso nel Road Feedback | Sempre trasmessa, anche valida | Interlock is open, road wheels cannot be moved | Home ROAD ECU croce; pagina Steering INTERLOCK OPEN |
| Velocità non valida | Errore | Bit `speed_valid` falso nel Road Feedback | Non valida: il target non si può calcolare | Vehicle speed reading is not valid | Home SPEED mostra N/A |
| Tensione sotto soglia di warning | Warning | Tensione di ingresso sotto la soglia di warning | Non cambia | Supply voltage is low | Home SUPPLY in giallo |
| Tensione sotto soglia di errore | Errore | Tensione di ingresso sotto la soglia di errore | Non cambia | Supply voltage is too low | Home SUPPLY in rosso |
| Tensione sopra soglia di overvoltage | Errore | Tensione di ingresso sopra la soglia di overvoltage | Non cambia | Supply voltage is too high | Home SUPPLY in rosso |
| Alimentazione motore bassa | Errore | Bit `motor_supply_low` vero nel Road Feedback | Non cambia | Motor supply is too low, road wheels cannot be moved | Pagina Steering tensione motore in rosso |

Durante la calibrazione del Road Side i fault Actuator fault, Interlock aperto e Alimentazione motore bassa non vengono generati. Velocità non valida resta attiva.

## Uscita da PARK (READY)

L'ingresso in PARK è sempre libero. L'uscita da PARK con long press di MODE è permessa solo se READY è vero:

- calibrazione volante valida;
- Road Side calibrato (`need_calib` falso nel Road Feedback);
- Road Side con impostazioni ricevute (`need_settings` falso nel Road Feedback);
- nessun fault di livello errore attivo.

I warning non bloccano. READY è indipendente dalla modalità: vale sia in PARK sia in guida. Se l'uscita da PARK è bloccata, il long press viene ignorato con il suono di deny.

## LED

- **Strip**: FAULT se c'è almeno un errore, altrimenti F1 durante la calibrazione volante o del Road Side, WAVE in PARK, FILL in guida con percentuale sulla velocità (fondo scala 180 km/h).
- **FAULT**: acceso con almeno un errore, spento con soli warning.
- **READY**: acceso quando READY è vero.
- **ACTIVITY**: acceso con almeno un warning.
- **ALIVE**: lampeggia sempre con periodo 1 s.
- Gli altri LED restano spenti.

Luminosità, volume e spunta Startup Effects sono in `Settings → UI`. Con Startup Effects spento non partono display, suono e LED di startup.

## Quando `request_valid` è falso

- modalità `PARK`;
- sensore non calibrato (l'ingresso in modalità di guida è impedito);
- calibrazione in corso (il campione del sensore non è valido);
- entrambi i canali del sensore non validi, plausibility fault, sensore stale;
- velocità non valida, perché il target non si può calcolare.

## Indicatori

- **Home**: SENSORS, CAN e ROAD ECU mostrano tick o croce in base ai fault; SPEED mostra N/A se la velocità non è valida; SUPPLY mostra la tensione di ingresso in volt con colori in base alle soglie, o N/A se la lettura non è disponibile.
- **Pagina Steering**: STALE se il feedback non arriva, INTERLOCK OPEN se l'interlock è aperto, FAULT se c'è actuator fault, VALID altrimenti. Precedenza: STALE, poi INTERLOCK OPEN, poi FAULT. Nella riga dello storico è mostrata la tensione motore (`motor_voltage_decivolt`) con un decimale, in rosso se `motor_supply_low`, N/A se il Road Feedback non è valido.
- **Pagina Sensor**: grafico e storico usano il campione solo se entrambi i canali sono validi e non c'è plausibility fault.

## Tensione di ingresso

La tensione di ingresso è letta dal partitore `ADC_12V_scaled` (R_top = 84.5k, R_bottom = 10k, rapporto 9.45) e mostrata in volt con al massimo un decimale. Le due soglie sono configurabili da `Settings → Supply` con step 0.5 V, range 5.0–15.0 V:

- **Supply warning**: default 10.0 V;
- **Supply error**: default 9.0 V;
- **Overvoltage threshold**: default 16.0 V, range 5.0–25.0 V.

La valutazione guarda prima l'errore, poi il warning: se la soglia di errore è sopra quella di warning si genera sempre errore. La tensione bassa non tocca `request_valid`.

## Impostazioni inviate al Road Side

`HUMAN_SETTINGS` (P, I, D, D-window, limite corrente, alimentazione motore minima) e `HUMAN_CALIB_SETTINGS` (range sweep, durata passo) sono inviati:

- come primi messaggi dopo l'init;
- ogni 100 ms finché `need_settings` è vero nel Road Feedback;
- a ogni cambio di una di queste impostazioni (entrambi i messaggi).

P, I, D, D-window, limite corrente e alimentazione minima sono in `Settings → Motor`; durata passo iniziale e incremento in `Settings → Calibration`, insieme al range sweep. Se `need_settings` è vero la calibrazione Road Side non parte.

## Comportamento verso il Road Side

- L'Human Side trasmette lo Steering Request a 100 Hz sempre, anche con `request_valid` falso, così il Road Side può rilevare con un timeout l'assenza di comandi.
- Se il CAN è stale lato Human Side, l'Human Side continua a trasmettere per provare a riprendere il controllo dello sterzo.
- La prontezza del Road Side non è un input dell'Human Side: il Road Side decide se accettare le richieste.
