#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Generates Khoj's browser icons from branding/logo/khoj-logo.svg.

Writes files into branding/overlay/, mirroring the Chromium source paths they
replace. apply_branding.py copies the overlay over the Chromium checkout. The
generated files are committed, so CI does not need these tools.

Needs only rsvg-convert (librsvg), so it runs on Linux or macOS. It also
writes the PNGs of macOS's asset catalog to branding/mac/AppIcon.appiconset.
Compiling that catalog into Assets.car needs Xcode's actool, so
khoj_build.py does it on the macOS runner (see compile_asset_catalog).
`--only android` regenerates just the Android launcher icons.
"""

import argparse
import json
import re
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


# Android launcher icons: (density, legacy icon px, adaptive layer px).
ANDROID_DENSITIES = [('mdpi', 48, 108), ('hdpi', 72, 162), ('xhdpi', 96, 216),
                     ('xxhdpi', 144, 324), ('xxxhdpi', 192, 432)]
ANDROID_RES = OVERLAY / 'chrome' / 'android' / 'java' / 'res_chromium_base'
# In an adaptive icon only the middle 66 of 108 units are always visible, so
# the round logo is drawn 70 units wide (its circle is about 66 across).
ANDROID_LOGO_UNITS = 70


def logo_body():
    """The logo's drawing, without the outer <svg> element and its title."""
    text = LOGO.read_text()
    body = text[text.index('>', text.index('<svg')) + 1:text.rindex('</svg>')]
    return re.sub(r'<title>.*?</title>', '', body, flags=re.S)


def render_svg(svg, size, dest, tmp):
    source = tmp / f'{dest.stem}_{size}.svg'
    source.write_text(svg)
    dest.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(['rsvg-convert', '-w', str(size), '-h', str(size), str(source), '-o', str(dest)],
                   check=True)


def android_icons(tmp):
    """Legacy and adaptive (foreground on a white background) launcher icons."""
    if ANDROID_RES.exists():
        shutil.rmtree(ANDROID_RES)
    offset = (108 - ANDROID_LOGO_UNITS) / 2
    foreground = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 108 108">'
                  f'<svg x="{offset}" y="{offset}" width="{ANDROID_LOGO_UNITS}" '
                  f'height="{ANDROID_LOGO_UNITS}" viewBox="0 0 256 256">{logo_body()}</svg></svg>')
    background = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 108 108">'
                  '<rect width="108" height="108" fill="#FFFFFF"/></svg>')
    for density, legacy, layer in ANDROID_DENSITIES:
        folder = ANDROID_RES / f'mipmap-{density}'
        render(legacy, folder / 'app_icon.png')
        render_svg(foreground, layer, folder / 'layered_app_icon.png', tmp)
        render_svg(background, layer, folder / 'layered_app_icon_background.png', tmp)


# Chromium's vector icons (.icon files, drawn by ui/gfx/paint_vector_icon.cc)
# that show the product logo: the infobars ("Continue where you left off"),
# the chip in the address bar on khoj:// pages, and menus. The format has
# no gradients, so the colour icon uses the logo's flat colours; the
# monochrome ones are tinted by the theme. Each keeps the canvas size of the
# Chromium file it replaces. Within one path the fill is even-odd, so a
# second circle cuts a hole (the compass ring).
VECTOR_ICONS = {
    # path: (canvas size, colour)
    'components/vector_icons/chromium/product_refresh.icon': (24, True),
    'components/vector_icons/chromium/product.icon': (24, False),
    'components/omnibox/browser/vector_icons/chrome_product.icon': (24, False),
    'components/omnibox/browser/vector_icons/product_chrome_refresh_old.icon': (15, False),
    'components/omnibox/browser/vector_icons/product_old.icon': (32, False),
}
NEEDLE_DEGREES = 35  # as in khoj-logo.svg


def _needle(cx, cy, length, half_width, north):
    """The four points of one half of the compass needle, rotated."""
    import math
    a = math.radians(NEEDLE_DEGREES)

    def rot(x, y):  # relative to the centre, y down, rotated clockwise
        return (cx + x * math.cos(a) - y * math.sin(a),
                cy + x * math.sin(a) + y * math.cos(a))
    tip = rot(0, -length if north else length)
    return [tip, rot(half_width, 0), rot(-half_width, 0)]


def vector_icon(size, colour):
    k = size / 24  # designed on a 24 unit canvas
    c = 12 * k
    f = lambda v: f'{v:.2f}'.rstrip('0').rstrip('.')
    lines = ['// Copyright (c) 2026 The Khoj Authors. All rights reserved.',
             '// Use of this source code is governed by a BSD-style license that can be',
             '// found in the LICENSE file.',
             '// Generated by scripts/make_icons.py from the Khoj compass logo.',
             '', f'CANVAS_DIMENSIONS, {size},']

    def circle(r):
        lines.append(f'CIRCLE, {f(c)}, {f(c)}, {f(r * k)},')

    def triangle(points):
        (x0, y0), *rest = points
        lines.append(f'MOVE_TO, {f(x0)}, {f(y0)},')
        for x, y in rest:
            lines.append(f'LINE_TO, {f(x)}, {f(y)},')
        lines.append('CLOSE,')

    north = _needle(c, c, 7.1 * k, 2.1 * k, True)
    south = _needle(c, c, 7.1 * k, 2.1 * k, False)
    if colour:
        lines += ['// Dial', 'PATH_COLOR_ARGB, 0xFF, 0x10, 0x38, 0x86,']
        circle(11.25)
        lines += ['NEW_PATH,', '// Ring', 'PATH_COLOR_ARGB, 0xE6, 0xFF, 0xFF, 0xFF,']
        circle(9.1)
        circle(8.15)
        lines += ['NEW_PATH,', '// North half of the needle',
                  'PATH_COLOR_ARGB, 0xFF, 0x2D, 0xD4, 0xBF,']
        triangle(north)
        lines += ['NEW_PATH,', '// South half', 'PATH_COLOR_ARGB, 0xFF, 0xE6, 0xEE, 0xF9,']
        triangle(south)
        lines += ['NEW_PATH,', '// Pivot', 'PATH_COLOR_ARGB, 0xFF, 0xFF, 0xFF, 0xFF,']
        circle(1.6)
        lines += ['NEW_PATH,', 'PATH_COLOR_ARGB, 0xFF, 0x0B, 0x2A, 0x66,']
        circle(1.05)
    else:
        lines.append('// Ring')
        circle(11)
        circle(9.3)
        lines += ['NEW_PATH,', '// Needle']
        triangle(north)
        lines.append('NEW_PATH,')
        triangle(south)
    return '\n'.join(lines) + '\n'


def vector_icons():
    for path, (size, colour) in VECTOR_ICONS.items():
        dest = OVERLAY / path
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(vector_icon(size, colour))



def extra_desktop_icons(tmp):
    """Windows file type icons (.htm and .pdf files once Khoj is the default
    browser) and the monochrome tray icon."""
    win = THEME / 'chromium' / 'win'
    write_ico(win / 'chromium_doc.ico', [16, 24, 32, 48, 256], tmp)
    write_ico(win / 'chromium_pdf.ico', [16, 24, 32, 48, 256], tmp)
    # The tray icon is a white silhouette: the ring and needle of the logo.
    mono = (
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">'
        '<path fill="#fff" fill-rule="evenodd" d="M12 1a11 11 0 1 0 0 22a11 11 0 1 0 0-22z'
        'M12 2.7a9.3 9.3 0 1 1 0 18.6a9.3 9.3 0 1 1 0-18.6z"/>'
        '<path fill="#fff" d="M16.07 6.18L13.72 13.2L10.28 10.8z'
        'M7.93 17.82L13.72 13.2L10.28 10.8z"/></svg>')
    render_svg(mono, 22, THEME / 'chromium' / 'product_logo_22_mono.png', tmp)

MAC_APPICONSET = REPO / 'branding' / 'mac' / 'AppIcon.appiconset'
# (type, pixels) of the PNG entries in app.icns. Apple's icns format: a
# header, then one (type, length, PNG data) entry per size.
ICNS_ENTRIES = [('icp4', 16), ('icp5', 32), ('ic11', 32), ('ic12', 64),
                ('ic07', 128), ('ic08', 256), ('ic13', 256), ('ic09', 512),
                ('ic14', 512), ('ic10', 1024)]


def write_icns(dest, tmp):
    chunks = b''
    for kind, size in ICNS_ENTRIES:
        data = render(size, tmp / f'icns_{kind}.png').read_bytes()
        chunks += kind.encode() + struct.pack('>I', 8 + len(data)) + data
    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_bytes(b'icns' + struct.pack('>I', 8 + len(chunks)) + chunks)


def mac_appiconset():
    """The PNGs and Contents.json of the AppIcon set in Assets.car."""
    if MAC_APPICONSET.exists():
        shutil.rmtree(MAC_APPICONSET)
    images = []
    for points in (16, 32, 128, 256, 512):
        for scale in (1, 2):
            px = points * scale
            name = f'appicon_{px}.png'
            if not (MAC_APPICONSET / name).exists():
                render(px, MAC_APPICONSET / name)
            images.append({'filename': name, 'idiom': 'mac', 'scale': f'{scale}x',
                           'size': f'{points}x{points}'})
    (MAC_APPICONSET / 'Contents.json').write_text(json.dumps(
        {'images': images, 'info': {'author': 'xcode', 'version': 1}}, indent=2) + '\n')


def compile_asset_catalog(dest):
    """Compiles branding/mac/AppIcon.appiconset into dest (an Assets.car).

    macOS only: needs Xcode's actool. Called by khoj_build.py's patch step.
    """
    with tempfile.TemporaryDirectory() as tmp_name:
        tmp = Path(tmp_name)
        catalog = tmp / 'Assets.xcassets'
        catalog.mkdir()
        (catalog / 'Contents.json').write_text(
            json.dumps({'info': {'author': 'xcode', 'version': 1}}))
        shutil.copytree(MAC_APPICONSET, catalog / 'AppIcon.appiconset')
        out = tmp / 'car'
        out.mkdir()
        subprocess.run(['xcrun', 'actool', '--compile', str(out), '--platform', 'macosx',
                        '--minimum-deployment-target', '12.0', '--app-icon', 'AppIcon',
                        '--output-partial-info-plist', str(tmp / 'partial.plist'),
                        '--output-format', 'human-readable-text', str(catalog)],
                       check=True, stdout=subprocess.DEVNULL)
        shutil.copy2(out / 'Assets.car', dest)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--only', choices=['android', 'vector'], help='Regenerate one set of icons')
    args = parser.parse_args()
    if args.only == 'vector':
        vector_icons()
        list_overlay()
        return
    if args.only == 'android':
        with tempfile.TemporaryDirectory() as tmp_name:
            android_icons(Path(tmp_name))
        list_overlay()
        return
    if OVERLAY.exists():
        shutil.rmtree(OVERLAY)
    chromium = THEME / 'chromium'
    vector_icons()
    with tempfile.TemporaryDirectory() as tmp_name:
        tmp = Path(tmp_name)

        # Generic product logos.
        chromium.mkdir(parents=True, exist_ok=True)
        shutil.copy2(LOGO, chromium / 'product_logo.svg')
        for size in (16, 24, 48, 64, 128, 256):
            render(size, chromium / f'product_logo_{size}.png')

        # Scaled UI resources (1x and 2x).
        for scale_dir, factor in (('default_100_percent', 1), ('default_200_percent', 2)):
            for size in (16, 32):
                render(size * factor, THEME / scale_dir / 'chromium' / f'product_logo_{size}.png')

        # Linux: window and menu icons, and the ones the .deb installs.
        for size in (24, 48, 64, 128, 256):
            render(size, chromium / 'linux' / f'product_logo_{size}.png')
        for size in (16, 32):
            render(size, THEME / 'default_100_percent' / 'chromium' / 'linux' /
                   f'product_logo_{size}.png')

        # Windows.
        win = chromium / 'win'
        write_ico(win / 'chromium.ico', [16, 20, 24, 32, 40, 48, 64, 128, 256], tmp)
        write_ico(win / 'app_list.ico', [16, 24, 32, 48, 256], tmp)
        render(600, win / 'tiles' / 'Logo.png')
        render(176, win / 'tiles' / 'SmallLogo.png')
        extra_desktop_icons(tmp)

        # macOS: app.icns here; Assets.car is compiled on the macOS runner.
        write_icns(chromium / 'mac' / 'app.icns', tmp)
        mac_appiconset()

        android_icons(tmp)

    list_overlay()


def list_overlay():
    files = sorted(p.relative_to(OVERLAY) for p in OVERLAY.rglob('*') if p.is_file())
    print(f'Wrote {len(files)} files under {OVERLAY.relative_to(REPO)}:')
    for f in files:
        print(f'  {f}')


if __name__ == '__main__':
    main()
