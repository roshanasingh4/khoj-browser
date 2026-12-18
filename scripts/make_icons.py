#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Generates Khoj's browser icons from branding/logo/khoj-logo.svg.

Writes files into branding/overlay/, mirroring the Chromium source paths they
replace. apply_branding.py copies the overlay over the Chromium checkout.

Run on macOS (needs rsvg-convert from librsvg, plus iconutil and Xcode's
actool for the macOS icon formats). The generated files are committed so CI
does not need these tools.
"""

import json
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
LOGO = REPO / 'branding' / 'logo' / 'khoj-logo.svg'
OVERLAY = REPO / 'branding' / 'overlay'
THEME = OVERLAY / 'chrome' / 'app' / 'theme'


def render(size, dest):
    dest.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(['rsvg-convert', '-w', str(size), '-h', str(size), str(LOGO), '-o', str(dest)],
                   check=True)
    return dest


def write_ico(dest, sizes, tmp):
    """Writes a Windows .ico with PNG-compressed entries (Vista and later)."""
    images = [render(s, tmp / f'ico_{s}.png').read_bytes() for s in sizes]
    header = struct.pack('<HHH', 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries = b''
    for size, data in zip(sizes, images):
        dim = 0 if size >= 256 else size
        entries += struct.pack('<BBBBHHII', dim, dim, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_bytes(header + entries + b''.join(images))


def main():
    if OVERLAY.exists():
        shutil.rmtree(OVERLAY)
    chromium = THEME / 'chromium'
    with tempfile.TemporaryDirectory() as tmp_name:
        tmp = Path(tmp_name)

        # Generic product logos.
        chromium.mkdir(parents=True, exist_ok=True)
        shutil.copy2(LOGO, chromium / 'product_logo.svg')
        for size in (16, 24, 48, 64, 128, 256):
            render(size, chromium / f'product_logo_{size}.png')

        # Scaled UI resources (1x and 2x).
        for scale_dir, factor in (('default_100_percent', 1), ('default_200_percent', 2)):
            base = THEME / scale_dir / 'chromium'
            for size in (16, 32):
                render(size * factor, base / f'product_logo_{size}.png')
                render(size * factor, base / 'linux' / f'product_logo_{size}.png')

        # Windows.
        win = chromium / 'win'
        write_ico(win / 'chromium.ico', [16, 20, 24, 32, 40, 48, 64, 128, 256], tmp)
        write_ico(win / 'app_list.ico', [16, 24, 32, 48, 256], tmp)
        render(600, win / 'tiles' / 'Logo.png')
        render(176, win / 'tiles' / 'SmallLogo.png')

        # macOS: .icns via iconutil, Assets.car via actool.
        mac = chromium / 'mac'
        iconset = tmp / 'app.iconset'
        iconset.mkdir()
        for size in (16, 32, 128, 256, 512):
            render(size, iconset / f'icon_{size}x{size}.png')
            render(size * 2, iconset / f'icon_{size}x{size}@2x.png')
        mac.mkdir(parents=True, exist_ok=True)
        subprocess.run(['iconutil', '-c', 'icns', str(iconset), '-o', str(mac / 'app.icns')], check=True)

        catalog = tmp / 'Assets.xcassets'
        appicon = catalog / 'AppIcon.appiconset'
        appicon.mkdir(parents=True)
        (catalog / 'Contents.json').write_text(json.dumps({'info': {'author': 'xcode', 'version': 1}}))
        images = []
        for points in (16, 32, 128, 256, 512):
            for scale in (1, 2):
                px = points * scale
                name = f'appicon_{px}.png'
                if not (appicon / name).exists():
                    render(px, appicon / name)
                images.append({'filename': name, 'idiom': 'mac', 'scale': f'{scale}x',
                               'size': f'{points}x{points}'})
        (appicon / 'Contents.json').write_text(json.dumps(
            {'images': images, 'info': {'author': 'xcode', 'version': 1}}, indent=2))
        out = tmp / 'car'
        out.mkdir()
        subprocess.run(['xcrun', 'actool', '--compile', str(out), '--platform', 'macosx',
                        '--minimum-deployment-target', '12.0', '--app-icon', 'AppIcon',
                        '--output-partial-info-plist', str(tmp / 'partial.plist'),
                        '--output-format', 'human-readable-text', str(catalog)],
                       check=True, stdout=subprocess.DEVNULL)
        shutil.copy2(out / 'Assets.car', mac / 'Assets.car')

    files = sorted(p.relative_to(OVERLAY) for p in OVERLAY.rglob('*') if p.is_file())
    print(f'Wrote {len(files)} files under {OVERLAY.relative_to(REPO)}:')
    for f in files:
        print(f'  {f}')


if __name__ == '__main__':
    main()
