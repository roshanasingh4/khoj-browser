#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Compile Khoj's WebUI pages (webui/) into a C++ header.

The header holds every file the pages serve, with TypeScript turned into
JavaScript, plus the English and Hindi strings. khoj_ui.cc serves them, so
Khoj needs no GRIT resource changes in Chromium.

The new tab page's background photos (webui/newtab/photos/, listed in
photos.json) are embedded as binary data in kNewTabPhotos. Android has its
own new tab page, so its builds pass --no-photos and carry none.

Usage:
  gen_webui.py --webui webui --out <dir>/khoj_webui_resources.h
               [--node <cmd...>] [--typescript <dir>] [--no-photos]
"""

import argparse
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent

# WebUI pages: page name -> C++ name. Each is served as separate files.
PAGES = {
    'newtab': 'NewTab',
    'privacy': 'Privacy',
    'guardian': 'Guardian',
    'learning': 'Learning',
    'update': 'Update',
    'welcome': 'Welcome',
    'report': 'Report',
    'exam': 'Exam',
    'blocked': 'Blocked',
    'students': 'Students',
    'reading': 'Reading',
    'data': 'Data',
}
# Strings for Khoj's native browser UI (the toolbar button and its menu):
# strings only, no page. table name -> C++ name.
STRING_TABLES = {
    'browser': 'Browser',
}
# Strings shared by every page but the new tab (the settings frame's toolbar
# and side menu, webui/shared/khoj_settings.*): merged into each page's table.
SHARED_STRINGS = 'shell'
NO_SHARED_STRINGS = {'newtab'}
SKIP = {'default_shortcuts.json'}
SERVED = {'.html', '.css', '.js', '.svg', '.json'}
CHUNK = 2000  # bytes per string literal piece; keeps every compiler happy

# New tab background photos: licences that let us ship them inside the
# browser. CC BY needs the photographer credited, which the new tab does.
# No ShareAlike or NonCommercial.
PHOTO_LICENCES = {'cc0', 'public-domain', 'cc-by-2.0', 'cc-by-3.0', 'cc-by-4.0'}
PHOTO_MAX_BYTES = 300 * 1024


def cxx_literal(data: str | bytes) -> str:
    """Returns `data` as adjacent C++ string literals (UTF-8, octal escapes).

    Bytes are written as they are, so binary data (which may hold NUL bytes)
    must be given its length explicitly, as cxx_bytes() does.
    """
    raw = data.encode('utf-8') if isinstance(data, str) else data
    pieces = []
    for start in range(0, len(raw), CHUNK):
        out = []
        for byte in raw[start:start + CHUNK]:
            ch = chr(byte)
            if ch == '\\':
                out.append('\\\\')
            elif ch == '"':
                out.append('\\"')
            elif ch == '\n':
                out.append('\\n')
            elif ch == '?':
                out.append('\\?')  # never form a trigraph
            elif 0x20 <= byte < 0x7f:
                out.append(ch)
            else:
                out.append('\\%03o' % byte)
        pieces.append('"' + ''.join(out) + '"')
    if not pieces:
        return '""'
    return '\n        '.join(pieces)


def cxx_bytes(data: bytes) -> str:
    """Returns binary `data` as a std::string_view expression."""
    return f'std::string_view(\n        {cxx_literal(data)},\n        {len(data)})'


def read_photos(webui: Path) -> tuple[list[dict], list[tuple[str, bytes]]]:
    """The new tab photos: their details for the page and their bytes."""
    folder = webui / 'newtab' / 'photos'
    listed = json.loads((folder / 'photos.json').read_text('utf-8'))
    details, files = [], []
    for entry in listed:
        name = entry.get('file', '')
        where = f'photos.json: {name or entry}'
        if not re.fullmatch(r'[a-z0-9-]+\.webp', name):
            sys.exit(f'gen_webui: {where}: file must be a lower-case .webp name')
        if entry.get('licence') not in PHOTO_LICENCES:
            sys.exit(f'gen_webui: {where}: licence must be one of '
                     f'{sorted(PHOTO_LICENCES)}')
        for key in ('title', 'place'):
            if set(entry.get(key, {})) != {'en', 'hi'}:
                sys.exit(f'gen_webui: {where}: {key} needs "en" and "hi"')
        if not entry['title']['en'] or not entry['title']['hi']:
            sys.exit(f'gen_webui: {where}: title is empty')
        if not str(entry.get('source', '')).startswith('https://'):
            sys.exit(f'gen_webui: {where}: source must be an https:// URL')
        if not entry.get('author') and not entry.get('collection'):
            sys.exit(f'gen_webui: {where}: needs an author or a collection')
        if entry['licence'].startswith('cc-by') and not entry.get('author'):
            sys.exit(f'gen_webui: {where}: CC BY photos must name the author')
        data = (folder / name).read_bytes()
        if not data.startswith(b'RIFF') or data[8:12] != b'WEBP':
            sys.exit(f'gen_webui: {where}: not a WebP file')
        if len(data) > PHOTO_MAX_BYTES:
            sys.exit(f'gen_webui: {where}: {len(data)} bytes; keep photos '
                     f'under {PHOTO_MAX_BYTES} bytes')
        details.append({k: entry[k] for k in ('file', 'title', 'place', 'author',
                                              'collection', 'licence', 'source')})
        files.append((name, data))
    if len({name for name, _ in files}) != len(files):
        sys.exit('gen_webui: photos.json lists a photo twice')
    return details, files


def transpile(ts_file: Path, js_file: Path, node: list[str],
              typescript: str | None) -> None:
    cmd = node + [str(REPO / 'scripts' / 'webui_transpile.cjs'),
                  str(ts_file), str(js_file)]
    if typescript:
        cmd.append(typescript)
    subprocess.run(cmd, check=True)
    if not js_file.exists():
        sys.exit(f'gen_webui: {ts_file.name} was not transpiled')


def page_files(webui: Path, page: str, tmp: Path, node: list[str],
               typescript: str | None) -> dict[str, str]:
    files: dict[str, str] = {}
    for f in sorted((webui / 'shared').iterdir()):
        if f.suffix in SERVED:
            files[f.name] = f.read_text(encoding='utf-8')
    for f in sorted((webui / page).iterdir()):
        if f.name in SKIP:
            continue
        if f.suffix == '.ts':
            js = tmp / (f.stem + '.js')
            transpile(f, js, node, typescript)
            files[js.name] = js.read_text(encoding='utf-8')
        elif f.suffix in SERVED:
            files[f.name] = f.read_text(encoding='utf-8')
    if not any(name.endswith('.html') for name in files):
        sys.exit(f'gen_webui: page {page} has no .html file')
    return files


def read_strings(webui: Path, table: str) -> tuple[dict, dict]:
    en = json.loads((webui / 'strings' / f'{table}.en.json').read_text('utf-8'))
    hi_path = webui / 'strings' / f'{table}.hi.json'
    hi = json.loads(hi_path.read_text('utf-8')) if hi_path.exists() else {}
    extra = set(hi) - set(en)
    if extra:
        sys.exit(f'gen_webui: {hi_path.name} has keys not in English: {extra}')
    return en, hi


def page_strings(webui: Path, page: str,
                 shared: bool = False) -> list[tuple[str, str, str]]:
    en, hi = read_strings(webui, page)
    if shared:
        shared_en, shared_hi = read_strings(webui, SHARED_STRINGS)
        clash = set(en) & set(shared_en)
        if clash:
            sys.exit(f'gen_webui: {page}.en.json reuses shared keys: {clash}')
        en = {**en, **shared_en}
        hi = {**hi, **shared_hi}
    rows = []
    for key, entry in en.items():
        hi_entry = hi.get(key, '')
        hi_text = hi_entry['text'] if isinstance(hi_entry, dict) else hi_entry
        rows.append((key, entry['text'], hi_text))
    return rows


def ncert_classes(taxonomy: dict) -> dict:
    """Subjects with NCERT topics in each class, for the new tab page."""
    order = [s['id'] for s in taxonomy['subjects']]
    by_class: dict[int, set[str]] = {}
    for topic in taxonomy['topics']:
        for number in topic['classes']:
            by_class.setdefault(number, set()).add(topic['subject'])
    used = set().union(*by_class.values()) if by_class else set()
    return {
        'classes': [{'class': number,
                     'subjects': [s for s in order if s in by_class[number]]}
                    for number in sorted(by_class)],
        'labels': {s['id']: {'en': s['en'], 'hi': s['hi']}
                   for s in taxonomy['subjects'] if s['id'] in used},
    }


def read_blocklist() -> list[str]:
    path = REPO / 'browser' / 'khoj' / 'blocklist.txt'
    domains = []
    for number, line in enumerate(path.read_text('utf-8').splitlines(), 1):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        if not re.fullmatch(r'[a-z0-9-]+(\.[a-z0-9-]+)+', line):
            sys.exit(f'gen_webui: {path.name}:{number}: not a domain: {line!r}')
        domains.append(line)
    if len(set(domains)) != len(domains):
        sys.exit(f'gen_webui: {path.name} has duplicate domains')
    return domains


def read_tracker_list() -> list[str]:
    """browser/khoj/trackers/trackers.txt (scripts/update_tracker_list.py)."""
    path = REPO / 'browser' / 'khoj' / 'trackers' / 'trackers.txt'
    domains = []
    for number, line in enumerate(path.read_text('utf-8').splitlines(), 1):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        if not re.fullmatch(r'[a-z0-9-]+(\.[a-z0-9-]+)+', line):
            sys.exit(f'gen_webui: {path.name}:{number}: not a domain: {line!r}')
        domains.append(line)
    # khoj::IsTrackerHost() looks domains up with a binary search.
    if domains != sorted(set(domains)):
        sys.exit(f'gen_webui: {path.name} is not sorted and unique; run '
                 'scripts/update_tracker_list.py')
    return domains


def read_version(name: str, parts: int) -> str:
    version = (REPO / name).read_text('utf-8').strip()
    if not re.fullmatch(r'\d+' + r'\.\d+' * (parts - 1), version):
        sys.exit(f'gen_webui: {name} is not a {parts}-part version: {version!r}')
    return version


def generate(webui: Path, node: list[str], typescript: str | None,
             photos: bool = True) -> str:
    out = [
        '// Generated by scripts/gen_webui.py from webui/. Do not edit.',
        '',
        '#ifndef CHROME_BROWSER_KHOJ_KHOJ_WEBUI_RESOURCES_H_',
        '#define CHROME_BROWSER_KHOJ_KHOJ_WEBUI_RESOURCES_H_',
        '',
        '#include <array>',
        '#include <string_view>',
        '',
        'namespace khoj {',
        '',
        'struct Resource {',
        '  std::string_view path;',
        '  std::string_view content;',
        '};',
        '',
        'struct LocalizedText {',
        '  std::string_view key;',
        '  std::string_view en;',
        '  std::string_view hi;  // Empty when there is no Hindi translation.',
        '};',
        '',
    ]
    with tempfile.TemporaryDirectory() as tmp:
        for page, name in PAGES.items():
            files = page_files(webui, page, Path(tmp), node, typescript)
            out.append(f'inline constexpr Resource k{name}Resources[] = {{')
            for path, content in files.items():
                out.append(f'    {{"{path}",\n        {cxx_literal(content)}}},')
            out.append('};')
            out.append('')
            out.append(f'inline constexpr LocalizedText k{name}Strings[] = {{')
            for key, en, hi in page_strings(
                    webui, page, shared=page not in NO_SHARED_STRINGS):
                out.append(f'    {{"{key}",\n        {cxx_literal(en)},\n'
                           f'        {cxx_literal(hi)}}},')
            out.append('};')
            out.append('')
    for table, name in STRING_TABLES.items():
        out.append(f'inline constexpr LocalizedText k{name}Strings[] = {{')
        for key, en, hi in page_strings(webui, table):
            out.append(f'    {{"{key}",\n        {cxx_literal(en)},\n'
                       f'        {cxx_literal(hi)}}},')
        out.append('};')
        out.append('')
    out.append('// Built-in blocklist (browser/khoj/blocklist.txt).')
    out.append('inline constexpr std::string_view kBuiltInBlocklist[] = {')
    for domain in read_blocklist():
        out.append(f'    "{domain}",')
    out.append('};')
    out.append('')
    out.append('// Tracker and ad network domains, sorted, for a binary search')
    out.append('// (browser/khoj/trackers/trackers.txt, docs/adr/0030).')
    out.append('inline constexpr std::string_view kTrackerDomains[] = {')
    for domain in read_tracker_list():
        out.append(f'    "{domain}",')
    out.append('};')
    out.append('')
    shortcuts = json.loads(
        (webui / 'newtab' / 'default_shortcuts.json').read_text('utf-8'))
    out.append('inline constexpr std::string_view kDefaultShortcutsJson =')
    out.append(f'    {cxx_literal(json.dumps(shortcuts, ensure_ascii=False))};')
    out.append('')
    taxonomy = json.loads(
        (REPO / 'browser' / 'khoj' / 'ncert_taxonomy.json').read_text('utf-8'))
    out.append('// NCERT subjects and topics (browser/khoj/ncert_taxonomy.json).')
    out.append('inline constexpr std::string_view kNcertTaxonomyJson =')
    out.append(f'    {cxx_literal(json.dumps(taxonomy, ensure_ascii=False, separators=(",", ":")))};')
    out.append('')
    out.append('// Subjects per NCERT class, for the new tab page (from the taxonomy).')
    out.append('inline constexpr std::string_view kNcertClassesJson =')
    out.append(f'    {cxx_literal(json.dumps(ncert_classes(taxonomy), ensure_ascii=False, separators=(",", ":")))};')
    out.append('')
    photo_details, photo_files = read_photos(webui)
    if not photos:
        photo_details, photo_files = [], []
    out.append('// New tab background photos (webui/newtab/photos/): their details')
    out.append('// for the page, and the WebP files, served by chrome://khoj-photos.')
    out.append('// Empty in Android builds, which have their own new tab page.')
    out.append('inline constexpr std::string_view kNewTabPhotosJson =')
    out.append(f'    {cxx_literal(json.dumps(photo_details, ensure_ascii=False, separators=(",", ":")))};')
    out.append(f'inline constexpr std::array<Resource, {len(photo_files)}> '
               'kNewTabPhotos = {{')
    for name, data in photo_files:
        out.append(f'    {{"{name}",\n     {cxx_bytes(data)}}},')
    out.append('}};')
    out.append('')
    out.append("// Khoj's own version (khoj_version.txt) and the Chromium it is built on.")
    out.append(f'inline constexpr char kKhojVersion[] = "{read_version("khoj_version.txt", 3)}";')
    out.append(f'inline constexpr char kChromiumVersion[] = "{read_version("chromium_version.txt", 4)}";')
    out += ['', '}  // namespace khoj', '',
            '#endif  // CHROME_BROWSER_KHOJ_KHOJ_WEBUI_RESOURCES_H_',
            '']
    return '\n'.join(out)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--webui', type=Path, default=REPO / 'webui')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--node', nargs='+',
                        help='command that runs node (default: node on PATH)')
    parser.add_argument('--typescript',
                        help='path to a TypeScript package to transpile with')
    parser.add_argument('--no-photos', action='store_true',
                        help='leave out the new tab photos (Android builds)')
    args = parser.parse_args()
    node = args.node or [shutil.which('node') or sys.exit('node not found')]
    header = generate(args.webui, node, args.typescript,
                      photos=not args.no_photos)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(header, encoding='utf-8')
    print(f'gen_webui: wrote {args.out} ({len(header)} bytes)')


if __name__ == '__main__':
    main()
