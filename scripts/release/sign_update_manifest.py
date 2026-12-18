#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Signs update.json with Khoj's Ed25519 update key, or verifies a signature.

Signing reads the 32-byte Ed25519 seed (base64) from the environment variable
KHOJ_UPDATE_SIGNING_KEY and writes <manifest>.sig: the base64 signature of
the exact bytes of the manifest, on one line.

    KHOJ_UPDATE_SIGNING_KEY=... python3 scripts/release/sign_update_manifest.py release/update.json
    python3 scripts/release/sign_update_manifest.py release/update.json --verify --public-key <base64>

See docs/update-protocol.md and docs/releasing.md.
"""

import argparse
import base64
import binascii
import os
import re
import sys
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey

sys.path.insert(0, str(Path(__file__).resolve().parent))
from make_update_manifest import ManifestError, parse_manifest_bytes  # noqa: E402

ENV_KEY = 'KHOJ_UPDATE_SIGNING_KEY'


class SignError(ValueError):
    pass


def b64decode_exact(text, length, what):
    text = text.strip()
    try:
        raw = base64.b64decode(text, validate=True)
    except (binascii.Error, ValueError) as err:
        raise SignError(f'{what} is not valid base64') from err
    if len(raw) != length:
        raise SignError(f'{what} must be {length} bytes, got {len(raw)}')
    return raw


def load_private_key(seed_b64):
    return Ed25519PrivateKey.from_private_bytes(b64decode_exact(seed_b64, 32, ENV_KEY))


def public_key_b64(private_key):
    raw = private_key.public_key().public_bytes(serialization.Encoding.Raw,
                                                serialization.PublicFormat.Raw)
    return base64.b64encode(raw).decode('ascii')


def sign(data, private_key):
    """Returns the signature file contents for manifest bytes `data`."""
    return base64.b64encode(private_key.sign(data)).decode('ascii') + '\n'


def verify(data, signature_text, public_key_text):
    """Raises SignError unless `signature_text` is a valid signature of `data`."""
    public_key = Ed25519PublicKey.from_public_bytes(b64decode_exact(public_key_text, 32, 'public key'))
    lines = signature_text.splitlines()
    if len(lines) != 1:
        raise SignError('signature file must hold exactly one line')
    signature = b64decode_exact(lines[0], 64, 'signature')
    try:
        public_key.verify(signature, data)
    except InvalidSignature as err:
        raise SignError('signature does not verify') from err


def header_has_key(header_text, public_key_text):
    """True if the C++ header holds the 32 key bytes as consecutive 0x.. literals."""
    key = b64decode_exact(public_key_text, 32, 'public key')
    values = bytes(int(h, 16) for h in re.findall(r'0[xX]([0-9a-fA-F]{2})\b', header_text))
    return key in values


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('manifest', type=Path, help='update.json')
    parser.add_argument('--signature', type=Path, help='Signature file (default: <manifest>.sig)')
    parser.add_argument('--verify', action='store_true', help='Verify instead of signing')
    parser.add_argument('--public-key', help='Base64 Ed25519 public key (with --verify)')
    parser.add_argument('--expect-header', type=Path,
                        help='When signing, fail unless this C++ header holds the matching public key')
    args = parser.parse_args()
    sig_path = args.signature or args.manifest.with_name(args.manifest.name + '.sig')
    data = args.manifest.read_bytes()
    try:
        parse_manifest_bytes(data)
        if args.verify:
            if not args.public_key:
                parser.error('--verify needs --public-key')
            verify(data, sig_path.read_text(encoding='ascii'), args.public_key)
            print(f'OK: {sig_path} is a valid signature of {args.manifest}')
            return
        seed = os.environ.get(ENV_KEY, '')
        if not seed.strip():
            sys.exit(f'error: {ENV_KEY} is not set')
        private_key = load_private_key(seed)
        signature = sign(data, private_key)
        verify(data, signature, public_key_b64(private_key))
        if args.expect_header and not header_has_key(args.expect_header.read_text(encoding='utf-8'),
                                                     public_key_b64(private_key)):
            raise SignError(f'{args.expect_header} does not hold the public key of {ENV_KEY}; '
                            'browsers would reject this signature')
    except (ManifestError, SignError) as err:
        sys.exit(f'error: {err}')
    with open(sig_path, 'w', encoding='ascii', newline='\n') as handle:
        handle.write(signature)
    print(f'wrote {sig_path}')
    print(f'public key: {public_key_b64(private_key)}')


if __name__ == '__main__':
    main()
