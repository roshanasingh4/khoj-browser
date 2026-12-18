# Privacy

Khoj is built for students. Privacy is a core design rule, not a setting.

> **Status:** early development. This document describes the current build and the rules all future features must follow. It will be updated as features are added, and the browser's `khoj://privacy` page will show the same information.

## Principles

- **Local first.** Browsing data stays on the device unless a parent or school has explicitly enabled a managed feature, and even then only the minimum is shared.
- **No third-party telemetry.** No usage statistics or crash reports are sent to Google or anyone else.
- **No advertising, no profiling, no sale of data.**
- **No cloud AI.** Future learning and safety features run on the device.
- **Transparency for students.** Students can see what is collected and who can see it.

## What the current browser sends

| Connection | Why | Can be turned off |
|---|---|---|
| Google Safe Browsing | Warns about phishing and malware. Uses hashed URL prefixes; full URLs are not sent by default. | Yes, in settings |
| Websites you visit | Normal browsing | n/a |
| Your chosen search engine | Searches you make | Change the search engine |
| Chromium component updates | Security-relevant data such as certificate revocation lists | Under review |

Khoj removes or disables Google sign-in, sync, usage statistics (UMA/UKM) reporting, crash uploads, and remote search suggestions by default. You can still visit and sign in to Google websites such as Search, YouTube and Classroom like any other site.

## What future managed features will and won't share

When a parent or school enables management (not built yet), Khoj is designed **never** to send by default:

- full browsing history, search queries, page contents or transcripts
- screenshots, keystrokes or mouse movements
- cookies, passwords or personal messages

Where authorised, it may share learning summaries such as curriculum topics, study time, quiz results and mastery estimates.

## Questions

Open an issue on this repository for privacy questions. For a security concern, see [SECURITY.md](SECURITY.md).
