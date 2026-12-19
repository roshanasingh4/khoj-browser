# 0017. Khoj for Linux computers

Status: Accepted, 2026-12

## Context

Some schools and computer labs in India run Ubuntu or other Debian-based
Linux, often on older computers. Chromium builds for Linux on the same free
Ubuntu runners Khoj already uses for Android ([ADR 0014](0014-android-app.md)),
and Khoj's code has no Windows- or macOS-only parts outside small
platform switches.

## Decision

- Build `chrome` and Chromium's Debian package target
  (`chrome/installer/linux:stable_deb`) for x64 on `ubuntu-24.04` runners,
  with the same staged build as the other platforms. The release file is
  `khoj-X.Y.Z-linux-x64.deb`.
- Give the package its own identity, set by `apply_branding.py` so no patch
  is needed:
  - package `khoj-browser-stable`, installed in `/opt/khoj`, shown in menus
    as "Khoj";
  - profile folder `~/.config/khoj`, school policies in
    `/etc/khoj/policies`, desktop file and icon `khoj-browser`.

  Khoj therefore installs next to Chromium or Chrome and never shares their
  settings or policies.
- Do not add Google's apt repository. Chromium's package installs Google's
  signing key and the `dl.google.com` Chrome repository, and a daily cron job
  adds them back. Khoj removes both: they would make every Khoj computer
  contact Google each day, and Khoj does not update through apt.
- Updates use the signed manifest like every platform, with a `linux-x64`
  entry. Khoj downloads the new `.deb`; the user opens it to install, as on
  Windows and macOS.
- Linux is optional in a release, like Android: a release needs Windows and
  macOS, and adds Linux when a build run built it.
- The CI smoke test installs the `.deb` with apt and runs the installed
  browser. This tests the package and its AppArmor profile, which Ubuntu
  24.04 requires before a program may use the user namespaces Chromium's
  sandbox relies on. The sandbox stays on.

## Consequences

- One more build to run and watch for each release.
- 64-bit Intel and AMD only. ARM Linux and RPM packages can follow if
  schools ask.
- The `.deb` is not signed beyond the SHA-256 in the signed update manifest
  and `SHA256SUMS.txt`, as on the other platforms for now.
