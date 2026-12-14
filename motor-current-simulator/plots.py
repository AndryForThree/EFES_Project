"""Plotly figures for the aliasing explorer. No Streamlit imports here."""

import math

import numpy as np
import plotly.graph_objects as go
from plotly.subplots import make_subplots

from aliasing import triangle

OK_COLOR = "#2563eb"
DC_COLOR = "#d97706"
BAND_COLOR = "#dc2626"
USEFUL_COLOR = "#16a34a"

LAYOUT = dict(
    template="plotly_white",
    margin=dict(l=10, r=10, t=54, b=10),
    font=dict(family="Segoe UI, system-ui, sans-serif", size=12, color="#334155"),
    legend=dict(orientation="h", yanchor="bottom", y=1.0, x=0),
    hovermode="closest",
)


def _fate(item, bandwidth):
    if item.is_dc:
        return "A DC (offset costante)", DC_COLOR
    if item.in_band(bandwidth):
        return "In banda (rumore)", BAND_COLOR
    return "Fuori banda", OK_COLOR


def _stems(figure, items, y_of, color, name, row=None, col=None):
    xs, ys = [], []
    for item in items:
        xs.extend([item.alias, item.alias, None])
        ys.extend([0.0, y_of(item), None])
    figure.add_trace(
        go.Scatter(x=xs, y=ys, mode="lines", name=name, hoverinfo="skip",
                   line=dict(color=color, width=2), showlegend=False),
        row=row, col=col,
    )
    figure.add_trace(
        go.Scatter(
            x=[item.alias for item in items], y=[y_of(item) for item in items],
            mode="markers", marker=dict(color=color, size=8), name=name,
            showlegend=row is None,
            customdata=[item.order for item in items],
            hovertemplate="k=%{customdata}<br>si ripiega a %{x:.4g} Hz<br>ampiezza %{y:.3f} V<extra></extra>",
        ),
        row=row, col=col,
    )


def spectrum_figure(items, bandwidth):
    """Harmonics at k*f_pwm, colored by where they fold after sampling."""
    figure = go.Figure()
    figure.add_trace(
        go.Scatter(
            x=[item.frequency for item in items], y=[item.amplitude for item in items],
            mode="markers", marker=dict(color=[_fate(item, bandwidth)[1] for item in items], size=8),
            customdata=[[item.order, item.alias] for item in items],
            hovertemplate="k=%{customdata[0]}<br>f=%{x:.4g} Hz<br>ampiezza %{y:.3f} V"
                          "<br>si ripiega a %{customdata[1]:.4g} Hz<extra></extra>",
            showlegend=False,
        )
    )
    for order, item in enumerate(items):
        figure.add_shape(type="line", x0=item.frequency, x1=item.frequency, y0=0, y1=item.amplitude,
                         line=dict(color=_fate(item, bandwidth)[1], width=2))
    for label, color in (("Fuori banda", OK_COLOR), ("A DC (offset costante)", DC_COLOR),
                         ("In banda (rumore)", BAND_COLOR)):
        figure.add_trace(go.Scatter(x=[None], y=[None], mode="markers",
                                    marker=dict(color=color, size=8), name=label))
    figure.update_layout(**LAYOUT, height=340, title="Spettro del ripple (righe a k·fpwm)")
    figure.update_xaxes(title="Frequenza", tickformat="~s")
    figure.update_yaxes(title="Ampiezza [V]", rangemode="tozero")
    return figure


def folded_figure(items, fs, bandwidth):
    """Folded baseband, full range on top and a zoom near 0 Hz below."""
    zoom_top = max(3 * bandwidth, 20.0)
    figure = make_subplots(rows=2, cols=1, vertical_spacing=0.28,
                           subplot_titles=(f"Intera banda 0…{fs / 2:,.0f} Hz".replace(",", "."),
                                           f"Zoom 0…{zoom_top:g} Hz (verde = banda utile)"))
    for label, color in (("Fuori banda", OK_COLOR), ("A DC (offset costante)", DC_COLOR),
                         ("In banda (rumore)", BAND_COLOR)):
        group = [item for item in items if _fate(item, bandwidth)[0] == label]
        if group:
            _stems(figure, group, lambda item: item.amplitude, color, label, row=1, col=1)
    figure.add_vrect(x0=0, x1=bandwidth, fillcolor=USEFUL_COLOR, opacity=0.12, line_width=0,
                     row=2, col=1)
    for label, color in (("Fuori banda", OK_COLOR), ("A DC (offset costante)", DC_COLOR),
                         ("In banda (rumore)", BAND_COLOR)):
        group = [item for item in items if _fate(item, bandwidth)[0] == label and item.alias <= zoom_top]
        if group:
            _stems(figure, group, lambda item: item.amplitude, color, label, row=2, col=1)
    for label, color in (("Fuori banda", OK_COLOR), ("A DC (offset costante)", DC_COLOR),
                         ("In banda (rumore)", BAND_COLOR)):
        figure.add_trace(go.Scatter(x=[None], y=[None], mode="markers",
                                    marker=dict(color=color, size=8), name=label))
    layout = dict(LAYOUT, margin=dict(l=10, r=10, t=54, b=60),
                  legend=dict(orientation="h", yanchor="top", y=-0.2, x=0))
    figure.update_layout(**layout, height=460, showlegend=True,
                         title="Dove si ripiega ogni armonica dopo il campionamento")
    top = max((item.amplitude for item in items), default=1.0) * 1.15
    figure.update_xaxes(range=[0, fs / 2], tickformat="~s", row=1, col=1)
    figure.update_xaxes(range=[0, zoom_top], tickformat="~s", row=2, col=1)
    figure.update_yaxes(range=[0, top], row=1, col=1)
    figure.update_yaxes(range=[0, top], row=2, col=1)
    return figure


def full_spectrum_figure(items, fs, bandwidth):
    """Useful band with its replicas, the sampling comb and the ripple lines.

    One linear axis so the replicas are visible and move when fs changes.
    """
    highest = max((item.frequency for item in items), default=fs)
    span = max(2 * fs, min(highest * 1.05, 6 * fs))
    replicas = int(span // fs)
    peak = max((item.amplitude for item in items), default=1.0)

    # The band is far narrower than the plot; keep a minimum visible width
    minimum_width = span * 0.007
    figure = go.Figure()
    for index in range(replicas + 1):
        center = index * fs
        half = max(bandwidth, minimum_width / 2)
        if center + half < 0 or center - half > span:
            continue
        figure.add_vrect(
            x0=max(center - half, 0), x1=min(center + half, span),
            fillcolor=USEFUL_COLOR, opacity=0.20 if index == 0 else 0.13, line_width=0,
            annotation_text="banda utile" if index == 0 else (f"copia {index}" if index <= 2 else ""),
            annotation_position="top inside", annotation_font_size=10,
        )
    for index in range(1, replicas + 1):
        figure.add_vline(x=index * fs, line=dict(color=BAND_COLOR, width=1, dash="dot"))

    for label, color in (("Fuori banda", OK_COLOR), ("A DC (offset costante)", DC_COLOR),
                         ("In banda (rumore)", BAND_COLOR)):
        group = [item for item in items if _fate(item, bandwidth)[0] == label]
        if not group:
            continue
        xs, ys = [], []
        for item in group:
            xs.extend([item.frequency, item.frequency, None])
            ys.extend([0.0, item.amplitude, None])
        figure.add_trace(go.Scatter(x=xs, y=ys, mode="lines", line=dict(color=color, width=2),
                                    name=label, hoverinfo="skip"))
        figure.add_trace(go.Scatter(
            x=[item.frequency for item in group], y=[item.amplitude for item in group],
            mode="markers", marker=dict(color=color, size=7), showlegend=False,
            customdata=[[item.order, item.alias] for item in group],
            hovertemplate="k=%{customdata[0]}<br>f=%{x:.0f} Hz<br>ampiezza %{y:.3f} V"
                          "<br>si ripiega a %{customdata[1]:.3g} Hz<extra></extra>",
        ))

    layout = dict(LAYOUT, margin=dict(l=10, r=10, t=54, b=10))
    figure.update_layout(**layout, height=360,
                         title=(f"Spettro completo: banda utile (±{bandwidth:g} Hz) e copie ogni "
                                f"fs = {fs:,.0f} Hz".replace(",", ".")))
    figure.update_xaxes(title="Frequenza [Hz]", range=[0, span], tickformat="~s")
    figure.update_yaxes(title="Ampiezza [V]", range=[0, peak * 1.2])
    return figure


def time_figure(f_pwm, duty, amplitude, fs, periods=2.2):
    """Triangle ripple with the actual sampling instants."""
    window = periods / f_pwm
    time = np.linspace(0, window, 1200)
    wave = triangle(time, f_pwm, duty, amplitude)
    count = int(math.floor(window * fs))
    sample_time = np.arange(count + 1) / fs
    sample_value = triangle(sample_time, f_pwm, duty, amplitude)
    figure = go.Figure()
    figure.add_trace(go.Scatter(x=time * f_pwm, y=wave, mode="lines", name="ripple",
                                line=dict(color=OK_COLOR, width=2)))
    figure.add_trace(go.Scatter(x=sample_time * f_pwm, y=sample_value, mode="markers",
                                name="campioni", marker=dict(color=BAND_COLOR, size=8)))
    figure.update_layout(**LAYOUT, height=340, title="Forma d'onda e istanti di campionamento")
    figure.update_xaxes(title="Tempo [periodi PWM]")
    figure.update_yaxes(title="Corrente (scala ripple) [V]")
    return figure


def dc_figure(items, fs):
    """One harmonic at a multiple of fs: its samples are all equal (DC)."""
    dc_items = [item for item in items if item.is_dc]
    if not dc_items:
        return None
    strongest = max(dc_items, key=lambda item: item.amplitude)
    multiple = round(strongest.frequency / fs)
    shown = multiple * fs
    phase = 1.0
    time = np.linspace(0, 4 / fs, 800)
    figure = go.Figure()
    figure.add_trace(go.Scatter(x=time * fs, y=np.cos(2 * np.pi * shown * time + phase),
                                mode="lines", name=f"cos(2π·{multiple}·fs·t)",
                                line=dict(color=DC_COLOR, width=1.5)))
    sample_time = np.arange(5) / fs
    sample_value = np.cos(2 * np.pi * shown * sample_time + phase)
    figure.add_trace(go.Scatter(x=sample_time * fs, y=sample_value, mode="markers",
                                name="campioni", marker=dict(color=DC_COLOR, size=9)))
    figure.update_layout(**LAYOUT, height=300,
                         title=f"k={strongest.order} a {strongest.frequency / 1000:g} kHz = {multiple}·fs: campioni costanti")
    figure.update_xaxes(title="Tempo [periodi di 1/fs]")
    figure.update_yaxes(title="Valore normalizzato", range=[-1.2, 1.2])
    figure.add_annotation(x=2.0, y=math.cos(phase), text=f"cos(φ) ≈ {math.cos(phase):.2f}",
                          showarrow=True, arrowhead=2, ax=40, ay=-30)
    return figure
