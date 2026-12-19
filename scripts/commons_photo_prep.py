#!/usr/bin/env python3
# Copyright 2026 The Khoj Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Prepares shortlisted Commons photos as new tab photo candidates.

Reads the list written by commons_photos.py and the titles in
commons_photo_shortlist.txt, downloads each original, crops it to 3:2,
scales it to 1920x1280 and saves a WebP small enough for gen_webui.py
(under 300 KB). Also writes candidates.json with each file's credit
details. A person still chooses which candidates go into the browser.

Runs from the commons-photos workflow. Needs Pillow.

    python3 scripts/commons_photo_prep.py --list commons-photos.json \\
        --shortlist scripts/commons_photo_shortlist.txt --out candidates
"""

import argparse
import io
import json
import re
import time
import urllib.request
from pathlib import Path

from PIL import Image, ImageOps

USER_AGENT = ('KhojBrowserWallpaperCurator/1.0 '
              '(https://github.com/roshanasingh4/khoj-browser)')
SIZE = (1920, 1280)
MAX_BYTES = 290 * 1024  # gen_webui.py allows 300 KB


def slug(title):
    name = re.sub(r'\.[a-z]+$', '', title.removeprefix('File:'), flags=re.I)
    name = re.sub(r'[^a-z0-9]+', '-', name.lower()).strip('-')
    return name[:48].rstrip('-')


def fetch(url):
    for attempt in range(4):
        req = urllib.request.Request(url, headers={'User-Agent': USER_AGENT})
        try:
            with urllib.request.urlopen(req, timeout=180) as resp:
                return resp.read()
        except urllib.error.HTTPError as e:
            if e.code == 429 and attempt < 3:
                time.sleep(30 * (attempt + 1))
                continue
            raise


def to_webp(raw):
    img = ImageOps.exif_transpose(Image.open(io.BytesIO(raw))).convert('RGB')
    img = ImageOps.fit(img, SIZE, Image.Resampling.LANCZOS, centering=(0.5, 0.5))
    for quality in (80, 74, 68, 62, 56, 50):
        buf = io.BytesIO()
        img.save(buf, 'WEBP', quality=quality, method=6)
        if buf.tell() <= MAX_BYTES:
            return buf.getvalue(), quality
    raise ValueError('could not get under the size limit')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--list', required=True)
    ap.add_argument('--shortlist', required=True)
    ap.add_argument('--out', required=True)
    args = ap.parse_args()

    listed = {p['title']: p for p in
              json.loads(Path(args.list).read_text('utf-8'))}
    titles = [line.strip() for line in
              Path(args.shortlist).read_text('utf-8').splitlines()
              if line.strip() and not line.startswith('#')]
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    done = []
    for title in titles:
        photo = listed.get(title)
        if not photo:
            print(f'skip (not in the list): {title}')
            continue
        try:
            data, quality = to_webp(fetch(photo['original']))
        except Exception as e:  # keep going; report at the end
            print(f'skip ({e}): {title}')
            continue
        name = slug(title) + '.webp'
        (out / name).write_bytes(data)
        done.append(dict(photo, file=name, webp_quality=quality,
                         webp_bytes=len(data)))
        print(f'{name}: {len(data) // 1024} KB at quality {quality}')
        time.sleep(2)  # be gentle
    (out / 'candidates.json').write_text(
        json.dumps(done, ensure_ascii=False, indent=1), 'utf-8')
    print(f'{len(done)} of {len(titles)} prepared')


if __name__ == '__main__':
    main()
