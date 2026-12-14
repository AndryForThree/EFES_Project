# Aliasing Explorer · Motor current

Tool educativo locale per capire **dove finiscono le armoniche del ripple PWM** dopo il campionamento.
Python + NumPy + Streamlit + Plotly, nessun servizio esterno.

Modello: il ripple di corrente è un triangolo a `f_pwm`. Le armoniche stanno a `k·f_pwm` con ampiezza
`|sin(πkD)|/k²`. Il campionamento a `fs` le ripiega in `0…fs/2`.

## Avvio

```bash
cd motor-current-simulator
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements.txt
./run.sh
```

`run.sh` avvia il server e **apre da solo il browser**. Sceglie la prima porta libera da 8501 in su
(così non litiga con lo steering-simulator) e stampa l'indirizzo. Per forzare una porta:
`PORT=8502 ./run.sh`. Se esiste già un ambiente in `../steering-simulator/.venv`, lo riusa senza
installare nulla. Test del nucleo: `.venv/bin/python -m pytest -q`.

## Cosa mostra

- **Metriche**: rapporto `fs/fpwm`, numero di armoniche in banda, rumore in banda (RMS), offset DC (RMS).
- **Spettro completo**: banda utile e copie a `k·fs`, con la linea tratteggiata di campionamento
  su ogni multiplo di `fs` e le armoniche del ripple. Muovendo `fs` le copie si spostano.
- **Spettro del ripple**: righe a `k·f_pwm`, colorate in base a dove finiranno.
- **Dove si ripiega**: intera banda `0…fs/2` e zoom vicino a 0 Hz, con la banda utile in verde.
- **Forma d'onda**: triangolo e istanti di campionamento reali.
- **Perché 0 Hz è DC**: un'armonica a `m·fs` dà sempre lo stesso valore campionato; è un offset
  costante, non rumore. Se il rapporto `fs/fpwm` non è esatto, la stessa armonica batte a
  `|k·fpwm − m·fs|` e può entrare nella banda utile.

## Casi interessanti

| fs | effetto |
|---|---|
| 20 kHz (= f_pwm) | le armoniche finiscono a 0 Hz → offset DC |
| 30 kHz (3:2) | le dispari a 10 kHz, la 3ª, 6ª, … a 0 Hz |
| 20.003 kHz | 3 Hz dentro la banda: rumore vero |

## Limiti

Modello ideale: ripple triangolare, campionamento ideale, nessun filtro analogico e nessun rumore
bianco. Serve a capire il ripiegamento, non a dimensionare il filtro (per quello c'è
`Electronic_Design/01_Steering_Sensor/scripts/filter_optimizer.py`).
