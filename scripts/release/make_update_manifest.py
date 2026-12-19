#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Writes update.json for a Khoj release, as described in docs/update-protocol.md.

The artifact directory must hold the installers and a SHA256SUMS.txt that
lists them (`<sha256>  <file name>` per line):

    khoj-<version>-windows-x64-setup.exe
    khoj-<version>-macos-arm64.dmg

Each file's size and SHA-256 are measured and checked against SHA256SUMS.txt.

    python3 scripts/release/make_update_manifest.py --version 0.2.0 \\
        --chromium 159.0.8154.113 --tag v0.2.0 --artifacts release/ \\
        --output release/update.json
"""

import argparse
import datetime
import hashlib
import json
import re
import sys
from pathlib import Path

REPO_URL = 'https://github.com/roshanasingh4/khoj-browser'
DOWNLOAD_PREFIX = f'{REPO_URL}/releases/download/'
MAX_BYTES = 16 * 1024
SCHEMA = 1

# Platform key in update.json -> installer file name pattern, in the order the
# keys appear in update.json. Browsers look up only their own key, so adding a
# platform does not affect older browsers.
PLATFORMS = {
    'windows-x64': 'khoj-{version}-windows-x64-setup.exe',
    'macos-arm64': 'khoj-{version}-macos-arm64.dmg',
    'android-arm64': 'khoj-{version}-android-arm64.apk',
    'linux-x64': 'khoj-{version}-linux-x64.deb',
    'android-arm': 'khoj-{version}-android-arm.apk',
}
# Every release must include these; the others are added when they were built.
REQUIRED_PLATFORMS = ('windows-x64', 'macos-arm64')

VERSION_RE = re.compile(r'(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)')
CHROMIUM_RE = re.compile(r'\d+\.\d+\.\d+\.\d+')
SHA256_RE = re.compile(r'[0-9a-f]{64}')
DATE_RE = re.compile(r'\d{4}-\d{2}-\d{2}')


class ManifestError(ValueError):
    pass


def _require(condition, message):
    if not condition:
        raise ManifestError(message)


def validate_manifest(manifest):
    """Raises ManifestError unless `manifest` (a dict) follows the protocol."""
    _require(isinstance(manifest, dict), 'manifest must be a JSON object')
    expected = ['schema', 'version', 'chromium', 'released', 'notes_url', 'critical', 'downloads']
    _require(list(manifest) == expected,
             f'manifest keys must be exactly {expected} in that order, got {list(manifest)}')
    _require(manifest['schema'] == SCHEMA and type(manifest['schema']) is int,
             f'schema must be {SCHEMA}')
    version = manifest['version']
    _require(isinstance(version, str) and VERSION_RE.fullmatch(version),
             f'version must be MAJOR.MINOR.PATCH, got {version!r}')
    _require(isinstance(manifest['chromium'], str) and CHROMIUM_RE.fullmatch(manifest['chromium']),
             f'chromium must be a 4-part version, got {manifest["chromium"]!r}')
    released = manifest['released']
    _require(isinstance(released, str) and DATE_RE.fullmatch(released),
             f'released must be YYYY-MM-DD, got {released!r}')
    try:
        datetime.date.fromisoformat(released)
    except ValueError as err:
        raise ManifestError(f'released is not a valid date: {released!r}') from err
    _require(manifest['notes_url'] == f'{REPO_URL}/releases/tag/v{version}',
             f'notes_url must be {REPO_URL}/releases/tag/v{version}')
    _require(type(manifest['critical']) is bool, 'critical must be true or false')

    downloads = manifest['downloads']
    _require(isinstance(downloads, dict), 'downloads must be an object')
    expected = [key for key in PLATFORMS if key in downloads]
    _require(list(downloads) == expected and len(expected) == len(downloads),
             f'downloads keys must come from {list(PLATFORMS)}, in that order')
    for key in REQUIRED_PLATFORMS:
        _require(key in downloads, f'downloads must include {key}')
    for key in expected:
        pattern = PLATFORMS[key]
        entry = downloads[key]
        _require(isinstance(entry, dict) and list(entry) == ['url', 'sha256', 'size'],
                 f'downloads.{key} must have exactly url, sha256, size')
        url = f'{DOWNLOAD_PREFIX}v{version}/{pattern.format(version=version)}'
        _require(entry['url'] == url, f'downloads.{key}.url must be {url}, got {entry["url"]!r}')
        _require(entry['url'].startswith(DOWNLOAD_PREFIX), f'downloads.{key}.url has a bad prefix')
        _require(isinstance(entry['sha256'], str) and SHA256_RE.fullmatch(entry['sha256']),
                 f'downloads.{key}.sha256 must be 64 lowercase hex characters')
        size = entry['size']
        _require(type(size) is int and 0 < size < 2**53, f'downloads.{key}.size must be a positive integer')


def serialize(manifest):
    """Returns the exact bytes that are published (and signed)."""
    data = (json.dumps(manifest, indent=2, ensure_ascii=True) + '\n').encode('ascii')
    if len(data) > MAX_BYTES:
        raise ManifestError(f'update.json is {len(data)} bytes; the limit is {MAX_BYTES}')
    return data


def parse_manifest_bytes(data):
    """Parses and validates published bytes; they must be exactly as serialize() writes them."""
    if len(data) > MAX_BYTES:
        raise ManifestError(f'update.json is {len(data)} bytes; the limit is {MAX_BYTES}')
    try:
        manifest = json.loads(data.decode('ascii'))
    except (UnicodeDecodeError, json.JSONDecodeError) as err:
        raise ManifestError(f'update.json is not valid ASCII JSON: {err}') from err
    validate_manifest(manifest)
    if serialize(manifest) != data:
        raise ManifestError('update.json is not in canonical form')
    return manifest


def read_sums(path):
    sums = {}
    for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        if not line.strip():
            continue
        match = re.fullmatch(r'([0-9a-f]{64}) [ *](\S+)', line)
        if not match:
            raise ManifestError(f'{path}:{number}: malformed line {line!r}')
        digest, name = match.groups()
        if name in sums and sums[name] != digest:
            raise ManifestError(f'{path}: conflicting checksums for {name}')
        sums[name] = digest
    return sums


def file_sha256(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as handle:
        for block in iter(lambda: handle.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def build_manifest(version, chromium, tag, artifacts, released=None, critical=False):
    if not VERSION_RE.fullmatch(version or ''):
        raise ManifestError(f'version must be MAJOR.MINOR.PATCH, got {version!r}')
    if tag != f'v{version}':
        raise ManifestError(f'tag must be v{version}, got {tag!r}')
    artifacts = Path(artifacts)
    sums_path = artifacts / 'SHA256SUMS.txt'
    if not sums_path.is_file():
        raise ManifestError(f'{sums_path} not found')
    sums = read_sums(sums_path)
    downloads = {}
    for key, pattern in PLATFORMS.items():
        name = pattern.format(version=version)
        path = artifacts / name
        if not path.is_file():
            if key in REQUIRED_PLATFORMS:
                raise ManifestError(f'{path} not found')
            continue
        digest = file_sha256(path)
        if sums.get(name) != digest:
            raise ManifestError(f'{name}: SHA-256 {digest} does not match SHA256SUMS.txt ({sums.get(name)})')
        downloads[key] = {
            'url': f'{DOWNLOAD_PREFIX}{tag}/{name}',
            'sha256': digest,
            'size': path.stat().st_size,
        }
    manifest = {
        'schema': SCHEMA,
        'version': version,
        'chromium': chromium,
        'released': released or datetime.datetime.now(datetime.timezone.utc).date().isoformat(),
        'notes_url': f'{REPO_URL}/releases/tag/{tag}',
        'critical': critical,
        'downloads': downloads,
    }
    validate_manifest(manifest)
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--version', required=True, help="Khoj's version (khoj_version.txt)")
    parser.add_argument('--chromium', required=True, help='Chromium version (chromium_version.txt)')
    parser.add_argument('--tag', required=True, help='Release tag, v<version>')
    parser.add_argument('--artifacts', required=True, type=Path,
                        help='Directory with the installers and SHA256SUMS.txt')
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--released', help='Release date YYYY-MM-DD (default: today, UTC)')
    parser.add_argument('--critical', action='store_true', help='Mark the update as critical')
    args = parser.parse_args()
    try:
        manifest = build_manifest(args.version, args.chromium, args.tag, args.artifacts,
                                  released=args.released, critical=args.critical)
        data = serialize(manifest)
        parse_manifest_bytes(data)
    except ManifestError as err:
        sys.exit(f'error: {err}')
    args.output.write_bytes(data)
    print(f'wrote {args.output} ({len(data)} bytes)')


if __name__ == '__main__':
    main()
