import json
import struct
import subprocess
import sys
import tempfile
import unittest
import wave
from pathlib import Path

from prepare_assets import SCRIPT_DIR, make_flash_header, make_package, prepare, read_assets


class PackageTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.index = self.root / 'assets.json'

    def write_index(self, entries):
        self.index.write_text(json.dumps({'assets': entries}))
        return read_assets([self.index])

    def test_mixed_payloads_and_exact_catalog_layout(self):
        palette = struct.pack('>16H', *range(16))
        payloads = [palette + bytes.fromhex('1f2a'), bytes.fromhex('f80007e0'), struct.pack('<3h', -32768, 0, 32767)]
        entries = []
        for i, fmt in enumerate(('palette4_alpha4', 'rgb565', 'pcm_s16le_mono_24000'), 1):
            (self.root / f'{i}.bin').write_bytes(payloads[i-1])
            width, height = 2, 1
            if i == 3:
                width, height = 0, 0
            entries.append({'id': i, 'name': f'TEST_{i}', 'file': f'{i}.bin',
                            'width': width, 'height': height, 'format': fmt})
        data, catalog = make_package(self.write_index(list(reversed(entries))))
        self.assertEqual(struct.unpack_from('<I', data)[0], 3)
        offset = 46
        for i, payload in enumerate(payloads):
            record = struct.unpack_from('<BIIHHB', data, 4+14*i)
            self.assertEqual(record, (i+1, offset, len(payload), entries[i]['width'], entries[i]['height'], i+1))
            self.assertEqual(data[offset:offset+len(payload)], payload)
            self.assertEqual(catalog[i]['offset'], offset)
            offset += len(payload)
        self.assertEqual(len(data), offset)
        self.assertEqual(make_package([]), (b'\0' * 4, []))

    def test_ids_names_and_enabled_are_validated_across_generators(self):
        base = {'id': 1, 'name': 'OPTIONAL', 'enabled': False, 'format': 'rgb565'}
        for value in (None, 0, 256, -1, True, 1.5, '1'):
            with self.subTest(id=value), self.assertRaisesRegex(SystemExit, 'ID Flash'):
                self.write_index([dict(base, id=value)])
        for changes, error in [({'name': 'INVALID'}, 'Nome'), ({'enabled': 'false'}, 'enabled'),
                               ({'format': 'mp3'}, 'Formato')]:
            with self.subTest(changes=changes), self.assertRaisesRegex(SystemExit, error):
                self.write_index([dict(base, **changes)])
        self.index.write_text(json.dumps({'assets': [base]}))
        other = self.root / 'audio.json'
        other.write_text(json.dumps({'assets': [dict(base, name='SECOND')]}))
        with self.assertRaisesRegex(SystemExit, 'ID Flash'):
            read_assets([self.index, other])
        other.write_text(json.dumps({'assets': [dict(base, id=2)]}))
        with self.assertRaisesRegex(SystemExit, 'Nome'):
            read_assets([self.index, other])

    def test_disabled_asset_keeps_enum_without_reading_file(self):
        assets = self.write_index([{'id': 255, 'name': 'OPTIONAL', 'enabled': False, 'format': 'rgb565'}])
        self.assertEqual(make_package(assets), (b'\0' * 4, []))
        header = make_flash_header(assets)
        self.assertIn('FLASH_ASSET_OPTIONAL = 255', header)
        (self.root / 'flash_assets_generated.h').write_text(header)
        source = self.root / 'check.c'
        source.write_text('#include "flash_assets_generated.h"\n'
                          '_Static_assert(FLASH_ASSET_OPTIONAL == 255, "ID");\n'
                          '_Static_assert(FLASH_CATALOG_ENTRY_BYTES == 14, "size");\n'
                          '_Static_assert(FLASH_FORMAT_PCM_S16LE_MONO_24000 == 3, "format");\n')
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-c', str(source),
                        '-o', str(self.root / 'check.o')], check=True)

    def test_payload_lengths_and_dimensions_are_checked(self):
        (self.root / 'bad.bin').write_bytes(b'\x00')
        base = {'id': 1, 'name': 'BAD', 'file': 'bad.bin', 'width': 1, 'height': 1, 'format': 'rgb565'}
        for changes in ({}, {'width': 65536}, {'width': True},
                        {'format': 'pcm_s16le_mono_24000', 'width': 0, 'height': 0}):
            with self.subTest(changes=changes), self.assertRaises(SystemExit):
                make_package(self.write_index([dict(base, **changes)]))

    def test_full_flow_and_failed_update_preserve_package(self):
        from PIL import Image
        Image.new('RGB', (2, 1), 'red').save(self.root / 'image.png')
        with wave.open(str(self.root / 'audio.wav'), 'wb') as audio:
            audio.setparams((1, 2, 24000, 0, 'NONE', 'not compressed'))
            audio.writeframes(struct.pack('<2h', -100, 100))
        images = {'output_dir': 'internal', 'binary_output_dir': 'images', 'assets': [
            {'name': 'INTERNAL', 'file': 'image.png'},
            {'name': 'PICTURE', 'id': 1, 'file': 'image.png', 'output': 'bin', 'format': 'rgb565'}]}
        audio = {'output_dir': 'audio', 'assets': [{'name': 'SOUND', 'id': 2, 'file': 'audio.wav'}]}
        settings = {'images': 'images.json', 'audio': 'audio.json', 'output_dir': 'flash',
                    'header': 'internal/flash_assets_generated.h', 'flash_size_bytes': 1024}
        image_config, audio_config, config = (self.root / name for name in ('images.json', 'audio.json', 'flash.json'))
        image_config.write_text(json.dumps(images))
        audio_config.write_text(json.dumps(audio))
        config.write_text(json.dumps(settings))
        command = [sys.executable, str(SCRIPT_DIR / 'prepare_assets.py'), '--config', str(config)]
        subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
        package = self.root / 'flash/assets.bin'
        header = self.root / settings['header']
        before, definitions = package.read_bytes(), header.read_bytes()
        self.assertEqual(struct.unpack_from('<I', before)[0], 2)
        self.assertEqual(before[32:], bytes.fromhex('f800f800') + struct.pack('<2h', -100, 100))
        subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
        self.assertEqual(package.read_bytes(), before)
        self.assertEqual(header.read_bytes(), definitions)
        audio['assets'][0]['id'] = 1
        audio_config.write_text(json.dumps(audio))
        failure = subprocess.run(command, capture_output=True, text=True)
        self.assertNotEqual(failure.returncode, 0)
        self.assertIn('ID Flash', failure.stderr)
        self.assertEqual(package.read_bytes(), before)
        self.assertEqual(header.read_bytes(), definitions)
        audio['assets'][0]['id'] = 2
        audio['assets'][0]['enabled'] = False
        audio['assets'][0]['file'] = 'missing.wav'
        audio_config.write_text(json.dumps(audio))
        subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
        self.assertEqual(struct.unpack_from('<I', package.read_bytes())[0], 1)
        self.assertEqual(header.read_bytes(), definitions)
        self.assertFalse((self.root / 'audio/SOUND.bin').exists())
        self.assertEqual(struct.unpack_from('<BIIHHB', package.read_bytes(), 4), (1, 18, 4, 2, 1, 2))
        single = package.read_bytes()
        settings['flash_size_bytes'] = 4
        config.write_text(json.dumps(settings))
        with self.assertRaisesRegex(SystemExit, 'capacità'):
            prepare(config, pack_only=True)
        self.assertEqual(package.read_bytes(), single)
        settings['flash_size_bytes'] = 1024
        config.write_text(json.dumps(settings))
        images['assets'][1]['file'] = 'missing.png'
        image_config.write_text(json.dumps(images))
        failure = subprocess.run(command, capture_output=True, text=True)
        self.assertNotEqual(failure.returncode, 0)
        self.assertEqual(package.read_bytes(), single)


if __name__ == '__main__':
    unittest.main()
