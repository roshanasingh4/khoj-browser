# Khoj Browser (खोज)

**A safer internet for curious minds.**

Khoj is an open-source, privacy-first, education-focused web browser built on Chromium, for students, parents, teachers and schools, starting in India.

> **Status: early development.** There is no usable build yet. This repository is being set up; the first goal is a reproducibly built, Khoj-branded, privacy-focused Chromium for Windows and macOS.

## Why Khoj

Students learn across Wikipedia, YouTube, Khan Academy, NCERT and countless other sites. Khoj aims to make that browsing:

- **Safe**: website filtering, SafeSearch, YouTube Restricted Mode and distraction-free YouTube, with parent and school controls.
- **Private**: no third-party telemetry, no advertising identifiers, no sale of data, and no full browsing history sent to anyone by default.
- **Local-first**: safety and learning features run on the device and keep working offline. No cloud AI is required.
- **Meaningful**: over time, Khoj will recognise what a student is learning and map it to the curriculum (NCERT first), with short quizzes and mastery tracking that students can see and correct.
- **Light**: designed to run on inexpensive 4 GB RAM school computers.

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
| Windows x64 | Planned (first build) |
| macOS Apple Silicon | Planned (first build) |
| macOS Intel | Later |
| Windows ARM64, Linux, Android | Later |

## Roadmap (high level)

1. **Foundation**: reproducible Chromium builds on GitHub Actions, Khoj branding, privacy clean-up, custom new-tab page.
2. **Safe browsing**: allowlists and blocklists, SafeSearch, YouTube controls, browser restrictions.
3. **Managed browsing**: parent and school dashboards, device enrollment, classroom sessions, website approval requests.
4. **Learning intelligence**: active learning time, local content classification, curriculum mapping.
5. **Assessments**: offline quizzes, mastery estimation, spaced revision.

## Building

Khoj is built entirely on free GitHub Actions runners. Build instructions will be added once the pipeline works.

## Contributing

The project is not yet ready for outside contributions. Issues and ideas are welcome.

## License

Khoj's own code is released under the [BSD 3-Clause License](LICENSE). Chromium and other third-party components keep their own licenses.

Khoj is an independent project and is not affiliated with Google or the Chromium project.
