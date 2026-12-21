# Privacy

Khoj is built for students. Privacy is a core design rule, not a setting.

> **Status:** early development. This document describes the current build and the rules all future features must follow. It will be updated as features are added, and the browser's `khoj://privacy` page will show the same information.

## Principles

- **Local first.** Browsing data stays on the device unless a parent or school has explicitly enabled a managed feature, and even then only the minimum is shared.
- **No third-party telemetry.** No usage statistics or crash reports are sent to Google or anyone else. To report a problem, you choose what to share at `khoj://report`.
- **No advertising, no profiling, no sale of data.**
- **No cloud AI.** Future learning and safety features run on the device.
- **Transparency for students.** Students can see what is collected and who can see it.

## What the current browser sends

| Connection | Why | Can be turned off |
|---|---|---|
| Google Safe Browsing | Warns about phishing and malware. Downloads lists of unsafe sites, and sends a short hashed prefix of an address only when it matches a list; full URLs are not sent by default. Uses Khoj's own Safe Browsing key, which works with no other Google service. Not available on Android yet. | Yes, in settings |
| Websites you visit | Normal browsing | n/a |
| Family filter: Cloudflare for Families (`family.cloudflare-dns.com`, 1.1.1.3) | Encrypted DNS that blocks adult and harmful sites. It receives the **names** of sites you open (for example `wikipedia.org`), not full addresses, page contents or what you type. See [Cloudflare's resolver privacy policy](https://developers.cloudflare.com/1.1.1.1/privacy/public-dns-resolver/). | Yes, in Settings → Privacy and security → Use secure DNS |
| Your chosen search engine | Searches you make | Change the search engine |
| Chromium component updates (`update.googleapis.com`, downloads from `dl.google.com`, `www.google.com/dl/` and `*.gvt1.com`) | Security-relevant data such as certificate revocation lists and safety lists. Chromium sends the versions of its components and the operating system, not your browsing. | Under review |
| Secure time check (`clients2.google.com`) | Chromium asks Google for the current time, so website certificates are checked against the right clock even if the computer's clock is wrong. Nothing about you is sent. | No (security) |
| Spelling dictionary (`redirector.gvt1.com`) | Downloaded once for the browser's language, so spell check works on the device. | Turn off spell check in Settings |
| Khoj update check (`github.com`, which serves the files from `release-assets.githubusercontent.com`) | Once a day Khoj downloads a small signed file that says what the newest version is. Nothing about you or your browsing is sent; GitHub sees an ordinary download from your internet address. By default you choose to download and install updates at `khoj://update`. On Windows, if a school or guardian turned on automatic updates, Khoj also downloads the new installer from GitHub without a click, checks it against the signed file and installs it; this sends nothing more. | The check: no (security updates matter). Automatic install: off unless a school or guardian turns it on |
| Problem reports (`github.com`), only if you choose | Khoj has no crash reporting. At `khoj://report` you can describe a problem. Khoj shows you the exact report: your text, the Khoj, Chromium and operating system versions, and which Khoj features are on. Nothing is sent unless you choose "Open a GitHub issue", which opens GitHub with the report in the page address; it is posted publicly only when you press Submit there. You can copy or save it instead. | Nothing is sent unless you choose |
| School or family dashboard | **Only if a guardian links one** at `khoj://guardian`. Sends daily totals only; see below. | Yes, the guardian can unlink it |
| Website requests (to the linked dashboard) | **Only when a student taps "Ask my guardian" on a blocked page and sends the request.** Sends that site's name (for example `www.example.com`, never the full address) and an optional note of up to 140 characters. See below. | Yes: don't send one, or unlink the dashboard |
| Class sessions and school time (to the linked school dashboard) | **Only while linked to a dashboard that has class sessions.** Asks for the class's current lesson and weekly school time: every minute during school time or a lesson, every 10 minutes otherwise. Sends only the device's link token, nothing about pages or the student. The dashboard learns that this linked device asked and when, and does not store it beyond normal web server logs. See below. | Yes, the guardian can unlink the dashboard |
| Exam key (to the exam's own sites), only during an exam | **Only while an exam started at `khoj://exam` runs.** Page requests to the `https` sites listed in the exam file carry an `X-Khoj-Exam-Key` header: a hash of the page address and the exam file, so the test site can check that the test is open in Khoj's exam mode with that file. It names no person and no device, and other sites never get it. See below. | Yes: it stops when the exam ends |
| Save-Data hint (to websites), only while data saver is on | **Only while data saver is on at `khoj://data`** (on Android it is on by default when you use mobile data). Requests carry the standard `Save-Data: on` header, so websites can send lighter pages. Websites can tell that data saver is on; nothing else is added. It is not sent from private windows. See below. | Yes, at `khoj://data` |

Every release publishes a **network audit** that lists every host a fresh copy of Khoj contacted and why; see [Check it yourself](#check-it-yourself-the-network-audit) below.

Khoj removes or disables Google sign-in, sync, usage statistics (UMA/UKM) reporting, crash uploads, and remote search suggestions by default. Google Translate offers, Google Lens, Google's AI Mode in the address bar (with its check at every start), the @gemini and @aimode shortcuts and the "AI innovations" settings are also off. Suggestions and Translate can be turned back on in Settings; they then send what you type, or the page you translate, to the search engine or Google. You can still visit and sign in to Google websites such as Search, YouTube and Classroom like any other site.

## Safety defaults

These are on when Khoj is installed. `khoj://privacy` shows whether each one is on.

- **Family filter.** Secure DNS through Cloudflare for Families blocks adult and malware sites, and Khoj shows its own "This site is blocked" page. Note: on Windows PCs joined to a domain or managed by an organisation, and on Windows with Microsoft Family Safety turned on, Chromium switches secure DNS off; schools can turn it back on with the `DnsOverHttpsMode` and `DnsOverHttpsTemplates` policies.
- **Built-in blocklist.** A short list of adult sites is blocked even if the family filter is off. It is checked on the device; nothing is sent.
- **SafeSearch.** Explicit results are hidden on Google, Bing and DuckDuckGo. Khoj adds the search engines' own SafeSearch settings to search addresses on the device; nothing extra is sent.
- **YouTube Restricted Mode** (moderate). Khoj adds YouTube's `YouTube-Restrict` request header; nothing extra is sent.
- **Tracker and ad blocking.** See below.

## Trackers, ads and third-party cookies (sends less)

Khoj blocks tracking of students by default ([ADR 0030](docs/adr/0030-tracker-blocking.md)). This sends nothing new; it stops pages from sending things.

- **Third-party cookies are blocked** in every profile, so companies whose content a page loads cannot recognise a student from site to site. This is Chromium's own setting with a different default; while a guardian PIN is set and tracker blocking is on, it is locked.
- **Trackers and ad networks are blocked.** When a page tries to load something from a known tracker or advertising domain of another company (about 3,900 domains, from the AdAway list under CC BY 3.0 and Khoj's own additions), the request never leaves the device. The site itself always opens, and nothing from the site's own domain is blocked. Learning sites, video playback, sign-in and payment pages are kept off the list.
- **The list is part of Khoj.** It updates with Khoj's signed releases; the browser never downloads it on its own, so no one learns that you use it.
- **The count stays here.** Khoj keeps one number, how many requests it blocked today, with the guardian's settings in `Khoj Guardian/trackers.json` in the browser's data folder. It records no sites or trackers, and the number is never sent to a dashboard or anywhere else. `khoj://privacy` shows it.
- **Who can change it.** Students cannot. A guardian, with the PIN at `khoj://guardian`, can turn it off for the device or allow trackers on sites that do not work without them. On Windows a school can turn it on or off with a policy. Exam mode and class sessions keep it on.

## Speed on low-memory computers

Khoj turns on Chromium's Memory Saver and, on battery, Energy Saver by default, and stops extensions from running after you close Khoj. These are settings on this device; nothing is sent. You can change them in Settings.

On computers, when memory runs low, Khoj keeps tabs it sees as learning (worked out on the device from the address and title) and lets Chromium free other tabs first. Nothing is stored or sent.

## Check it yourself: the network audit

Every Khoj release with a Linux build publishes a network audit, `khoj-<version>-network-audit.md`, attached to the release and summarised in its release notes. It is made by starting a fresh copy of that release with Chromium's own network log on, leaving it on the new tab page for 3 minutes, opening every `khoj://` page and one plain website, and listing every host the browser looked up or connected to, with the reason for each. The release is not published if a host appears that this page does not explain. You can run the same audit on your own computer: see [docs/network-audit.md](docs/network-audit.md) for the exact steps.

## Blocked websites and requests

A guardian can block websites of their choice at `khoj://guardian`. When a site on that list is blocked, the block page offers "Ask my guardian":

- **The guardian is nearby:** they type their PIN on the block page and allow the site for today or always. Nothing is sent.
- **A dashboard is linked:** the student can send a request. Only the site's name, the time and an optional short note go to the dashboard. The dashboard deletes requests after 30 days.

Approvals never unblock Safe Browsing warnings, Khoj's built-in adult list or the family filter. The guardian's lists, approvals and the last 30 days of requests are kept in the browser profile on this device; removing the guardian PIN clears them. `khoj://guardian` shows them all, and the guardian can remove any approval there.

## Daily time limit (kept on this device)

A guardian (with the PIN) or a school can limit the time a student spends each day on sites that are **not** learning sites. It is off by default.

- Time is counted the same way as learning time: only while a Khoj window is in front and the student is active, on pages that Khoj does not see as learning. Learning sites never count.
- Khoj keeps only **today's total** as one number, with any extra time the guardian added and whether the "5 minutes left" pop-up was shown, in `Khoj Guardian/time-limit.json` in the browser's data folder. It keeps no list of sites, resets at midnight, and the file is removed when there is nothing to keep.
- Nothing about it is sent anywhere. Dashboards still receive only daily learning minutes per subject and the count of safety blocks; pages stopped by the time limit are not counted there.
- When the time is up, the block page says so kindly. The guardian can add time for today with the PIN on the device. `khoj://learning` and the new tab page show the student the time left.

## Eye care breaks (kept on this device)

After a long stretch on screen (45 minutes by default), Khoj suggests a break and looking outside. See [ADR 0029](docs/adr/0029-eye-care.md).

- Screen time is counted like learning time (a Khoj window in front and the student active), on any page. Khoj keeps, per student, today's longest stretch and the number of breaks, and the student's choices (how often, and the optional 20-20-20 reminder), in `Khoj Guardian/eye-care.json`. The guardian's default is kept with the guardian settings.
- **"Check your eyes"**: if pages are often zoomed above 125% on several sites, on 3 of the last 14 days, `khoj://learning` suggests an eye test. Khoj keeps only which days that happened and, for today only, up to three short codes (hashes) made from site names, to count different sites. This is a health inference: **only the student sees it**, on their own page. It is never sent anywhere and never shown to a guardian, a school or a dashboard. The student can hide it.
- Khoj never uses the camera for this.
- Reminders are not shown during an exam, a class session or school time. Nothing about eye care is sent to a dashboard.

## Data meter and data saver (kept on this device)

`khoj://data` shows how much data Khoj uses and can make it use less ([ADR 0027](docs/adr/0027-data-saver.md)).

- Khoj counts the bytes of its own network requests: per day, as mobile data or other data, and per site of the page they belong to. Private windows count only in the totals; their sites are not kept. It is kept for 31 days in `Khoj Guardian/data-usage.json` in the browser's data folder, with your data saver and budget settings.
- It is never sent anywhere. It is not part of the dashboard's daily totals and not in problem reports. "Clear the data meter" deletes it.
- The data budget only shows notices at 80% and 100%. It never blocks a site.
- While data saver is on, websites receive the `Save-Data: on` hint (see the table above). Videos wait for a tap and Khoj does not preload pages. "Fewer images", if you turn it on, holds back pictures on sites you did not choose; Khoj's own pages always show them.

## Exam mode (kept on this device)

A teacher can make an exam file at `khoj://exam` and start it there to keep the browser on an online test until the time is up or someone types the quit code or the guardian PIN. See [docs/exam-file.md](docs/exam-file.md).

- The exam file is made in the page and saved as a normal download. Its quit code is stored only as a salted hash (PBKDF2-HMAC-SHA256). Nothing is uploaded.
- While the exam runs, Khoj keeps the exam file, when it started and ends, and **how many times Khoj stopped being the window in front** (on Android, how many times the app went to the background) in `Khoj Guardian/exam.json`, and the exam's browser rules in `Khoj Guardian/managed/zz-exam.json`. Both files are deleted when the exam ends.
- The only thing sent is the exam key header above, to the exam's own sites. The leave count, the times and the result are **not** sent anywhere; the finish screen shows them once on the device and they are gone after a restart.
- When the exam ends, Khoj clears cookies, site storage and cache of the exam's sites (unless the exam file says not to), so the next student does not stay signed in.
- Learning time and the daily time limit do not count during an exam.

## Class sessions and school time (from a school dashboard)

A school that runs a Khoj dashboard can start a **class session** for a group ("Fractions, until 11:40: only these sites") and set the group's weekly **school time**. See [ADR 0026](docs/adr/0026-classroom-sessions.md).

- Only browsers linked to that dashboard (by the guardian's link, or the own link of the student using Khoj) are affected. The browser asks the dashboard what applies, sending only the link's device token. The dashboard learns that a linked device asked and when; it keeps no record of it (these requests are logged only at debug level, and the request log never names a device). Unlinked browsers never ask.
- The teacher **cannot see the student's screen, tabs or browsing**, and nothing about pages is sent because of this. During a lesson or school time, blocked pages are not counted in the daily totals either.
- The last answer (the lesson's title, sites and end time, the school time and the school's name) is kept in `Khoj Guardian/classroom.json` so school time works offline. It is deleted when the dashboard is unlinked or removes the device.
- Learning time counts as usual; the daily time limit is separate.

## Guardian PIN and school policies

A guardian can set a PIN at `khoj://guardian` to lock the protections. The PIN is stored on the device only as a salted hash (PBKDF2-HMAC-SHA256), and nothing is sent anywhere. The PIN lets a guardian change settings; it does **not** let them see browsing history, searches or what a student types.

Schools can set the same protections with operating-system policies. See [docs/school-setup.md](docs/school-setup.md). Students can always see at `khoj://privacy` whether a guardian or a school manages the browser.

## Learning time (kept on this device)

Khoj notes how long you spend on learning sites, so you can see your own progress at `khoj://learning` ("My learning").

- It counts time only while a Khoj window is in front and you are active, never in private (incognito) or guest windows.
- The subject and NCERT topic are worked out **on this device** from the site name and page title. No page contents, no typing and no cloud AI are used.
- It is stored in your browser profile for 90 days, then deleted. You can correct which subject a site counts as, or delete all of it, on the "My learning" page.

## Students sharing one device (kept on this device)

If brothers and sisters share one phone or computer, a guardian (with the PIN) can add up to six students at `khoj://students`. Nothing is sent anywhere because of this.

- For each student Khoj keeps a first name or nickname, an optional class, an avatar colour and, if the guardian chose, their own daily time limit. A student's PIN is stored only as a salted hash.
- Each student's learning time and today's time against the limit are kept in separate files on the device. Who is using Khoj right now is kept in memory only.
- Everything else in the browser is shared by the students: history, bookmarks, saved passwords, website sign-ins, downloads and the guardian's website lists. A guardian can choose to close the tabs, and to clear history and site data, each time a different student picks their name.
- When a student asks to open a blocked website, the request notes which student asked, so the guardian sees the name.
- Each student can be linked to a dashboard on their own (below). That link sends only that student's daily totals, exactly as a device link does.

## Reading and accessibility settings (kept on this device)

Each student can choose text spacing, text size, a colour tint, higher contrast, a reading ruler and a stronger focus outline at `khoj://reading` ([ADR 0028](docs/adr/0028-reading-and-accessibility.md)). Nothing is sent anywhere because of this.

- The choices are kept in one file on the device, for each student (or for the device when nobody has been added). They are never synced, never sent to a dashboard and never put in a report.
- Guardians do not see them on `khoj://guardian`. A guardian with the PIN can change a student's settings for them on `khoj://reading`, for example for a young child.
- Removing a student deletes their reading settings.
- The settings change how websites look on this device only. Websites are not told which settings are on, though a page's own code can measure the spacing or size of its text, as it can for any user's font settings.
- They keep working in exam mode and in class sessions.

## School or family dashboard

A guardian can link Khoj to a dashboard server that a school or family runs itself (see [server/README.md](server/README.md)). Linking needs the guardian PIN and a one-time pairing code. Once linked, the browser sends, at most a few times a day:

- for each day: minutes per **subject** (for example "Maths: 42") and the **number** of pages blocked
- the device name the guardian typed, and the Khoj version

On a shared device, the guardian's link sends the totals of all students together, and a student's own link (made at `khoj://students`) sends only that student's totals, with the name the guardian typed for it.

It **never** sends website addresses, page titles, search queries, page contents, screenshots, keystrokes, passwords, messages or the time of day of any visit. The one exception is a website request the student chooses to send (above): the site's name, the time and their note. If the dashboard has class sessions, the browser also asks it for the current lesson and school time (above), sending only its device token. The exact format is public in [docs/dashboard-protocol.md](docs/dashboard-protocol.md). Students can see at `khoj://privacy` and on "My learning" whether a dashboard is linked and its name.

## Welcome page and new tab page

The first time a new profile starts on a computer, `khoj://welcome` asks which language Khoj's pages should use (Hindi or English) and whether a guardian is setting up the browser. The language choice is saved on this computer only. It is not sent anywhere.

The new tab page shows today's learning time and whether a guardian or school protects the browser. Both are read on the device. The NCERT class you pick is saved in this browser only. A subject button is an ordinary search with your search engine, sent only when you click it, just like typing the search yourself.

## Extensions

By default students can add extensions. A guardian can choose "only approved extensions" or "no extensions" at `khoj://guardian`; Khoj then uses Chromium's own extension policies on this computer. Nothing is sent.

## Android

Khoj for Android follows the same rules and makes the same connections as on a computer. Learning time counts only while a learning page is on screen. Android has no browser extensions. Updates are downloaded from Khoj's GitHub releases page, and Android installs one only if it is signed by the Khoj team.

## Questions

Open an issue on this repository for privacy questions. For a security concern, see [SECURITY.md](SECURITY.md).
