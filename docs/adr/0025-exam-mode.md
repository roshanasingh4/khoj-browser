# 0025. Exam mode for online tests

Status: Accepted, 2026-12

## Context

Schools run class tests and mock board exams on websites: Google Forms,
Microsoft Forms, Moodle quizzes, coaching portals and their own servers.
Teachers asked for a way to keep students on the test while it runs, the
way Safe Exam Browser (SEB) does in many colleges. SEB is a separate program,
needs an install per computer and has no Android app most students can use.
Khoj is already on the lab computers and the students' phones, and already
blocks sites on the device, so it can do the same job without a second
browser and without sending anything to a server.

Exam mode must not become a way to watch students. Khoj has no telemetry and
no cloud AI, and exam mode adds neither. It also must not weaken Safe
Browsing, site isolation, certificate checks or the sandbox.

## Decision

**An exam file.** A teacher makes a `.khojexam` file on `khoj://exam`
(format in [docs/exam-file.md](../exam-file.md)): a title, the test's `https`
start address, the other sites the test needs (`forms.example.com` for one
host, `*.example.com` for a site and all its subdomains, at most 100), how
long it lasts (5 to 300 minutes) and/or a fixed end time, a quit code, and
two options: allow printing (off by default) and clear the exam sites' data
at the end (on by default). The quit code is stored only as a salted
PBKDF2-SHA256 hash (200,000 iterations from the page; files may use 100,000
to 2,000,000). The page builds the file with WebCrypto and saves it with a
normal download; nothing is uploaded. The teacher shares the file like any
other: a pen drive, the school's own site, a chat group.

**Starting.** The student (or the teacher at a lab computer) picks the file
on `khoj://exam`. The page reads it in the page and asks C++ to check it;
C++ parses it strictly (unknown keys, wrong types, a passed end time, an
`http` start address or a file over 64 KiB are refused) and shows a summary
with the exam key before anything changes. Starting checks the file again.
Exam mode then applies to the whole browser, every profile:

- **Sites.** `SafetyThrottle` (patch 0003) checks every main-frame and
  prerender navigation against the exam's sites first. A page outside them is
  cancelled and the tab shows `khoj://exam/?blocked=<host>` ("This site is not
  part of the exam"). `about:blank`, `blob:` addresses and `khoj://exam` stay
  allowed. Khoj's adult list still applies to the exam's sites. The
  guardian's own block list and the daily time limit do not, because a
  teacher's test must open.
- **Chromium's own second line.** A policy file,
  `<user data dir>/Khoj Guardian/managed/zz-exam.json`, sets `URLBlocklist`
  `["*"]` with the exam's sites in `URLAllowlist` (this also covers frames,
  which the throttle does not see), and turns off developer tools, private
  and guest windows, new profiles, downloads, the password manager, printing
  (unless the file allows it) and, on computers, new extensions. The guardian
  folder is loaded by `ConfigDirPolicyLoader` (ADR 0007), which merges files
  in name order with the last one winning, so `zz-exam.json` wins over the
  guardian's `guardian.json` and the guardian's file is never rewritten.
  Operating-system policies from a school still win over both.
- **Tabs.** Every other tab is closed and the test opens. On computers the
  exam tab's window goes fullscreen, and Khoj puts it back in fullscreen
  within a few seconds if it is left.
- **Leaving.** Each time no Khoj window is in front (on Android, each time the
  app goes to the background) is counted. The count is shown on the exam page
  and on the finish screen. It stays on the device; Khoj does not send it.
- **Exam key header.** Page requests to the exam's `https` sites carry
  `X-Khoj-Exam-Key`: the lower-case hex SHA-256 of the address (without its
  `#fragment`) followed by the file's config key (the SHA-256 of the exact
  file). A test site that knows the file can check that the student uses
  Khoj's exam mode with that exact file, as SEB's config key does. Other
  sites never get it, and it says nothing about the student or the device.
- **Learning time and the time limit** stop counting while an exam runs.

**Ending.** The exam ends when the time is up (the duration from the start,
or the end time, whichever comes first, never more than 300 minutes after
the start), when someone types the quit code on `khoj://exam`, or when the
guardian types the guardian PIN there. Wrong quit codes wait 30 seconds after
5 tries, doubling up to 10 minutes; the PIN shares the guardian PIN's
existing limit. At the end Khoj closes the exam sites' tabs, leaves
fullscreen, clears cookies, site storage and cache for the exam sites'
registrable domains (if the file asks, which is the default), removes
`zz-exam.json` and `exam.json`, and shows a finish screen with the title,
start and end times, why it ended and how many times Khoj was left. The
result is kept in memory only and is gone after a restart. On computers a
small Chromium pop-up says "5 minutes left" once.

**State.** `<user data dir>/Khoj Guardian/exam.json` keeps the exam file,
when it started, when it ends and the leave count, so exam mode survives a
crash or restart. An exam whose end passed while Khoj was closed ends as soon
as the browser's windows are back.

**No new patch.** The checks live in the existing safety throttle and the
page is registered with one line in patch 0002. `ExamMode`
(`browser/khoj/khoj_exam.*`) is a process-wide service like `SiteRules`.

**Android.** The same file and rules apply. Other tabs are closed and the
test loads in the exam tab. Android has no fullscreen lock and cannot stop
the student opening other apps, so Khoj counts each time the app goes to the
background instead. Android's own browser settings are native screens that a
WebUI cannot cover.

## Alternatives considered

- **A separate navigation throttle for exams.** Cleaner on paper, but it
  would need a new patch to register it and would run after or before the
  safety throttle in an order that is easy to break. Checking inside
  `SafetyThrottle` keeps one place that decides what opens and keeps the
  patch count down (ADR 0002).
- **Only policies, no throttle.** `URLBlocklist` alone would block the
  sites, but shows Chromium's generic error page and cannot add the exam key
  header. The policy stays as the second line.
- **A file chooser in C++.** A `SelectFileDialog` from the WebUI would need
  more desktop and Android code. Reading the file in the page and checking it
  in C++ is simpler and the check is just as strict. Saving with a blob
  download uses Chromium's normal download path.
- **A kiosk or operating-system lock** (Windows assigned access, Android
  screen pinning). Stronger, but needs admin rights and set-up per device and
  takes over the whole computer. Schools that want it can combine it with
  exam mode; see [docs/school-setup.md](../school-setup.md).
- **Sending results or the leave count to a server or the dashboard.** This
  would let a teacher see who left the test, but it sends new data off the
  device and turns a lock into monitoring. Not done. The finish screen shows
  the count to whoever is at the device.
- **SEB's own config file format.** It is a large plist with many settings
  Khoj could not honour. A small JSON file with only what Khoj enforces is
  easier to read, check and make by hand.

## Consequences

- Teachers get a lock for online tests with no install, account or server.
- Test sites that want proof check one header with a few lines of code
  (example in [docs/exam-file.md](../exam-file.md)); sites that do not care
  need nothing.
- One new header is sent, only to sites the teacher listed and only during an
  exam. PRIVACY.md and `khoj://privacy` list it.

## Limits

- Exam mode locks the browser, not the computer. Another program, another
  browser or a second device is outside Khoj's reach. On Android, other apps
  stay a swipe away; Khoj only counts it.
- Times use the device's clock. A student who moves the clock forward can
  end a timed exam early (the test site would see the early finish). The
  test site's own timer is the one to trust.
- The throttle sees main-frame navigations only. Frames rely on the
  `URLBlocklist` policy, so a test that embeds another site must list it.
- Anyone who has the exam file can compute exam keys, as with SEB's config
  key. The header is good evidence when the teacher starts the file and
  students never get it; otherwise it catches mistakes, not a determined
  student.
- The exam key is sent on page requests (main frame, including redirects
  within the exam's sites), not on images, scripts or fetches.
- Tabs open before the exam are closed when it starts, so their back and
  forward history goes with them.
- A Windows registry policy to start an exam file on every lab computer
  (`ExamFile` under `HKLM\SOFTWARE\Policies\Khoj`) is a planned follow-up.
