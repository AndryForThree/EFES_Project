# Calibrazione dello sterzo EFES via SPI

## Sensore e metodo

Il TLE5009A16D ha due die GMR. Ciascuno fornisce una coppia seno/coseno, letta tramite ADC a 10 bit. Il volante ha una corsa meccanica nominale da −170° a +170°. Il min/max di Infineon usa un giro completo per acquisire i veri estremi. Con la corsa EFES, uno degli estremi può cadere nei 20° mancanti, a seconda dell’orientamento del magnete. Per calibrare il gruppo montato, senza rimuovere i finecorsa, usiamo l’**ellipse fitting**. [Datasheet del sensore, §2.5](https://www.infineon.com/assets/row/public/documents/30/49/infineon-tle5x09a16-d-datasheet-en.pdf#page=25) · [Procedura min/max Infineon, §3.4.4](https://www.infineon.com/assets/row/public/documents/30/49/infineon-tle5009-exxxx-datasheet-en.pdf#page=19)

Le coppie seno/coseno disegnano quasi un’ellisse completa. Il fit usa punti distribuiti lungo la corsa anche quando manca un estremo. Per ciascun die stima centro, semiassi e inclinazione, da cui si correggono offset, differenze di ampiezza e scostamento dalla quadratura. La correzione sottrae il centro, ruota il punto sugli assi dell’ellisse e lo normalizza a un cerchio. Lo STM32 ricava quattro coefficienti per applicare questa trasformazione. Il perno fissa lo zero meccanico e il verso noto della passata permette di ricavare il segno di ciascun die. Gli angoli intermedi possono essere sconosciuti e l’operatore può variare la velocità durante la passata, purché i punti restino distribuiti lungo la corsa. [Libreria C b2ac](https://github.com/hbldh/b2ac)

## Responsabilità

- Lo **STM32 Human Side** è il master e l’**FPGA** è lo slave. Il collegamento previsto usa SPI3 e `SENSOR_SPI_nCS`.
- **SteeringSensor** gestisce la procedura, legge i campioni tramite il driver SPI, calcola i due fit e invia le correzioni. App inoltra i pulsanti e rende disponibile alla UI lo stato del sensore tramite `App_View`.
- L’**FPGA** acquisisce e conserva i campioni durante la passata. Ricava lo zero corretto con il CORDIC al caricamento del fit. Durante l’uso applica le correzioni prima del CORDIC e riferisce l’angolo allo zero e al verso del volante. Lo STM32 legge e usa gli angoli assoluti restituiti via SPI.

## Procedura concordata

1. **Zero.** Da `Settings → Calibration → Steering Wheel`, l’operatore inserisce il perno e preme **OK**. Lo STM32 invia `CAPTURE_ZERO`. L’FPGA salva al proprio interno i quattro valori ADC del primo campione completo ricevuto dopo il comando. Alla lettura successiva lo STM32 riceve l’esito **Completato**. Il riferimento grezzo resta sull’FPGA.
2. **Passata.** L’operatore rimuove il perno, porta il volante alla battuta sinistra e preme **OK**. Lo STM32 invia **START_CALIB** e aspetta un periodo di campionamento prima di dare il via all’operatore. L’FPGA azzera il contatore e salva in RAM, in ordine, i gruppi `cos A, sin A, cos B, sin B`. Alla battuta destra l’operatore preme **OK** e lo STM32 invia **STOP_CALIB**. L’FPGA verifica il CRC, congela il buffer e risponde nella stessa transazione con **OK** e il numero effettivo di acquisizioni, oppure con **KO**.
3. **Lettura e fit.** Dopo un esito **OK** di **STOP_CALIB**, lo STM32 invia `READ_CALIB`. Un’unica risposta contiene tutti i campioni in ordine, nel numero annunciato, e un CRC finale. Lo STM32 verifica il CRC dell’intera risposta prima di usare i campioni. Poi controlla il minimo di acquisizioni valide, calcola i due fit e verifica i salti tra campioni consecutivi. Solo se entrambi i die passano i controlli, invia le nuove correzioni.
4. **Applicazione della nuova calibrazione.** Lo STM32 invia i parametri del fit appena stimato e il segno del verso per ciascun die come parte della procedura in corso. L’FPGA verifica i parametri, applica le nuove correzioni alla lettura grezza salvata col perno e ricava con il CORDIC i due riferimenti angolari di zero. Attiva insieme le correzioni complete dei due die e conferma l’esito. Se rifiuta i parametri, conserva il set precedente.

Se l’operatore preme **Indietro**, il tentativo viene annullato e la calibrazione già attiva resta disponibile. Se scade il tempo massimo della passata, lo STM32 invia **ABORT_CALIB**. Se invece l’FPGA deve acquisire oltre la capacità del buffer prima di **STOP_CALIB**, interrompe la raccolta, invalida la passata e risponde direttamente **KO** a **STOP_CALIB**. Per scartare i campioni basta invalidare il buffer.

### Controllo dei salti

Il numero minimo di campioni evita di avviare il fit con troppo pochi punti. Il controllo dei salti intercetta invece tratti poco campionati anche quando il fit ha trovato un’ellisse valida. Lo STM32 esegue entrambi i controlli perché ha già i campioni e i coefficienti del fit in RAM. Può decidere se accettare la passata prima di inviare le correzioni all’FPGA. Il CORDIC dell’FPGA continua a calcolare l’angolo durante l’uso normale.

Per ciascun die, lo STM32 applica la correzione e prende due vettori consecutivi `(x1, y1)` e `(x2, y2)` nell’ordine di acquisizione.

- Il prodotto scalare `D = x1*x2 + y1*y2` è proporzionale al coseno del salto.
- Il modulo del prodotto vettoriale 2D `C = abs(x1*y2 - y1*x2)` è proporzionale al seno del salto.

I prodotti hanno lo stesso fattore di scala, pari al prodotto delle lunghezze dei due vettori. Per `D > 0`, `C/D` è quindi la tangente del salto. Con un salto di 3° vale circa 0,052 e con un salto di 45° vale 1. Per applicare la soglia di 30° senza divisione né `atan2`, si scarta la passata se `D <= 0` oppure se `C > D * tan(30°)`, dove `tan(30°)` vale circa 0,57735.

Il confronto funziona anche attraversando ±180° e termina all’ultimo campione acquisito. Il primo e l’ultimo appartengono alle due battute e restano fuori da questo confronto. Una passata corta ma regolare può superare il controllo, quindi l’operatore conferma entrambe le battute.

| Parametro predefinito | Valore |
|---|---:|
| Frequenza di acquisizione FPGA durante la calibrazione | 60 Hz |
| Attesa prima di dare il via all’operatore dopo START_CALIB | Un periodo di acquisizione, circa 16,7 ms a 60 Hz |
| Capacità del buffer FPGA | 360 acquisizioni di entrambi i die |
| Durata massima nominale della passata | 6 s, ricavati da capacità e frequenza |
| Minimo di acquisizioni valide | 120 |
| Massimo salto tra campioni consecutivi per die | 30° |
| Ritrasmissioni delle correzioni dopo il primo invio | 3 |

Sono 360 coppie per die, quindi 720 coppie complessive e 1.440 valori ADC. I parametri sono modificabili. Il limite di durata segue capacità e frequenza.

## Protocollo SPI concordato

Una transazione inizia quando lo STM32 abbassa `CS` e termina quando lo rialza. Ogni richiesta ha un formato noto. La lunghezza della risposta con la passata si ricava dal conteggio annunciato da **STOP_CALIB**.

Salvare la passata in RAM sull’FPGA rende la cadenza dell’acquisizione indipendente dalle letture SPI del micro. Separare **STOP_CALIB** dalla lettura dei campioni permette allo STM32 di conoscere esito e conteggio prima di generare il clock per i dati. Il micro può ricevere la risposta in più pezzi, mantenendo selezionata l’FPGA. I pezzi appartengono alla stessa risposta e condividono il CRC finale. Se il controllo fallisce, lo STM32 scarta i dati e può richiedere nuovamente tutta la passata dal buffer congelato.

- Lo STM32 genera sempre il clock. Per **CAPTURE_ZERO**, legge l’esito in una transazione separata con **READ_ZERO_STATUS**. L’FPGA può rispondere **In corso**, **Completato** o **Errore**. Lo STM32 ripete la lettura entro il timeout. Per **STOP_CALIB** legge direttamente **OK/KO** e il conteggio nella stessa transazione.
- **START_CALIB** usa l’attesa di un periodo di acquisizione lato STM32 prima del via sulla UI. La temporizzazione dei campioni è gestita dall’FPGA e l’operatore può iniziare senza leggere un ACK di **START_CALIB**. Se **START_CALIB** non ha avviato una passata valida, l’esito di **STOP_CALIB** è **Errore**.
- Ogni richiesta e risposta SPI ha un **CRC**, compresi gli esiti e la risposta con l’intera passata. Copre comando o stato e dati. Il ricevente lo verifica prima di eseguire il comando o usare i dati. Un CRC errato sul caricamento lascia attive le correzioni precedenti.
- Dopo `UPLOAD_FIT` o `LOAD_CALIBRATION`, lo STM32 usa `READ_CALIBRATION_STATUS`. Con esito OK, l’FPGA restituisce il CRC del set applicato e i due offset di zero. Lo STM32 verifica il CRC della risposta, poi confronta il CRC del set con quello calcolato sui fit inviati (versi inclusi) e sugli zeri restituiti dopo `UPLOAD_FIT`, oppure sul set completo inviato con `LOAD_CALIBRATION`. Conserva fit, versi e zeri quando il confronto riesce. Il micro può ritrasmettere entro il limite di retry se il CRC del set differisce. Se entro 100 ms dall’invio di CAPTURE_ZERO, UPLOAD_FIT o LOAD_CALIBRATION manca un esito valido e definitivo, chiama `Error_Handler()`.
- All’avvio l’FPGA parte senza calibrazione attiva e tiene inibite le funzioni normali, compresa la lettura degli angoli assoluti. I comandi per caricare la calibrazione e per eseguire una nuova procedura restano disponibili. Le funzioni normali si abilitano dopo che l’FPGA ha attivato un set valido per entrambi i die.
- Il driver del sensore conserva in RAM un unico set con i parametri del fit, il verso e i due offset angolari di zero calcolati dall’FPGA. App si occuperà in futuro del salvataggio in flash e del ripristino. `LOAD_CALIBRATION` accetta solo un set completo, con fit, verso e offset di zero per entrambi i die. Se allo STM32 manca una parte del set, si ripete l’intera calibrazione prima di abilitare le funzioni normali.

La lettura congiunta dei quattro canali e il CRC in entrambi i sensi riprendono l’approccio dell’ADS131M04. L’attivazione congiunta delle correzioni riprende la separazione fra dati ricevuti e dati applicati del DAC AD5686R. [TI ADS131M04-Q1, §8.3.12](https://www.ti.com/lit/ds/symlink/ads131m04-q1.pdf#page=28) · [Analog Devices AD5686R, aggiornamento simultaneo](https://www.analog.com/media/en/technical-documentation/data-sheets/ad5686r_5685r_5684r.pdf#page=23)

## Formati dei messaggi

La [specifica SPI della calibrazione](SteeringSensor_SPI_Wire.md) contiene i layout per comando, la procedura operativa e un esempio di scambio in esadecimale. I formati proposti restano da confermare.

## Stato del prototipo

Sono già presenti la libreria di calibrazione con il fit C in `double`, il percorso App/UI nei Settings, il driver SPI master e i blocchi VHDL dello slave SPI, del CORDIC e del generatore ADC sintetico. Il fit e il percorso UI sono stati provati su PC con campioni sintetici. Il firmware STM32 compila con il fit incluso. [Libreria sensore](../Firmware/EFES_FW_HumanSide/customLibs/SteeringSensor/SteeringSensor.c) · [Generatore ADC sintetico](src/steering_adc_sim.vhd)

Restano da implementare il collegamento SPI end-to-end, il calcolo dello zero sull’FPGA e i controlli concordati sulla passata e sul caricamento. Restano da confermare i formati della bozza, fissare i timeout delle transazioni e definire il comando della passata simulata. Resta aperto come lo STM32 rileva e gestisce un riavvio indipendente dell’FPGA. La prova completa sul banco resta da eseguire.
