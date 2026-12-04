# Audio di startup della Human Side

`mono_audio.py` combina più voci sinusoidali in un solo canale PCM.
Il preset **Accoglienza lenta** è definito in `generate_audio.py` con le
frequenze, gli ingressi, le ampiezze e gli inviluppi approvati nell'anteprima.

Dalla radice del progetto, con Python 3 e la sola libreria standard:

```sh
python3 Firmware/Scripts/AudioGeneration/generate_audio.py
```

Il generatore scrive `Firmware/ExternalFlash/Audio/SBW_STARTUP_AUDIO.bin`.
`--output` permette di scegliere un altro percorso.

| Proprietà | Valore |
| --- | --- |
| Formato | PCM raw mono, 16 bit con segno, little-endian |
| Frequenza di campionamento | 24.000 Hz |
| Durata | 3.400 ms |
| Campioni e dimensione | 81.600 campioni, 163.200 byte |

Per ottenere l'asset che la libreria Music legge dalla W25Q32:

```sh
python3 Firmware/Scripts/AudioGeneration/generate_audio.py \
  --slot-output Firmware/ExternalFlash/Audio/SBW_STARTUP_SLOT.bin
```

`SBW_STARTUP_SLOT.bin` è il file da scrivere a **`0x003D0000`** nella W25Q32.
L'area riservata allo startup audio va da `0x003D0000` a `0x003FFFFF`.
L'intestazione di 12 byte contiene il magic ASCII `EFMA`, la frequenza e il
numero di campioni (due `uint32` little-endian). Subito dopo c'è il PCM raw.

Il firmware genera i beep operativi direttamente, a 24 kHz. Lo startup
legge il PCM da SPI2 in blocchi da 512 campioni e lo riproduce con TIM2,
DMA1 Channel 2 e DAC1 OUT1. La libreria usa la stessa scala di ampiezza per
beep e PCM e spegne il PAM8301 quando il suono termina.

L'animazione di startup usa l'inizio dell'audio come riferimento. Lo sfondo
entra a 0 ms, il simbolo a 650 ms e la scritta a 1.600 ms.
