#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for scripts/release/ (no network).

    python3 -m unittest discover scripts/release
"""

import base64
import copy
import hashlib
import json
import os
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey  # noqa: E402

import make_update_manifest as mum  # noqa: E402
import sign_update_manifest as sum_  # noqa: E402

VERSION = '0.2.0'
CHROMIUM = '159.0.8154.113'


def seed_b64(private_key):
    from cryptography.hazmat.primitives import serialization
    raw = private_key.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw,
                                    serialization.NoEncryption())
    return base64.b64encode(raw).decode('ascii')


class Fixture(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        lines = []
        for key, pattern in mum.PLATFORMS.items():
            name = pattern.format(version=VERSION)
            content = f'fake installer for {key}\n'.encode() * 100
            (self.dir / name).write_bytes(content)
            lines.append(f'{hashlib.sha256(content).hexdigest()}  {name}\n')
        (self.dir / 'SHA256SUMS.txt').write_text(''.join(lines))

    def tearDown(self):
        self.tmp.cleanup()

    def manifest(self, **kwargs):
        return mum.build_manifest(VERSION, CHROMIUM, f'v{VERSION}', self.dir,
                                  released='2026-12-20', **kwargs)


class ManifestTest(Fixture):
    def test_builds_protocol_manifest(self):
        manifest = self.manifest()
        self.assertEqual(list(manifest), ['schema', 'version', 'chromium', 'released',
                                          'notes_url', 'critical', 'downloads'])
        self.assertEqual(manifest['schema'], 1)
        self.assertFalse(manifest['critical'])
        self.assertEqual(manifest['notes_url'],
                         'https://github.com/roshanasingh4/khoj-browser/releases/tag/v0.2.0')
        win = manifest['downloads']['windows-x64']
        self.assertEqual(win['url'], 'https://github.com/roshanasingh4/khoj-browser/releases/'
                                     'download/v0.2.0/khoj-0.2.0-windows-x64-setup.exe')
        self.assertEqual(win['size'], (self.dir / 'khoj-0.2.0-windows-x64-setup.exe').stat().st_size)
        mac = manifest['downloads']['macos-arm64']
        self.assertTrue(mac['url'].endswith('/v0.2.0/khoj-0.2.0-macos-arm64.dmg'))

    def test_serialization_is_deterministic_and_round_trips(self):
        data = mum.serialize(self.manifest())
        self.assertEqual(data, mum.serialize(self.manifest()))
        self.assertLessEqual(len(data), mum.MAX_BYTES)
        self.assertEqual(mum.parse_manifest_bytes(data), json.loads(data))

    def test_rejects_non_canonical_bytes(self):
        data = mum.serialize(self.manifest())
        compact = json.dumps(json.loads(data)).encode()
        with self.assertRaises(mum.ManifestError):
            mum.parse_manifest_bytes(compact)

    def test_checksum_mismatch_rejected(self):
        (self.dir / 'khoj-0.2.0-macos-arm64.dmg').write_bytes(b'tampered')
        with self.assertRaisesRegex(mum.ManifestError, 'does not match'):
            self.manifest()

    def test_missing_artifact_rejected(self):
        (self.dir / 'khoj-0.2.0-windows-x64-setup.exe').unlink()
        with self.assertRaisesRegex(mum.ManifestError, 'not found'):
            self.manifest()

    def test_bad_version_and_tag_rejected(self):
        for version, tag in [('0.2', 'v0.2'), ('0.2.0-beta', 'v0.2.0-beta'), ('01.2.0', 'v01.2.0'),
                             ('0.2.0', '0.2.0'), ('0.2.0', 'v0.3.0')]:
            with self.subTest(version=version, tag=tag), self.assertRaises(mum.ManifestError):
                mum.build_manifest(version, CHROMIUM, tag, self.dir)

    def test_bad_url_rejected(self):
        good = self.manifest()
        bad_urls = [
            'https://evil.example/khoj-0.2.0-windows-x64-setup.exe',
            'http://github.com/roshanasingh4/khoj-browser/releases/download/v0.2.0/khoj-0.2.0-windows-x64-setup.exe',
            'https://github.com/someone-else/khoj-browser/releases/download/v0.2.0/khoj-0.2.0-windows-x64-setup.exe',
            'https://github.com/roshanasingh4/khoj-browser/releases/download/v0.1.0/khoj-0.2.0-windows-x64-setup.exe',
        ]
        for url in bad_urls:
            manifest = copy.deepcopy(good)
            manifest['downloads']['windows-x64']['url'] = url
            with self.subTest(url=url), self.assertRaises(mum.ManifestError):
                mum.validate_manifest(manifest)

    def test_bad_fields_rejected(self):
        good = self.manifest()
        mutations = [
            lambda m: m.update(schema=2),
            lambda m: m.update(critical='no'),
            lambda m: m.update(released='2026-13-40'),
            lambda m: m.update(chromium='159'),
            lambda m: m['downloads']['macos-arm64'].update(sha256='A' * 64),
            lambda m: m['downloads']['macos-arm64'].update(size=0),
            lambda m: m['downloads']['macos-arm64'].update(size=True),
            lambda m: m['downloads'].pop('macos-arm64'),
            lambda m: m.update(extra=1),
        ]
        for index, mutate in enumerate(mutations):
            manifest = copy.deepcopy(good)
            mutate(manifest)
            with self.subTest(index=index), self.assertRaises(mum.ManifestError):
                mum.validate_manifest(manifest)

    def test_size_limit(self):
        manifest = self.manifest()
        manifest['chromium'] = CHROMIUM + ' ' * mum.MAX_BYTES
        with self.assertRaises(mum.ManifestError):
            mum.serialize(manifest)

    def test_malformed_sums_rejected(self):
        (self.dir / 'SHA256SUMS.txt').write_text('not a checksum line\n')
        with self.assertRaisesRegex(mum.ManifestError, 'malformed'):
            self.manifest()


class SignTest(Fixture):
    def setUp(self):
        super().setUp()
        self.key = Ed25519PrivateKey.generate()
        self.public = sum_.public_key_b64(self.key)
        self.data = mum.serialize(self.manifest())

    def test_round_trip(self):
        signature = sum_.sign(self.data, self.key)
        self.assertTrue(signature.endswith('\n'))
        self.assertEqual(len(signature.splitlines()), 1)
        self.assertEqual(len(base64.b64decode(signature.strip(), validate=True)), 64)
        sum_.verify(self.data, signature, self.public)

    def test_seed_loading(self):
        loaded = sum_.load_private_key(seed_b64(self.key) + '\n')
        self.assertEqual(sum_.public_key_b64(loaded), self.public)
        for bad in ['', 'not base64!', base64.b64encode(b'short').decode()]:
            with self.subTest(bad=bad), self.assertRaises(sum_.SignError):
                sum_.load_private_key(bad)

    def test_tampered_manifest_fails(self):
        signature = sum_.sign(self.data, self.key)
        tampered = self.data.replace(b'"critical": false', b'"critical": true')
        self.assertNotEqual(tampered, self.data)
        with self.assertRaises(sum_.SignError):
            sum_.verify(tampered, signature, self.public)
        with self.assertRaises(sum_.SignError):
            sum_.verify(self.data + b' ', signature, self.public)

    def test_wrong_key_fails(self):
        signature = sum_.sign(self.data, self.key)
        other = sum_.public_key_b64(Ed25519PrivateKey.generate())
        with self.assertRaises(sum_.SignError):
            sum_.verify(self.data, signature, other)

    def test_header_check(self):
        raw = base64.b64decode(self.public)
        header = 'inline constexpr uint8_t kKey[32] = {' + ', '.join(f'0x{b:02x}' for b in raw) + '};'
        self.assertTrue(sum_.header_has_key(header, self.public))
        self.assertFalse(sum_.header_has_key(header, sum_.public_key_b64(Ed25519PrivateKey.generate())))

    def test_cli_sign_and_verify(self):
        path = self.dir / 'update.json'
        path.write_bytes(self.data)
        env = dict(os.environ, KHOJ_UPDATE_SIGNING_KEY=seed_b64(self.key))
        script = str(HERE / 'sign_update_manifest.py')
        subprocess.run([sys.executable, script, str(path)], env=env, check=True,
                       capture_output=True)
        self.assertTrue((self.dir / 'update.json.sig').is_file())
        ok = subprocess.run([sys.executable, script, str(path), '--verify', '--public-key', self.public],
                            capture_output=True)
        self.assertEqual(ok.returncode, 0, ok.stderr)
        path.write_bytes(self.data.replace(b'"schema": 1', b'"schema": 1 '))
        bad = subprocess.run([sys.executable, script, str(path), '--verify', '--public-key', self.public],
                             capture_output=True)
        self.assertNotEqual(bad.returncode, 0)

    def test_cli_missing_key_fails(self):
        path = self.dir / 'update.json'
        path.write_bytes(self.data)
        env = {k: v for k, v in os.environ.items() if k != 'KHOJ_UPDATE_SIGNING_KEY'}
        result = subprocess.run([sys.executable, str(HERE / 'sign_update_manifest.py'), str(path)],
                                env=env, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('KHOJ_UPDATE_SIGNING_KEY is not set', result.stderr)


class AssembleTest(unittest.TestCase):
    COMMIT = 'a' * 40

    def make_build(self, root, platform, commit=None, version=VERSION):
        name = mum.PLATFORMS[platform].format(version=version)
        directory = root / platform
        directory.mkdir(parents=True)
        content = platform.encode() * 50
        digest = hashlib.sha256(content).hexdigest()
        (directory / name).write_bytes(content)
        (directory / 'SHA256SUMS.txt').write_text(f'{digest}  {name}\n')
        info = {'khoj_version': version, 'chromium_version': CHROMIUM, 'platform': platform,
                'git_commit': commit or self.COMMIT,
                'artifact': {'name': name, 'size': len(content), 'sha256': digest}}
        (directory / 'build-info.json').write_text(json.dumps(info))

    def assemble(self, root):
        return subprocess.run([sys.executable, str(HERE / 'assemble_release.py'), '--input', str(root / 'in'),
                               '--output', str(root / 'out'), '--version', VERSION, '--commit', self.COMMIT],
                              capture_output=True, text=True)

    def test_assembles_release(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for platform in mum.PLATFORMS:
                self.make_build(root / 'in', platform)
            result = self.assemble(root)
            self.assertEqual(result.returncode, 0, result.stderr)
            out = root / 'out'
            mum.parse_manifest_bytes((out / 'update.json').read_bytes())
            sums = mum.read_sums(out / 'SHA256SUMS.txt')
            self.assertIn('khoj-0.2.0-macos-arm64-build-info.json', sums)
            notes = (out / 'release-notes.md').read_text()
            self.assertIn(CHROMIUM, notes)
            self.assertNotIn('{{', notes)

    def test_rejects_wrong_commit_and_missing_platform(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            self.make_build(root / 'in', 'windows-x64', commit='b' * 40)
            self.make_build(root / 'in', 'macos-arm64')
            self.assertIn('built from', self.assemble(root).stderr)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            self.make_build(root / 'in', 'windows-x64')
            self.assertIn('needs every platform', self.assemble(root).stderr)


class KeyGenTest(unittest.TestCase):
    def test_generates_private_file_and_refuses_overwrite(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'key.b64'
            script = str(HERE / 'gen_update_key.py')
            result = subprocess.run([sys.executable, script, str(path)], capture_output=True, text=True,
                                    check=True)
            seed = path.read_text().strip()
            self.assertEqual(len(base64.b64decode(seed)), 32)
            self.assertNotIn(seed, result.stdout)
            self.assertIn('gh secret set KHOJ_UPDATE_SIGNING_KEY', result.stdout)
            public = sum_.public_key_b64(sum_.load_private_key(seed))
            self.assertIn(public, result.stdout)
            if os.name == 'posix':
                self.assertEqual(stat.S_IMODE(path.stat().st_mode), 0o600)
            again = subprocess.run([sys.executable, script, str(path)], capture_output=True, text=True)
            self.assertNotEqual(again.returncode, 0)
            self.assertEqual(path.read_text().strip(), seed)


if __name__ == '__main__':
    unittest.main()
