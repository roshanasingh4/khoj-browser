#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Checks that every patch in patches/series applies to the pinned Chromium.

Downloads only the files the patches touch (from Chromium's Gitiles at the
version in chromium_version.txt) and applies the series in order, so a
broken patch is caught in a minute instead of hours into a build.
"""

import base64
import re
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
GITILES = 'https://chromium.googlesource.com/chromium/src/+/{version}/{path}?format=TEXT'


def series() -> list[Path]:
    patches = []
    for line in (REPO / 'patches' / 'series').read_text().splitlines():
        line = line.strip()
        if line and not line.startswith('#'):
            patches.append(REPO / 'patches' / line)
    return patches


def fetch(version: str, path: str) -> bytes | None:
    url = GITILES.format(version=version, path=path)
    for attempt in range(4):
        try:
            with urllib.request.urlopen(url, timeout=60) as response:
                return base64.b64decode(response.read())
        except urllib.error.HTTPError as error:
            if error.code == 404:
                return None  # A file the series creates.
            if attempt == 3:
                raise
        except urllib.error.URLError:
            if attempt == 3:
                raise
        time.sleep(2 ** attempt)
    return None


def main() -> None:
    version = (REPO / 'chromium_version.txt').read_text().strip()
    patches = series()
    paths = set()
    for patch in patches:
        text = patch.read_text(encoding='utf-8')
        paths.update(re.findall(r'^--- a/(\S+)$', text, flags=re.M))
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        subprocess.run(['git', 'init', '-q'], cwd=work, check=True)
        for path in sorted(paths):
            data = fetch(version, path)
            if data is None:
                continue
            target = work / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        print(f'Fetched {len(paths)} file(s) from Chromium {version}')
        for patch in patches:
            result = subprocess.run(['git', 'apply', '--whitespace=nowarn',
                                     str(patch)], cwd=work)
            if result.returncode:
                sys.exit(f'::error::{patch.relative_to(REPO)} does not apply '
                         f'to Chromium {version}')
            print(f'OK {patch.relative_to(REPO)}')


if __name__ == '__main__':
    main()
