#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Picks the kept build tree each fast test build starts from.

Full builds (build.yml) keep their finished tree as an artifact named
khoj-base-<platform> for 30 days. For each platform asked for, this finds the
newest such artifact that a trusted run made and prints the job matrix for
.github/workflows/fast-build.yml.

A run is trusted when it is a run of build.yml, started by hand
(workflow_dispatch needs write access to this repository) from a branch of
this repository. Anyone can open a pull request whose workflows upload an
artifact with the same name, so the name alone proves nothing.

The kept tree only saves time: fast builds put back the upstream copy of
every file Khoj changes before applying this checkout's changes, so the
result does not depend on which kept tree was used.
"""

import argparse
import json
import os
import sys
import urllib.request

API = 'https://api.github.com'
RUNNERS = {
    'windows': ('windows-2022', 4),
    'macos': (None, 3),   # from --macos-runner
    'android': ('ubuntu-24.04', 4),
    'android-arm': ('ubuntu-24.04', 4),
    'linux': ('ubuntu-24.04', 4),
}
GROUPS = {
    'both': ['windows', 'macos'],
    'all': ['windows', 'macos', 'linux', 'android', 'android-arm'],
}


def get(path):
    request = urllib.request.Request(API + path, headers={
        'Accept': 'application/vnd.github+json',
        'Authorization': f'Bearer {os.environ["GITHUB_TOKEN"]}',
        'X-GitHub-Api-Version': '2022-11-28',
    })
    with urllib.request.urlopen(request, timeout=60) as response:
        return json.load(response)


def trusted(run, repo):
    """Why `run` may not provide a kept tree, or None if it may."""
    if run.get('path') != '.github/workflows/build.yml':
        return f'it is a run of {run.get("path")}, not build.yml'
    if run.get('event') != 'workflow_dispatch':
        return f'it was started by {run.get("event")}, not by hand'
    if (run.get('head_repository') or {}).get('full_name') != repo:
        return 'it ran on code from another repository'
    return None


def find(repo, platform, branch, base_run, runs):
    """Returns (run id, artifact) for the newest trusted kept tree."""
    name = f'khoj-base-{platform}'
    artifacts = get(f'/repos/{repo}/actions/artifacts?name={name}&per_page=100')['artifacts']
    candidates = [a for a in artifacts if not a.get('expired')]
    if base_run:
        candidates = [a for a in candidates if str(a['workflow_run']['id']) == base_run]
    # Prefer a tree built from this branch: it shares the most code.
    candidates.sort(key=lambda a: (a['workflow_run'].get('head_branch') == branch,
                                   a['created_at']), reverse=True)
    for artifact in candidates:
        run_id = artifact['workflow_run']['id']
        if run_id not in runs:
            runs[run_id] = get(f'/repos/{repo}/actions/runs/{run_id}')
        reason = trusted(runs[run_id], repo)
        if reason is None:
            return run_id, artifact
        print(f'Skipping {name} from run {run_id}: {reason}', file=sys.stderr)
    return None, None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--platforms', required=True)
    parser.add_argument('--branch', default='')
    parser.add_argument('--base-run', default='')
    parser.add_argument('--macos-runner', default='macos-26')
    args = parser.parse_args()
    repo = os.environ['GITHUB_REPOSITORY']
    if args.base_run and not args.base_run.isdigit():
        sys.exit('base_run must be a run ID (a number)')
    platforms = GROUPS.get(args.platforms, [args.platforms])
    if any(p not in RUNNERS for p in platforms):
        sys.exit(f'Unknown platforms: {args.platforms}')

    include, missing, runs = [], [], {}
    for platform in platforms:
        run_id, artifact = find(repo, platform, args.branch, args.base_run, runs)
        if run_id is None:
            missing.append(platform)
            continue
        runner, jobs = RUNNERS[platform]
        include.append({
            'platform': platform,
            'runner': runner or args.macos_runner,
            'jobs': jobs,
            'base_run': str(run_id),
            'base_commit': runs[run_id].get('head_sha', ''),
        })
        print(f'{platform}: kept tree from run {run_id} '
              f'({runs[run_id].get("head_branch")}, {runs[run_id].get("head_sha", "")[:12]}, '
              f'{artifact["size_in_bytes"] / 2**30:.1f} GiB)', file=sys.stderr)
    if missing:
        sys.exit(f'No kept build tree for {", ".join(missing)}. Run the full build '
                 '(build.yml) once for it; kept trees last 30 days.')
    print(json.dumps({'include': include}))


if __name__ == '__main__':
    main()
