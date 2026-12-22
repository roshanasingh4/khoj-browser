#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Puts a content fingerprint on the site's stylesheet and script links.

`styles.css` becomes `styles.css?v=<hash>`. Browsers and hosting caches keep
old copies of these files, and a new page with an old stylesheet looks broken.
A changed file gets a new address, so an old copy is never used.

Run it after changing any .css or .js file in site/. `--check` (lint.yml)
fails when a fingerprint is out of date.
"""

import argparse
import hashlib
import re
import sys
from pathlib import Path

SITE = Path(__file__).resolve().parent.parent / 'site'
LINK = re.compile(r'((?:href|src)=")([\w-]+\.(?:css|js))(?:\?v=[0-9a-f]*)?(")')


def stamp(text, site):
    def replace(match):
        digest = hashlib.sha256((site / match[2]).read_bytes()).hexdigest()[:10]
        return f'{match[1]}{match[2]}?v={digest}{match[3]}'
    return LINK.sub(replace, text)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    stale = []
    for page in sorted(SITE.glob('*.html')):
        old = page.read_text(encoding='utf-8')
        new = stamp(old, SITE)
        if new == old:
            continue
        stale.append(page.name)
        if not args.check:
            page.write_text(new, encoding='utf-8', newline='\n')
    if args.check and stale:
        sys.exit(f'error: out of date in {", ".join(stale)}; run python3 scripts/stamp_site.py')
    print('site fingerprints: ' + (f'updated {", ".join(stale)}' if stale else 'up to date'))


if __name__ == '__main__':
    main()
