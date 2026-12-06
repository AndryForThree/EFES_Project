#!/usr/bin/env python3
"""Convert WAV inputs or synthesized voices to raw PCM for the Flash packer."""

import argparse
import json
import re
import wave
from pathlib import Path

from mono_audio import Voice, encode_pcm_s16le, render_mono


SCRIPT_DIR = Path(__file__).resolve().parent
SAMPLE_RATE_HZ = 24000


def generate_audio(spec, base_dir):
    if ('file' in spec) == ('voices' in spec):
        raise ValueError(f'Choose file or voices for {spec["name"]}')
    if 'file' in spec:
        with wave.open(str(base_dir / spec['file']), 'rb') as source:
            if (source.getnchannels(), source.getsampwidth(), source.getframerate(), source.getcomptype()) != (1, 2, SAMPLE_RATE_HZ, 'NONE'):
                raise ValueError(f'WAV must be mono PCM 16-bit at 24000 Hz: {spec["file"]}')
            expected = source.getnframes() * 2
            data = source.readframes(source.getnframes())
            if len(data) != expected:
                raise ValueError(f'Truncated WAV: {spec["file"]}')
    else:
        voices = [Voice(**voice) for voice in spec['voices']]
        samples = render_mono(voices, spec['duration_ms'], SAMPLE_RATE_HZ, spec.get('overtones', []))
        data = encode_pcm_s16le(samples)
    if not data:
        raise ValueError(f'Empty audio: {spec["name"]}')
    return data


def generate(config):
    settings = json.loads(config.read_text())
    output = config.parent / settings['output_dir']
    entries, binaries, names = [], {}, set()
    for spec in settings['assets']:
        name = spec['name']
        if not re.fullmatch(r'[A-Z][A-Z0-9_]*', name) or name in ('INVALID', 'COUNT') or name in names:
            raise ValueError(f'Invalid or duplicate audio name: {name}')
        if type(spec.get('enabled', True)) is not bool:
            raise ValueError(f'enabled must be true or false: {name}')
        names.add(name)
        entry = {'id': spec['id'], 'name': name, 'enabled': spec.get('enabled', True),
                 'format': 'pcm_s16le_mono_24000'}
        if entry['enabled']:
            filename = name + '.bin'
            binaries[filename] = generate_audio(spec, config.parent)
            entry.update(file=filename, width=0, height=0)
        entries.append(entry)
    index = output / 'assets.json'
    previous = set()
    if index.exists():
        previous = {entry['file'] for entry in json.loads(index.read_text())['assets'] if 'file' in entry}
        if any(not re.fullmatch(r'[A-Z][A-Z0-9_]*\.bin', name) for name in previous):
            raise ValueError(f'Invalid audio index: {index}')
    output.mkdir(parents=True, exist_ok=True)
    for filename, data in binaries.items():
        (output / filename).write_bytes(data)
        print(f'Generated {output / filename}: {len(data)} bytes')
    for filename in previous - binaries.keys():
        (output / filename).unlink(missing_ok=True)
    index.write_text(json.dumps({'assets': entries}, indent=2) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--config', type=Path, default=SCRIPT_DIR / 'audio.json')
    args = parser.parse_args()
    try:
        generate(args.config.resolve())
    except (OSError, ValueError, KeyError, TypeError, wave.Error) as error:
        parser.exit(1, f'Audio generation failed: {error}\n')


if __name__ == '__main__':
    main()
