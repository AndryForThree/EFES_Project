# BOM · Debug Interface Module · Rev. A

Quantità per **un modulo**. Spunta i componenti che hai già o che hai ordinato.

| Fatto | Qtà | Voce | Specifica per l'ordine |
| --- | ---: | --- | --- |
| ☐ | 1 | Base stampata | [STEP](base.step) o [STL](base.stl). Ordina un solo pezzo. |
| ☐ | 1 | Coperchio stampato | [STEP](coperchio.step) o [STL](coperchio.stl). Ordina un solo pezzo. |
| ☐ | 1 | Programmatore ST-Link V2 clone | Usa l'esemplare che hai già, con USB-A maschio e connettore debug 2×5. |
| ☐ | 1 | Selettore a slitta 4PDT ON–ON | **CIT Relay & Switch MS4208L4**, leva da 4 mm. La sede è progettata per questo codice. |
| ☐ | 1 | Connettore femmina debug 2×5, passo 2,54 mm | **Sullins SFH11-PBPC-D05-ST-BK**, diritto, con terminali a saldare e chiave di polarizzazione. |
| ☐ | 2 | Viti passanti M3×30 a testa bassa | La testa deve entrare nell'incasso **Ø6,6 × 2,05 mm**. Nel CAD la testa misura **Ø5,4 × 1,95 mm**. Controlla le quote del modello che ordini. |
| ☐ | 2 | Dadi esagonali M3 | Standard, chiave 5,5 mm, spessore nominale 2,4 mm. Si montano sotto la griglia Eitech. |
| ☐ | 2 | Rondelle piane M3, se servono sul telaio | Sotto la griglia. La lunghezza M3×30 assume **2 mm complessivi** di spessore per griglia e rondella. |
| ☐ | 2 | Fascette in nylon larghe **2,5 mm** | Una per lo ST-Link e una per lo scarico di trazione del fascio. Utile averne qualcuna di ricambio, perché per aprirle vanno tagliate. |
| ☐ | 1 | Prolunga USB-A maschio–femmina dati | Il CAD è stato verificato con una testa femmina da **20 × 12 mm**. Scegli la lunghezza in base alla posizione del PC. |
| ☐ | Quanto basta | Filo flessibile multifilare isolato | Ad esempio **AWG 28–30**. Misura le tratte verso Human e Road e lascia gioco ai capi. Per ogni ramo prevedi **SWDIO, SWCLK e GND**, più **NRST** e **VTref** se richiesti dal cablaggio effettivo. |
| ☐ | 2 set, se da ordinare | Terminazioni lato schede | Una per **Human J7** e una per **Road J14**. Verifica tipo di contatto, verso e pinout sulla revisione delle tue PCB. Includi i contatti a crimpare se il corpo si vende separatamente. |
| ☐ | Quanto basta | Guaina termorestringente | Per isolare i terminali saldati e la giunzione GND. Il CAD è stato verificato con ingombri isolati fino a **Ø1,50 mm** sul Sullins e **Ø1,40 mm** sul CIT. |
| ☐ | Quanto basta | Stagno da saldatura | Conta come materiale di consumo se lo hai già a banco. |

Prima dell'ordine controlla le **terminazioni lato schede** e l'ingombro della **testa delle viti**. Prima di saldare, verifica pinout del clone e continuità del selettore in entrambe le posizioni. Il box header maschio usato come riferimento CAD è già rappresentato dal connettore sullo ST-Link. Nell'ordine serve solo la femmina Sullins.

[Istruzioni di produzione](ISTRUZIONI.md) · [Tabella cablaggio SWD](../README.md#cablaggio-swd)
