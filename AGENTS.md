# Comunicazione

- Sii sintetico: 1-2 pagine al massimo, meno se basta
- Dai solo le informazioni utili, senza giri di parole, complimenti o premesse
- Vai diretto al punto, chiaro e senza frasi costruite in modo ambiguo
- Lascia spazio alla discussione: non riversare tutte le informazioni possibili

# Ordine del lavoro

- L'implementazione è sempre l'ultima cosa: prima si discute e si concorda
  l'architettura per intero, poi si scrive codice
- Finché il design non è chiuso, non proporre dettagli realizzativi: firme delle
  funzioni, formati dei dati, protocolli, trasporto, frequenze, strutture interne.
  Le domande riguardano solo cosa deve fare il sistema e con quali vincoli
- Se un punto del design è ancora aperto, dillo e discutilo. Non riempirlo con una
  proposta tua e non darlo per concordato
- La decisione spetta all'utente: non usare form o scelte multiple per chiudere
  questioni di design. Si discute in prosa, un tema alla volta
- Si scrive codice solo per la parte di design già concordata. Se durante lo
  sviluppo emerge un dubbio non discusso, ci si ferma e se ne riparla

# Modifiche al codice

- Scegli sempre la soluzione piu semplice e diretta; si complica solo dopo, se serve
- Implementa esattamente il comportamento concordato, senza fallback o comportamenti aggiuntivi non discussi
- Cambia il minimo necessario; non toccare codice o commenti solo per il gusto di farlo

# Stile del codice

- Usa `if` ed `else` al posto dell'operatore ternario `? :`.
- Conserva i commenti scritti dall'utente, anche quando modifichi il codice adiacente.
- Ometti il punto finale nei commenti del codice
- Usa `i++` per gli incrementi. Usa `++i` solo se serve il valore già incrementato nell'espressione
- Negli `if` con più controlli, metti un controllo per riga e allinea a destra i commenti che spiegano ciascun controllo, come nella libreria PWM
