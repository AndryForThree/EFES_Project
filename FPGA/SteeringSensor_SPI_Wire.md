# EFES — Specifica SPI della calibrazione

Versione impaginata in [PDF](SteeringSensor_SPI_LaTeX/EFES_Specifica_SPI.pdf) e [sorgente LaTeX](SteeringSensor_SPI_LaTeX/main.tex).

La sequenza operativa è concordata. Opcode, codifica numerica, profilo CRC e byte di attesa costituiscono la **bozza da confermare** prima di implementare il collegamento. Le motivazioni e lo stato del prototipo sono nella [guida alla calibrazione](SteeringSensor_SPI.md).

## Regole comuni

- STM32 master, FPGA slave, `CS` attivo basso. Una transazione va dal fronte di discesa al fronte di salita di `CS`. Formato proposto: mode 0, byte da 8 bit, MSB first. I campi multibyte sono little-endian e i campi con segno usano il complemento a due.
- **Comandi senza risposta nella stessa transazione.** L’FPGA valida lunghezza e CRC alla chiusura di `CS` prima di eseguire il comando. Lo STM32 ignora MISO.
- **Comandi con risposta nella stessa transazione.** Lo STM32 invia la richiesta, poi un byte `00` di attesa e altri byte `00` per dare clock alla risposta. `CS` resta basso. L’FPGA verifica la richiesta prima di preparare la risposta su MISO. Le lunghezze MISO indicano i soli byte utili. Questa regola vale per `STOP_CALIB` e per i comandi di lettura. La passata congelata resta disponibile per riletture.
- **CRC.** `[CRC]` occupa 2 B little-endian e copre tutto il messaggio, dall’opcode all’ultimo dato, incluso lo stato nelle risposte. Il campo CRC e i byte di attesa e di clock sono esclusi. Profilo CRC-16/IBM-3740, polinomio `0x1021`, init `0xFFFF`, riflessione disattivata, XOR finale `0x0000`. Il vettore ASCII `123456789` produce `0x29B1`. [Catalogo CRC RevEng](https://reveng.sourceforge.io/crc-catalogue/all.htm#crc.cat.crc-16-ibm-3740)
- Nei layout, `u8`, `u16`, `i8` e `i32` indicano campi da 1, 2, 1 e 4 byte. L’esito è un `u8`: `00` Completato (OK), `01` In corso, `02` Errore (KO). Lo STM32 verifica opcode, lunghezza prevista e CRC prima di usare la risposta.

## Comandi di acquisizione

### `01` — `CAPTURE_ZERO`

**MOSI** `[01][CRC]` · **3 B**

L’FPGA salva al proprio interno i quattro valori del primo ciclo ADC completo dopo il comando. Lo STM32 legge l’esito con `READ_ZERO_STATUS`. I valori grezzi dello zero restano sull’FPGA.

### `02` — `START_CALIB`

**MOSI** `[02][CRC]` · **3 B**

L’FPGA azzera il contatore e inizia a salvare i campioni. Dopo l’invio, lo STM32 aspetta un periodo di acquisizione e dà il via sulla UI. La procedura prosegue senza interrogare l’esito di `START_CALIB`.

### `03` — `STOP_CALIB`

**MOSI** `[03][CRC]` · **3 B**, poi i byte di attesa e di clock.

**MISO** `[03][esito:u8][N:u16][CRC]` · **6 B**

Dopo aver verificato il CRC della richiesta, l’FPGA chiude la raccolta e congela il buffer mentre `CS` è ancora basso. Risponde **OK** con il numero di acquisizioni salvate, oppure **KO** con `N = 0` se manca una passata valida, per esempio dopo un overflow.

### `04` — `ABORT_CALIB`

**MOSI** `[04][CRC]` · **3 B**

Annulla solo il tentativo di calibrazione in corso e invalida la passata. La calibrazione già attiva resta disponibile. È il comando usato allo scadere del tempo massimo della passata.

### `05` — `READ_ZERO_STATUS`

**MOSI** `[05][CRC]` · **3 B**, poi i byte di clock descritti sopra.

**MISO** `[05][esito:u8][CRC]` · **4 B**

Legge l’esito di `CAPTURE_ZERO`. La lettura non consuma l’esito.

### `06` — `READ_CALIB`

**MOSI** `[06][CRC]` · **3 B**, poi i byte di clock.

**MISO OK** `[06][00][campione_0] … [campione_N-1][CRC]` · **8 × N + 4 B**, al massimo **2.884 B**.

**MISO Errore** `[06][02][CRC]` · **4 B** se manca un buffer valido.

Ogni campione contiene `[cos_A:u16][sin_A:u16][cos_B:u16][sin_B:u16]`. I valori ADC vanno da 0 a 1023. Lo STM32 ha già `N` dall’esito di `STOP_CALIB` e legge prima i due byte d’intestazione per sapere quanti byte seguono. Può suddividere la ricezione in più chiamate al driver mantenendo `CS` basso. Se il CRC finale fallisce, scarta la risposta e può rileggere l’intera passata.

## Comandi per le correzioni

`fit_A` e `fit_B` hanno entrambi questo layout da **25 B**:

```text
[centro_cos:i32][centro_sin:i32][m00:i32][m01:i32][m10:i32][m11:i32][verso:i8]
```

Per ogni die, i centri sono in conteggi ADC. Per decodificarli si divide il valore `i32` per 2¹⁶. Per decodificare ciascun coefficiente `mij` si divide per 2²⁴. Lo STM32 usa l’intero più vicino in fase di codifica (a metà, lontano da zero).

```text
dc = cos_adc − centro_cos
ds = sin_adc − centro_sin
x  = m00 × dc + m01 × ds
y  = m10 × dc + m11 × ds
fase = atan2(y, x)
angolo = riporta_in_[-π,π)(verso × (fase − zero))
```

`verso` vale +1 se la fase corretta cresce durante la passata da sinistra a destra, −1 se decresce. `zero_A` e `zero_B` sono le fasi dei rispettivi die al perno, calcolate dall’FPGA con la stessa correzione prima di applicare il verso. Sul filo sono `i32` little-endian in radianti × 2¹⁶, con estensione del segno dall’uscita CORDIC. Ad esempio, −0,5 rad è −32768 e viaggia come `00 80 FF FF`. Lo STM32 conserva gli offset nella codifica ricevuta e li reinvia invariati con `LOAD_CALIBRATION`.

### `07` — `UPLOAD_FIT`

**MOSI** `[07][fit_A][fit_B][CRC]` · **53 B**

Conclude una nuova calibrazione. L’FPGA applica il fit al riferimento grezzo salvato col perno, ricava entrambi gli zeri con il CORDIC e attiva insieme le correzioni. Lo STM32 verifica l’esito con `READ_CALIBRATION_STATUS`.

### `08` — `LOAD_CALIBRATION`

**MOSI** `[08][fit_A][fit_B][zero_A:i32][zero_B:i32][CRC]` · **61 B**

Ripristina un set completo, di norma all’avvio. L’FPGA usa gli offset ricevuti e attiva insieme i due die. Se allo STM32 manca una parte del set, si ripete la procedura di calibrazione completa.

### `09` — `READ_CALIBRATION_STATUS`

**MOSI** `[09][CRC]` · **3 B**, poi i byte di clock.

**MISO** `[09][stato:u8][calib_crc:u16][zero_A:i32][zero_B:i32][CRC]` · **14 B**

Lo stato riguarda l’ultimo `UPLOAD_FIT` o `LOAD_CALIBRATION`: `0x00` OK (set applicato), `0x01` In corso, `0x02` KO. Solo con OK, `calib_crc` e gli offset sono significativi. `calib_crc` copre i 58 byte `[fit_A][fit_B][zero_A][zero_B]` del set applicato, versi inclusi, con lo stesso algoritmo del CRC del messaggio. Lo STM32 verifica il CRC della risposta e confronta `calib_crc` con il CRC dei fit inviati e degli zeri restituiti dopo `UPLOAD_FIT`, oppure con il CRC del set completo inviato con `LOAD_CALIBRATION`.

Lo STM32 chiama `Error_Handler()` se entro 100 ms dall’invio di `CAPTURE_ZERO`, `UPLOAD_FIT` o `LOAD_CALIBRATION` manca un esito valido e definitivo. Il limite di 6 s della passata è indipendente.

## Procedura completa

1. **Zero.** Inserire il perno, premere **OK**, inviare `CAPTURE_ZERO` e leggere `READ_ZERO_STATUS` fino a OK o errore.
2. **Passata.** Rimuovere il perno e portarsi alla battuta sinistra. Premere **OK**, inviare `START_CALIB`, attendere un periodo di acquisizione e voltare a destra quando la UI dà il via. Alla battuta destra premere **OK** e inviare `STOP_CALIB`. Nella stessa transazione, leggere l’esito e il conteggio. A **60 Hz** la capacità di **360 acquisizioni** dà un limite nominale di **6 s**. Se il tempo scade, lo STM32 invia `ABORT_CALIB`. Se entra un campione oltre capacità, l’FPGA invalida la passata e `STOP_CALIB` risponde KO.
3. **Controlli e fit.** Leggere la passata intera e verificarne CRC e conteggio. Servono almeno **120 acquisizioni valide**. Fare il fit di entrambi i die. Dopo la correzione, scartare la passata se il salto tra due campioni consecutivi supera **30°** su almeno un die. Il [controllo vettoriale](SteeringSensor_SPI.md#controllo-dei-salti) termina all’ultimo campione. Una passata corta ma regolare può superarlo, quindi l’operatore conferma entrambe le battute.
4. **Attivazione.** Inviare `UPLOAD_FIT` e interrogare `READ_CALIBRATION_STATUS`. Conservare fit, verso e zeri quando lo stato conferma il set attivo. Se il CRC del set differisce, il driver può ritrasmettere il set fino a **tre volte dopo il primo invio**. L’FPGA abilita gli angoli assoluti quando ha una calibrazione completa per entrambi i die.

## Esempio e verifiche aperte

Con **360 acquisizioni**, `STOP_CALIB` usa questi byte in esadecimale nella stessa transazione:

```text
STOP_CALIB    MOSI  03 93 D1 00  00 00 00 00 00 00
              MISO  -- -- -- --  03 00 68 01 BE 8D
```

`68 01` rappresenta 360 e `--` indica byte ignorati. Restano da verificare il tempo necessario allo slave VHDL per preparare la risposta, in particolare a `STOP_CALIB`, frequenza e timeout SPI, codifica numerica sull’FPGA, recupero dopo riavvio indipendente e comando del generatore per la passata simulata. I comandi di uso normale degli angoli restano fuori da questa specifica di calibrazione. Per un esempio di documentazione dei frame MOSI/MISO con CRC, vedere [TI ADS131M04, §8.5.1.7](https://www.ti.com/lit/ds/symlink/ads131m04.pdf#page=36).
