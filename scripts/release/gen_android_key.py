#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Creates Khoj's Android signing key and stores it as repository secrets.

Android only installs an update if it is signed with the same key as the
installed app, so this key must be kept for as long as Khoj exists. Run it
once, on a trusted machine, with `gh` signed in to an account that can set
the repository's secrets:

    python3 scripts/release/gen_android_key.py ~/khoj-android-key-backup

It does three things:
  1. Creates an RSA-4096 key and a self-signed certificate valid for 30
     years, in a password-protected PKCS#12 keystore (alias "khoj").
  2. Writes a backup to the given directory (mode 0700): the keystore and
     its password. Move the backup to safe offline storage, such as a
     password manager plus an encrypted USB drive. GitHub secrets cannot be
     read back, so this backup is the only copy you can recover.
  3. Sets KHOJ_ANDROID_KEYSTORE (base64) and KHOJ_ANDROID_KEYSTORE_PASSWORD
     with `gh secret set`, passing the values on stdin, never on the
     command line.

It refuses to run if the secrets already exist, because a new key would
stop every installed copy from updating. The password is never printed.
The certificate fingerprint it prints is public: add it to docs/releasing.md
and scripts/release/android_signing.py. See docs/releasing.md.
"""

import argparse
import base64
import datetime
import os
import secrets
import subprocess
import sys
from pathlib import Path

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.hazmat.primitives.serialization import pkcs12
from cryptography.x509.oid import NameOID

REPO = 'roshanasingh4/khoj-browser'
ALIAS = 'khoj'
SECRET_KEYSTORE = 'KHOJ_ANDROID_KEYSTORE'
SECRET_PASSWORD = 'KHOJ_ANDROID_KEYSTORE_PASSWORD'
VALID_YEARS = 30


def make_keystore(password):
    """Returns (PKCS#12 bytes, SHA-256 fingerprint of the certificate)."""
    key = rsa.generate_private_key(public_exponent=65537, key_size=4096)
    name = x509.Name([
        x509.NameAttribute(NameOID.COMMON_NAME, 'Khoj'),
        x509.NameAttribute(NameOID.ORGANIZATION_NAME, 'The Khoj Authors'),
    ])
    now = datetime.datetime.now(datetime.timezone.utc)
    cert = (x509.CertificateBuilder()
            .subject_name(name)
            .issuer_name(name)
            .public_key(key.public_key())
            .serial_number(x509.random_serial_number())
            .not_valid_before(now - datetime.timedelta(days=1))
            .not_valid_after(now + datetime.timedelta(days=365 * VALID_YEARS))
            .add_extension(x509.BasicConstraints(ca=False, path_length=None), critical=True)
            .sign(key, hashes.SHA256()))
    # AES-256 and SHA-256 rather than the legacy RC2/3DES defaults; Java 11 and
    # later (and so apksigner) read these keystores.
    encryption = (serialization.PrivateFormat.PKCS12.encryption_builder()
                  .kdf_rounds(600000)
                  .key_cert_algorithm(pkcs12.PBES.PBESv2SHA256AndAES256CBC)
                  .hmac_hash(hashes.SHA256())
                  .build(password.encode('ascii')))
    data = pkcs12.serialize_key_and_certificates(ALIAS.encode('ascii'), key, cert, None, encryption)
    return data, cert.fingerprint(hashes.SHA256()).hex()


def existing_secrets():
    out = subprocess.run(['gh', 'secret', 'list', '--repo', REPO, '--json', 'name', '--jq', '.[].name'],
                         check=True, capture_output=True, text=True).stdout
    return set(out.split())


def write_private(path, data):
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, 'wb') as handle:
        handle.write(data)


def set_secret(name, value):
    subprocess.run(['gh', 'secret', 'set', name, '--repo', REPO], input=value.encode('ascii'), check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('backup_dir', type=Path, help='New directory for the offline backup')
    args = parser.parse_args()

    taken = existing_secrets() & {SECRET_KEYSTORE, SECRET_PASSWORD}
    if taken:
        sys.exit(f'error: {", ".join(sorted(taken))} already set on {REPO}. Khoj already has an '
                 'Android key; replacing it would stop installed copies from updating. Not changed.')
    try:
        args.backup_dir.mkdir(mode=0o700, parents=True)
    except FileExistsError:
        sys.exit(f'error: {args.backup_dir} already exists; choose a new directory')

    password = secrets.token_urlsafe(32)
    keystore, fingerprint = make_keystore(password)
    write_private(args.backup_dir / 'khoj-android.p12', keystore)
    write_private(args.backup_dir / 'password.txt', (password + '\n').encode('ascii'))
    write_private(args.backup_dir / 'README.txt', (
        'Khoj Android signing key. Keep this folder secret and keep it forever.\n'
        f'Keystore: khoj-android.p12 (PKCS#12, alias "{ALIAS}"); password in password.txt.\n'
        f'Certificate SHA-256: {fingerprint}\n'
        f'GitHub secrets: {SECRET_KEYSTORE} (base64 of the keystore), {SECRET_PASSWORD}.\n'
        'If the secrets are lost, set them again from this folder. If this folder and the\n'
        'secrets are both lost, installed copies of Khoj can never be updated.\n').encode('ascii'))

    set_secret(SECRET_KEYSTORE, base64.b64encode(keystore).decode('ascii'))
    set_secret(SECRET_PASSWORD, password)

    print(f'\nSet {SECRET_KEYSTORE} and {SECRET_PASSWORD} on {REPO}.')
    print(f'Backup written to {args.backup_dir} (keystore, password, README).')
    print('Move that folder to safe offline storage now; it is the only copy you can read back.\n')
    print('Certificate SHA-256 fingerprint (public, safe to share):')
    print(f'  {fingerprint}')


if __name__ == '__main__':
    main()
