# Linee guida per il report finale Steer-By-Wire

Usa queste linee guida quando proponi la struttura, scrivi o rivedi il report. Aggiorna il file quando concordiamo una modifica al metodo, al focus o allo stile.

## Focus del report

- Il report è per un corso di elettronica. Il lettore deve poter seguire il ragionamento dietro al design di FPGA, alimentazione, interconnessioni, memoria, ADC e DAC. Per le scelte significative, collega il requisito o il vincolo alla soluzione adottata e spiega perché è stata scelta.
- Dedica più spazio alle decisioni che hanno cambiato il design o richiesto un compromesso. Tieni brevi le scelte di routine. Usa calcoli, schemi e confronti quando chiariscono una decisione.
- Descrivi brevemente cosa fa il dispositivo, con quali segnali interagisce e quale comportamento ci si aspetta. La demo con il professore copre i dettagli operativi, le singole funzionalità e l'uso del sistema.
- Dedica circa una pagina al software. Spiega il suo ruolo e come interagisce con l'hardware. Riserva i dettagli implementativi alla discussione durante la demo.
- Valorizza PCB, specifiche dello sterzo, meccanica, cablaggio e collaborazione tra team con pochi esempi concreti. Collega ogni esempio alla scelta progettuale che ha influenzato e chiarisci il contributo di Andrea.

## Metodo di lavoro

1. Consulta i file di progetto, gli schemi, le bozze e le conversazioni accessibili. Ricostruisci le scelte e i compromessi a partire dalle fonti. Quando una motivazione resta incerta e incide sul testo, chiedi ad Andrea un chiarimento mirato con il contesto già ricostruito.
2. Prima della stesura, proponi il filo logico del report e, per ogni sezione, la domanda progettuale a cui risponde. Concorda con Andrea quali concetti approfondire, quali accennare e quali lasciare alla demo.
3. Scrivi in inglese a partire dai concetti concordati. In revisione verifica che ogni paragrafo aiuti il lettore a capire il design, il contesto necessario o il percorso che ha portato alla scelta.

## Stile del testo in inglese

- Nel sorgente LaTeX scrivi ogni paragrafo di prosa su una sola riga. Lascia una riga vuota tra paragrafi.
- Usa un lessico semplice e termini tecnici precisi. Prendi come riferimento il ritmo delle bozze di Andrea e tieni insieme, nella stessa frase, le idee che formano un unico passaggio del ragionamento, per esempio una scelta e il suo motivo o una causa e i suoi effetti. Usa il punto quando cambia l'idea. Mantieni un tono diretto ed elimina gergo aziendale, formule di circostanza e giri di parole.
- Mantieni un tono impersonale nell'introduzione. Nei capitoli tecnici usa la prima persona solo quando chiarisce una decisione presa da Andrea. Descrivi il comportamento del circuito con il componente o il sistema come soggetto (*The ADC samples …*).
