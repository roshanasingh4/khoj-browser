#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Generates a new Ed25519 key pair for signing Khoj's update manifest.

Writes the private 32-byte seed (base64) to PATH with mode 0600 and prints
the public key. The private key is never printed. Run it on a trusted
machine, store the seed as the repository secret, then delete the file.

    python3 scripts/release/gen_update_key.py ~/khoj-update-key.b64

See docs/releasing.md.
"""

import argparse
import base64
import os
import sys
from pathlib import Path

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

REPO = 'roshanasingh4/khoj-browser'


def cpp_array(raw):
    """One row for kUpdatePublicKeys in browser/khoj/khoj_update_key.h."""
    rows = []
    for i in range(0, len(raw), 8):
        rows.append('         ' + ', '.join(f'0x{b:02x}' for b in raw[i:i + 8]) + ',')
    rows[0] = '    {{' + rows[0].lstrip()
    rows[-1] = rows[-1].rstrip(',') + '}},'
    return '\n'.join(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('path', type=Path, help='File to write the private seed to (must not exist)')
    args = parser.parse_args()

    private_key = Ed25519PrivateKey.generate()
    seed = private_key.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw,
                                     serialization.NoEncryption())
    public = private_key.public_key().public_bytes(serialization.Encoding.Raw,
                                                   serialization.PublicFormat.Raw)
    try:
        # O_EXCL refuses to overwrite; the mode applies at creation.
        fd = os.open(args.path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    except FileExistsError:
        sys.exit(f'error: {args.path} already exists; refusing to overwrite it')
    with os.fdopen(fd, 'w', encoding='ascii') as handle:
        handle.write(base64.b64encode(seed).decode('ascii') + '\n')
    os.chmod(args.path, 0o600)

    print(f'Private seed written to {args.path} (mode 0600). Keep it secret.\n')
    print('Public key (base64):')
    print(f'  {base64.b64encode(public).decode("ascii")}\n')
    print('Public key (C++): add this row to kUpdatePublicKeys in browser/khoj/khoj_update_key.h')
    print('and raise the array size by one:')
    print(cpp_array(public) + '\n')
    print('Store the private seed as the repository secret, then delete the file:')
    print(f'  gh secret set KHOJ_UPDATE_SIGNING_KEY --repo {REPO} < {args.path}')
    print(f'  shred -u {args.path}   # macOS: rm -P {args.path}')


if __name__ == '__main__':
    main()
