"""Render enveloped sinusoidal voices to raw mono PCM."""

import math
import struct
from array import array
from collections.abc import Sequence
from dataclasses import dataclass


@dataclass(frozen=True)
class Voice:
    start_ms: int
    end_ms: int
    frequency_hz: float
    gain: float
    attack_ms: int


def render_mono(
    voices: Sequence[Voice],
    duration_ms: int,
    sample_rate_hz: int,
    overtones: Sequence[float] = (),
) -> array:
    """Mix voices into one channel. Overtone gains start at harmonic two."""
    if duration_ms <= 0 or sample_rate_hz <= 0:
        raise ValueError("Clip duration and sample rate must be positive.")

    sample_count = (duration_ms * sample_rate_hz + 500) // 1000
    samples = array("f", [0.0]) * sample_count
    for voice in voices:
        if not 0 <= voice.start_ms < voice.end_ms <= duration_ms:
            raise ValueError("Each voice must start and end within the clip.")
        if voice.attack_ms <= 0 or voice.frequency_hz <= 0:
            raise ValueError("Voice frequency and attack time must be positive.")

        first = (voice.start_ms * sample_rate_hz + 500) // 1000
        last = (voice.end_ms * sample_rate_hz + 500) // 1000
        if last - first < 2:
            continue

        for i in range(first, last):
            elapsed = (i - first) / sample_rate_hz
            phase = math.tau * voice.frequency_hz * elapsed
            attack = math.sin(math.pi / 2 * min(1.0, elapsed * 1000 / voice.attack_ms))
            decay = math.cos(math.pi / 2 * (i - first) / (last - first - 1))
            harmonics = sum(
                gain * math.sin(order * phase) for order, gain in enumerate(overtones, start=2)
            )
            waveform = math.sin(phase) + math.exp(-5 * elapsed) * harmonics
            samples[i] += voice.gain * attack**2 * decay**2 * waveform
    return samples


def encode_pcm_s16le(samples: Sequence[float]) -> bytes:
    """Quantize normalized samples to signed 16-bit little-endian PCM."""
    pcm = [max(-32768, min(32767, round(sample * 32768))) for sample in samples]
    return struct.pack(f"<{len(pcm)}h", *pcm)
