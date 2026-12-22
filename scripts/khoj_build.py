#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
#
# The staged "build until the CI deadline, checkpoint, resume" approach is
# adapted from ungoogled-chromium-windows and ungoogled-chromium-macos
# (BSD-3-Clause, Copyright (c) The ungoogled-chromium Authors).
"""Khoj build driver.

Fetches the pinned Chromium source with upstream depot_tools, applies Khoj's
patches, configures GN, and runs a time-boxed ninja build so that free CI
runners can build Chromium across several chained jobs.

Commands (run in order on the first CI stage; later stages run unpack/build):
  fetch      Clone depot_tools and the pinned Chromium source, run hooks.
  patch      Apply patches listed in patches/series.
  refresh    Update a kept build's tree to this checkout (fast test builds).
  configure  Write out/Default/args.gn and run `gn gen`.
  build      Run ninja until finished or until the deadline is reached.
  pack       Archive the source + build tree as a checkpoint.
  unpack     Restore a checkpoint archive.
  package    Produce the distributable browser from a finished build.
"""

import argparse
import base64
import hashlib
import json
import os
import platform
import re
import shutil
import signal
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
IS_WIN = sys.platform == 'win32'
IS_MAC = sys.platform == 'darwin'
# The machine running the build.
PLATFORM = 'windows' if IS_WIN else 'macos' if IS_MAC else 'linux'
# What is built: windows, macos and linux natively; android (arm64) and
# android-arm (32-bit, for budget phones) on a Linux host.
# Set with --target or KHOJ_TARGET (scripts/ci/prepare_runner.sh sets it).
TARGET = PLATFORM

EXIT_TIMEOUT = 124  # build stopped at the deadline; resume in the next stage
CHROMIUM_GIT = 'https://chromium.googlesource.com/chromium/src.git'
DEPOT_TOOLS_GIT = 'https://chromium.googlesource.com/chromium/tools/depot_tools.git'
BUILD_TARGETS = {
    'windows': ['chrome', 'mini_installer'],
    'macos': ['chrome'],
    'android': ['chrome_public_apk'],
    'android-arm': ['chrome_public_apk'],
    # The browser and its .deb installer (chrome/installer/linux).
    'linux': ['chrome', 'chrome/installer/linux:stable_deb'],
}
GCLIENT_TARGET_OS = {'windows': 'win', 'macos': 'mac', 'android': 'android',
                     'android-arm': 'android', 'linux': 'linux'}


def is_android():
    return TARGET in ('android', 'android-arm')


def log(msg):
    print(f'[khoj {time.strftime("%H:%M:%S")}] {msg}', flush=True)


def run(cmd, cwd=None, env=None, check=True):
    log('$ ' + ' '.join(str(c) for c in cmd))
    return subprocess.run([str(c) for c in cmd], cwd=cwd, env=env, check=check)


def chromium_version():
    version = (REPO / 'chromium_version.txt').read_text().strip()
    if not re.fullmatch(r'\d+\.\d+\.\d+\.\d+', version):
        sys.exit(f'Invalid chromium_version.txt: {version!r}')
    return version


def paths(workdir):
    workdir = Path(workdir).resolve()
    return workdir, workdir / 'depot_tools', workdir / 'src', workdir / 'src' / 'out' / 'Default'


def tool_env(depot_tools):
    env = dict(os.environ)
    env['PATH'] = str(depot_tools) + os.pathsep + env['PATH']
    env['DEPOT_TOOLS_UPDATE'] = '0'          # stay on the pinned depot_tools
    env['DEPOT_TOOLS_METRICS'] = '0'         # no depot_tools telemetry
    env['DEPOT_TOOLS_REPORT_BUILD'] = '0'
    env['GCLIENT_SUPPRESS_GIT_VERSION_WARNING'] = '1'
    if IS_WIN:
        env['DEPOT_TOOLS_WIN_TOOLCHAIN'] = '0'  # use the runner's Visual Studio
    return env


def disk_report(label, workdir):
    target = Path(workdir)
    while not target.exists():
        target = target.parent
    usage = shutil.disk_usage(target)
    log(f'disk [{label}] free={usage.free / 2**30:.1f} GiB total={usage.total / 2**30:.1f} GiB')


def depot_tools_revision(version):
    """Reads the depot_tools commit pinned by Chromium's own DEPS file."""
    url = f'https://chromium.googlesource.com/chromium/src/+/refs/tags/{version}/DEPS?format=TEXT'
    with urllib.request.urlopen(url, timeout=60) as resp:
        deps = base64.b64decode(resp.read()).decode()
    match = re.search(r"depot_tools\.git'\s*\+\s*'@'\s*\+\s*'([0-9a-f]{40})'", deps)
    if not match:
        sys.exit('Could not find the depot_tools revision in DEPS')
    return match.group(1)


def git_fetch_pinned(url, dest, ref):
    dest.mkdir(parents=True, exist_ok=True)
    if not (dest / '.git').exists():
        run(['git', 'init', '-q'], cwd=dest)
        run(['git', 'remote', 'add', 'origin', url], cwd=dest)
    run(['git', 'fetch', '--depth=1', 'origin', ref], cwd=dest)
    run(['git', 'checkout', '-q', '--force', 'FETCH_HEAD'], cwd=dest)


def cmd_fetch(args):
    workdir, depot_tools, src, _ = paths(args.workdir)
    version = chromium_version()
    disk_report('before fetch', workdir)

    dt_rev = depot_tools_revision(version)
    log(f'Chromium {version}, depot_tools {dt_rev}')
    git_fetch_pinned(DEPOT_TOOLS_GIT, depot_tools, dt_rev)
    env = tool_env(depot_tools)
    if IS_WIN:
        # First run bootstraps depot_tools' own Python and Git.
        run([depot_tools / 'gclient.bat', '--version'], env=env)

    git_fetch_pinned(CHROMIUM_GIT, src, f'refs/tags/{version}')

    target_os = GCLIENT_TARGET_OS[TARGET]
    # Android also needs the Linux host's dependencies, so only native
    # builds restrict the checkout to the target OS.
    target_os_only = 'False' if is_android() else 'True'
    # 32-bit Android counts as a low-end device, and Chromium's release
    # build for it expects Google's AFDO profile (a compile-time speed
    # profile; nothing from it reaches users' devices or sends data).
    pgo_profiles = 'True' if TARGET == 'android-arm' else 'False'
    (workdir / '.gclient').write_text(f'''solutions = [
  {{
    "name": "src",
    "url": "{CHROMIUM_GIT}",
    "managed": False,
    "custom_deps": {{
      "src/third_party/angle/third_party/VK-GL-CTS/src": None,
    }},
    "custom_vars": {{
      "checkout_pgo_profiles": {pgo_profiles},
    }},
  }},
]
target_os = ["{target_os}"]
target_os_only = {target_os_only}
''')
    gclient = depot_tools / ('gclient.bat' if IS_WIN else 'gclient')
    run([gclient, 'sync', '--no-history', '--force', '--reset', '--delete_unversioned_trees',
         '--jobs', '8'], cwd=workdir, env=env)
    disk_report('after fetch', workdir)


def read_series():
    series = REPO / 'patches' / 'series'
    for line in series.read_text().splitlines():
        line = line.strip()
        if line and not line.startswith('#'):
            yield REPO / 'patches' / line


def apply_khoj(src):
    """Applies everything Khoj changes in a Chromium tree."""
    patches = list(read_series())
    log(f'{len(patches)} patch(es) in series')
    for patch in patches:
        if not patch.is_file():
            sys.exit(f'Missing patch listed in series: {patch}')
        # --check first so a conflicting patch never applies partially.
        run(['git', 'apply', '--check', '--whitespace=nowarn', patch], cwd=src)
        run(['git', 'apply', '--whitespace=nowarn', patch], cwd=src)
    branding = REPO / 'scripts' / 'apply_branding.py'
    if branding.exists():
        run([sys.executable, branding, '--src', src])
    add_webui(src)
    write_safe_browsing_key(src)
    if TARGET == 'macos':
        write_mac_asset_catalog(src)


def cmd_patch(args):
    workdir, _, src, _ = paths(args.workdir)
    if not (src / '.git').exists():
        sys.exit(f'{src} is not a fresh checkout; use refresh on a kept build')
    before = git_changes(src)
    saved = {}
    for rel in before:
        if (src / rel).is_file():
            saved[rel] = (src / rel).read_bytes()
    apply_khoj(src)
    save_khoj_state(workdir, src, before, saved)


# What Khoj changed in the tree, kept with the build so a later fast build
# (refresh) can put the upstream files back before applying newer changes.
STATE_DIR = 'khoj-state'


def git_changes(src):
    """{path: status} for files git sees as changed or new in Chromium's src."""
    out = subprocess.run(['git', 'status', '--porcelain=v1', '-z', '--no-renames',
                          '--untracked-files=all'],
                         cwd=src, check=True, capture_output=True).stdout
    changes = {}
    for entry in out.split(b'\0'):
        if len(entry) > 3 and not entry.endswith(b'/'):
            changes[entry[3:].decode('utf-8')] = entry[:2].decode('ascii')
    return changes


def git_blobs(src, paths_):
    """Reads the committed content of files with one `git cat-file --batch`."""
    request = ''.join(f'HEAD:{p}\n' for p in paths_).encode('utf-8')
    out = subprocess.run(['git', 'cat-file', '--batch'], cwd=src, input=request,
                         check=True, capture_output=True).stdout
    blobs, pos = {}, 0
    for rel in paths_:
        end = out.index(b'\n', pos)
        header = out[pos:end].split()
        pos = end + 1
        if header[-1] == b'missing':
            continue
        size = int(header[2])
        blobs[rel] = out[pos:pos + size]
        pos += size + 1
    return blobs


def save_khoj_state(workdir, src, before, saved):
    """Records the upstream copy of every file Khoj changed or added.

    `before` and `saved` describe the tree just before Khoj's changes (gclient
    hooks leave a few generated files). A file is Khoj's if it changed then.
    """
    after = git_changes(src)
    changed = {}   # path -> upstream bytes (None = file did not exist)
    for rel in after.keys() | before.keys():
        path = src / rel
        if rel in before:
            old = saved.get(rel)
            now = path.read_bytes() if path.is_file() else None
            if old != now:
                changed[rel] = old
        elif after[rel] == '??':
            changed[rel] = None
        else:
            changed[rel] = b''   # filled from git below
    committed = git_blobs(src, sorted(r for r, v in changed.items() if v == b''))
    for rel, value in list(changed.items()):
        if value == b'':
            changed[rel] = committed.get(rel)
    state = workdir / STATE_DIR
    if state.exists():
        shutil.rmtree(state)
    upstream = state / 'upstream'
    for rel, data in changed.items():
        if data is not None:
            target = upstream / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
    manifest = {
        'workdir': workdir.as_posix(),
        'khoj_commit': os.environ.get('GITHUB_SHA', ''),
        'chromium_version': chromium_version(),
        'target': TARGET,
        'changed': sorted(r for r, v in changed.items() if v is not None),
        'added': sorted(r for r, v in changed.items() if v is None),
    }
    (state / 'manifest.json').write_text(json.dumps(manifest, indent=1) + '\n')
    log(f'recorded {len(manifest["changed"])} changed and {len(manifest["added"])} '
        f'added file(s) for fast builds')


def cmd_refresh(args):
    """Brings a kept build's tree up to date with this checkout of Khoj.

    Puts back the upstream copy of every file Khoj changed, applies Khoj's
    current changes, then gives each file whose content ended up the same its
    old timestamp, so ninja rebuilds only what really changed.
    """
    workdir, _, src, _ = paths(args.workdir)
    manifest_path = workdir / STATE_DIR / 'manifest.json'
    if not manifest_path.is_file():
        sys.exit('This build has no khoj-state; it cannot be refreshed')
    manifest = json.loads(manifest_path.read_text())
    if manifest['chromium_version'] != chromium_version():
        sys.exit(f'The kept build is Chromium {manifest["chromium_version"]}; this checkout '
                 f'needs {chromium_version()}. Run a full build.')
    if manifest['target'] != TARGET:
        sys.exit(f'The kept build is for {manifest["target"]}, not {TARGET}')
    if Path(manifest['workdir']) != workdir:
        sys.exit(f'The kept build was made in {manifest["workdir"]}, not {workdir}; '
                 'ninja would rebuild everything')
    log(f'refreshing a build of Khoj {manifest["khoj_commit"][:12] or "(unknown)"}')

    def digest(path):
        return hashlib.sha256(path.read_bytes()).digest()

    known = manifest['changed'] + manifest['added']
    before = {}
    for rel in known:
        path = src / rel
        if path.is_file():
            before[rel] = (digest(path), path.stat().st_mtime_ns)
    upstream = workdir / STATE_DIR / 'upstream'
    for rel in manifest['changed']:
        (src / rel).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(upstream / rel, src / rel)
    for rel in manifest['added']:
        (src / rel).unlink(missing_ok=True)

    apply_khoj(src)

    kept = rebuilt = 0
    for rel, (old_digest, old_mtime) in before.items():
        path = src / rel
        if not path.is_file():
            continue
        if digest(path) == old_digest:
            stat = path.stat()
            os.utime(path, ns=(stat.st_atime_ns, old_mtime))
            kept += 1
        else:
            rebuilt += 1
            log(f'changed: {rel}')
    log(f'{kept} file(s) unchanged, {rebuilt} changed from the kept build '
        '(plus any newly changed files)')


def write_mac_asset_catalog(src):
    """Compiles Khoj's macOS app icon catalog (Assets.car) with Xcode's actool.

    Every other icon is committed in branding/overlay/; this one can only be
    made on a Mac, so it is built here from branding/mac/AppIcon.appiconset.
    """
    sys.path.insert(0, str(REPO / 'scripts'))
    import make_icons
    dest = src / 'chrome' / 'app' / 'theme' / 'chromium' / 'mac' / 'Assets.car'
    if not dest.exists():
        sys.exit(f'Assets.car not found upstream: {dest}')
    make_icons.compile_asset_catalog(dest)
    log('macOS Assets.car rebuilt from the Khoj logo')


SB_KEY_HEADER = 'components/safe_browsing/core/browser/db/khoj_safe_browsing_key.h'


def write_safe_browsing_key(src):
    """Writes the header patch 0007 reads Safe Browsing's API key from.

    The key comes from the KHOJ_SAFE_BROWSING_API_KEY secret and is never
    logged. Without it Safe Browsing cannot download its lists, so packaging
    records that and the release workflow refuses such a build.
    """
    key = os.environ.get('KHOJ_SAFE_BROWSING_API_KEY', '').strip()
    if key and not re.fullmatch(r'[A-Za-z0-9_-]{20,100}', key):
        sys.exit('KHOJ_SAFE_BROWSING_API_KEY does not look like a Google API key')
    if not key:
        log('warning: KHOJ_SAFE_BROWSING_API_KEY is not set; Safe Browsing will not work '
            'in this build, and it cannot be released')
    (src / SB_KEY_HEADER).write_text(
        '// Generated by scripts/khoj_build.py. Do not edit.\n'
        '#ifndef COMPONENTS_SAFE_BROWSING_CORE_BROWSER_DB_KHOJ_SAFE_BROWSING_KEY_H_\n'
        '#define COMPONENTS_SAFE_BROWSING_CORE_BROWSER_DB_KHOJ_SAFE_BROWSING_KEY_H_\n\n'
        'namespace khoj {\n'
        '// Key for Google Safe Browsing only (no other Google API).\n'
        f'inline constexpr char kSafeBrowsingApiKey[] = "{key}";\n'
        '}  // namespace khoj\n\n'
        '#endif  // COMPONENTS_SAFE_BROWSING_CORE_BROWSER_DB_KHOJ_SAFE_BROWSING_KEY_H_\n',
        encoding='ascii', newline='\n')
    log(f'Safe Browsing key {"written" if key else "left empty"}')


def safe_browsing_ready(src):
    """True when this build's Safe Browsing can download its lists."""
    if is_android():
        # Android checks pages through Google Play services' private code,
        # which Chromium builds lack (docs/adr/0015), so the key does not help.
        return False
    header = src / SB_KEY_HEADER
    return header.is_file() and re.search(r'kSafeBrowsingApiKey\[\] = "[^"]+"',
                                          header.read_text(encoding='ascii')) is not None


def add_webui(src):
    """Copies Khoj's own code into the tree and generates its resources."""
    for repo_dir, tree_dir in (('browser/khoj', 'chrome/browser/khoj'),
                               ('browser/webui/khoj',
                                'chrome/browser/ui/webui/khoj')):
        dest = src / tree_dir
        if dest.exists():
            shutil.rmtree(dest)
        shutil.copytree(REPO / repo_dir, dest,
                        ignore=shutil.ignore_patterns('*.txt'))
    dest = src / 'chrome' / 'browser' / 'khoj'
    # Chromium's own node and TypeScript (fetched by gclient from DEPS).
    node = [sys.executable, src / 'third_party' / 'node' / 'node.py']
    typescript = src / 'third_party' / 'node' / 'node_modules' / 'typescript'
    if not typescript.is_dir():
        sys.exit(f'TypeScript not found at {typescript}')
    # Android has its own new tab page, so it carries no new tab photos.
    no_photos = ['--no-photos'] if is_android() else []
    run([sys.executable, REPO / 'scripts' / 'gen_webui.py',
         '--webui', REPO / 'webui',
         '--out', dest / 'khoj_webui_resources.h',
         '--node', *node, '--typescript', typescript, *no_photos])


def gn_binary(src):
    """The gn binary that gclient installed from DEPS (the depot_tools gn
    wrapper needs depot_tools' self-bootstrap, which is disabled here)."""
    return src / 'buildtools' / {'windows': 'win/gn.exe', 'macos': 'mac/gn',
                                 'linux': 'linux64/gn'}[PLATFORM]


def ensure_host_deps(src):
    """Installs the Linux packages an Android or Linux build needs (once per runner)."""
    if not (is_android() or TARGET == 'linux') or os.environ.get('CI') != 'true':
        return
    marker = Path('/tmp/khoj-host-deps-installed')
    if marker.exists():
        return
    platform_flag = '--android' if is_android() else '--no-android'
    run(['sudo', sys.executable, src / 'build' / 'install-build-deps.py',
         platform_flag, '--no-prompt', '--no-arm', '--no-chromeos-fonts',
         '--no-nacl', '--no-syms'])
    marker.touch()


def cmd_configure(args):
    _, depot_tools, src, out = paths(args.workdir)
    gn_args = (REPO / 'flags' / 'common.gn').read_text() + '\n'
    gn_args += (REPO / 'flags' / f'{TARGET}.gn').read_text()
    out.mkdir(parents=True, exist_ok=True)
    (out / 'args.gn').write_text(gn_args)
    ensure_host_deps(src)
    run([gn_binary(src), 'gen', out], cwd=src, env=tool_env(depot_tools))


def interrupt(proc):
    """Stops ninja gracefully so its build log stays consistent for resuming."""
    try:
        if IS_WIN:
            proc.send_signal(signal.CTRL_BREAK_EVENT)
        else:
            os.killpg(proc.pid, signal.SIGINT)
        proc.wait(timeout=600)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()


def cmd_build(args):
    _, depot_tools, src, out = paths(args.workdir)
    ninja = src / 'third_party' / 'ninja' / ('ninja.exe' if IS_WIN else 'ninja')
    cmd = [str(ninja), '-C', str(out), '-j', str(args.jobs)] + BUILD_TARGETS[TARGET]
    ensure_host_deps(src)
    remaining = args.deadline - time.time() if args.deadline else None
    log(f'build: {" ".join(cmd)}; time left: '
        f'{"unlimited" if remaining is None else f"{remaining / 60:.0f} min"}')
    if remaining is not None and remaining < 300:
        log('Less than 5 minutes left; skipping to checkpoint')
        return EXIT_TIMEOUT

    kwargs = {}
    if IS_WIN:
        kwargs['creationflags'] = subprocess.CREATE_NEW_PROCESS_GROUP
    else:
        kwargs['start_new_session'] = True
    started = time.time()
    proc = subprocess.Popen(cmd, cwd=src, env=tool_env(depot_tools), **kwargs)
    try:
        code = proc.wait(timeout=remaining)
    except subprocess.TimeoutExpired:
        log('Deadline reached; stopping ninja for checkpoint')
        interrupt(proc)
        log(f'compiled for {(time.time() - started) / 60:.0f} min this stage')
        return EXIT_TIMEOUT
    log(f'ninja exited {code} after {(time.time() - started) / 60:.0f} min')
    return 0 if code == 0 else 1


# Files Khoj adds or patches that only exist in desktop builds.
DESKTOP_ONLY_SOURCES = {
    'chrome/browser/khoj/khoj_toolbar.cc',
    'chrome/browser/ui/browser_actions.cc',
    'chrome/browser/ui/startup/startup_browser_creator_impl.cc',
    # Customize toolbar side panel (patch 0014); Android has no toolbar
    # customisation.
    'chrome/browser/ui/webui/side_panel/customize_chrome/customize_toolbar/'
    'customize_toolbar_handler.cc',
    # Desktop startup infobars and Settings (patches 0017, 0018); Android
    # has its own settings.
    'chrome/browser/ui/startup/infobar_utils.cc',
    'chrome/browser/ui/webui/settings/settings_localized_strings_provider.cc',
    # About Khoj's update check (browser/webui/khoj/BUILD.gn, desktop only).
    'chrome/browser/ui/webui/khoj/khoj_version_updater.cc',
    # Learning-aware tab memory saver (ADR 0031); Android keeps its own tabs.
    'chrome/browser/khoj/khoj_tab_memory.cc',
}

# Files Khoj patches that only exist in Android builds.
ANDROID_ONLY_SOURCES = {
    # 32-bit app on a translated device (patch 0032).
    'base/android/jni_android.cc',
}


def khoj_sources():
    """Chromium-relative paths of every C++ file Khoj adds or patches."""
    files = set()
    for repo_dir, tree_dir in (('browser/khoj', 'chrome/browser/khoj'),
                               ('browser/webui/khoj',
                                'chrome/browser/ui/webui/khoj')):
        for f in (REPO / repo_dir).glob('*.cc'):
            files.add(f'{tree_dir}/{f.name}')
    for patch in read_series():
        files.update(re.findall(r'^\+\+\+ b/(\S+\.(?:cc|mm))$',
                                patch.read_text(encoding='utf-8'), flags=re.M))
    if is_android():
        files -= DESKTOP_ONLY_SOURCES
    else:
        files -= ANDROID_ONLY_SOURCES
    if TARGET != 'macos':
        # Objective-C++ files (patch 0015's Keychain name) build on macOS
        # only, which the compile check does not cover.
        files = {f for f in files if not f.endswith('.mm')}
    return sorted(files)


def cmd_check(args):
    """Compiles only Khoj's own and patched C++ files (fast CI check)."""
    _, depot_tools, src, out = paths(args.workdir)
    gn = gn_binary(src)
    env = tool_env(depot_tools)
    ensure_host_deps(src)
    objects = []
    for source in khoj_sources():
        result = subprocess.run([str(gn), 'outputs', str(out), f'//{source}'],
                                cwd=src, env=env, capture_output=True, text=True)
        outputs = [line.strip() for line in result.stdout.splitlines()
                   if line.strip().endswith(('.o', '.obj'))]
        # gn also lists copies built by secondary toolchains (on Android, the
        # 32-bit android_clang_arm one). The browser never builds those, and
        # they need Google's AFDO profile, which Khoj does not download. Keep
        # the default toolchain's objects, whose paths start with obj/.
        outputs = [o for o in outputs if o.startswith('obj/')] or outputs
        if result.returncode or not outputs:
            sys.exit(f'No object file for {source} (is it in a BUILD.gn?)\n'
                     f'{result.stdout}{result.stderr}')
        objects += outputs
    log(f'compiling {len(objects)} object file(s): {" ".join(objects)}')
    ninja = src / 'third_party' / 'ninja' / ('ninja.exe' if IS_WIN else 'ninja')
    started = time.time()
    code = run([ninja, '-C', out, '-j', str(args.jobs), '-k', '0', *objects], cwd=src,
               env=env, check=False).returncode
    log(f'ninja exited {code} after {(time.time() - started) / 60:.0f} min')
    return 0 if code == 0 else 1


def sha256(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as handle:
        for block in iter(lambda: handle.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def cmd_pack(args):
    workdir, _, _, _ = paths(args.workdir)
    archive = Path(args.output).resolve()
    archive.parent.mkdir(parents=True, exist_ok=True)
    disk_report('before pack', workdir)
    parts = ['src', 'depot_tools', '.gclient']
    if (workdir / STATE_DIR).is_dir():
        parts.append(STATE_DIR)
    if IS_WIN:
        # Same format the ungoogled-chromium Windows CI uses; .git folders are not
        # needed after the first stage.
        run(['7z', 'a', '-tzip', '-mx=3', '-mtc=on', '-snl', '-xr!.git', archive,
             *parts], cwd=workdir)
    else:
        tar = subprocess.Popen(['tar', '--exclude=.git', '-cf', '-', *parts],
                               cwd=workdir, stdout=subprocess.PIPE)
        subprocess.run(['zstd', '-T0', '-6', '-q', '-o', str(archive)], stdin=tar.stdout, check=True)
        if tar.wait() != 0:
            sys.exit('tar failed')
    (archive.parent / (archive.name + '.sha256')).write_text(sha256(archive) + '\n')
    # A kept build must be unpacked at the same path (ninja's records use it).
    (archive.parent / (archive.name + '.workdir')).write_text(workdir.as_posix() + '\n')
    log(f'checkpoint {archive.name}: {archive.stat().st_size / 2**30:.2f} GiB')


def cmd_unpack(args):
    workdir, _, _, _ = paths(args.workdir)
    archive = Path(args.input).resolve()
    expected = (archive.parent / (archive.name + '.sha256')).read_text().strip()
    if sha256(archive) != expected:
        sys.exit('Checkpoint checksum mismatch')
    workdir.mkdir(parents=True, exist_ok=True)
    if IS_WIN:
        # Chromium's tree has relative symlinks that climb out of their folder
        # (node_modules/.bin, perfetto headers, LICENSE links). 7-Zip 25 and later
        # refuse those as "dangerous" unless -snld is given. The archive is our
        # own checkpoint and its SHA-256 was checked above, so allow them.
        run(['7z', 'x', '-y', '-snl', '-snld', archive, f'-o{workdir}'])
    else:
        zstd = subprocess.Popen(['zstd', '-d', '-q', '-c', str(archive)], stdout=subprocess.PIPE)
        subprocess.run(['tar', '-xf', '-'], cwd=workdir, stdin=zstd.stdout, check=True)
        if zstd.wait() != 0:
            sys.exit('zstd failed')
    archive.unlink()
    disk_report('after unpack', workdir)


def product_name(out):
    """Returns the browser's app bundle: Khoj.app, or Chromium.app if unbranded.

    The build output also holds helper bundles such as "Khoj Helper
    (Alerts).app", which sort before Khoj.app, so never pick one by globbing.
    """
    for name in ('Khoj.app', 'Chromium.app'):
        app = out / name
        if (app / 'Contents' / 'Info.plist').exists():
            return app
    sys.exit(f'Neither Khoj.app nor Chromium.app found in {out}')


def cmd_smoke(args):
    """Runs scripts/smoke_test.mjs against the built browser."""
    _, _, _, out = paths(args.workdir)
    if is_android():
        # build.yml's android-smoke job runs scripts/android_smoke_test.mjs
        # on an emulator instead, from the uploaded APK.
        log('android: smoke tests run in the android-smoke job (emulator)')
        return 0
    if IS_WIN:
        browser = out / 'chrome.exe'
    elif TARGET == 'linux':
        # CI installs the .deb first and points this at /opt/khoj/chrome.
        browser = Path(os.environ.get('KHOJ_SMOKE_BROWSER') or out / 'chrome')
    else:
        app = product_name(out)
        browser = app / 'Contents' / 'MacOS' / app.stem
    if not browser.exists():
        sys.exit(f'Browser not found: {browser}')
    return run(['node', REPO / 'scripts' / 'smoke_test.mjs', browser],
               check=False).returncode


def cmd_audit(args):
    """Runs scripts/network_audit.mjs on the installed Linux browser.

    Lists every host a fresh Khoj contacts and fails on one that
    scripts/network_audit_expected.json does not explain (docs/adr/0031).
    Linux only for now: it runs with a normal window under xvfb-run.
    """
    _, _, src, out = paths(args.workdir)
    if TARGET != 'linux':
        log(f'{TARGET}: the network audit runs on Linux only (docs/network-audit.md)')
        return 0
    browser = Path(os.environ.get('KHOJ_SMOKE_BROWSER') or out / 'chrome')
    if not browser.exists():
        sys.exit(f'Browser not found: {browser}')
    command = ['node', REPO / 'scripts' / 'network_audit.mjs', browser,
               '--out', Path(args.output).resolve()]
    # Names the reason (traffic annotation) of each request.
    annotations = src / 'tools' / 'traffic_annotation' / 'summary' / 'annotations.xml'
    if annotations.exists():
        command += ['--annotations', annotations]
    if not os.environ.get('DISPLAY'):
        if not shutil.which('xvfb-run'):
            sys.exit('xvfb-run not found; install the xvfb package')
        command = ['xvfb-run', '-a'] + command
    return run(command, check=False).returncode


def khoj_version():
    version = (REPO / 'khoj_version.txt').read_text().strip()
    if not re.fullmatch(r'\d+\.\d+\.\d+', version):
        sys.exit(f'Invalid khoj_version.txt: {version!r}')
    return version


def make_dmg(app, dmg):
    """Builds a compressed DMG holding the app and an Applications symlink."""
    staging = dmg.parent / 'dmg-staging'
    shutil.rmtree(staging, ignore_errors=True)
    staging.mkdir()
    try:
        run(['ditto', app, staging / app.name])
        (staging / 'Applications').symlink_to('/Applications')
        if dmg.exists():
            dmg.unlink()
        # hdiutil on CI runners sometimes fails with "Resource busy"; retry.
        for attempt in range(1, 4):
            result = run(['hdiutil', 'create', '-volname', 'Khoj', '-srcfolder', staging,
                          '-fs', 'HFS+', '-format', 'ULFO', '-ov', dmg], check=False)
            if result.returncode == 0:
                break
            if attempt == 3:
                sys.exit(f'hdiutil create failed with exit code {result.returncode}')
            log(f'hdiutil failed (attempt {attempt}); retrying')
            time.sleep(15 * attempt)
        run(['hdiutil', 'verify', dmg])
    finally:
        shutil.rmtree(staging, ignore_errors=True)


def cmd_package(args):
    _, _, src, out = paths(args.workdir)
    dist = Path(args.output).resolve()
    dist.mkdir(parents=True, exist_ok=True)
    version = khoj_version()
    if is_android():
        target = 'android-arm64' if TARGET == 'android' else 'android-arm'
        artifact = dist / f'{args.name}-{version}-{target}.apk'
        shutil.copy2(out / 'apks' / 'ChromePublic.apk', artifact)
    elif TARGET == 'linux':
        target = 'linux-x64'
        # chrome/installer/linux names it after PACKAGE in the .info file,
        # which apply_branding.py sets to khoj-browser.
        debs = sorted(out.glob('khoj-browser-stable_*_amd64.deb'))
        if len(debs) != 1:
            sys.exit(f'Expected one khoj-browser .deb in {out}, found {debs}: '
                     'was branding applied?')
        artifact = dist / f'{args.name}-{version}-{target}.deb'
        shutil.copy2(debs[0], artifact)
    elif IS_WIN:
        target = 'windows-x64'
        artifact = dist / f'{args.name}-{version}-{target}-setup.exe'
        shutil.copy2(out / 'mini_installer.exe', artifact)
    else:
        target = 'macos-arm64'
        app = product_name(out)
        if app.name != 'Khoj.app':
            sys.exit(f'Expected Khoj.app, found {app.name}: was branding applied?')
        # Ad-hoc signature so the app runs on Apple Silicon; real signing comes later.
        run(['codesign', '--force', '--deep', '--sign', '-', app])
        artifact = dist / f'{args.name}-{version}-{target}.dmg'
        make_dmg(app, artifact)
    size = artifact.stat().st_size
    # A whole browser is well over 20 MiB; anything smaller means the wrong
    # file was packaged, so stop before it can be uploaded or released.
    if size < 20 * 2**20:
        sys.exit(f'{artifact.name} is only {size} bytes; refusing to package it')
    digest = sha256(artifact)
    with open(dist / 'SHA256SUMS.txt', 'w', newline='\n') as sums:
        sums.write(f'{digest}  {artifact.name}\n')
    info = {
        'khoj_version': version,
        'chromium_version': chromium_version(),
        'platform': target,
        'git_commit': os.environ.get('GITHUB_SHA', ''),
        # Whether Safe Browsing can download its lists; release.yml refuses false.
        'safe_browsing': safe_browsing_ready(src),
        'artifact': {'name': artifact.name, 'size': size, 'sha256': digest},
    }
    if os.environ.get('KHOJ_BASE_RUN'):
        # A fast test build (fast-build.yml), never released.
        info['fast_build_from_run'] = os.environ['KHOJ_BASE_RUN']
    with open(dist / 'build-info.json', 'w', newline='\n') as handle:
        json.dump(info, handle, indent=2)
        handle.write('\n')
    log(f'packaged {artifact.name} ({size / 2**20:.0f} MiB)')


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--workdir', required=True, help='Directory holding depot_tools/ and src/')
    parser.add_argument('--target', choices=sorted(BUILD_TARGETS),
                        default=os.environ.get('KHOJ_TARGET') or None,
                        help='What to build (default: KHOJ_TARGET, else this machine)')
    sub = parser.add_subparsers(dest='command', required=True)
    sub.add_parser('fetch')
    sub.add_parser('patch')
    sub.add_parser('refresh', help="update a kept build's tree to this checkout")
    sub.add_parser('configure')
    build = sub.add_parser('build')
    build.add_argument('--jobs', type=int, default=os.cpu_count())
    build.add_argument('--deadline', type=float, default=0,
                       help='Unix time at which to stop and checkpoint (0 = no limit)')
    check = sub.add_parser('check', help="compile only Khoj's C++ files")
    check.add_argument('--jobs', type=int, default=os.cpu_count())
    pack = sub.add_parser('pack')
    pack.add_argument('--output', required=True)
    unpack = sub.add_parser('unpack')
    unpack.add_argument('--input', required=True)
    sub.add_parser('smoke', help='run smoke tests on the built browser')
    audit = sub.add_parser('audit', help='list the hosts a fresh browser contacts (Linux)')
    audit.add_argument('--output', default='network-audit')
    package = sub.add_parser('package')
    package.add_argument('--output', required=True)
    package.add_argument('--name', default='khoj')
    args = parser.parse_args()

    global TARGET
    TARGET = args.target or PLATFORM
    if TARGET not in BUILD_TARGETS:
        sys.exit(f'Cannot build for {TARGET}; pass --target')
    if is_android() and PLATFORM != 'linux':
        sys.exit('Android builds need a Linux machine')
    if TARGET in ('windows', 'macos', 'linux') and TARGET != PLATFORM:
        sys.exit(f'{TARGET} builds need a {TARGET} machine')
    log(f'{args.command} for {TARGET} on {PLATFORM} ({platform.machine()})')
    handler = {
        'fetch': cmd_fetch, 'patch': cmd_patch, 'refresh': cmd_refresh,
        'configure': cmd_configure,
        'build': cmd_build, 'check': cmd_check, 'smoke': cmd_smoke, 'audit': cmd_audit, 'pack': cmd_pack, 'unpack': cmd_unpack, 'package': cmd_package,
    }[args.command]
    sys.exit(handler(args) or 0)


if __name__ == '__main__':
    main()
