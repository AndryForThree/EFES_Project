# Produzione meccanica EFES

Quantità per **un dimostratore** nella configurazione CAD corrente. La distinta stampa conta ciascun pezzo una sola volta e indica le verifiche di montaggio ancora aperte.

| File | Contenuto |
| --- | --- |
| [Pacchetto JLC3DP](JLC3DP/README.md) | STEP con nomi univoci, distinta di caricamento e messaggi per la revisione tecnica. |
| [Distinta_3D.csv](Distinta_3D.csv) | Pezzi da stampare, quantità, STEP, STL e stato. |
| [Distinta_Minuteria.csv](Distinta_Minuteria.csv) | Totali di ferramenta e piccoli elementi meccanici di montaggio. |
| [Distinta_Minuteria_per_modulo.csv](Distinta_Minuteria_per_modulo.csv) | Quantità di ferramenta per modulo e note di montaggio. |
| [Indice_Produzione.csv](Indice_Produzione.csv) | Indice completo, comprese foratura ABS, lavorazioni EiTech, diffusore e guarnizioni. |

Gli STL sono posati sul piano Z=0. Verificare orientamento, supporti e tolleranze nello slicer. Quando la colonna STL è vuota per un pezzo da stampare, usare lo STEP indicato.

## Quote ancora aperte

- Le sedi del gruppo motore e le quote del potenziometro di posizione, delle coniche e dei manicotti sono preliminari.
- L'ABS contiene i fori già modellati. Gli attacchi al telaio, i supporti dei perni ruota e gli ingombri dei portaruota richiedono ancora le quote dei pezzi reali.
- La manopola della velocità usa la scatola montata direttamente sugli angolari. Verificare l'accesso a dadi e connettori e la piega dei cavi sul montaggio fisico.
- Misurare fili, calze e guaina termorestringente dall'assieme reale.

## Montaggio

- **Volante.** Stampare due copie di `Finecorsa_Battuta`. Per ±90°, ±110°, ±130° o ±150° si montano entrambe nei fori della corsa scelta. Per ±170° si monta una sola battuta nel foro posteriore. La distinta comprende una M3×25, due rondelle e un dado DIN985 per ciascuna battuta, oltre a un perno removibile Ø3 mm per lo zero.
- **Speaker.** Con il percorso CAD della calza, montare quattro distanziali M3 passanti commerciali da 15 mm con quattro M3×30 ISO4762. I quattro distanziali stampabili da 11,2 mm e le M3×25 della distinta base si possono usare spostando la calza. Le due M3×16 stringono la cornice sulle guarnizioni.
- **Debug.** Usare una piattina EiTech da tre fori come ponte. Collegare il foro esterno della scatola a quello della lastra a 20 mm, ruotando la piattina di 140° in pianta. Montare un distanziale stampato sotto ciascuno dei due appoggi sull'ABS. La M3×40 a testa bassa fissa la scatola alla lastra, la M3×30 a testa bassa fissa la scatola al ponte e la M3×25 fissa il ponte alla lastra. Le teste basse devono entrare nella sede Ø6,6 × 2,05 mm del coperchio.
- **Giunto T.** Tubetto metallico Ø6 con foro Ø3,5, tagliato a 53,6 mm e sbavato al banco.

La slitta `Supporto_Motore_Esempio` è uno studio separato. Per l'assieme corrente usare base e slitta di `Gruppo_Motore`. Le sedi commerciali e i modelli delle PCB sono riferimenti di montaggio.

## Rigenerazione

Aprire in FreeCAD [Rigenera_Produzione.FCMacro](../Rigenera_Produzione.FCMacro) per aggiornare file e distinte. Le macro dei singoli moduli aggiornano sia gli export locali sia la relativa sottocartella qui. La variabile `CARTELLA_PRODUZIONE` consente di scegliere un'altra radice. I generatori Python accettano anche `--cartella-produzione`.

Gli export STEP/STL sono rigenerabili e seguono le regole del repository per i file CAD.
