# Khoj roadmap

This is the public plan for Khoj. It replaces the earlier private build plan.
Dates are not promised; milestones are done when they are done and tested.
The reasons behind the larger choices are in [docs/adr/](docs/adr/).

## Build 1: a safe, private browser (in progress)

The first installable Khoj for Windows x64 and macOS Apple Silicon.

| Milestone | What | Status |
|---|---|---|
| M1 | Reproducible Chromium builds on free GitHub Actions, staged across jobs | Done |
| M2 | Khoj branding, privacy build settings (no Google services or telemetry) | Done |
| M3 | `khoj://` addresses, native new tab and `khoj://privacy` pages, English and Hindi, light and dark | Done |
| M4 | Safety defaults: family DNS, built-in blocklist, SafeSearch, YouTube Restricted Mode, block page | Done |
| M5 | Guardian PIN, locked settings as policies, school policy kit, smoke tests | Done |
| M6 | Installers (Windows setup.exe, macOS DMG), checksums, GitHub Release workflow | Written, untested on a full build |
| M7 | Extension controls: all, approved only, or none | Written, not compiled yet |
| M8 | First full build passes smoke tests on both platforms; release 0.1.0 | Next |

Build 1 is **unsigned** (no paid code-signing certificates yet). Windows
SmartScreen and macOS Gatekeeper will warn on first launch; the release notes
explain how to open it.

## Build 2: learning and managed browsing (written, needs a full build)

| Feature | What | Status |
|---|---|---|
| Learning time | On-device tracking of active time on learning sites, mapped to NCERT subjects and topics | Written |
| My learning | `khoj://learning`: the student sees their own time, and can correct subjects or delete history | Written |
| Dashboard link | A guardian links the browser to a dashboard with a one-time code; daily totals only | Written |
| Dashboard server | Self-hosted Go server with SQLite, English and Hindi, for a school or family | Written |
| Update check | Daily check of a signed manifest; the user downloads and installs | Written |
| Website requests | Friendlier block page; the guardian's own blocked list; a student asks and the guardian allows with the PIN or from the dashboard ([ADR 0021](docs/adr/0021-website-approval-requests.md)) | Written |
| Daily time limits | A guardian (PIN) or a school (Windows registry) limits daily time on sites that are not learning sites; learning sites never count; kind "time's up" page where the guardian adds time ([ADR 0022](docs/adr/0022-daily-time-limits.md)) | Written |
| Weekly summary | Printable dashboard page per group: last 7 days per student, by subject, with the change from the week before | Written |
| Android | arm64 phone and tablet app with the same protections, pages and learning time ([ADR 0014](docs/adr/0014-android-app.md)) | Building; release needs an Android signing key |
| Linux | x64 `.deb` for Ubuntu and Debian, with its own profile and policy folders and no Google apt repository ([ADR 0017](docs/adr/0017-linux-build.md)) | Building |

## Later

Roughly in this order. Each item gets a decision record before it starts.

- **Code signing** for Windows and macOS, so installs do not warn.
- **macOS Intel** builds.
- **Classroom sessions**: a teacher limits sites to a lesson's list for a
  period.
- **Distraction-free YouTube**: hide recommendations and comments, keep the
  video.
- **Better classification**: more topics and classes, Hindi-medium content,
  and checks against real student browsing (with consent).
- **Quizzes and mastery**: short offline quizzes on topics a student has
  studied, spaced revision, and mastery estimates the student can see and
  correct. No cloud AI.
- **Postgres** support in the dashboard server for larger schools.
- **Windows ARM64, Linux ARM64**, and RPM packages for Linux.
- **More Indian languages** after English and Hindi.

## Things Khoj will not do

- Send browsing history, page contents, searches or screenshots to anyone by
  default.
- Use cloud AI for safety or learning features.
- Show advertising, or sell or share data for profit.
- Weaken Chromium's security features to make a feature easier.
