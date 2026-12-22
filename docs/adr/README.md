# Architecture decision records

Each record explains one significant choice: the situation, the decision and what follows from it. Records are not edited after they are accepted; a new record supersedes an old one.

| Number | Decision |
|---|---|
| [0001](0001-build-on-github-actions.md) | Build only on free GitHub Actions runners |
| [0002](0002-upstream-chromium-small-patches.md) | Upstream Chromium with a small set of Khoj patches |
| [0003](0003-native-webui-pages.md) | Khoj's pages are native WebUI pages |
| [0004](0004-keep-safe-browsing.md) | Keep Google Safe Browsing on |
| [0005](0005-family-dns-cloudflare.md) | Cloudflare for Families as the default secure DNS |
| [0006](0006-khoj-display-scheme.md) | Show khoj:// but keep chrome:// inside |
| [0007](0007-guardian-policies-folder.md) | Guardian locks are Chromium policies from a folder |
| [0008](0008-unsigned-first-build.md) | Build 1 ships unsigned |
| [0009](0009-self-hosted-go-dashboard.md) | Self-hosted dashboard server in Go |
| [0010](0010-daily-totals-only.md) | Dashboards receive daily totals only |
| [0011](0011-signed-check-and-prompt-updates.md) | Signed update check; the user installs |
| [0012](0012-on-device-ncert-classification.md) | Learning time is classified on the device against NCERT |
| [0013](0013-extension-modes.md) | Extensions: allowed by default, guardian can restrict |
| [0014](0014-android-app.md) | Khoj for Android phones and tablets |
| [0015](0015-safe-browsing-key.md) | Safe Browsing gets its own Google API key |
| [0016](0016-khoj-look-and-feel.md) | Khoj looks like its own product on computers |
| [0017](0017-linux-build.md) | Khoj for Linux computers |
| [0018](0018-low-memory-defaults.md) | Defaults for low-memory computers |
| [0019](0019-report-a-problem.md) | "Report a problem" builds a report the user shares |
| [0020](0020-automatic-install-for-schools.md) | Automatic install for schools (amends 0011) |
| [0021](0021-website-approval-requests.md) | Students can ask a guardian to allow a blocked website |
| [0022](0022-daily-time-limits.md) | Daily time limits for sites that are not learning sites |
| [0023](0023-fast-test-builds.md) | Fast test builds start from a kept build |
| [0024](0024-students-on-shared-devices.md) | Students on a shared family device |
| [0025](0025-exam-mode.md) | Exam mode for online tests |
| [0026](0026-classroom-sessions.md) | Class sessions and school time from a school dashboard |
| [0027](0027-data-saver.md) | Data meter, data budget and data saver |
| [0028](0028-reading-and-accessibility.md) | Reading and accessibility settings for each student |
| [0029](0029-eye-care.md) | Eye care breaks, kept on the device |
| [0030](0030-tracker-blocking.md) | Block trackers, ad networks and third-party cookies for students |
| [0031](0031-network-audit-and-tab-memory.md) | A public network audit of every release, and learning tabs kept in memory |
| [0032](0032-android-experimental.md) | Android apps as an experimental addition to 0.2.0 |
| [0033](0033-android-new-tab.md) | Khoj's own new tab page on Android |
