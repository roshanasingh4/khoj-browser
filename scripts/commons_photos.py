#!/usr/bin/env python3
# Copyright 2026 The Khoj Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Lists photos of India on Wikimedia Commons that could become new tab
wallpapers.

Only photos whose licence lets Khoj ship them inside the browser are kept:
CC0, public domain and CC BY (not ShareAlike, not NonCommercial). Photos with
extra restrictions, such as personality rights, are skipped. The result is a
JSON list for a person to choose from; nothing is added to the browser
automatically.

Runs from the commons-photos workflow, because Commons rate-limits some
shared cloud addresses. Uses only the standard library.

    python3 scripts/commons_photos.py --out photos.json
"""

import argparse
import html
import json
import re
import sys
import time
import urllib.parse
import urllib.request

API = 'https://commons.wikimedia.org/w/api.php'
USER_AGENT = ('KhojBrowserWallpaperCurator/1.0 '
              '(https://github.com/roshanasingh4/khoj-browser)')

# Curated categories first: reviewers have already checked their quality.
CATEGORIES = [
    'Featured pictures of India',
    'Quality images of India',
    'Valued images of India',
]

MIN_WIDTH = 2400
MIN_ASPECT = 1.35  # landscape only, the new tab is wider than it is tall
MAX_SUBCATEGORY_DEPTH = 2


def api(params, retries=5):
    params = dict(params, format='json', formatversion='2', maxlag='5')
    url = API + '?' + urllib.parse.urlencode(params)
    for attempt in range(retries):
        req = urllib.request.Request(url, headers={'User-Agent': USER_AGENT})
        try:
            with urllib.request.urlopen(req, timeout=60) as resp:
                data = json.load(resp)
        except urllib.error.HTTPError as e:
            if e.code in (429, 503) and attempt + 1 < retries:
                wait = int(e.headers.get('Retry-After') or 0) or 30 * (attempt + 1)
                print(f'HTTP {e.code}, waiting {wait}s', file=sys.stderr)
                time.sleep(wait)
                continue
            raise
        if data.get('error', {}).get('code') == 'maxlag':
            time.sleep(10)
            continue
        time.sleep(1)  # be gentle
        return data
    raise RuntimeError('Commons API kept refusing: ' + url)


def subcategories(title):
    out, cont = [], {}
    while True:
        data = api(dict(action='query', list='categorymembers',
                        cmtitle='Category:' + title, cmtype='subcat',
                        cmlimit='500', **cont))
        out += [m['title'].removeprefix('Category:')
                for m in data['query']['categorymembers']]
        if 'continue' not in data:
            return out
        cont = data['continue']


def plain(text):
    text = re.sub(r'<[^>]+>', '', text or '')
    return re.sub(r'\s+', ' ', html.unescape(text)).strip()


def licence_ok(short):
    s = short.lower().replace('-', ' ')
    if 'nc' in s.split() or 'nd' in s.split() or 'sa' in s.split():
        return False
    return (s.startswith('cc0') or s.startswith('public domain') or
            s == 'pd' or re.fullmatch(r'cc by( \d(\.\d)?)?', s) is not None)


def files_in(category):
    cont = {}
    while True:
        data = api(dict(action='query', generator='categorymembers',
                        gcmtitle='Category:' + category, gcmtype='file',
                        gcmlimit='100', prop='imageinfo',
                        iiprop='url|size|mime|extmetadata',
                        iiurlwidth='2560', **cont))
        for page in data.get('query', {}).get('pages', []):
            yield page
        if 'continue' not in data:
            return
        cont = data['continue']


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out', required=True)
    ap.add_argument('--limit', type=int, default=400,
                    help='stop after this many suitable photos')
    args = ap.parse_args()

    cats, seen_cats = [], set()
    for c in CATEGORIES:
        frontier = [(c, 0)]
        while frontier:
            name, depth = frontier.pop(0)
            if name in seen_cats:
                continue
            seen_cats.add(name)
            cats.append(name)
            if depth < MAX_SUBCATEGORY_DEPTH:
                frontier += [(s, depth + 1) for s in subcategories(name)]

    results, seen = [], set()
    checked = 0
    for cat in cats:
        for page in files_in(cat):
            title = page['title']
            if title in seen or not page.get('imageinfo'):
                continue
            seen.add(title)
            checked += 1
            info = page['imageinfo'][0]
            meta = {k: v.get('value', '') for k, v in
                    (info.get('extmetadata') or {}).items()}
            w, h = info.get('width', 0), info.get('height', 0)
            if info.get('mime') not in ('image/jpeg', 'image/png'):
                continue
            if w < MIN_WIDTH or not h or w / h < MIN_ASPECT:
                continue
            short = plain(meta.get('LicenseShortName'))
            if not licence_ok(short):
                continue
            if plain(meta.get('Restrictions')):
                continue
            results.append({
                'title': title,
                'page': info.get('descriptionurl'),
                'original': info.get('url'),
                'thumb_2560': info.get('thumburl'),
                'width': w,
                'height': h,
                'licence': short,
                'licence_url': plain(meta.get('LicenseUrl')),
                'artist': plain(meta.get('Artist')),
                'credit': plain(meta.get('Credit')),
                'object_name': plain(meta.get('ObjectName')),
                'description': plain(meta.get('ImageDescription'))[:400],
                'category': cat,
            })
            if len(results) >= args.limit:
                break
        if len(results) >= args.limit:
            break

    with open(args.out, 'w', encoding='utf-8') as f:
        json.dump(results, f, ensure_ascii=False, indent=1)
    print(f'{len(cats)} categories, {checked} files checked, '
          f'{len(results)} suitable photos written to {args.out}')


if __name__ == '__main__':
    main()
