# Ordine JLC3DP · EFES

Il pacchetto contiene **32 modelli STEP per 36 pezzi** destinati a un dimostratore. I file hanno nomi del tipo `NomeAssieme_NomeComponente.step`, per esempio `Interlock_Coperchio.step` e `Velocita_Simulata_Coperchio.step`.

## Caricamento

1. Carica i file STEP di [Caricamento_01](STEP/Caricamento_01), [Caricamento_02](STEP/Caricamento_02), [Caricamento_03](STEP/Caricamento_03) e [Caricamento_04](STEP/Caricamento_04). Sono quattro selezioni da **10 + 10 + 10 + 2** nello stesso carrello.
2. Usa la [distinta di caricamento](Distinta_Caricamento.csv) per impostare le quantità. `Volante_Finecorsa_Battuta.step` va ordinato ×2. Il pacchetto completo include anche `Speaker_Distanziale_ABS.step` ×4 e i due `Telaio_Debug_Distanziale_*.step` ×1 ciascuno. Con i distanziali commerciali, salta queste tre righe nel secondo caricamento. Restano **29 modelli e 30 pezzi**, in quattro selezioni da **10 + 7 + 10 + 2**.
3. Parti dal **PA12 MJF per i componenti meccanici**. Per la barra LED chiedi conferma della resina SLA e della disponibilità in nero per la mascherina. Fai confermare il materiale dei due coperchi con gli incassi sottili. Per le superfici di accoppiamento scegli la finitura standard e chiedi conferma prima di aggiungere verniciatura o levigatura.
4. Verifica modelli e pezzi della configurazione scelta, il numero di batch `W…` comune e il costo di spedizione. Invia il carrello alla revisione manuale. Copia il [messaggio principale](Messaggi_JLC3DP.md#1-messaggio-principale) nella chat di supporto con il numero di batch, oppure usa le [note per singola riga](Messaggi_JLC3DP.md#2-note-per-singola-riga). Se JLC segnala una criticità, fatti indicare il file, la zona e la modifica consigliata prima di pagare.

Il nome storico `Speaker_Distanziale_ABS` identifica il distanziale che appoggia sulla lastra ABS. Il materiale di stampa si sceglie nel preventivo. Anche `arancione` e `blu` nei file del gruppo motore sono nomi CAD. Scegli i colori esplicitamente se contano per il montaggio.

[Guida ufficiale all'ordine JLC3DP](https://jlc3dp.com/help/article/how-to-place-a-3d-printing-order) · [Tabella di spessori e tolleranze](https://jlc3dp.com/help/article/3d-printing-design-guideline)

## Produzione e acquisti al banco

- Usa la [distinta minuteria](../Distinta_Minuteria.csv) per gli acquisti e la [distinta per modulo](../Distinta_Minuteria_per_modulo.csv) per preparare il montaggio.
- Per il **Debug con il ponte** usa due tubetti M3 passanti con diametro esterno vicino a 7 mm, uno da **12 mm** sotto il fissaggio diretto e uno da **11 mm** sotto il ponte.
- Per lo **speaker con il percorso CAD della calza**, usa **4 tubetti M3 passanti da 15 mm** con diametro esterno vicino a 7 mm e **4 viti M3×30 ISO4762** al posto delle M3×25 della distinta base. La culla interferisce con la calza a 14 mm. A 15 mm restano circa 0,44 mm di luce minima nel CAD. Prova il montaggio con la calza reale prima di forare l'ABS. Per usare un rialzo da 12 mm, riposiziona la calza.
- Usa l'[indice generale](../Indice_Produzione.csv) per le altre lavorazioni. La lastra ABS è da forare al banco con il montaggio reale. Le boccole banana vanno confrontate con le aperture CAD da Ø7,74 mm con due piani a 6,55 mm.
- Controlla le quote reali di potenziometro di posizione, coniche e manicotti del gruppo motore. La revisione JLC riguarda la produzione dei modelli. Le verifiche di montaggio sono riportate nella [distinta 3D del progetto](../Distinta_3D.csv).

La pubblicazione delle macro aggiorna gli STEP rinominati e la distinta di caricamento. Per ricreare il pacchetto dagli STEP già pubblicati esegui `python3 CAD/produzione.py` dalla radice del progetto. Dopo una modifica geometrica, ricontrolla le quote citate nei messaggi prima di inoltrarli.
