#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Compile Khoj's WebUI pages (webui/) into a C++ header.

The header holds every file the pages serve, with TypeScript turned into
JavaScript, plus the English and Hindi strings. khoj_ui.cc serves them and
the safety throttle uses the blocked page, so Khoj needs no GRIT resource
changes in Chromium.

Usage:
  gen_webui.py --webui webui --out <dir>/khoj_webui_resources.h
               [--node <cmd...>] [--typescript <dir>]
"""

import argparse
import base64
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
}
# Pages shown as error pages (no URL of their own): one self-contained HTML
# string with CSS and images inlined. page name -> C++ name.
INLINE_PAGES = {
    'blocked': 'Blocked',
}
# Strings for Khoj's native browser UI (the toolbar button and its menu):
# strings only, no page. table name -> C++ name.
STRING_TABLES = {
    'browser': 'Browser',
}
SKIP = {'default_shortcuts.json'}
SERVED = {'.html', '.css', '.js', '.svg', '.json'}
CHUNK = 2000  # bytes per string literal piece; keeps every compiler happy


def cxx_literal(data: str) -> str:
    """Returns `data` as adjacent C++ string literals (UTF-8, octal escapes)."""
    raw = data.encode('utf-8')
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


def page_strings(webui: Path, page: str) -> list[tuple[str, str, str]]:
    en = json.loads((webui / 'strings' / f'{page}.en.json').read_text('utf-8'))
    hi_path = webui / 'strings' / f'{page}.hi.json'
    hi = json.loads(hi_path.read_text('utf-8')) if hi_path.exists() else {}
    extra = set(hi) - set(en)
    if extra:
        sys.exit(f'gen_webui: {hi_path.name} has keys not in English: {extra}')
    rows = []
    for key, entry in en.items():
        hi_entry = hi.get(key, '')
        hi_text = hi_entry['text'] if isinstance(hi_entry, dict) else hi_entry
        rows.append((key, entry['text'], hi_text))
    return rows


def inline_page(webui: Path, page: str) -> str:
    files = {}
    for folder in ('shared', page):
        for f in (webui / folder).iterdir():
            files[f.name] = f
    html = next(f for name, f in files.items() if name.endswith('.html'))
    text = html.read_text(encoding='utf-8')

    def style(match):
        css = files[match.group(1)].read_text(encoding='utf-8')
        return f'<style>\n{css}</style>'

    def image(match):
        data = base64.b64encode(files[match.group(1)].read_bytes()).decode()
        return f'src="data:image/svg+xml;base64,{data}"'

    text = re.sub(r'<link rel="stylesheet" href="([^"]+)">', style, text)
    text = re.sub(r'src="([^"]+\.svg)"', image, text)
    if re.search(r'(href|src)="(?!data:)[^"#]+"', text):
        sys.exit(f'gen_webui: {page} still references external files')
    return text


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


def read_version(name: str, parts: int) -> str:
    version = (REPO / name).read_text('utf-8').strip()
    if not re.fullmatch(r'\d+' + r'\.\d+' * (parts - 1), version):
        sys.exit(f'gen_webui: {name} is not a {parts}-part version: {version!r}')
    return version


def generate(webui: Path, node: list[str], typescript: str | None) -> str:
    out = [
        '// Generated by scripts/gen_webui.py from webui/. Do not edit.',
        '',
        '#ifndef CHROME_BROWSER_KHOJ_KHOJ_WEBUI_RESOURCES_H_',
        '#define CHROME_BROWSER_KHOJ_KHOJ_WEBUI_RESOURCES_H_',
        '',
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
            for key, en, hi in page_strings(webui, page):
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
    for page, name in INLINE_PAGES.items():
        out.append(f'inline constexpr std::string_view k{name}PageHtml =')
        out.append(f'    {cxx_literal(inline_page(webui, page))};')
        out.append('')
        out.append(f'inline constexpr LocalizedText k{name}Strings[] = {{')
        for key, en, hi in page_strings(webui, page):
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
    args = parser.parse_args()
    node = args.node or [shutil.which('node') or sys.exit('node not found')]
    header = generate(args.webui, node, args.typescript)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(header, encoding='utf-8')
    print(f'gen_webui: wrote {args.out} ({len(header)} bytes)')


if __name__ == '__main__':
    main()
