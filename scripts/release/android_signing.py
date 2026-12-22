#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Signs a built Khoj APK with Khoj's Android release key.

The build signs the APK with Chromium's public test key, which anyone can
use. Before release, this script replaces that signature with Khoj's own
key, checks that the new signer is exactly the certificate pinned in
android_cert_sha256.txt, and updates the artifact's build-info.json and
SHA256SUMS.txt so assemble_release.py can check it as usual.

    python3 scripts/release/android_signing.py DIR

DIR is the downloaded khoj-android-<run> artifact. The keystore comes from
the environment: KHOJ_ANDROID_KEYSTORE (base64 PKCS#12, alias "khoj") and
KHOJ_ANDROID_KEYSTORE_PASSWORD, which apksigner reads from the environment
itself so it never appears on a command line. apksigner is found through
APKSIGNER or the newest $ANDROID_HOME/build-tools. Used by release.yml; see
docs/releasing.md.
"""

import argparse
import base64
import binascii
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
PIN_FILE = HERE / 'android_cert_sha256.txt'
ALIAS = 'khoj'
# 64-bit and 32-bit builds of the same app, signed with the same key.
PLATFORMS = ('android-arm64', 'android-arm')


def fail(message):
    sys.exit(f'error: {message}')


def sha256(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as handle:
        for block in iter(lambda: handle.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def pinned_fingerprint():
    """The release certificate's SHA-256, from android_cert_sha256.txt."""
    lines = [line.strip().lower() for line in PIN_FILE.read_text(encoding='ascii').splitlines()]
    pins = [line for line in lines if line and not line.startswith('#')]
    if not pins:
        fail(f'{PIN_FILE.name} has no fingerprint yet. Create the key with gen_android_key.py '
             'and add the fingerprint it prints (see docs/releasing.md).')
    if len(pins) != 1 or not re.fullmatch(r'[0-9a-f]{64}', pins[0]):
        fail(f'{PIN_FILE.name} must hold exactly one SHA-256 fingerprint (64 hex characters)')
    return pins[0]


def find_apksigner():
    if os.environ.get('APKSIGNER'):
        return os.environ['APKSIGNER']
    home = os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT')
    if not home:
        fail('set APKSIGNER or ANDROID_HOME so apksigner can be found')

    def version_key(path):
        return [int(part) if part.isdigit() else -1 for part in re.split(r'[.-]', path.parent.name)]

    tools = sorted(Path(home, 'build-tools').glob('*/apksigner'), key=version_key)
    if not tools:
        fail(f'no apksigner under {home}/build-tools')
    return str(tools[-1])


def signer_fingerprints(apksigner, apk):
    """Every certificate that signed the APK, each listed once.

    Older apksigner versions print "Signer #1 certificate SHA-256 digest";
    newer ones name the signature scheme instead and repeat the line for each
    scheme. Any line with a certificate digest counts, so an unexpected signer
    is never missed.
    """
    out = subprocess.run([apksigner, 'verify', '--verbose', '--print-certs', str(apk)],
                         check=True, capture_output=True, text=True).stdout
    print(out)
    found = re.findall(r'certificate SHA-256 digest: *([0-9a-fA-F]{64})', out)
    return sorted({digest.lower() for digest in found})


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('dir', type=Path, help='Downloaded Android build artifact')
    args = parser.parse_args()

    pin = pinned_fingerprint()
    keystore_b64 = os.environ.get('KHOJ_ANDROID_KEYSTORE', '')
    if not keystore_b64 or not os.environ.get('KHOJ_ANDROID_KEYSTORE_PASSWORD'):
        fail('KHOJ_ANDROID_KEYSTORE and KHOJ_ANDROID_KEYSTORE_PASSWORD must be set; an Android '
             'build is never released with the test key')
    try:
        keystore = base64.b64decode(keystore_b64, validate=True)
    except binascii.Error:
        fail('KHOJ_ANDROID_KEYSTORE is not valid base64')

    info_path = args.dir / 'build-info.json'
    info = json.loads(info_path.read_text(encoding='utf-8'))
    if info.get('platform') not in PLATFORMS:
        fail(f'{info_path} is for {info.get("platform")!r}, not one of {PLATFORMS}')
    artifact = info.get('artifact') or {}
    apk = args.dir / artifact.get('name', '')
    if not apk.is_file() or apk.suffix != '.apk':
        fail(f'{apk} not found')
    if sha256(apk) != artifact.get('sha256'):
        fail(f'{apk.name} does not match build-info.json; refusing to sign it')
    if 'signer_sha256' in info:
        fail(f'{apk.name} is already signed for release')

    apksigner = find_apksigner()
    signed = apk.with_name(apk.stem + '.signed.apk')
    with tempfile.TemporaryDirectory() as tmp:
        ks_path = Path(tmp) / 'khoj.p12'
        fd = os.open(ks_path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, 'wb') as handle:
            handle.write(keystore)
        # apksigner drops the test-key signature and signs with v2 and v3 (and
        # v1 for old Android). No v4 .idsig file: that is only for streaming
        # installs from a computer.
        subprocess.run([apksigner, 'sign', '--ks', str(ks_path), '--ks-type', 'PKCS12',
                        '--ks-key-alias', ALIAS, '--ks-pass', 'env:KHOJ_ANDROID_KEYSTORE_PASSWORD',
                        '--key-pass', 'env:KHOJ_ANDROID_KEYSTORE_PASSWORD',
                        '--v4-signing-enabled', 'false', '--out', str(signed), str(apk)],
                       check=True)

    signers = signer_fingerprints(apksigner, signed)
    if signers != [pin]:
        signed.unlink()
        fail(f'signed APK has signers {signers}, expected only the pinned certificate {pin}')

    unsigned_digest = artifact['sha256']
    signed.replace(apk)
    digest = sha256(apk)
    info['artifact'] = {'name': apk.name, 'size': apk.stat().st_size, 'sha256': digest}
    info['unsigned_sha256'] = unsigned_digest
    info['signer_sha256'] = pin
    with open(info_path, 'w', encoding='utf-8', newline='\n') as handle:
        json.dump(info, handle, indent=2)
        handle.write('\n')
    with open(args.dir / 'SHA256SUMS.txt', 'w', encoding='ascii', newline='\n') as handle:
        handle.write(f'{digest}  {apk.name}\n')
    print(f'signed {apk.name} with certificate {pin}')


if __name__ == '__main__':
    main()
