# Generatore della cinematica motore-ruota

Genera `Kinematics_generated.h` e `Kinematics_generated.c` nel Road Side a
partire dal progetto attivo dello steering simulator. La tabella contiene
`KINEMATICS_POINT_COUNT` punti `{ motor_mdeg, wheel_mdeg }` in milligradi,
positivo = destra; `Kinematics.c` usa la tabella per le conversioni in
entrambe le direzioni con interpolazione lineare.

Sorgente predefinito: `steering-simulator/outputs/Progetto_sterzo.json`
(il progetto salvato dal simulatore). Destinazione predefinita:
`Firmware/EFES_FW_RoadSide/customLibs/Kinematics/`.

Dalla radice del progetto, con un Python che abbia numpy e accesso al pacchetto
`steering` del simulatore (per esempio `steering-simulator/.venv/bin/python`):

```sh
steering-simulator/.venv/bin/python Firmware/Scripts/KinematicsGeneration/generate_kinematics.py
```

Opzioni:

- `--project`: percorso del progetto simulatore da usare.
- `--output`: cartella di destinazione dei file generati.
- `--points`: numero di punti della tabella (default 1000).

Il generatore verifica che la curva sia monotona e si interrompe con un errore
esplicito se il progetto non è valido. I file generati non vanno modificati a
mano e sono esclusi da Git. Dopo un clone o dopo aver cambiato la meccanica nel
simulatore, rigenerare prima di compilare il firmware.
