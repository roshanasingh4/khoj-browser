#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Checks a finished build's artifacts and assembles the release directory.

`--input` holds one sub-directory per platform artifact, as produced by
`khoj_build.py package` (installer, SHA256SUMS.txt, build-info.json). Every
installer is checked against its SHA256SUMS.txt and build-info.json, and
build-info must name the expected Khoj version and git commit.

The output directory receives:
  khoj-<v>-windows-x64-setup.exe, khoj-<v>-macos-arm64.dmg and, when built,
  khoj-<v>-android-arm64.apk and khoj-<v>-android-arm.apk (signed by
  android_signing.py first) and khoj-<v>-linux-x64.deb
  a second copy of each installer without the version in its name, such as
  khoj-windows-x64-setup.exe, so releases/latest/download/<name> always gives
  the newest version (the website links to these)
  khoj-<v>-<platform>-build-info.json
  khoj-<v>-network-audit.md  (when given: the Linux build's network audit,
                     scripts/network_audit.mjs; required when Linux is in
                     the release)
  SHA256SUMS.txt     (installers, build-info files and the network audit)
  update.json        (unsigned; sign with sign_update_manifest.py)
  release-notes.md   (from release_notes.md; not uploaded as an asset)

Used by .github/workflows/release.yml; see docs/releasing.md.
"""

import argparse
import json
import re
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import make_update_manifest as mum  # noqa: E402


def fail(message):
    sys.exit(f'error: {message}')


def check_platform_dir(directory, version, commits):
    sums_path = directory / 'SHA256SUMS.txt'
    info_path = directory / 'build-info.json'
    for path in (sums_path, info_path):
        if not path.is_file():
            fail(f'{path} not found')
    try:
        sums = mum.read_sums(sums_path)
    except mum.ManifestError as err:
        fail(str(err))
    if not sums:
        fail(f'{sums_path} is empty')
    for name, digest in sums.items():
        path = directory / name
        if not path.is_file():
            fail(f'{path} is listed in SHA256SUMS.txt but missing')
        actual = mum.file_sha256(path)
        if actual != digest:
            fail(f'{path}: SHA-256 {actual} does not match SHA256SUMS.txt ({digest})')
        print(f'verified {name}')

    info = json.loads(info_path.read_text(encoding='utf-8'))
    platform = info.get('platform')
    if platform not in mum.PLATFORMS:
        fail(f'{info_path}: unknown platform {platform!r}')
    expected_name = mum.PLATFORMS[platform].format(version=version)
    if info.get('khoj_version') != version:
        fail(f'{info_path}: built as Khoj {info.get("khoj_version")!r}, releasing {version!r}')
    if info.get('git_commit') not in commits:
        fail(f'{info_path}: built from {info.get("git_commit")!r}, which is not one of the '
             f'build runs\' commits {sorted(commits)}')
    if info.get('safe_browsing') is not True:
        fail(f'{info_path}: Safe Browsing does not work in this {platform} build (no Safe Browsing '
             'API key, or not supported on the platform yet); Khoj is never released without it. '
             'See docs/adr/0015-safe-browsing-key.md.')
    artifact = info.get('artifact') or {}
    if artifact.get('name') != expected_name:
        fail(f'{info_path}: artifact is {artifact.get("name")!r}, expected {expected_name!r}')
    path = directory / expected_name
    if not path.is_file() or sums.get(expected_name) != artifact.get('sha256'):
        fail(f'{expected_name}: missing, or build-info.json and SHA256SUMS.txt disagree')
    if path.stat().st_size != artifact.get('size'):
        fail(f'{expected_name}: size differs from build-info.json')
    if not re.fullmatch(r'\d+\.\d+\.\d+\.\d+', str(info.get('chromium_version'))):
        fail(f'{info_path}: bad chromium_version')
    return platform, info, path


# How each platform is named in the release notes' downloads table.
PLATFORM_LABELS = {
    'windows-x64': 'Windows (x64)',
    'macos-arm64': 'macOS (Apple Silicon)',
    'linux-x64': 'Linux (x64, .deb for Ubuntu and Debian)',
    'android-arm64': 'Android (64-bit)',
    'android-arm': 'Android (32-bit, older budget phones)',
}


def stable_name(name, version):
    """The installer's file name without the version; the same in every release."""
    stable = name.replace(f'-{version}-', '-', 1)
    if stable == name:
        fail(f'{name} does not contain the version {version}')
    return stable


def downloads_table(installers):
    """Markdown rows, one per platform in the release: (platform, file name)."""
    return '\n'.join(f'| {PLATFORM_LABELS.get(platform, platform)} | `{name}` |'
                     for platform, name in installers)


def check_network_audit(path):
    """The Markdown report of scripts/network_audit.mjs; returns its text."""
    if not path.is_file():
        fail(f'{path} not found')
    text = path.read_text(encoding='utf-8')
    if not text.startswith('# Khoj network audit'):
        fail(f'{path} is not a network audit report (scripts/network_audit.mjs)')
    if 'Result: **passed**' not in text:
        fail(f'{path}: the network audit did not pass; Khoj is never released with '
             'unexpected hosts (docs/network-audit.md)')
    return text


def audit_notes(text, asset):
    """The release notes' network audit section: the report's host table."""
    if text is None:
        return ('This release has no Linux build, so it has no network audit. '
                'See docs/network-audit.md to run one yourself.')
    table = [line for line in text.split('## Details')[0].splitlines()
             if line.startswith('|')]
    return ('Every host a fresh copy of this release contacted (Linux build, new '
            f'profile, default settings) is listed in `{asset}`, with the reason '
            'for each. All of them are expected and explained in PRIVACY.md.\n\n' +
            '\n'.join(table))


def render_notes(template, values):
    text = template
    for key, value in values.items():
        text = text.replace('{{' + key + '}}', value)
    leftover = re.findall(r'\{\{\w+\}\}', text)
    if leftover:
        fail(f'release notes template has unknown placeholders: {leftover}')
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--input', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--version', required=True)
    parser.add_argument('--commit', required=True, help='Commit the release is tagged at')
    parser.add_argument('--build-commit', action='append', default=[],
                        help='Head commit of a build run (repeat for each run; default: --commit). '
                             'The workflow checks each one is an ancestor of --commit.')
    parser.add_argument('--critical', action='store_true')
    parser.add_argument('--network-audit', type=Path,
                        help="network-audit.md of the Linux build's run (required with Linux)")
    parser.add_argument('--notes-template', type=Path, default=HERE / 'release_notes.md')
    args = parser.parse_args()

    if not mum.VERSION_RE.fullmatch(args.version):
        fail(f'version must be MAJOR.MINOR.PATCH, got {args.version!r}')
    commits = set(args.build_commit) or {args.commit}
    for commit in commits | {args.commit}:
        if not re.fullmatch(r'[0-9a-f]{40}', commit):
            fail(f'commit must be a full SHA, got {commit!r}')
    if args.output.exists() and any(args.output.iterdir()):
        fail(f'{args.output} is not empty')
    args.output.mkdir(parents=True, exist_ok=True)

    found = {}
    for directory in sorted(p for p in args.input.iterdir() if p.is_dir()):
        platform, info, installer = check_platform_dir(directory, args.version, commits)
        if platform in found:
            fail(f'two artifacts for {platform}')
        found[platform] = (info, installer)
    missing = set(mum.REQUIRED_PLATFORMS) - set(found)
    if missing:
        fail(f'no build for {sorted(missing)}; a release needs {list(mum.REQUIRED_PLATFORMS)}')
    chromium = {info['chromium_version'] for info, _ in found.values()}
    if len(chromium) != 1:
        fail(f'platforms were built from different Chromium versions: {sorted(chromium)}')
    chromium = chromium.pop()
    audit_text = check_network_audit(args.network_audit) if args.network_audit else None
    if 'linux-x64' in found and audit_text is None:
        fail('the release has a Linux build but no --network-audit; every release with '
             'Linux publishes its network audit (docs/network-audit.md)')

    names = []
    for platform in (p for p in mum.PLATFORMS if p in found):
        info, installer = found[platform]
        shutil.copy2(installer, args.output / installer.name)
        info_name = f'khoj-{args.version}-{platform}-build-info.json'
        shutil.copy2(installer.parent / 'build-info.json', args.output / info_name)
        stable = stable_name(installer.name, args.version)
        shutil.copy2(installer, args.output / stable)
        names += [installer.name, stable, info_name]
    audit_name = f'khoj-{args.version}-network-audit.md'
    if audit_text is not None:
        (args.output / audit_name).write_text(audit_text, encoding='utf-8', newline='\n')
        names.append(audit_name)
    sums = ''.join(f'{mum.file_sha256(args.output / n)}  {n}\n' for n in names)
    (args.output / 'SHA256SUMS.txt').write_text(sums, encoding='utf-8', newline='\n')

    tag = f'v{args.version}'
    try:
        manifest = mum.build_manifest(args.version, chromium, tag, args.output, critical=args.critical)
        data = mum.serialize(manifest)
        mum.parse_manifest_bytes(data)
    except mum.ManifestError as err:
        fail(str(err))
    (args.output / 'update.json').write_bytes(data)

    notes = render_notes(args.notes_template.read_text(encoding='utf-8'), {
        'VERSION': args.version,
        'TAG': tag,
        'CHROMIUM': chromium,
        'COMMIT': args.commit,
        'CHECKSUMS': sums.rstrip('\n'),
        'DOWNLOADS': downloads_table((p, found[p][1].name)
                                     for p in mum.PLATFORMS if p in found),
        'NETWORK_AUDIT': audit_notes(audit_text, audit_name),
    })
    (args.output / 'release-notes.md').write_text(notes, encoding='utf-8', newline='\n')
    print(f'assembled {tag} (Chromium {chromium}) in {args.output}')


if __name__ == '__main__':
    main()
