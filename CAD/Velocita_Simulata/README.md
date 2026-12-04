# Comando della velocità simulata EFES

Scatola da **49 × 24 × 23,5 mm** con base e coperchio arrotondati, viti incassate e manopola zigrinata da **Ø21 mm**. È tra i longheroni, a destra dello switch interlock, e poggia direttamente sui due angolari del motore. I fori M3 sono a **40 mm** di interasse.

- [Assieme FreeCAD](assieme.FCStd) · [Assieme STEP](assieme.step) · [STEP del potenziometro](PDB181-E420F-104B.step)
- STL da stampare [base](produzione/base.stl), [coperchio](produzione/coperchio.stl) e [manopola](produzione/manopola.stl).
- [Macro del telaio](../Telaio/Telaio.FCMacro) per rigenerare il montaggio e il cablaggio.

## Componenti e montaggio

Il Bourns PDB181-E420F-104B è un **100 kΩ lineare con albero a D Ø6 mm, lunghezza 20 mm, piatto da 12 mm e boccola M7×0,75**. Il foro nel coperchio è Ø7,4 mm. Il CAD usa ingombri nominali e filettature semplificate. Verificare l'accoppiamento della manopola stampata con il componente reale. [Datasheet Bourns](https://www.bourns.com/docs/product-datasheets/pdb18.pdf)

1. Fissare il potenziometro al coperchio con dado e rondella della boccola. Orientare le tre linguette verso l'uscita cavo Ø5 mm. Saldare e isolare le connessioni, poi trattenere il cavo con una fascetta da 2,5 mm inserita nel tunnel della base.
2. Usare le sedi nella base per passare sopra la piattina dello switch e la minuteria del longherone. Fissare la scatola agli angolari con due M3×30 a testa bassa a croce, due rondelle e due dadi M3 sotto gli angolari.
3. Inserire la manopola sull'albero a D. La tacca superiore indica la posizione.

I file STEP di produzione e gli STL sono orientati sul piano di stampa. Controllare nello slicer l'apertura laterale della base e il tunnel della fascetta.

## Collegamento a RoadSide

| Bourns | RoadSide J11 | Funzione |
| --- | --- | --- |
| 1 | 8 | Ritorno `POT_VehicleSpeed_VSS` |
| 2 | 6 | Cursore `ADC_VehicleSpeed` |
| 3 | 10 | Alimentazione `3V3` |

Il ramo passa all'esterno del telaio, poi davanti alla RoadSide fino a J11. [Schema e distinta cablaggio](../../Cablaggio/EFES_System_Interconnect/README.md)

Per rigenerare gli export, eseguire [generate.py](generate.py) con il Python di FreeCAD oppure eseguire [Velocita_Simulata.FCMacro](Velocita_Simulata.FCMacro) da FreeCAD.
