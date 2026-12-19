#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Applies Khoj branding to a Chromium checkout.

1. BRANDING file: product name, company, macOS bundle ID.
2. Icons: copies branding/overlay/ over the source tree.
3. Install identity: Windows install folder, registry/ProgIDs, Active Setup
   and toast-activator GUIDs, and the macOS profile folder, so Khoj never
   collides with an installed Chromium. Also the Android app name (its
   package name is a GN argument in flags/android.gn).
4. User-visible strings: "Chromium" -> "Khoj" in the *chromium_strings*
   resources, re-keying every translation with GRIT's own message IDs so
   Hindi and other translations keep working.

Every edit asserts it found what it expected; an upstream change makes this
script fail loudly instead of producing a half-branded browser.
"""

import argparse
import re
import shutil
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent

PRODUCT = 'Khoj'
COMPANY = 'The Khoj Authors'
BUNDLE_ID = 'io.github.roshanasingh4.khoj'
CREATOR_CODE = 'Khoj'

# Resource bundles holding brand-specific strings. GRDP parts are handled
# through the GRD that includes them.
STRING_GRDS = [
    'chrome/app/chromium_strings.grd',
    'components/components_chromium_strings.grd',
    'extensions/strings/extensions_strings.grd',
]
# Android's strings name the browser "Chrome" even in Chromium builds. Only
# the browser's own name changes; Google products and services keep theirs.
ANDROID_STRING_GRDS = [
    'chrome/browser/ui/android/strings/android_chrome_strings.grd',
    'components/browser_ui/strings/android/browser_ui_strings.grd',
]

# Transliterations of "Chromium" used by translations, per language.
TRANSLITERATIONS = {
    'hi': ['क्रोमियम'],
}
# Transliterations of "Chrome", for the Android strings.
ANDROID_TRANSLITERATIONS = {
    'hi': ['क्रोम'],
}

# The link naming the Chromium open-source project (About page credit) keeps
# the word "Chromium": Khoj is made possible by the Chromium project.
PROTECT_SOURCE = re.compile(r'(<ph name="BEGIN_LINK_CHROMIUM">.*?</ph>)Chromium(<ph name="END_LINK_CHROMIUM">)', re.S)
PROTECT_XTB = re.compile(r'(<ph name="BEGIN_LINK_CHROMIUM"\s*/>)([^<]*)(<ph name="END_LINK_CHROMIUM"\s*/>)')
WORD = re.compile(r'\bChromium\b')
# "Chrome" or "Google Chrome" as the browser's name, but not in names such as
# ChromeOS, Chrome OS, Chrome Web Store, Chrome Enterprise or Chrome Remote
# Desktop, which are other products.
CHROME_WORD = re.compile(r'(?:\bGoogle )?\bChrome\b(?![ -]?(?:OS\b|Web Store|Enterprise|Remote Desktop|book))')
SENTINEL = '\uE000KHOJ_KEEP\uE000'


def log(msg):
    print(f'[branding] {msg}', flush=True)


def replace_exact(path, old, new, count=1):
    text = path.read_text(encoding='utf-8')
    found = text.count(old)
    if found != count:
        sys.exit(f'{path}: expected {count} occurrence(s) of {old!r}, found {found}')
    path.write_text(text.replace(old, new), encoding='utf-8')


# 1. BRANDING ------------------------------------------------------------
def brand_file(src):
    path = src / 'chrome/app/theme/chromium/BRANDING'
    values = {
        'COMPANY_FULLNAME': COMPANY,
        'COMPANY_SHORTNAME': COMPANY,
        'PRODUCT_FULLNAME': PRODUCT,
        'PRODUCT_SHORTNAME': PRODUCT,
        'PRODUCT_INSTALLER_FULLNAME': f'{PRODUCT} Installer',
        'PRODUCT_INSTALLER_SHORTNAME': f'{PRODUCT} Installer',
        'COPYRIGHT': f'Copyright @LASTCHANGE_YEAR@ {COMPANY}. All rights reserved.',
        'MAC_BUNDLE_ID': BUNDLE_ID,
        'MAC_CREATOR_CODE': CREATOR_CODE,
    }
    lines = []
    seen = set()
    for line in path.read_text().splitlines():
        key = line.split('=', 1)[0]
        if key in values:
            line = f'{key}={values[key]}'
            seen.add(key)
        lines.append(line)
    missing = set(values) - seen
    if missing:
        sys.exit(f'BRANDING is missing keys: {sorted(missing)}')
    path.write_text('\n'.join(lines) + '\n')
    log('BRANDING updated')


# 2. Icons ---------------------------------------------------------------
def copy_overlay(src):
    overlay = REPO / 'branding' / 'overlay'
    count = 0
    for file in overlay.rglob('*'):
        if file.is_file():
            target = src / file.relative_to(overlay)
            if not target.exists():
                sys.exit(f'Overlay target does not exist upstream: {target}')
            shutil.copy2(file, target)
            count += 1
    log(f'{count} icon files replaced')


# 3. Windows install identity ---------------------------------------------
def install_modes(src):
    path = src / 'chrome/install_static/chromium_install_modes.h'
    edits = [
        ('kProductPathName[] = L"Chromium";', f'kProductPathName[] = L"{PRODUCT}";'),
        ('.base_app_name = L"Chromium",', f'.base_app_name = L"{PRODUCT}",'),
        ('.base_app_id = L"Chromium",', f'.base_app_id = L"{PRODUCT}",'),
        ('.browser_prog_id_prefix = L"ChromiumHTM",', f'.browser_prog_id_prefix = L"{PRODUCT}HTM",'),
        ('L"Chromium HTML Document",', f'L"{PRODUCT} HTML Document",'),
        ('.direct_launch_url_scheme = "chromium",', '.direct_launch_url_scheme = "khoj-browser",'),
        ('.pdf_prog_id_prefix = L"ChromiumPDF",', f'.pdf_prog_id_prefix = L"{PRODUCT}PDF",'),
        ('L"Chromium PDF Document",', f'L"{PRODUCT} PDF Document",'),
        # Fresh GUIDs so Khoj's registrations never overwrite Chromium's.
        ('L"{7D2B3E1D-D096-4594-9D8F-A6667F12E0AC}",', 'L"{4B1C9E0A-6F3D-4E8B-9A2C-5D7E1F3B8C64}",'),
    ]
    for old, new in edits:
        replace_exact(path, old, new)

    # Toast activator CLSID {635EFA6F-08D6-4EC9-BD14-8A0FDE975159} -> Khoj's own.
    text = path.read_text()
    toast = re.compile(r'(\.toast_activator_clsid = )\{0x635EFA6F,\s*0x08D6,\s*0x4EC9,\s*\{[^}]*\}\}')
    if len(toast.findall(text)) != 1:
        sys.exit(f'{path}: toast activator CLSID not found as expected')
    text = toast.sub(r'\1{0x8E2A4C71, 0x3B5D, 0x4F96, {0xA1, 0x7C, 0x2E, 0x94, 0xD3, 0x6B, 0x58, 0x0F}}', text)
    path.write_text(text)
    log('Windows install identity updated')

    # macOS profile directory (~/Library/Application Support/<name>); Windows
    # derives it from kProductPathName above.
    replace_exact(src / 'chrome/common/chrome_paths_mac.mm',
                  'product_dir_name = "Chromium";', f'product_dir_name = "{PRODUCT}";')
    log('macOS profile directory updated')


# 3b. Android app name -------------------------------------------------------

def android_names(src):
    """The launcher name and widget titles of the Android app."""
    path = src / 'chrome/android/java/res_chromium_base/values/channel_constants.xml'
    edits = [
        ('<string name="app_name" translatable="false">Chromium</string>',
         f'<string name="app_name" translatable="false">{PRODUCT}</string>'),
        ('<string name="bookmark_widget_title" translatable="false">Chromium bookmarks</string>',
         f'<string name="bookmark_widget_title" translatable="false">{PRODUCT} bookmarks</string>'),
        ('<string name="search_widget_title" translatable="false">Chromium search</string>',
         f'<string name="search_widget_title" translatable="false">{PRODUCT} search</string>'),
        ('<string name="quick_action_search_widget_title" translatable="false">Chromium quick action search</string>',
         f'<string name="quick_action_search_widget_title" translatable="false">{PRODUCT} quick action search</string>'),
    ]
    for old, new in edits:
        replace_exact(path, old, new)
    log('Android app name updated')


# 4. Strings ---------------------------------------------------------------
def import_grit(src):
    sys.path.insert(0, str(src / 'tools' / 'grit'))
    from grit import grd_reader  # pylint: disable=import-outside-toplevel
    return grd_reader


def parse_grd(grd_reader, path):
    """Parses a .grd, defining any build variable it asks for as False.

    Every message (in every <if> branch) is returned, so the variable values
    do not matter for computing IDs.
    """
    defines = {}
    for _ in range(100):
        try:
            return grd_reader.Parse(str(path), debug=False, defines=defines)
        except AssertionError as err:
            match = re.search(r'undefined Grit variable found: (\w+)', str(err))
            if not match:
                raise
            defines[match.group(1)] = False
    sys.exit(f'Could not parse {path}')


def message_ids(grd_reader, path):
    root = parse_grd(grd_reader, path)
    ids = []
    for node in root.Preorder():
        if node.name == 'message':
            ids.append((node.attrs['name'], node.GetCliques()[0].GetId()))
    return ids, root


def grd_files(root, grd_path):
    """Returns (source files with messages, {lang: xtb path})."""
    sources = {grd_path}
    xtbs = {}
    for node in root.Preorder():
        if node.name == 'part':
            sources.add((grd_path.parent / node.attrs['file']).resolve())
        elif node.name == 'file' and node.attrs.get('lang'):
            xtbs[node.attrs['lang']] = (grd_path.parent / node.attrs['path']).resolve()
    return sources, xtbs


def rebrand_text(text, word):
    """Replaces the brand word in message text, leaving <ex> examples alone."""
    parts = re.split(r'(<ex>.*?</ex>)', text, flags=re.S)
    return ''.join(part if part.startswith('<ex>') else word.sub(PRODUCT, part) for part in parts)


def rebrand_source(text, word=WORD):
    def message(match):
        body = PROTECT_SOURCE.sub(lambda m: m.group(1) + SENTINEL + m.group(2), match.group(2))
        body = rebrand_text(body, word).replace(SENTINEL, 'Chromium')
        return match.group(1) + body + match.group(3)
    return re.sub(r'(<message\b[^>]*>)(.*?)(</message>)', message, text, flags=re.S)


def rebrand_translation(text, lang, word=WORD, transliterations=None):
    text = PROTECT_XTB.sub(lambda m: m.group(1) + SENTINEL + m.group(3), text)
    text = word.sub(PRODUCT, text)
    table = TRANSLITERATIONS if transliterations is None else transliterations
    for native in table.get(lang.split('-')[0], []):
        text = text.replace(native, PRODUCT)
    return text


def restore_protected(original, rebranded):
    protected = PROTECT_XTB.findall(original)
    for begin, inner, end in protected:
        rebranded = rebranded.replace(begin + SENTINEL + end, begin + inner + end, 1)
    return rebranded


def strings(src):
    grd_reader = import_grit(src)
    total_messages = total_translations = 0
    jobs = [(rel, WORD, TRANSLITERATIONS) for rel in STRING_GRDS]
    jobs += [(rel, CHROME_WORD, ANDROID_TRANSLITERATIONS) for rel in ANDROID_STRING_GRDS]
    for rel, word, transliterations in jobs:
        grd = (src / rel).resolve()
        old_ids, root = message_ids(grd_reader, grd)
        sources, xtbs = grd_files(root, grd)
        for source in sources:
            source.write_text(rebrand_source(source.read_text(encoding='utf-8'), word), encoding='utf-8')
        new_ids, _ = message_ids(grd_reader, grd)
        if [n for n, _ in old_ids] != [n for n, _ in new_ids]:
            sys.exit(f'{rel}: message list changed while rebranding')
        remap = {old: new for (_, old), (_, new) in zip(old_ids, new_ids) if old != new}
        total_messages += len(remap)

        pattern = re.compile(r'<translation id="(\d+)">(.*?)</translation>', re.S)
        for lang, xtb in xtbs.items():
            if not xtb.exists():
                continue
            text = xtb.read_text(encoding='utf-8')

            def retarget(match, lang=lang, word=word, transliterations=transliterations):
                old_id, body = match.group(1), match.group(2)
                if old_id not in remap:
                    return match.group(0)
                new_id = remap[old_id]
                new_body = restore_protected(body, rebrand_translation(body, lang, word, transliterations))
                return f'<translation id="{new_id}">{new_body}</translation>'

            updated = pattern.sub(retarget, text)
            total_translations += sum(1 for i, _ in pattern.findall(text) if i in remap)
            xtb.write_text(updated, encoding='utf-8')
        log(f'{rel}: {len(remap)} messages rebranded across {len(xtbs)} languages')
    log(f'strings: {total_messages} messages, {total_translations} translations re-keyed')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--src', required=True, type=Path, help='Chromium src/ directory')
    parser.add_argument('--only', choices=['branding', 'icons', 'install', 'android', 'strings'],
                        help='Run a single step (for testing)')
    args = parser.parse_args()
    src = args.src.resolve()
    steps = {
        'branding': brand_file,
        'icons': copy_overlay,
        'install': install_modes,
        'android': android_names,
        'strings': strings,
    }
    for name, step in steps.items():
        if args.only in (None, name):
            step(src)


if __name__ == '__main__':
    main()
