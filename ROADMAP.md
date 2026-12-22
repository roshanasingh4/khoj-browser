# Khoj roadmap

This is the public plan for Khoj. It replaces the earlier private build plan.
Dates are not promised; milestones are done when they are done and tested.
The reasons behind the larger choices are in [docs/adr/](docs/adr/).

## Build 1: a safe, private browser (released as 0.1.0)

The first installable Khoj. 0.1.0 was released on 20 December 2026 for
Windows x64, macOS Apple Silicon and Linux x64.

| Milestone | What | Status |
|---|---|---|
| M1 | Reproducible Chromium builds on free GitHub Actions, staged across jobs | Done |
| M2 | Khoj branding, privacy build settings (no Google services or telemetry) | Done |
| M3 | `khoj://` addresses, native new tab and `khoj://privacy` pages, English and Hindi, light and dark | Done |
| M4 | Safety defaults: family DNS, built-in blocklist, SafeSearch, YouTube Restricted Mode, block page | Done |
| M5 | Guardian PIN, locked settings as policies, school policy kit, smoke tests | Done |
| M6 | Installers (Windows setup.exe, macOS DMG), checksums, GitHub Release workflow | Done |
| M7 | Extension controls: all, approved only, or none | Done |
| M8 | First full build passes smoke tests; release 0.1.0 | Done |

Build 1 is **unsigned** (no paid code-signing certificates yet). Windows
SmartScreen and macOS Gatekeeper warn on first launch; the release notes
explain how to open it.

## Build 2: learning and managed browsing (in 0.1.0 and 0.1.1)

| Feature | What | Status |
|---|---|---|
| Learning time | On-device tracking of active time on learning sites, mapped to NCERT subjects and topics | Done |
| My learning | `khoj://learning`: the student sees their own time, and can correct subjects or delete history | Done |
| Dashboard link | A guardian links the browser to a dashboard with a one-time code; daily totals only | Done |
| Dashboard server | Self-hosted Go server with SQLite, English and Hindi, for a school or family | Done |
| Update check | Daily check of a signed manifest published with each GitHub release; also on the About page | Done |
| Website requests | Friendlier block page; the guardian's own blocked list; a student asks and the guardian allows with the PIN or from the dashboard ([ADR 0021](docs/adr/0021-website-approval-requests.md)) | Done |
| Daily time limits | A guardian (PIN) or a school (Windows registry) limits daily time on sites that are not learning sites; learning sites never count; kind "time's up" page where the guardian adds time ([ADR 0022](docs/adr/0022-daily-time-limits.md)) | Done |
| Weekly summary | Printable dashboard page per group: last 7 days per student, by subject, with the change from the week before | Done |
| Android | arm64 phone and tablet app, and a 32-bit build for budget phones, with the same protections, pages and learning time ([ADR 0014](docs/adr/0014-android-app.md)) | Built; not yet shown to work on a phone (web pages crash on our Intel emulators, which translate ARM code); joins releases after a real-phone test |
| Linux | x64 `.deb` for Ubuntu and Debian, with its own profile and policy folders and no Google apt repository ([ADR 0017](docs/adr/0017-linux-build.md)) | Done |
| Report a problem | `khoj://report` builds a report the user can read and copy; nothing is sent ([ADR 0019](docs/adr/0019-report-a-problem.md)) | Done |
| Low-memory defaults | Settings that keep Khoj usable on 4 GB computers ([ADR 0018](docs/adr/0018-low-memory-defaults.md)) | Done |
| Automatic install for schools | On Windows, a school or guardian can let Khoj install signed updates by itself ([ADR 0020](docs/adr/0020-automatic-install-for-schools.md)) | Done |
| Native look | Khoj pages use the look of Chromium's Settings, with a side menu, cards and Chromium controls (0.1.1) | Done |
| Fast test builds | Test builds start from a kept full build and take 1.5 to 3 hours ([ADR 0023](docs/adr/0023-fast-test-builds.md)) | Done |

## Build 3: shared devices, exams and classrooms (0.2.0)

| Feature | What | Status |
|---|---|---|
| Students on a shared device | Up to six students on one phone or computer, each with their own learning record, time limit, NCERT class and dashboard link; "Who is using Khoj?" at start ([ADR 0024](docs/adr/0024-students-on-shared-devices.md)) | Written, needs a build |
| Exam mode | `khoj://exam`: a teacher makes an exam file with the test's sites, time and a quit code; starting it keeps the whole browser on the test, fullscreen on computers, counts leaving, and test sites can check an exam key header ([ADR 0025](docs/adr/0025-exam-mode.md), [docs/exam-file.md](docs/exam-file.md)) | Written, needs a build |
| Class sessions and school time | On the dashboard a teacher starts a lesson for a group (title, sites, until when) or sets weekly school time; linked browsers then open only the lesson's sites, or learning sites and the school's sites, offline too, and show "Class: Fractions until 11:40" ([ADR 0026](docs/adr/0026-classroom-sessions.md)) | Written, needs a build |

## Build 4: wellbeing, lighter browsing and trust (0.3.0)

| Feature | What | Status |
|---|---|---|
| Eye care breaks | After a long stretch on screen, a gentle break reminder (pop-up on computers, a message on Android, never during exams or class), an optional 20-20-20 reminder, today's longest stretch and breaks with an outdoor tip on `khoj://learning`, and a private "Check your eyes" suggestion when pages are often zoomed; guardian default with the PIN ([ADR 0029](docs/adr/0029-eye-care.md)) | Built and tested on computers; not released yet |
| Network audit | Every release publishes the list of every host a fresh Khoj contacts and why, from Chromium's own network log on the Linux build; an unexpected host fails the build; anyone can run it ([ADR 0031](docs/adr/0031-network-audit-and-tab-memory.md), [docs/network-audit.md](docs/network-audit.md)) | Built and tested on computers; not released yet |
| Learning tabs kept in memory | On computers, Memory Saver keeps tabs Khoj sees as learning and lets other tabs go first ([ADR 0031](docs/adr/0031-network-audit-and-tab-memory.md)) | Built and tested on computers; not released yet |
| Reading and accessibility | `khoj://reading`: each student's own text spacing (Hindi-aware), text size, colour tint, contrast, reading ruler and focus outline on every website, also in exams and classes; links to NCERT books in Indian Sign Language and Sugamya Pustakalaya ([ADR 0028](docs/adr/0028-reading-and-accessibility.md)) | Built and tested on computers; not released yet |
| Tracker blocking | Trackers, ad networks and third-party cookies are blocked by default for every student; a guardian can allow a site or turn it off with the PIN, a school can turn it on or off; today's count is shown on `khoj://privacy` and never sent ([ADR 0030](docs/adr/0030-tracker-blocking.md)) | Built and tested on computers; not released yet |
| Data meter, budget and data saver | `khoj://data`: an on-device meter of mobile and other data per day and per site, a daily or monthly budget with notices at 80% and 100% (never blocks), and data saver (Off, on mobile data, Always) with the `Save-Data` hint, no autoplay and optional "Fewer images" ([ADR 0027](docs/adr/0027-data-saver.md)) | Built and tested on computers; not released yet |

## Later

Roughly in this order. Each item gets a decision record before it starts.

- **Code signing** for Windows and macOS, so installs do not warn.
- **macOS Intel** builds.
- **Send a link to the class** from the dashboard (after class sessions,
  ADR 0026).
- **Distraction-free YouTube**: hide recommendations and comments, keep the
  video.
- **Better classification**: more topics and classes, Hindi-medium content,
  and checks against real student browsing (with consent).
- **Quizzes and mastery**: short offline quizzes on topics a student has
  studied, spaced revision, and mastery estimates the student can see and
  correct. No cloud AI.
- **Data saver follow-ups** (after ADR 0027): a warning before downloads
  over 20 MB on mobile data, the budget notice in Android's Messages UI, and
  an optional guardian or school lock for the budget.
- **Postgres** support in the dashboard server for larger schools.
- **Windows ARM64, Linux ARM64**, and RPM packages for Linux.
- **More Indian languages** after English and Hindi.

## Things Khoj will not do

- Send browsing history, page contents, searches or screenshots to anyone by
  default.
- Use cloud AI for safety or learning features.
- Show advertising, or sell or share data for profit.
- Weaken Chromium's security features to make a feature easier.
