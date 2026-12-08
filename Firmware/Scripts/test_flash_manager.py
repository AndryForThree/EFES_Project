import json
import struct
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path

from prepare_assets import make_flash_header


class FlashManagerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.root = Path(cls.temp.name)
        firmware = Path(__file__).resolve().parent.parent / 'EFES_FW_HumanSide'
        cls.flash_size = json.loads((Path(__file__).parent / 'flash.json').read_text())['flash_size_bytes']
        entries = [{'id': i, 'name': f'TEST_{i}'} for i in range(1, 4)]
        (cls.root / 'flash_assets_generated.h').write_text(make_flash_header(entries))
        (cls.root / 'main.h').write_text('void Error_Handler(void);\nuint32_t HAL_GetTick(void);\n')
        cls.binary = cls.root / 'flash_manager_test'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-pedantic', '-fshort-enums',
                        '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-I', str(cls.root), '-I', str(firmware / 'customLibs/FLASH'),
                        str(firmware / 'customLibs/FLASH/FlashAssetManager.c'),
                        str(firmware / 'customLibs/FLASH/FlashRingManager.c'),
                        str(firmware / 'customLibs/FLASH/FlashAccess.c'),
                        str(firmware / 'tests/FlashManager/test_flash_manager.c'),
                        '-o', str(cls.binary)], check=True)
        cls.payloads = [bytes(range(32)) + b'\x1f\x2f', bytes.fromhex('f80007e0001f'),
                        struct.pack('<4h', -32768, 0, 100, 32767)]
        catalog = bytearray()
        offset = 64
        for i, payload in enumerate(cls.payloads, 1):
            width, height = 0, 0
            if i == 1:
                width, height = 2, 1
            elif i == 2:
                width, height = 3, 1
            catalog.extend(struct.pack('<IIIHHI', i, offset, len(payload), width, height, i))
            offset += len(payload)
        cls.package = struct.pack('<I', 3) + catalog + b''.join(cls.payloads)

    def run_case(self, scenario, data=None, expected=0):
        if data is None:
            data = self.package
        image = self.root / 'assets.bin'
        image.write_bytes(data)
        result = subprocess.run([str(self.binary), scenario, str(image)], capture_output=True, text=True)
        self.assertEqual(result.returncode, expected, result.stderr)

    def test_async_read_busy_retry_and_independent_ready_flags(self):
        self.run_case('read')

    def test_ring_uses_all_slots_before_erasing_and_writes_identical_saves(self):
        self.run_case('ring_rotation')
        self.run_case('ring_two_sectors')

    def test_ring_recovers_from_a_torn_save(self):
        body = struct.pack('<II', 0xffffffff, 42)
        record = struct.pack('<III', 0x31474E52, zlib.crc32(body), 4) + body
        torn = struct.pack('<IIII', 0x31474E52, 0xffffffff, 4, 0)
        data = self.package.ljust(4096, b'\xff') + record + torn
        self.run_case('ring_recovery', data)

    def test_ring_retries_failed_writes_until_the_limit(self):
        self.run_case('ring_retries')
        self.run_case('ring_retry_limit', expected=42)

    def test_ring_finds_latest_across_sectors_and_id_wrap(self):
        def record(record_id, value):
            body = struct.pack('<II', record_id, value)
            return struct.pack('<III', 0x31474E52, zlib.crc32(body), 4) + body

        prefix = self.package.ljust(4096, b'\xff')
        wrapped = prefix + record(0, 10) + b'\x00' * 20 + record(1, 42)
        wrapped = wrapped.ljust(8192, b'\xff') + record(0xfffffffe, 20) + record(0xffffffff, 21)
        self.run_case('ring_load_latest', wrapped)
        interrupted = prefix.ljust(8192, b'\xff') + record(7, 42)
        self.run_case('ring_load_latest', interrupted)
        damaged = (prefix + record(5, 10)).ljust(8192, b'\xff')
        damaged += b'\x00' * 20 + b'\xff' * 20 + record(7, 20) + record(8, 42)
        self.run_case('ring_load_latest', damaged)

    def test_ring_starts_after_assets_or_empty_catalog(self):
        catalog = struct.pack('<IIIIHHI', 1, 1, 8190, 2, 1, 1, 2)
        self.run_case('ring_aligned_assets', catalog.ljust(8192, b'\xff'))
        self.run_case('ring_empty_catalog', struct.pack('<I', 0))

    def test_misuse_and_missing_assets_are_fatal(self):
        for scenario in ('before_init', 'read_before_init', 'init_twice', 'missing',
                         'invalid_id', 'null_buffer', 'null_ready', 'zero_length', 'range',
                         'overflow', 'consumer_owns_buffer'):
            with self.subTest(scenario=scenario):
                self.run_case(scenario, expected=42)

    def test_invalid_catalogs_are_fatal(self):
        cases = []
        for count in (33, 255, 0xffffffff):
            cases.append(struct.pack('<I', count))
        for offset, fmt, value in ((4, 'I', 0), (24, 'I', 1), (44, 'I', 2),
                                   (8, 'I', 63), (8, 'I', 0xffffffff),
                                   (12, 'I', 35), (16, 'H', 0), (18, 'H', 65535),
                                   (20, 'I', 99), (52, 'I', 7)):
            damaged = bytearray(self.package)
            struct.pack_into('<' + fmt, damaged, offset, value)
            cases.append(damaged)
        for i, data in enumerate(cases):
            with self.subTest(case=i):
                self.run_case('catalog', data, expected=42)
        crossing_flash_end = struct.pack('<IIIIHHI', 1, 1, self.flash_size - 1, 2, 1, 1, 2)
        self.run_case('catalog', crossing_flash_end, expected=42)

    def test_pcm_ignores_image_dimensions(self):
        data = bytearray(self.package)
        struct.pack_into('<HH', data, 56, 10, 20)
        self.run_case('read', data)

    def test_catalog_allows_gaps_but_rejects_overlap_after_a_gap(self):
        data = bytearray(self.package)
        gap = b'\xff' * 8
        data[98:98] = gap
        for field in (28, 48):
            offset = struct.unpack_from('<I', data, field)[0]
            struct.pack_into('<I', data, field, offset + len(gap))
        self.run_case('read', data)
        struct.pack_into('<I', data, 48, 111)
        self.run_case('catalog', data, expected=42)

    def test_empty_catalog_and_id_above_255(self):
        self.run_case('catalog', struct.pack('<I', 0))
        data = bytearray(self.package)
        struct.pack_into('<I', data, 44, 256)
        self.run_case('last_id', data)

    def test_full_catalog_capacity(self):
        count = 32
        catalog = bytearray()
        for i in range(count):
            catalog.extend(struct.pack('<IIIHHI', i+1, 4+20*count+2*i, 2, 1, 1, 2))
        self.run_case('last_entry', struct.pack('<I', count) + catalog + b'\x00\x00' * count)

    def test_real_generated_package_if_present(self):
        path = Path(__file__).resolve().parent.parent / 'ExternalFlash/assets.bin'
        if not path.exists():
            self.skipTest('Generate project assets to check the real package')
        self.run_case('catalog', path.read_bytes())


if __name__ == '__main__':
    unittest.main()
