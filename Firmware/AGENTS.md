# Stile del firmware C

## Formattazione e nomi

- Usa tab per i rientri. Nei blocchi su più righe allinea con i tab operatori, valori e commenti quando aiuta a leggere le colonne.
- Metti la graffa di apertura sulla stessa riga della firma della funzione.
- Nei puntatori, attacca `*` al tipo, come in `const uint8_t* buffer`.
- Usa `if` ed `else` al posto del ternario `? :`.
- Usa `i++`. Usa `++i` solo se serve il valore già incrementato nell'espressione.
- Ometti il suffisso `U` quando il tipo è chiaro. Usalo quando serve a preservare il comportamento dell'espressione, per esempio `1U << 31` su STM32.
- Scegli nomi semplici e indica le unità dove servono, ad esempio `length_bytes`, `clock_khz`, `attack_ms` ed `elapsed_ticks`.

## Struct e costanti

- Per lo stato a runtime, assegna i campi delle struct uno per uno.
- Nei cataloghi e nelle configurazioni statiche, usa campi nominati, uno per riga.
- Usa `#define` per limiti e valori predefiniti. Metti nel `.h` le costanti pubbliche e nel `.c` quelle interne.
- Salva ogni dato in un posto solo. Evita una seconda copia se puoi ricavare il valore direttamente da un dato già disponibile.

## Commenti e header

- Conserva i commenti dell'utente anche quando modifichi il codice vicino. Modificali solo se richiesto.
- Scrivi i nuovi commenti in inglese semplice, brevi e senza punto finale. Spiega lo scopo del blocco o il motivo di un passaggio poco ovvio.
- Apri il `.h` con nome della libreria, autore e una breve indicazione d'uso. Mantieni i gruppi di funzioni già presenti e usa i separatori a tre righe come in PWM.
- Sopra una funzione pubblica, aggiungi un breve commento `//` quando chiarisce prerequisiti, parametri o valore di ritorno.

## Controlli e registri

- Controlla i parametri all'inizio delle funzioni pubbliche, prima di usarli. Controlla il puntatore prima di leggerne i campi. Nelle funzioni interne usa le garanzie dell'API.
- Se più condizioni portano allo stesso `Error_Handler()`, usa un solo `if` con una condizione per riga, operatori allineati e un commento per ogni controllo.
- Per le periferiche implementate a livello di registri, usa i nomi STM32 dei registri e shift espliciti, come `(1 << 6)` o `(0x7 << 8)`. Indica il nome e l'effetto dei campi poco ovvi.
- Metti un controllo per riga quando leggi più flag dello stesso registro. Ripeti il registro se ogni condizione risulta più leggibile.
- Nel driver SPI, gestisci SPI direttamente dai registri. Per DMA e DMAMUX puoi usare LL dove semplifica il codice.
- Modifica solo quanto serve alla richiesta. Conserva commenti, formattazione e decisioni nelle parti vicine.
