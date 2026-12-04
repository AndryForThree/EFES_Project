#!/usr/bin/env python3
"""Generate the raw PCM clip for the Human Side startup screen."""

import argparse
import struct
from pathlib import Path

from mono_audio import Voice, encode_pcm_s16le, render_mono


SAMPLE_RATE_HZ = 24_000
STARTUP_DURATION_MS = 3400
STARTUP_OVERTONES = (0.17, 0.035)
STARTUP_VOICES = (
    Voice(start_ms=0, end_ms=2630, frequency_hz=587, gain=0.043, attack_ms=515),
    Voice(start_ms=650, end_ms=3400, frequency_hz=880, gain=0.037, attack_ms=540),
    Voice(start_ms=785, end_ms=3220, frequency_hz=740, gain=0.041, attack_ms=610),
    Voice(start_ms=1600, end_ms=3300, frequency_hz=1175, gain=0.021, attack_ms=220),
)

DEFAULT_OUTPUT = (
    Path(__file__).resolve().parents[2] / "ExternalFlash/Audio/SBW_STARTUP_AUDIO.bin"
)
SLOT_HEADER = struct.Struct("<4sII")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT, help="Output PCM binary.")
    parser.add_argument("--slot-output", type=Path, help="Also write the framed SPI flash asset.")
    args = parser.parse_args()
    if args.slot_output and args.slot_output.resolve() == args.output.resolve():
        parser.error("--slot-output and --output must be different files")

    samples = render_mono(STARTUP_VOICES, STARTUP_DURATION_MS, SAMPLE_RATE_HZ, STARTUP_OVERTONES)
    binary = encode_pcm_s16le(samples)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(binary)
    print(f"Generated {args.output} ({len(samples)} samples, {len(binary)} bytes)")
    if args.slot_output:
        header = SLOT_HEADER.pack(b"EFMA", SAMPLE_RATE_HZ, len(samples))
        args.slot_output.parent.mkdir(parents=True, exist_ok=True)
        args.slot_output.write_bytes(header + binary)
        print(f"Generated {args.slot_output} ({len(header) + len(binary)} bytes)")


if __name__ == "__main__":
    main()
