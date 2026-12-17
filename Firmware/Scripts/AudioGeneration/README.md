# Generatore audio

Preparazione completa, dalla radice del progetto:

```sh
make -C Firmware/Scripts
```

Per rigenerare soltanto l'audio:

```sh
python3 Firmware/Scripts/AudioGeneration/generate_audio.py
```

`generate_audio.py` converte gli audio elencati in `audio.json` in PCM raw e
scrive l'indice `Firmware/ExternalFlash/Audio/assets.json`. Non assegna indirizzi
e non genera il catalogo Flash: se ne occupa `../prepare_assets.py`.
I binari individuali sono intermedi; il file da trasferire è
`Firmware/ExternalFlash/assets.bin`, prodotto dal comando completo.

## Sorgenti modificabili

- WAV in `source/`, referenziati con `file` in `audio.json`
- Suoni sintetizzati definiti con `voices`, `duration_ms` e `overtones` nello stesso JSON
- `output_dir` nel JSON per scegliere dove scrivere i risultati

Ogni voce ha `name` e `id`. Gli ID sono condivisi con le immagini: non duplicarli,
non cambiarli e non riutilizzarli. `enabled: false` esclude un suono dal pacchetto
mantenendone l'ID nell'header generato, senza leggerne il sorgente.
Per aggiungere un WAV non serve modificare il Python:

```json
{
  "name": "MY_SOUND",
  "id": 8,
  "file": "source/my_sound.wav"
}
```

Un suono usa `file` oppure `voices`, mai entrambi. Tutti gli audio sono
**mono PCM con segno, 16 bit little-endian, 24000 Hz**. WAV diversi vengono
rifiutati; il contenitore RIFF non viene incluso nei binari. `mono_audio.py`
si occupa soltanto di sintetizzare e quantizzare le voci.

## Audio esistenti

| Asset | Sorgente | Durata | Byte PCM |
| --- | --- | --- | --- |
| `SBW_STARTUP_AUDIO`, ID 5 | Preset Accoglienza lenta in `audio.json` | 3400 ms | 163200 |
| `SBW_ERROR_AUDIO`, ID 14 | `source/SBW_ERROR.wav` | 2874 ms | 137972 |
| `SBW_WARNING_AUDIO`, ID 15 | `source/SBW_WARNING.wav` | 1635 ms | 78496 |

Il preset di startup mantiene frequenze, ingressi, ampiezze e inviluppi originali.
Error e warning includono beep e voce nel WAV; gli altri beep operativi sono
sintetizzati direttamente dalla libreria Music nel C e questo generatore non li
modifica.

Il vecchio slot con intestazione EFMA e indirizzo fisso non viene più generato.
Il firmware attuale usa ancora quell'indirizzo; la lettura del nuovo catalogo
verrà integrata successivamente insieme al caricatore e al display.

Vedi [la guida generale](../README.md) per catalogo, destinazioni e verifiche.
