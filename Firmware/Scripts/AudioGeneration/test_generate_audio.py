import json
import struct
import tempfile
import unittest
import wave
from pathlib import Path

from generate_audio import generate, generate_audio


class AudioTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def wav(self, channels=1, width=2, rate=24000, data=b'\x00\x00'):
        path = self.root / 'input.wav'
        with wave.open(str(path), 'wb') as output:
            output.setparams((channels, width, rate, 0, 'NONE', 'not compressed'))
            output.writeframes(data)
        return {'id': 1, 'name': 'SOUND', 'file': 'input.wav'}

    def test_wav_payload_is_preserved_without_riff_header(self):
        pcm = struct.pack('<5h', -32768, -100, 0, 100, 32767)
        spec = self.wav(data=pcm)
        self.assertEqual(generate_audio(spec, self.root), pcm)

    def test_unsupported_and_empty_wav_are_rejected(self):
        for options in ({'channels': 2, 'data': b'\x00'*4}, {'width': 1}, {'rate': 48000}, {'data': b''}):
            with self.subTest(options=options), self.assertRaises(ValueError):
                generate_audio(self.wav(**options), self.root)

    def test_synthesized_voice_has_expected_duration_and_signal(self):
        spec = {'name': 'TONE', 'duration_ms': 100, 'voices': [
            {'start_ms': 0, 'end_ms': 100, 'frequency_hz': 1000, 'gain': 0.1, 'attack_ms': 5}]}
        data = generate_audio(spec, self.root)
        samples = struct.unpack('<2400h', data)
        self.assertEqual(samples[0], 0)
        self.assertGreater(max(samples), 1000)
        self.assertLess(min(samples), -1000)
        self.assertLessEqual(max(abs(sample) for sample in samples), 3277)
        with self.assertRaisesRegex(ValueError, 'Choose file or voices'):
            generate_audio(dict(spec, file='input.wav'), self.root)

    def test_disabled_audio_and_cleanup_preserve_unmanaged_files(self):
        spec = self.wav()
        config = self.root / 'audio.json'
        settings = {'output_dir': 'output', 'assets': [spec]}
        config.write_text(json.dumps(settings))
        generate(config)
        (self.root / 'output/keep.bin').write_bytes(b'keep')
        spec['enabled'] = False
        spec['file'] = 'missing.wav'
        config.write_text(json.dumps(settings))
        generate(config)
        self.assertFalse((self.root / 'output/SOUND.bin').exists())
        self.assertEqual((self.root / 'output/keep.bin').read_bytes(), b'keep')
        entry = json.loads((self.root / 'output/assets.json').read_text())['assets'][0]
        self.assertEqual(entry['id'], 1)
        self.assertFalse(entry['enabled'])
        self.assertNotIn('file', entry)


if __name__ == '__main__':
    unittest.main()
