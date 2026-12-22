# Khoj Browser (खोज)

**A safer internet for curious minds.**

Khoj is an open-source, privacy-first, education-focused web browser built on Chromium, for students, parents, teachers and schools, starting in India.

> **Status: alpha.** Khoj is still being tested, so expect bugs and changes between versions. Khoj 0.1 is out for Windows x64, macOS Apple Silicon and Linux x64 on the [releases page](https://github.com/roshanasingh4/khoj-browser/releases). The installers are not code-signed yet, so Windows and macOS warn on first launch. Android is built but not yet tested on real phones, and joins the releases after that. See [ROADMAP.md](ROADMAP.md).

## Why Khoj

Students learn across Wikipedia, YouTube, Khan Academy, NCERT and countless other sites. Khoj aims to make that browsing:

- **Safe**: website filtering, SafeSearch and YouTube Restricted Mode, with guardian and school controls, website approval requests and daily time limits.
- **Ready for tests**: exam mode at `khoj://exam` keeps the browser on an online test until the time is up or the teacher types a quit code. Teachers make the exam file in the page; nothing is uploaded, and test sites can check an exam key header ([docs/exam-file.md](docs/exam-file.md)).
- **Ready for class**: on a school's dashboard a teacher starts a lesson for a group ("Fractions, until 11:40") or sets weekly school time, and linked browsers open only the lesson's sites, or learning sites and the school's sites, offline too. Teachers never see students' screens or tabs ([ADR 0026](docs/adr/0026-classroom-sessions.md)).
- **Private**: no third-party telemetry, no advertising identifiers, no sale of data, and no full browsing history sent to anyone by default.
- **Checkable**: every release publishes a network audit listing every host a fresh copy of Khoj contacts and why, and anyone can run it themselves ([docs/network-audit.md](docs/network-audit.md)).
- **No tracking of children**: trackers, ad networks and third-party cookies are blocked by default, as India's DPDP Act asks for children. Pages still open; only what they load from tracker domains of other companies is blocked, which also saves mobile data ([ADR 0030](docs/adr/0030-tracker-blocking.md)).
- **Local-first**: safety and learning features run on the device and keep working offline. No cloud AI is required.
- **Meaningful**: Khoj recognises on the device which NCERT subject and topic a student is studying and shows them their own learning time at `khoj://learning`, which they can see and correct. Quizzes and mastery tracking come later.
- **Made for students**: every new tab shows today's learning time and NCERT books by class. On computers there is also a welcome page in Hindi or English, and a Khoj button in the toolbar for "My learning", guardian settings and privacy.
- **Kind to eyes**: after a long stretch on screen, a gentle reminder to take a break and look outside (never during tests or lessons), an optional 20-20-20 reminder, and a private "Check your eyes" suggestion for students who often zoom pages. All on the device, no camera ([ADR 0029](docs/adr/0029-eye-care.md)).
- **Saves mobile data**: `khoj://data` shows how much data Khoj used each day and which sites used it, on the device only. Set a daily or monthly data budget for a notice at 80% and 100%, and turn on data saver to ask sites for lighter pages, stop videos playing by themselves and, if you like, show pictures only on sites you choose ([ADR 0027](docs/adr/0027-data-saver.md)).
- **Shared family devices**: brothers and sisters on one phone or computer each pick their name at "Who is using Khoj?" and get their own learning record, time limit and dashboard link.
- **Easier to read**: each student picks their own text spacing, text size, colour tint, contrast, reading ruler and focus outline at `khoj://reading`, for every website, also during exams. Hindi keeps its letters joined. The settings stay on the device ([ADR 0028](docs/adr/0028-reading-and-accessibility.md)).
- **Light**: designed to run on inexpensive 4 GB RAM school computers. When memory runs low, Khoj keeps learning tabs and lets other tabs go first.

## Principles

- Privacy by design, with data minimization by default.
- Local-first processing; no mandatory cloud AI.
- Security is never traded away for privacy. Chromium's sandboxing, site isolation and phishing/malware protection stay on.
- Minimal divergence from upstream Chromium, so security updates ship quickly.
- Transparency for students: a built-in `khoj://privacy` page shows what is collected, what is stored, and who can see it.
- Open source and independently auditable.

## Platforms

| Platform | Status |
|---|---|
| Windows x64 | Released (0.1) |
| macOS Apple Silicon | Released (0.1) |
| Android (64-bit phones and tablets, and 32-bit budget phones) | Experimental in 0.2.0: no phishing warnings yet, and not tried on real phones |
| Linux x64 (Ubuntu and Debian, `.deb`) | Released (0.1) |
| macOS Intel | Later |
| Windows ARM64, Linux ARM64 | Later |

## What is in this repository

- The browser: Chromium settings, patches and Khoj's own code. See [ARCHITECTURE.md](ARCHITECTURE.md).
- A self-hosted dashboard for schools and families: [server/](server/README.md).
- Plans and decisions: [ROADMAP.md](ROADMAP.md) and [docs/adr/](docs/adr/).
- Testing with families: [docs/family-test.md](docs/family-test.md).
- For schools: [docs/school-setup.md](docs/school-setup.md). Privacy: [PRIVACY.md](PRIVACY.md).
- Protocols: [dashboard](docs/dashboard-protocol.md) and [updates](docs/update-protocol.md). Releases: [docs/releasing.md](docs/releasing.md).

## Building

Khoj is built entirely on free GitHub Actions runners (`.github/workflows/build.yml`); nobody needs to build Chromium on their own computer. The internal pages can be previewed locally with `node webui/dev/server.mjs`. See [AGENTS.md](AGENTS.md) for the checks to run before pushing.

## Contributing

The project is not yet ready for large outside contributions. Issues and ideas are welcome; read [AGENTS.md](AGENTS.md) first.

## License

Khoj's own code is released under the [BSD 3-Clause License](LICENSE). Chromium and other third-party components keep their own licenses.

The new tab photos are photos of India from Wikimedia Commons, under CC BY
or CC0 licences; see
[webui/newtab/photos/CREDITS.md](webui/newtab/photos/CREDITS.md) for each
photo's author and source.

Khoj is an independent project and is not affiliated with Google or the Chromium project.
