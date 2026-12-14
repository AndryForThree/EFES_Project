"""Streamlit explorer for PWM ripple aliasing on an ADC.

All the math lives in aliasing.py, all the figures in plots.py. This file
only wires the widgets and shows the results.
"""

import streamlit as st

from aliasing import harmonics, summary
from plots import dc_figure, folded_figure, full_spectrum_figure, spectrum_figure, time_figure

st.set_page_config(page_title="Aliasing Explorer · Motor current", page_icon="📈", layout="wide")
st.markdown("""<style>
.block-container{padding-top:1.6rem;padding-bottom:2.5rem;max-width:1500px}
[data-testid="stMetric"]{background:#f2f5f8;border:1px solid #e4eaf0;border-radius:10px;padding:12px 16px}
[data-testid="stMetricValue"]{font-variant-numeric:tabular-nums;font-size:1.5rem}
.subtitle{font-size:15px;color:#718096;line-height:1.6;margin-bottom:18px}
</style>""", unsafe_allow_html=True)

st.title("Aliasing Explorer · Motor current")
st.markdown(
    '<div class="subtitle">Il ripple del motore è un triangolo a <b>f<sub>pwm</sub></b>: le sue armoniche '
    'stanno a <b>k·f<sub>pwm</sub></b>. Il campionamento a <b>f<sub>s</sub></b> le ripiega in '
    '<b>0…f<sub>s</sub>/2</b>. Una componente che finisce esattamente a <b>0 Hz</b> è un offset '
    'costante (DC), non rumore.</div>',
    unsafe_allow_html=True,
)

with st.sidebar:
    st.header("Parametri")
    f_pwm = st.slider("Frequenza PWM [Hz]", 1000, 50000, 20000, 100)
    fs = st.slider("Frequenza di campionamento [Hz]", 2000, 100000, 30000, 1)
    duty = st.slider("Duty [%]", 5, 95, 50, 1)
    amplitude = st.slider("Ampiezza ripple (semi) [V]", 0.1, 3.3, 1.55, 0.05)
    bandwidth = st.slider("Banda utile [Hz]", 1, 200, 10, 1)
    max_order = st.slider("Armoniche modellate", 1, 25, 12, 1)
    st.caption("Prova: fs = 20.003 kHz (drift 3 Hz) mette la fondamentale dentro la banda. "
               "fs = 30 kHz la manda a 10 kHz. fs = 20 kHz la porta a 0 Hz (DC).")

items = harmonics(f_pwm, duty / 100, amplitude, max_order, fs)
stats = summary(items, fs, f_pwm, bandwidth)

columns = st.columns(4)
columns[0].metric("fs / fpwm", f"{stats['ratio']:.4f}", f"Δ {stats['delta_hz']:g} Hz", delta_color="off")
columns[1].metric("Armoniche in banda", stats["band_count"])
columns[2].metric("Rumore in banda (RMS)", f"{stats['band_rms']:.3f} V")
columns[3].metric("Offset DC (RMS)", f"{stats['dc_rms']:.3f} V")

if stats["band_count"] > 0:
    st.error(f"{stats['band_count']} armoniche cadono dentro [0, {bandwidth} Hz]: è rumore vero, "
             f"ampiezza combinata {stats['band_rms']:.3f} V RMS.")
elif stats["dc_count"] > 0:
    st.warning(f"Nessun rumore in banda. {stats['dc_count']} armoniche finiscono a 0 Hz: "
               f"offset costante di {stats['dc_rms']:.3f} V RMS, da calibrare o sottrarre.")
else:
    st.success("Nessun rumore in banda e nessun offset DC: tutte le armoniche finiscono lontano da 0 Hz.")

st.plotly_chart(full_spectrum_figure(items, fs, bandwidth), width="stretch")

left, right = st.columns(2)
with left:
    st.plotly_chart(spectrum_figure(items, bandwidth), width="stretch")
with right:
    st.plotly_chart(folded_figure(items, fs, bandwidth), width="stretch")

st.plotly_chart(time_figure(f_pwm, duty / 100, amplitude, fs), width="stretch")

with st.expander("Perché una componente a 0 Hz è DC"):
    dc = dc_figure(items, fs)
    if dc is None:
        st.info("Nessuna armonica cade esattamente su un multiplo di fs: nessun offset DC dal ripple.")
    else:
        st.plotly_chart(dc, width="stretch")
        st.markdown(
            "Un'armonica a `m·fs` vale `cos(2π·m·n + φ) = cos(φ)` a ogni campione `n`: sempre lo "
            "stesso valore. È una costante che si somma alla misura, non un disturbo che varia nel "
            "tempo. Se invece il rapporto `fs/fpwm` non è esatto, la stessa armonica batte a "
            "`|k·fpwm − m·fs|` e può entrare nella banda utile: quella è rumore."
        )

with st.expander("Dettaglio armoniche"):
    st.dataframe(
        [
            {
                "k": item.order,
                "frequenza [kHz]": round(item.frequency / 1000, 1),
                "ampiezza [V]": round(item.amplitude, 3),
                "si ripiega a [Hz]": round(item.alias, 3),
                "esito": "DC" if item.is_dc else ("in banda" if item.in_band(bandwidth) else "fuori banda"),
            }
            for item in items
        ],
        width="stretch",
        hide_index=True,
    )

st.caption("Modello ideale: ripple triangolare, campionamento ideale, nessun filtro analogico. "
           "Serve a capire il ripiegamento, non a dimensionare il filtro.")
