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
4b. Linux: the .deb package's name, install folder, menu entry and
   metadata, plus the profile, school policy and desktop-file names, so Khoj
   installs next to (never over) Chromium.
5. Management wording: Chromium's "Managed by your organization" sign,
   which guardian controls also trigger (they are policies), says
   "Protected by your guardian or school" in English and Hindi. Other
   languages keep Chromium's translation, which is still true.

Every edit asserts it found what it expected; an upstream change makes this
script fail loudly instead of producing a half-branded browser.
"""

import argparse
import os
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


def write_text(path, text, encoding=None):
    """Path.write_text that leaves a file alone when its content is unchanged.

    Fast test builds (khoj_build.py refresh) reuse an earlier build's tree,
    where ninja rebuilds whatever a newer timestamp touches, so files must
    only be rewritten when their content changes.
    """
    data = text.replace('\n', os.linesep).encode(encoding or 'utf-8')
    if path.is_file() and path.read_bytes() == data:
        return
    path.write_bytes(data)


def replace_exact(path, old, new, count=1):
    text = path.read_text(encoding='utf-8')
    found = text.count(old)
    if found != count:
        sys.exit(f'{path}: expected {count} occurrence(s) of {old!r}, found {found}')
    write_text(path, text.replace(old, new), encoding='utf-8')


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
    write_text(path, '\n'.join(lines) + '\n')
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
            if target.read_bytes() != file.read_bytes():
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
    write_text(path, text)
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


# 3c. Linux identity --------------------------------------------------------
REPO_URL = 'https://github.com/roshanasingh4/khoj-browser'
LINUX_PACKAGE = 'khoj-browser'
LINUX_INFO = {
    'PACKAGE': LINUX_PACKAGE,
    'SNAPNAME': LINUX_PACKAGE,
    'INSTALLDIR': '/opt/khoj',
    'ENROLLMENTDIR': '/etc/khoj/policies/enrollment',
    'MENUNAME': PRODUCT,
    'SHORTDESC': 'A safe, private web browser for students',
    'FULLDESC': ('Khoj is a web browser for students, guardians and schools. '
                 'It keeps data on the device, filters unsafe sites and shows '
                 'time spent learning.'),
    'MAINTNAME': COMPANY,
    'MAINTMAIL': 'roshanasingh4@users.noreply.github.com',
    'PRODUCTURL': REPO_URL,
    'DEVELOPER_NAME': COMPANY,
    'BUGTRACKERURL': f'{REPO_URL}/issues',
    'HELPURL': REPO_URL,
    'RDN': BUNDLE_ID,
}


def linux_names(src):
    """Package metadata (chrome/installer/linux) and Linux file names."""
    path = src / 'chrome/installer/linux/common/chromium-browser.info'
    lines = []
    seen = set()
    for line in path.read_text().splitlines():
        key = line.split('=', 1)[0]
        if key in LINUX_INFO:
            line = f'{key}="{LINUX_INFO[key]}"'
            seen.add(key)
        lines.append(line)
    missing = set(LINUX_INFO) - seen
    if missing:
        sys.exit(f'{path}: missing keys {sorted(missing)}')
    write_text(path, '\n'.join(lines) + '\n')

    # Profile folder: ~/.config/khoj instead of ~/.config/chromium.
    replace_exact(src / 'chrome/common/chrome_paths_linux.cc',
                  'std::string data_dir_basename = "chromium";',
                  'std::string data_dir_basename = "khoj";')
    # School policies: /etc/khoj/policies instead of /etc/chromium/policies.
    replace_exact(src / 'components/policy/core/common/policy_paths.cc',
                  'const char kPolicyPath[] = "/etc/chromium/policies";',
                  'const char kPolicyPath[] = "/etc/khoj/policies";')
    # The .desktop file and icon the package installs are named after
    # PACKAGE; the browser must use the same names so the taskbar shows
    # Khoj's icon and "set as default browser" works.
    replace_exact(src / 'base/version_info/nix/version_extra_utils.cc',
                  'return "chromium-browser.desktop";',
                  f'return "{LINUX_PACKAGE}.desktop";')
    replace_exact(src / 'chrome/browser/shell_integration_linux.cc',
                  'return "chromium-browser";', f'return "{LINUX_PACKAGE}";')
    log('Linux package and file names updated')

    # Chromium's .deb installs Google's apt signing key and adds Google's
    # Chrome apt repository (dl.google.com) on install, and a daily cron job
    # adds it back. Khoj has no apt repository (it updates through
    # khoj://update), and the machine must not contact Google every day, so
    # both are removed. Uninstalling still cleans up any old copies.
    replace_exact(src / 'chrome/installer/linux/debian/postinst',
                  '## MAIN ##\ninstall_key\ninstall_deb822_sources\n',
                  '## MAIN ##\n# Khoj adds no apt repository or signing key.\n')
    write_text(src / 'chrome/installer/linux/common/repo.cron',
        '#!/bin/sh\n'
        '# Khoj adds no apt repository, so there is nothing to check.\n'
        '# Khoj updates itself through khoj://update.\n'
        'exit 0\n')
    log('Linux package adds no Google apt repository')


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
            write_text(source, rebrand_source(source.read_text(encoding='utf-8'), word), encoding='utf-8')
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
            write_text(xtb, updated, encoding='utf-8')
        log(f'{rel}: {len(remap)} messages rebranded across {len(xtbs)} languages')
    log(f'strings: {total_messages} messages, {total_translations} translations re-keyed')


# 5. Management wording ----------------------------------------------------
# (resource file, message name, English source, Hindi translation). Only the
# messages for a manager Chromium cannot name: guardian controls (policies
# from a folder, patches/khoj/0004) and a school's Group Policy or MDM look
# the same to Chromium, so the wording must be true for both. Messages that
# name a manager's domain keep Chromium's wording. Placeholders keep their
# names; Hindi uses the .xtb form <ph name="..." />.
MANAGEMENT_STRINGS = [
    ('chrome/app/generated_resources.grd', 'IDS_MANAGED',
     'Protected by your guardian or school',
     'आपके अभिभावक या स्कूल द्वारा सुरक्षित'),
    ('chrome/app/generated_resources.grd', 'IDS_MANAGED_WITH_HYPERLINK',
     'Your <ph name="BEGIN_LINK">&lt;a href="$1"&gt;</ph>browser is protected'
     '<ph name="END_LINK">&lt;/a&gt;</ph> by your guardian or school',
     'आपके अभिभावक या स्कूल ने यह <ph name="BEGIN_LINK" />ब्राउज़र सुरक्षित'
     '<ph name="END_LINK" /> किया है'),
    ('chrome/app/generated_resources.grd', 'IDS_CONTROLLED_SETTING_POLICY',
     'This setting is set by your guardian or school.',
     'यह सेटिंग आपके अभिभावक या स्कूल ने तय की है।'),
    ('components/components_strings.grd', 'IDS_MANAGEMENT_SUBTITLE',
     'Your browser is protected by your guardian or school',
     'आपका ब्राउज़र आपके अभिभावक या स्कूल द्वारा सुरक्षित है'),
    ('chrome/app/chromium_strings.grd', 'IDS_MANAGEMENT_DIALOG_BROWSER_MANAGED',
     f'{PRODUCT} is protected by your guardian or school',
     f'{PRODUCT} आपके अभिभावक या स्कूल द्वारा सुरक्षित है'),
    # Other Chromium wording Khoj replaces: Google and "Chrome" names that
    # Chromium builds still show (they are not in the *chromium_strings*
    # files that the brand word pass covers).
    ('chrome/app/generated_resources.grd', 'IDS_SETTINGS_PEOPLE',
     'Your profile', 'आपकी प्रोफ़ाइल'),
    ('chrome/app/generated_resources.grd', 'IDS_SHOW_CUSTOMIZE_CHROME_SIDE_PANEL',
     f'Customize {PRODUCT}', 'खोज को अपने हिसाब से बनाएँ'),
    ('chrome/app/generated_resources.grd', 'IDS_NTP_CUSTOMIZE_NO_BACKGROUND_LABEL',
     'Default', 'डिफ़ॉल्ट'),
    ('chrome/app/generated_resources.grd', 'IDS_SETTINGS_CHROME_COLORS',
     f'{PRODUCT} colors', 'खोज के रंग'),
    ('chrome/app/generated_resources.grd', 'IDS_SETTINGS_SITE_SETTINGS_BLOCK_AUTOPLAY',
     f'Let {PRODUCT} choose when sites can play sound (recommended)',
     'साइटें कब आवाज़ चला सकती हैं, यह खोज को तय करने दें (सुझाया गया)'),
]


def reword(body, text):
    """Replaces a message body, keeping its surrounding whitespace."""
    lead = re.match(r'\s*', body).group(0)
    trail = re.search(r'\s*$', body).group(0)
    return lead + text + trail


def retarget_translations(text, lang, remap, overrides):
    """Gives each reworded message a translation under its new id.

    A message's id comes from its English text, so a reworded message can
    share its new id with another message that already has that text (such
    as "Default"). Then the translation already there is used, because grit
    stops at two translations with one id. The old translation stays too:
    another message may still use it, and grit ignores unused ones.
    """
    end = '</translationbundle>'
    for name, (old, new) in remap.items():
        existing = re.compile(r'<translation id="' + new + r'">(.*?)</translation>', re.S)
        if lang == 'hi':
            hindi = f'<translation id="{new}">{overrides[name][1]}</translation>'
            if existing.search(text):
                text = existing.sub(lambda m, h=hindi: h, text, count=1)
            else:
                text = text.replace(end, hindi + '\n' + end, 1)
        elif not existing.search(text):
            # Chromium's own translation ("managed by your organization")
            # stays true; keep it under the new id.
            found = re.search(r'<translation id="' + old + r'">(.*?)</translation>', text, re.S)
            if found:
                text = text.replace(
                    end, f'<translation id="{new}">{found.group(1)}</translation>\n' + end, 1)
    return text


def management_strings(src):
    grd_reader = import_grit(src)
    for rel in sorted({entry[0] for entry in MANAGEMENT_STRINGS}):
        overrides = {name: (en, hi) for grd_rel, name, en, hi in MANAGEMENT_STRINGS
                     if grd_rel == rel}
        grd = (src / rel).resolve()
        old_ids, root = message_ids(grd_reader, grd)
        sources, xtbs = grd_files(root, grd)
        found = set()
        for source in sources:
            text = source.read_text(encoding='utf-8')
            for name, (en, _) in overrides.items():
                pattern = re.compile(r'(<message name="' + name + r'"[^>]*>)(.*?)(</message>)', re.S)
                count = len(pattern.findall(text))
                if count == 0:
                    continue
                if count != 1 or name in found:
                    sys.exit(f'{rel}: {name} is defined more than once')
                text = pattern.sub(lambda m, en=en: m.group(1) + reword(m.group(2), en) + m.group(3),
                                   text)
                found.add(name)
            write_text(source, text, encoding='utf-8')
        if found != set(overrides):
            sys.exit(f'{rel}: messages not found: {sorted(set(overrides) - found)}')
        new_ids, _ = message_ids(grd_reader, grd)
        if [n for n, _ in old_ids] != [n for n, _ in new_ids]:
            sys.exit(f'{rel}: message list changed while rewording')
        remap = {name: (old, new) for (name, old), (_, new) in zip(old_ids, new_ids)
                 if name in overrides}
        for lang, xtb in xtbs.items():
            if not xtb.exists():
                continue
            text = retarget_translations(xtb.read_text(encoding='utf-8'), lang, remap,
                                         overrides)
            write_text(xtb, text, encoding='utf-8')
        log(f'{rel}: {len(remap)} management messages reworded')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--src', required=True, type=Path, help='Chromium src/ directory')
    parser.add_argument('--only', choices=['branding', 'icons', 'install', 'android', 'linux',
                                           'strings', 'management'],
                        help='Run a single step (for testing)')
    args = parser.parse_args()
    src = args.src.resolve()
    steps = {
        'branding': brand_file,
        'icons': copy_overlay,
        'install': install_modes,
        'android': android_names,
        'linux': linux_names,
        'strings': strings,
        'management': management_strings,
    }
    for name, step in steps.items():
        if args.only in (None, name):
            step(src)


if __name__ == '__main__':
    main()
