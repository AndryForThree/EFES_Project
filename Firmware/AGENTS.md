# Stile del firmware C

- Usa tab per i rientri.
- Metti la parentesi graffa di apertura sulla stessa riga della firma della funzione.
- Nei tipi puntatore, attacca `*` al tipo, come in `int* valore`.
- Ometti il suffisso `U` dai letterali interi quando il tipo è già chiaro dal contesto. Usalo quando serve a preservare la semantica dell'espressione.
- Nelle tabelle di configurazione, usa blocchi separati e campi nominati su righe individuali quando aiutano a leggere i dati.
- Usa nomi semplici e indica le unità dove servono, ad esempio `frequency_hz`, `attack_ms` e `elapsed_ticks`.
- Per lo stato a runtime, assegna i campi delle struct uno per uno. Nei cataloghi statici, usa campi nominati su righe separate.
- Scrivi i nuovi commenti in inglese. Tienili brevi e spiega lo scopo del blocco.
