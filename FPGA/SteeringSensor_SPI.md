# Calibrazione dello sterzo EFES via SPI

## Sensore e metodo

Il TLE5009A16D ha due die GMR. Ciascuno fornisce una coppia seno/coseno, letta tramite ADC a 10 bit. Il volante ha una corsa meccanica nominale da −170° a +170°. Il min/max di Infineon usa un giro completo per acquisire i veri estremi. Con la corsa EFES, uno degli estremi può cadere nei 20° mancanti, a seconda dell’orientamento del magnete. Per calibrare il gruppo montato, senza rimuovere i finecorsa, usiamo l’**ellipse fitting**. [Datasheet del sensore, §2.5](https://www.infineon.com/assets/row/public/documents/30/49/infineon-tle5x09a16-d-datasheet-en.pdf#page=25) · [Procedura min/max Infineon, §3.4.4](https://www.infineon.com/assets/row/public/documents/30/49/infineon-tle5009-exxxx-datasheet-en.pdf#page=19)

Le coppie seno/coseno disegnano quasi un’ellisse completa. Il fit usa punti distribuiti lungo la corsa anche quando manca un estremo. Per ciascun die stima centro, semiassi e inclinazione, da cui si correggono offset, differenze di ampiezza e scostamento dalla quadratura. La correzione sottrae il centro, ruota il punto sugli assi dell’ellisse e lo normalizza a un cerchio. Lo STM32 ricava quattro coefficienti per applicare questa trasformazione. Il perno fissa lo zero meccanico e il verso noto della passata permette di ricavare il segno di ciascun die. Gli angoli intermedi possono essere sconosciuti e l’operatore può variare la velocità durante la passata, purché i punti restino distribuiti lungo la corsa. [Libreria C b2ac](https://github.com/hbldh/b2ac)

## Responsabilità

- Lo **STM32 Human Side** è il master e l’**FPGA** è lo slave. Il collegamento previsto usa SPI3 e `SENSOR_SPI_nCS`.
- **SteeringSensor** possiede l’intera sequenza: stato, transazioni SPI, attese, timeout, fit, controlli e invio delle correzioni. App inoltra gli eventi dell’operatore e rende disponibile alla UI lo stato del sensore tramite `App_View`. La UI è uno specchio dello stato: mostra istruzioni ed esito senza calcolare tempi e senza decidere transizioni. La procedura avanza dal loop principale.
- L’**FPGA** acquisisce e conserva i campioni durante la passata. Ricava lo zero corretto con il CORDIC al caricamento del fit. Durante l’uso applica le correzioni prima del CORDIC e riferisce l’angolo allo zero e al verso del volante. Lo STM32 legge e usa gli angoli assoluti restituiti via SPI.

## Procedura concordata

Dalla voce di menu `Settings → Calibration → Steering Wheel` l’app chiede conferma prima di iniziare, con le opzioni CANCEL e OK. La schermata di calibrazione sfrutta tutto lo spazio tra header e footer e mostra due fasi, **Zero** e **Position Sweep**, con la fase attiva evidenziata come una riga selezionata nei Settings. Il volante stilizzato è a sinistra, le istruzioni a destra, le informazioni aggiuntive in basso.

1. **Zero.** L’operatore inserisce il perno e preme **OK**. Lo STM32 invia `CAPTURE_ZERO`. L’FPGA salva al proprio interno i quattro valori ADC del primo campione completo ricevuto dopo il comando. Alla lettura successiva lo STM32 riceve l’esito **Completato**. Il riferimento grezzo resta sull’FPGA. Un esito KO o un timeout in questa fase porta a `Error_Handler()`.
2. **Passata.** La fase **Position Sweep** parte con il volante mostrato a circa −45° e una freccia verso sinistra: l’operatore rimuove il perno, porta il volante alla battuta sinistra e preme **OK**. Lo STM32 invia **START_CALIB** e aspetta un periodo di campionamento; poi la libreria dà il via, il volante sullo schermo viene animato verso +45° destra con freccia verso destra e l’istruzione mostra il tempo massimo fornito dalla libreria, senza valori scritti nel codice. L’FPGA azzera il contatore e salva in RAM, in ordine, i gruppi `cos A, sin A, cos B, sin B`. Alla battuta destra l’operatore preme **OK** e lo STM32 invia **STOP_CALIB**. L’FPGA verifica il CRC, congela il buffer e risponde nella stessa transazione con **OK** e il numero effettivo di acquisizioni, oppure con **KO**.
3. **Lettura e fit.** Dopo un esito **OK** di **STOP_CALIB**, lo STM32 invia `READ_CALIB`. Un’unica risposta contiene tutti i campioni in ordine, nel numero annunciato, e un CRC finale. Lo STM32 verifica il CRC dell’intera risposta prima di usare i campioni. Poi controlla il minimo di acquisizioni valide, calcola i due fit e verifica i salti tra campioni consecutivi. Solo se entrambi i die passano i controlli, invia le nuove correzioni. Durante la lettura e il fit la UI mostra l’analisi in corso.
4. **Applicazione della nuova calibrazione.** Lo STM32 invia i parametri del fit appena stimato e il segno del verso per ciascun die come parte della procedura in corso. L’FPGA verifica i parametri, applica le nuove correzioni alla lettura grezza salvata col perno e ricava con il CORDIC i due riferimenti angolari di zero. Attiva insieme le correzioni complete dei due die e conferma l’esito. Un KO o un errore persistente porta a `Error_Handler()`.

Per ora l’utente non può annullare la procedura durante la calibrazione. Se scade il tempo massimo della passata, la libreria se ne accorge da sola, invia **ABORT_CALIB** e chiude il tentativo come fallito con motivo **sweep time expired**; la UI mostra l’esito senza richiedere OK. Se l’FPGA deve acquisire oltre la capacità del buffer prima di **STOP_CALIB**, interrompe la raccolta, invalida la passata e risponde direttamente **KO** a **STOP_CALIB**.

### Esito, retry e uscita

L’esito viene mostrato nella schermata di calibrazione, non nel Banner modale. Se la calibrazione riesce compare **Calibration Complete** in verde con la sola opzione **Exit**. Se fallisce compare **Calibration Failed** in rosso con il motivo e le opzioni affiancate **Exit** e **Retry**, selezionabili con LEFT/RIGHT e confermate con OK. Il **Retry** rifà solo la fase Position Sweep mantenendo lo zero già acquisito sull’FPGA. **Exit** torna esattamente alla voce di menu da cui si era entrati. I motivi di fallimento sono: troppi pochi campioni, salto tra campioni oltre il limite, fit non valido e sweep time expired.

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
| Ritrasmissioni per errore CRC dopo il primo invio | 3 (4 tentativi totali) |

Sono 360 coppie per die, quindi 720 coppie complessive e 1.440 valori ADC. I parametri sono modificabili. Il limite di durata segue capacità e frequenza.

## Protocollo SPI concordato

Una transazione inizia quando lo STM32 abbassa `CS` e termina quando lo rialza. Ogni richiesta ha un formato noto. La lunghezza della risposta con la passata si ricava dal conteggio annunciato da **STOP_CALIB**.

Salvare la passata in RAM sull’FPGA rende la cadenza dell’acquisizione indipendente dalle letture SPI del micro. Separare **STOP_CALIB** dalla lettura dei campioni permette allo STM32 di conoscere esito e conteggio prima di generare il clock per i dati. Il micro può ricevere la risposta in più pezzi, mantenendo selezionata l’FPGA. I pezzi appartengono alla stessa risposta e condividono il CRC finale. Se il controllo fallisce, lo STM32 scarta i dati e può richiedere nuovamente tutta la passata dal buffer congelato.

- Lo STM32 genera sempre il clock. Per **CAPTURE_ZERO**, legge l’esito in una transazione separata con **READ_ZERO_STATUS**. L’FPGA può rispondere **In corso**, **Completato** o **Errore**. Lo STM32 interroga a intervalli regolari personalizzabili per caso e va in `Error_Handler()` se entro 100 ms non arriva un esito definitivo. Per **STOP_CALIB** legge direttamente **OK/KO** e il conteggio nella stessa transazione.
- **START_CALIB** usa l’attesa di un periodo di acquisizione lato STM32 prima del via sulla UI. La temporizzazione dei campioni è gestita dall’FPGA e l’operatore può iniziare senza leggere un ACK di **START_CALIB**. Se **START_CALIB** non ha avviato una passata valida, l’esito di **STOP_CALIB** è **Errore**.
- Ogni richiesta e risposta SPI ha un **CRC**, compresi gli esiti e la risposta con l’intera passata. Copre comando o stato e dati. Il ricevente lo verifica prima di eseguire il comando o usare i dati. Un CRC errato sul caricamento lascia attive le correzioni precedenti.
- In caso di CRC errato su un comando con risposta, lo STM32 ritrasmette il comando fino a 3 volte dopo il primo invio (4 tentativi totali); se l’errore persiste chiama `Error_Handler()`. Sui comandi senza risposta non è possibile verificare la trasmissione. Un esito KO dell’FPGA porta subito a `Error_Handler()`. L’uso errato della libreria porta a `Error_Handler()`.
- Dopo `UPLOAD_FIT` o `LOAD_CALIBRATION`, lo STM32 usa `READ_CALIBRATION_STATUS`. Con esito OK, l’FPGA restituisce il CRC del set applicato e i due offset di zero. Lo STM32 verifica il CRC della risposta, poi confronta il CRC del set con quello calcolato sui fit inviati (versi inclusi) e sugli zeri restituiti dopo `UPLOAD_FIT`, oppure sul set completo inviato con `LOAD_CALIBRATION`. Conserva fit, versi e zeri quando il confronto riesce; un CRC del set diverso segue la regola di ritrasmissione. Se entro 100 ms dall’invio di CAPTURE_ZERO, UPLOAD_FIT o LOAD_CALIBRATION manca un esito valido e definitivo, chiama `Error_Handler()`.
- All’avvio l’FPGA parte senza calibrazione attiva e tiene inibite le funzioni normali, compresa la lettura degli angoli assoluti. I comandi per caricare la calibrazione e per eseguire una nuova procedura restano disponibili. Le funzioni normali si abilitano dopo che l’FPGA ha attivato un set valido per entrambi i die.
- Il driver espone `Set` e `Get`. `Set` copia il set in RAM e esegue `LOAD_CALIBRATION` in polling, senza DMA, perché avviene durante l’init; al ritorno l’FPGA deve essere configurata e pronta, altrimenti `Error_Handler()`. `Get` è valido solo dopo un `Set` riuscito o una calibrazione completa; senza set valido è uso errato e porta a `Error_Handler()`. La struct di calibrazione contiene `isValid`. App leggerà e salverà il set nel RingBuffer in una fase successiva: se `isValid` è falso chiede la calibrazione, altrimenti passa il set a `Set`. `LOAD_CALIBRATION` accetta solo un set completo, con fit, verso e offset di zero per entrambi i die.
- Se l’FPGA riparte in modo indipendente, lo STM32 se ne accorge da un comando normale che torna KO e va in `Error_Handler()`. I comandi di uso normale degli angoli saranno definiti più avanti.

La lettura congiunta dei quattro canali e il CRC in entrambi i sensi riprendono l’approccio dell’ADS131M04. L’attivazione congiunta delle correzioni riprende la separazione fra dati ricevuti e dati applicati del DAC AD5686R. [TI ADS131M04-Q1, §8.3.12](https://www.ti.com/lit/ds/symlink/ads131m04-q1.pdf#page=28) · [Analog Devices AD5686R, aggiornamento simultaneo](https://www.analog.com/media/en/technical-documentation/data-sheets/ad5686r_5685r_5684r.pdf#page=23)

## Formati dei messaggi

La [specifica SPI della calibrazione](SteeringSensor_SPI_Wire.md) contiene i layout per comando, la procedura operativa e un esempio di scambio in esadecimale. Opcode, layout e profilo CRC sono accettati come base. La frequenza SPI per il primo banco è 1.3125 MHz e il byte di attesa è uno; lo slave VHDL dovrà garantire tempi di risposta compatibili.

L’uso normale degli angoli è descritto nella [specifica SPI dell’uso normale](SteeringSensor_SPI_Normal.md).

## Stato del prototipo

Sono presenti la libreria di fit C in `double`, il percorso App/UI nei Settings, il driver SPI master e i blocchi VHDL dello slave SPI, del CORDIC e del generatore ADC sintetico. Il fit è stato provato su PC con campioni sintetici. La libreria lato STM32 `SteeringSensor` è stata riscritta secondo l’architettura concordata: calibrazione, uso normale, transazioni SPI con CRC e ritrasmissioni, polling, fit, controlli, Set/Get e schermata di calibrazione nella UI. [Generatore ADC sintetico](src/steering_adc_sim.vhd)

Restano da implementare lato FPGA il collegamento SPI, il calcolo dello zero, la raccolta della passata e i comandi di uso normale. La frequenza SPI è 1.3125 MHz e l’attesa è un byte `00`; resta da garantire lato VHDL il tempo di preparazione della risposta. Restano da definire la codifica numerica sull’FPGA, la soglia di plausibilità e il comando della passata simulata. La persistenza in flash e la comunicazione al Road Side restano da fare. La prova completa sul banco resta da eseguire.
