"""Configure-only icon resource regressions; never compile or open an app."""
from __future__ import annotations

import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


HELPER = Path(__file__).absolute().parents[1] / 'cmake/armistice_app_icon.cmake'


class AppIconTests(unittest.TestCase):
    def setUp(self):
        self.cmake = os.environ.get('ARMISTICE_TEST_CMAKE') or shutil.which('cmake')
        if not self.cmake:
            self.skipTest('CMake prerequisite unavailable; icon generation not checked')
        self.temporary = tempfile.TemporaryDirectory(prefix='armistice_icon_contract_')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name) / 'Unicode \u03c0 with spaces'
        self.source = self.root / 'source'
        self.icons = self.source / 'icon inputs'
        self.build = self.root / 'build outputs'
        self.icons.mkdir(parents=True)

    def configure(self):
        cmake = '\n'.join([
            'cmake_minimum_required(VERSION 3.21)',
            'project(IconContract LANGUAGES NONE)',
            f'set(ARMISTICE_ICO_DIR "{self.icons.as_posix()}")',
            f'include("{HELPER.as_posix()}")',
            'armistice_app_icon(probe PROBE_RESOURCE)',
            'get_property(_includes SOURCE "${PROBE_RESOURCE}" PROPERTY INCLUDE_DIRECTORIES)',
            'file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/include_directory.txt" "${_includes}")',
        ])
        (self.source / 'CMakeLists.txt').write_text(cmake, encoding='utf-8')
        options = {'creationflags': subprocess.CREATE_NO_WINDOW} if os.name == 'nt' else {}
        return subprocess.run([self.cmake, '-S', str(self.source), '-B', str(self.build)],
                              capture_output=True, timeout=30, **options)

    def assert_generated(self, expected):
        resource = (self.build / 'probe_armistice.rc').read_text(encoding='utf-8')
        self.assertTrue(resource.startswith('#pragma code_page(65001)\n'))
        self.assertIn('1 ICON "probe_resolved.ico"', resource)
        self.assertNotIn(self.source.as_posix(), resource)
        self.assertNotIn('\u03c0', resource)
        self.assertEqual((self.build / 'probe_resolved.ico').read_bytes(), expected)
        self.assertEqual((self.build / 'include_directory.txt').read_text(encoding='utf-8'),
                         self.build.as_posix())

    def test_named_icon_in_unicode_and_spaced_source(self):
        payload = b'owned configure-only icon fixture\x00\xff'
        named = self.icons / 'probe.ico'
        named.write_bytes(payload)
        before = hashlib.sha256(payload).hexdigest()
        result = self.configure()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assert_generated(payload)
        self.assertEqual(hashlib.sha256(named.read_bytes()).hexdigest(), before)

    def test_fallback_uses_same_build_local_name(self):
        payload = b'owned fallback icon fixture'
        (self.icons / 'argentum.ico').write_bytes(payload)
        result = self.configure()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assert_generated(payload)

    def test_missing_icons_fail_without_inventing_asset(self):
        result = self.configure()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b'no icon for', result.stdout + result.stderr)
        self.assertFalse((self.build / 'probe_resolved.ico').exists())


if __name__ == '__main__':
    unittest.main()
