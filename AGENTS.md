# Working on Khoj (for contributors and coding agents)

Read [ARCHITECTURE.md](ARCHITECTURE.md) first, then the decision records in
[docs/adr/](docs/adr/). This file lists the rules that are easy to break.

## Building

- **Never build Chromium locally.** All browser builds run on free GitHub
  Actions runners (`build.yml`). To check C++ quickly, run the
  `compile-check` workflow (about an hour). Android builds on Ubuntu runners
  (`build.yml` with platforms `android` or `all`), and its `android-smoke`
  job tests the APK on an emulator (`scripts/android_smoke_test.mjs`).
  The 32-bit Android build for budget phones is platform `android-arm`.
  Linux x64 also builds on Ubuntu (platforms `linux` or `all`); its smoke
  test installs the `.deb` and runs the installed browser.
- For a test browser after a small change, run `fast-build.yml` (1.5 to 3
  hours). It reuses the tree the last full build kept, so a full build must
  have run in the last 30 days. Releases always use `build.yml`.
- Files Khoj changes in the Chromium tree must only be rewritten when their
  content changes (see `write_text` in `scripts/apply_branding.py`), or fast
  builds rebuild them for nothing.
- App icons come from `scripts/make_icons.py` (needs `rsvg-convert`) and are
  committed under `branding/`. Only macOS's `Assets.car` is compiled during
  the macOS build, because it needs Xcode.
- Code that differs on Android uses `BUILDFLAG(IS_ANDROID)`. Android has no
  extensions, no desktop browser windows and its own new tab page.
- Web pages can be previewed locally without a build:
  `node webui/dev/server.mjs`, then open `http://localhost:8411/<page>/`.
  Add `?lang=hi` for Hindi, `?platform=android` for the Android version, and
  the page's mock options (see `webui/dev/cr.js`).
- `.github/workflows/staged-build.yml` is generated. Edit
  `scripts/gen_ci_workflow.py` and regenerate; never edit it by hand.

## Checks to run before pushing

```sh
python3 scripts/check_patches.py                     # patch headers and series
python3 scripts/gen_ci_workflow.py --check           # generated workflow is current
python3 scripts/gen_webui.py --out /tmp/khoj/khoj_webui_resources.h
python3 scripts/classifier_ref.py --check            # classifier test cases
python3 -m unittest discover scripts/release         # release tools
python3 -m unittest scripts/test_apply_branding.py   # branding string rules
node --test scripts/test_network_audit.mjs           # network audit parser
python3 scripts/update_tracker_list.py --check       # tracker list (ADR 0030)
python3 scripts/stamp_site.py --check                # site stylesheet and script fingerprints
python3 -m unittest scripts/test_tracker_list.py     # tracker list keeps learning sites
(cd server && go vet ./... && go test ./...)         # dashboard server
```

`lint.yml` runs these on every push. After changing a web page, also run
the accessibility audit against the preview server (needs Playwright and a
copy of axe-core, see [docs/accessibility.md](docs/accessibility.md)):

```sh
AXE_PATH=/path/to/axe.min.js node scripts/a11y_check.mjs --pages <page>
```

## Patches

- Prefer GN args, copied files or the generated header over patching
  Chromium. A patch should only hook Khoj's code in.
- Every patch starts with the header described in
  [patches/README.md](patches/README.md) and is listed in `patches/series`.
- Patches must apply cleanly to the version in `chromium_version.txt`. Check
  against raw files at
  `https://raw.githubusercontent.com/chromium/chromium/<version>/<path>`.
- Never weaken sandboxing, site isolation, Safe Browsing or certificate checks.

## C++

- Follow Chromium style. Check every API against the pinned Chromium version;
  APIs change between releases.
- Khoj's code is in namespace `khoj` and files start with the Khoj BSD-3
  copyright header.
- New sources go in `browser/khoj/BUILD.gn` or `browser/webui/khoj/BUILD.gn`.
  Watch for GN dependency cycles with `//chrome/browser`.

## Web pages

- Every user-visible string goes in `webui/strings/<page>.en.json` and
  `.hi.json`. No hard-coded text.
- Hindi: use अभिभावक for parent or guardian (never माता-पिता). Keep the
  tone simple and respectful; students read these pages.
- Support light and dark themes, keyboard use, screen readers and narrow
  windows. Pages must look professional.
- Users see `khoj://` addresses. Never show `chrome://` in text.

## Privacy rules (non-negotiable)

- Local first: data stays on the device unless a guardian or school turned on
  a feature that needs it, and then only what [PRIVACY.md](PRIVACY.md) lists.
- No telemetry, advertising identifiers or cloud AI.
- A change that sends anything new off the device needs a decision record, a
  PRIVACY.md update and a row on `khoj://privacy`.

## Writing

- Plain English. No em dashes in docs or user-facing text.
- Keep README, PRIVACY.md and the protocol docs in step with the code.

## Releases

See [docs/releasing.md](docs/releasing.md). The update signing key is a
repository secret; never commit a private key, and never print one in logs.
