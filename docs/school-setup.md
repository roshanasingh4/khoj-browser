# Setting up Khoj for a school or family

Khoj is safe by default, so it can be used without any setup. This guide is for guardians and school IT staff who want to lock the protections.

## At home: guardian PIN

1. Open `khoj://guardian`.
2. Set a PIN of 4 to 12 digits that your student doesn't know.
3. Choose the protections: the family filter, Incognito windows, and which extensions are allowed (all, only ones you approve, or none).

With a PIN set:

- the family filter, SafeSearch and YouTube Restricted Mode can't be turned off in Settings;
- Guest mode is off, so nobody can browse around the protections;
- by default, Incognito windows are off. Extensions stay allowed unless you choose "only approved" or "none".

Students can see that a guardian has set a PIN at `khoj://privacy`.

On the same page you can link Khoj to a school or family dashboard you run yourself (see [server/README.md](../server/README.md)). It receives only daily minutes per subject and the number of blocked pages; see [PRIVACY.md](../PRIVACY.md). The PIN doesn't let a guardian see a student's browsing history, searches or what they type.

**Limits.** The PIN protects settings inside Khoj. Someone who can change files on the computer could remove it. For stronger protection:

- give the student a **standard (non-administrator)** account on the computer;
- use the operating-system policies below. They apply to every account and can't be changed from inside the browser.

## In school: operating-system policies

Khoj supports Chromium's [enterprise policies](https://chromeenterprise.google/policies/). The `school-kit` folder has a recommended set:

| File | For |
|---|---|
| [`khoj-recommended-policies.json`](school-kit/khoj-recommended-policies.json) | The policy list, for reference or other tools |
| [`khoj-recommended-policies.reg`](school-kit/khoj-recommended-policies.reg) | Windows: import as administrator with `reg import khoj-recommended-policies.reg`, or copy the values into Group Policy Preferences |
| [`khoj-recommended-policies.mobileconfig`](school-kit/khoj-recommended-policies.mobileconfig) | macOS: deploy through your MDM, or double-click it and approve it in System Settings → Privacy & Security → Profiles |

What the recommended set does:

| Policy | Value | Effect |
|---|---|---|
| `DnsOverHttpsMode`, `DnsOverHttpsTemplates` | `secure`, Cloudflare for Families | Family filter always on |
| `ForceGoogleSafeSearch` | `true` | SafeSearch on Google, Bing and DuckDuckGo |
| `ForceYouTubeRestrict` | `1` | YouTube Restricted Mode (moderate). Use `2` for strict |
| `IncognitoModeAvailability` | `1` | No Incognito windows |
| `BrowserGuestModeEnabled`, `BrowserAddPersonEnabled` | `false` | No Guest mode and no extra profiles |
| `ExtensionInstallBlocklist`, `ExtensionInstallAllowlist` | `["*"]`, `[]` | No extensions, except IDs you add to the allowlist |
| `DeveloperToolsAvailability` | `2` | Developer tools off |
| `DownloadRestrictions` | `1` | Blocks downloads that Safe Browsing flags as dangerous |
| `SyncDisabled`, `BrowserSignin`, `MetricsReportingEnabled` | `true`, `0`, `false` | No browser sign-in, sync or usage reports |

Notes:

- **Linux.** Put JSON policy files in `/etc/khoj/policies/managed/` (for example `sudo cp khoj-recommended-policies.json /etc/khoj/policies/managed/`). Khoj uses its own folder, so other Chromium browsers on the computer are not affected.
- **Windows registry key.** Khoj reads `HKLM\SOFTWARE\Policies\Chromium`. Other Chromium builds installed on the same PC read the same key.
- **Secure DNS on managed Windows PCs.** When a PC is joined to a domain, Chromium turns secure DNS off unless a policy sets it. The recommended set does set it, which keeps the family filter on.
- **Order.** Operating-system policies take priority over a guardian PIN. `khoj://privacy` and `khoj://guardian` tell students and guardians when a school or organisation manages the browser.
- **Check.** Open `chrome://policy` in Khoj to see every policy in effect and where it came from.

## Daily time limit

A guardian or school can limit daily time on sites that are **not** learning
sites ([ADR 0022](adr/0022-daily-time-limits.md)). Learning sites never
count; on mixed sites such as YouTube, only pages Khoj does not see as
learning count. When the time is used up, those sites show a kind "Time's up
for today" page until midnight (device time).

- **Guardian:** at `khoj://guardian`, turn on "Limit time on other sites"
  and choose the minutes for Monday to Friday and, if you like, a different
  value for Saturday and Sunday. On the "Time's up" page you can add 15 or 30
  minutes for today with your PIN.
- **School (Windows):** set DWORD values under `HKLM\SOFTWARE\Policies\Khoj`:

  | Value | Meaning |
  |---|---|
  | `DailyTimeLimitMinutes` | `5` to `720`: the daily limit. `0`: no limit, even if a guardian set one |
  | `WeekendTimeLimitMinutes` | Optional. `5` to `720` for Saturday and Sunday; `0`: no limit on those days. If missing, the daily value applies |

  The school's values win over the guardian's. Time cannot be added on the
  block page for a school's limit. These values are not in the recommended
  `.reg` file by default; uncomment them there to use them.
- macOS, Linux and Android have no school setting for this yet; a guardian
  can set it with the PIN.

On a shared device a guardian can give each student their own limit at
`khoj://students` ([ADR 0024](adr/0024-students-on-shared-devices.md)). The
school's values still win over every student's, and `0` turns students'
limits off too.

Nothing about the limit is sent to a dashboard. Someone who can change the
computer's clock or files can get around it; use standard accounts.

## Trackers, ads and third-party cookies

Khoj blocks trackers, ad networks and third-party cookies for every student
by default ([ADR 0030](adr/0030-tracker-blocking.md)), which helps schools
meet the DPDP Act's rule against tracking children. Websites still open;
only what they load from other companies' tracker and ad domains is
blocked.

- **Guardian:** at `khoj://guardian`, turn off "Block trackers and ads" for
  the device, or add a site that does not work (for example a fee payment
  page) to "Sites where trackers are allowed".
- **School (Windows):** set the DWORD `TrackerBlocking` under
  `HKLM\SOFTWARE\Policies\Khoj`: `1` keeps it on (a guardian cannot turn
  it off), `0` turns it off for the device. The school's value wins.
- **Third-party cookies (every platform):** Chromium's
  `BlockThirdPartyCookies` policy (`true` or `false`) locks the cookie
  setting through Group Policy, MDM or the policy folder.
- macOS, Linux and Android have no school setting for tracker blocking yet;
  a guardian can change it with the PIN.

If a school web application stops working, try it with a guardian's allowed
site first, then tell us at `khoj://report` which domain it needs.

## Exam mode for online tests

Exam mode ([ADR 0025](adr/0025-exam-mode.md)) keeps Khoj on an online test
until the time is up or the teacher types a quit code. It needs no server
and no account.

1. On any computer with Khoj, open `khoj://exam` and fill in "Make an exam
   file": the test's start address (it must start with `https://`), the
   other sites the test loads, the time, and a quit code. Save the file.
2. List **every** site the test needs: sign-in pages, image or video hosts,
   and sites shown in frames. Khoj blocks everything else, frames included.
   Try the file on one computer or phone before the test. The format is in
   [docs/exam-file.md](exam-file.md).
3. On each computer, open `khoj://exam`, choose the file, check the summary
   and press Start. Other tabs close, the test opens in fullscreen, and
   developer tools, private windows, downloads, printing (unless allowed)
   and new extensions are off until the end.
4. To end early, type the quit code (or the guardian PIN) on `khoj://exam`.
   At the end, Khoj clears the test sites' cookies and saved data, so the
   next student starts signed out, and shows how many times Khoj stopped
   being the window in front. That count is not sent anywhere; note it down
   if you need it.

Your test site can check the `X-Khoj-Exam-Key` header to see that the test
is open in exam mode with your file ([docs/exam-file.md](exam-file.md) has a
short example). In a lab, start the file yourself and do not hand it to
students: anyone with the file can compute the key.

Exam mode locks the browser, not the computer. For a stronger lock in a lab,
combine it with the operating system's own kiosk tools: Windows assigned
access or a standard account with no other apps, and on Android, screen
pinning (Settings, Security, App pinning). Use standard accounts so students
cannot change the clock or Khoj's files.

## Class sessions and school time

If the school runs a Khoj dashboard ([server/README.md](../server/README.md))
and its browsers are linked to it, teachers can limit sites for a lesson or
for the school day ([ADR 0026](adr/0026-classroom-sessions.md)).

1. On the dashboard, open a group and choose *Class sessions*.
2. **A lesson now**: type a title, the sites the lesson needs (one per line,
   `example.com` for one site or `*.example.com` for a site and its
   subdomains), whether Khoj's learning sites stay open, and how long or
   until when. Choose *Start*. Linked browsers in the group open only those
   sites, and show "Class: Fractions until 11:40" on the new tab page and
   `khoj://learning`. *End now* ends it early.
3. **School time**: tick the days and times of the school day and list the
   school's own sites. During school time, browsers open only Khoj's
   learning sites and those sites; a lesson narrows it further.
4. A blocked page shows the lesson or school time, until when, and the
   school's name. No PIN lifts it; a guardian who disagrees can unlink the
   dashboard at `khoj://guardian`. Exam mode wins over a class.

Browsers ask the dashboard once a minute during school time and every 10
minutes otherwise, and keep the last answer, so school time works offline
and a lesson ends on time. A lesson started while a browser is offline does
not reach it. Use standard accounts so students cannot change the clock.

## Eye care breaks

After a long stretch on screen (45 minutes by default), Khoj gently
suggests a break and looking outside ([ADR 0029](adr/0029-eye-care.md)). It
never blocks a page, and it is not shown during exam mode, a class session
or school time, so tests and lessons are not interrupted. A guardian can
change the default length and keep reminders on at `khoj://guardian`;
students choose their own length on `khoj://learning`. Nothing about it is
sent to the dashboard.

## Data saver on mobile data

Students on phones, or on laptops sharing a phone's hotspot, can see their
data use and set a data budget at `khoj://data` ([ADR 0027](adr/0027-data-saver.md)).
There is nothing for a school or guardian to set, and no PIN: the budget
only shows notices and never blocks a site. Data saver is on by default on
Android when the phone uses mobile data, and off by default on computers.
Windows sees a phone hotspot as a metered network and turns it on there when
a student chooses "When using mobile data"; macOS and Linux cannot tell a
hotspot from Wi-Fi, so students there choose "Always". Data saver keeps
working during exam mode and class sessions, but pictures always show while
an exam runs.

## Automatic updates (Windows)

By default Khoj tells students when an update is ready and they install it.
On Windows, a school or guardian can make updates install by themselves
([ADR 0020](adr/0020-automatic-install-for-schools.md)):

- **School:** set the DWORD `AutoInstallUpdates` to `1` under
  `HKLM\SOFTWARE\Policies\Khoj` (included in
  [`khoj-recommended-policies.reg`](school-kit/khoj-recommended-policies.reg)).
  Set it to `0` to keep updates manual even if a guardian turns them on.
- **Guardian:** turn on "Install Khoj updates automatically" at
  `khoj://guardian`.

Khoj then downloads each new version, checks it against the Khoj team's
signed release information (exact size and SHA-256), installs it quietly and
asks the student to restart Khoj. Problems are shown at `khoj://update`, and
Khoj tries again later.

Limits:

- It works only when Khoj was **installed for each student's account** (the
  normal double-click install). If you install Khoj for all users with
  `--system-level`, update it with your own deployment tools.
- A release that keeps the same Chromium version must be installed by hand;
  `khoj://update` says so.
- macOS, Linux and Android do not install updates automatically.
