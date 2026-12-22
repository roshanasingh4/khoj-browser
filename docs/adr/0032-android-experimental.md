# 0032. Android apps as an experimental addition to 0.2.0

Status: Accepted, 2026-12

## Context

[ADR 0015](0015-safe-browsing-key.md) keeps Android out of releases because
Safe Browsing does not work there: Chromium's Android version needs Google's
own code for it. The Android apps also crashed at startup in CI, where the
emulator translates ARM code.

On an ARM emulator (Android 15, no translation) the 64-bit 0.2.0 app starts,
loads websites and shows its protections as on. The CI crash comes from the
translation. The 32-bit app could not be tried, because that emulator runs
64-bit apps only.

## Decision

- The project owner chose to offer both 0.2.0 apps now, marked experimental.
- The release notes say first that the app does not warn about phishing or
  malware pages, and that it has not been tried on a real phone. The app
  says the same about Safe Browsing on `khoj://privacy`.
- `sign-android.yml` signs the apps with Khoj's Android key, checks that they
  come from the release's own commit, and adds them to the release.
- `release.yml` still refuses a platform without Safe Browsing, so Android is
  never added to a release by default.
- `update.json` is signed and already published, so it does not list these
  apps. People who install them get the next version from the releases page.

## Consequences

- Android users have less protection than on a computer until Khoj has its
  own Safe Browsing on Android. That work comes before Android can stop being
  experimental.
