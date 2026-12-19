# 0014. Khoj for Android phones and tablets

Status: Accepted, 2026-12

## Context

Most Indian students go online on Android phones, not computers. Khoj's
features (the family filter, SafeSearch, guardian PIN, learning time,
dashboard link and update check) live in the browser, so they can work on
Android too. Chromium builds for Android only on Linux, and Khoj builds only
on free GitHub Actions runners ([ADR 0001](0001-build-on-github-actions.md)).

## Decision

- Build Chromium's standard phone app (`chrome_public_apk`) for arm64 on
  Ubuntu runners, with the same staged build as Windows and macOS. The
  package name is `io.github.roshanasingh4.khoj`, so Khoj installs next to
  Chrome or Chromium and never replaces them.
- Use the phone build, not Chromium's experimental "desktop Android" mode.
  Android keeps its own new tab page and has no extensions.
- Register Khoj's `khoj://` pages on every platform. A page string named
  `<key>Android` replaces `<key>` on Android, so pages say "this device" and
  give advice that fits a phone. The guardian page hides extension controls.
- Keep the guardian policy loader in Android builds (patch 0006), so guardian
  settings apply exactly as on a computer.
- Learning time counts the tab on screen (the selected tab of the visible,
  non-incognito tab model). Time in the background or with the screen off
  is not counted.
- Updates: the signed manifest gains an `android-arm64` entry. Khoj opens the
  APK download in the tab; Android installs it over Khoj only if it is signed
  with the same key as the installed app.

## Consequences

- One codebase and one CI for all three platforms. Android adds about one
  more set of build stages per build.
- Android release APKs need Khoj's own signing key. Test builds are signed
  with Chromium's public debug key and must not be shared as releases: anyone
  could sign an "update" with that key.
- Smoke tests run on an Android emulator in CI (`android-smoke` in
  `build.yml`). The APK is arm64 only, so the free x86_64 runners run it
  through the emulator's ARM translation; this is slower than a phone and
  checks the pages and startup, not performance.
- A student who can uninstall apps can remove Khoj. Device-level controls are
  for the family or school to set up; Khoj does not try to manage the phone.
