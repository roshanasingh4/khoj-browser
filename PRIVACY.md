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
| Family filter: Cloudflare for Families (`family.cloudflare-dns.com`, 1.1.1.3) | Encrypted DNS that blocks adult and harmful sites. It receives the **names** of sites you open (for example `wikipedia.org`), not full addresses, page contents or what you type. See [Cloudflare's resolver privacy policy](https://developers.cloudflare.com/1.1.1.1/privacy/public-dns-resolver/). | Yes, in Settings → Privacy and security → Use secure DNS |
| Your chosen search engine | Searches you make | Change the search engine |
| Chromium component updates | Security-relevant data such as certificate revocation lists | Under review |

Khoj removes or disables Google sign-in, sync, usage statistics (UMA/UKM) reporting, crash uploads, and remote search suggestions by default. You can still visit and sign in to Google websites such as Search, YouTube and Classroom like any other site.

## Safety defaults

These are on when Khoj is installed. `khoj://privacy` shows whether each one is on.

- **Family filter.** Secure DNS through Cloudflare for Families blocks adult and malware sites, and Khoj shows its own "This site is blocked" page. Note: on Windows PCs joined to a domain or managed by an organisation, and on Windows with Microsoft Family Safety turned on, Chromium switches secure DNS off; schools can turn it back on with the `DnsOverHttpsMode` and `DnsOverHttpsTemplates` policies.
- **Built-in blocklist.** A short list of adult sites is blocked even if the family filter is off. It is checked on the device; nothing is sent.
- **SafeSearch.** Explicit results are hidden on Google, Bing and DuckDuckGo. Khoj adds the search engines' own SafeSearch settings to search addresses on the device; nothing extra is sent.
- **YouTube Restricted Mode** (moderate). Khoj adds YouTube's `YouTube-Restrict` request header; nothing extra is sent.

## Guardian PIN and school policies

A guardian can set a PIN at `khoj://guardian` to lock the protections. The PIN is stored on the device only as a salted hash (PBKDF2-HMAC-SHA256), and nothing is sent anywhere. The PIN lets a guardian change settings; it does **not** let them see browsing history, searches or what a student types.

Schools can set the same protections with operating-system policies. See [docs/school-setup.md](docs/school-setup.md). Students can always see at `khoj://privacy` whether a guardian or a school manages the browser.

## What future managed features will and won't share

When a guardian or school turns on future reporting features (not built yet), Khoj is designed **never** to send by default:

- full browsing history, search queries, page contents or transcripts
- screenshots, keystrokes or mouse movements
- cookies, passwords or personal messages

Where authorised, it may share learning summaries such as curriculum topics, study time, quiz results and mastery estimates.

## Questions

Open an issue on this repository for privacy questions. For a security concern, see [SECURITY.md](SECURITY.md).
