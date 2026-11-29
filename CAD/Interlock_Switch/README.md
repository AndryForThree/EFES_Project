# Scatola switch interlock · EFES

Base e coperchio da **39 × 18,5 × 23,5 mm** complessivi, con il bilanciere fino a **29,5 mm** dal piano della griglia nello STEP. Lo switch scatta nel coperchio da **2,8 mm** con le sue clip. I due fori passanti **Ø3,4 mm** sono distanziati di **30 mm in X e 10 mm in Y**. Le stesse viti fissano coperchio, base e griglia Eitech, con dadi sotto la griglia.

- [Assieme FreeCAD](assieme.FCStd) · [Assieme STEP](assieme.step). Base e coperchio turchesi semitrasparenti, switch in grafite opaco e gruppo **Ferramenta telaio Eitech** con viti, rondelle e dadi.
- [Base STL](produzione/base.stl) · [Coperchio STL](produzione/coperchio.stl)
- [Base STEP](produzione/base.step) · [Coperchio STEP](produzione/coperchio.step)

## Distinta per una scatola

| Qtà | Pezzo |
| --- | --- |
| 1 + 1 | Base e coperchio stampati |
| 1 | E-Switch RA1113112R |
| 2 | Viti passanti M3×30 a testa bassa a croce, uguali a quelle del Debug Interface Module. Testa CAD Ø5,4 × 1,95 mm, sede Ø6,6 × 2,05 mm. |
| 2, se servono | Rondelle piane M3, Ø3,2 × Ø7 × 0,5 mm, sotto la griglia. |
| 2 | Gli stessi dadi esagonali M3 del Debug Interface Module, chiave 5,5 mm, altezza 2,4 mm. |
| 2 | Fascette in nylon da 2,5 mm, una all'ingresso e una all'uscita |
| 2 | Spezzoni di cavo, uno in ingresso e uno in uscita. Passaggi Ø4 mm, verificati nel CAD con cavo Ø3 mm. |
| 2 | Spezzoni di guaina termorestringente per isolare le saldature sulle linguette |

## Stampa e montaggio

Stampa base e coperchio con le facce piane sul piatto, come orientati negli STL. Nello slicer controlla i ponti da 4 mm dei due passaggi fascetta e la parte superiore dei due fori cavo.

1. Premi lo switch nel coperchio dall'esterno. Verifica che la flangia appoggi e che entrambe le clip tengano.
2. Infila un cavo in ciascun foro. Metti la guaina sui fili, saldali lateralmente alle due linguette e isola le saldature. Piega i fili verso i rispettivi fori lasciando un po' di gioco per aprire il coperchio.
3. Appoggia ciascun cavo nella sua culla concava, passa una fascetta sotto ciascun supporto e verifica che entrambi i cavi siano trattenuti. Ogni tunnel misura **4,0 × 2,3 mm**. Chiudi il coperchio e avvita alla griglia.

## Quote e verifica

Il disegno specifico E-Switch indica un'apertura **19,6 × 13,0 mm** per un pannello da 2–3 mm. Il CAD usa **19,6 × 13,2 mm**, con **0,10 mm aggiunti per lato in larghezza**. Il controllo CAD verifica il passaggio delle parti rigide e la presenza delle clip sotto il bordo. [Disegno specifico E-Switch](https://configured-product-images.s3.amazonaws.com/2D/specs/RA1113112R.pdf) · [Datasheet RA1 locale](<../../Datasheets/Switch/RA1%20(1).pdf>)

Fra la punta delle linguette e il fondo ci sono **3,0 mm nominali**, o **2,0 mm** con la tolleranza di 1 mm dello switch. Il CAD verifica il percorso laterale di due fili Ø3 mm, il passaggio delle due fascette e uno spazio per ciascuna saldatura isolata da **4,2 × 6,5 mm** in pianta, esteso fino a **1,2 mm** sotto la linguetta. Sul primo pezzo verifica lo scatto delle clip e la piega con i fili e la guaina effettivi.

La ferramenta è modellata con ingombri nominali e filetti semplificati. Rimane **1 mm** fra base e rondelle per lo spessore del telaio, con foro nominale **Ø3,5 mm** come nel modello Eitech del progetto. Le teste restano **0,10 mm** sotto il coperchio. Con le rondelle montate le punte sporgono **4,65 mm** sotto i dadi. [Distinta Debug Interface Module](../Debug_Interface_Module/produzione/BOM.md) · [Geometria telaio EFES](../Telaio_Modulare/libreria_pezzi.py)

Lo switch nell'assieme viene dallo [STEP della libreria KiCad EFES](../../PCB/CustomLibs/3D/SWITCH_RA1113112R.stp). Il [generatore parametrico](generate.py) contiene le quote in testa al file. Puoi eseguirlo in FreeCAD 1.1.4 già aperto oppure con il Python di FreeCAD da terminale. In entrambi i casi rigenera i documenti con colori e trasparenze. Da terminale, usa `--output <cartella>` per provare modifiche in una cartella di lavoro.
