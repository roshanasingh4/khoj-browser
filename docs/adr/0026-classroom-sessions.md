# 0026. Class sessions and school time

Status: Accepted, 2026-12

## Context

Teachers in computer labs and classes with phones asked for one thing again
and again: "during my lesson, only the sites for the lesson". Today a school
can block sites for good (policies, the guardian's list) or lock a test with
exam mode (ADR 0025), but nothing sits in between: a light limit that a
teacher turns on for 40 minutes from the dashboard they already use, and a
weekly school time when only learning sites open.

Most schools that run a Khoj dashboard (ADR 0009) link every lab computer and
many students' phones to it. The dashboard already knows each device's
group. It does not know, and must not learn, what a student is looking at.
Khoj has no telemetry and no cloud AI, and this feature adds neither.

## Decision

**On the dashboard.** For one of their groups, a teacher (any member of the
group, or an admin, as for website requests) can:

- **start a class session now**: a lesson title (at most 80 characters), the
  sites the lesson needs as host patterns (`example.com` for one host,
  `*.example.com` for a site and its subdomains, at most 100, the same form
  as exam files), whether Khoj's built-in learning sites stay open too, and
  how long (10 to 240 minutes) or until when today. Starting a session ends
  the group's running one. The teacher can end it early;
- **set the weekly school time**: for each day, up to two time ranges, in
  the school's time zone (`Asia/Kolkata` by default, or the server's `TZ`),
  and the group's own sites. The server stores wall clock times and the
  zone, not UTC, so "9:00 to 13:00 on Mondays" stays right all year.

The pages are in English and Hindi and use the dashboard's existing look,
sign-in and CSRF checks. Starting and ending sessions and saving school time
go to the audit log with the group name and lesson title only, never the
sites. Ended sessions are deleted after 30 days.

**Protocol.** A new optional feature `classroom` and one endpoint,
`POST /api/v1/classroom`, documented in
[docs/dashboard-protocol.md](../dashboard-protocol.md). The browser sends only
its device token. The answer has the server's clock, the school's name, the
group's running session (or `null`) and its school time (or `null`). Older
servers do not list the feature, so the browser never asks them; older
browsers never ask.

**Which link.** On a shared device (ADR 0024) the classes that apply come
from the own link of the student using Khoj, if that link is to a dashboard
with class sessions, otherwise from the device's link. While nobody has
picked a name, the device's link applies. Each link's last answer is kept
separately, so switching students applies the right school time at once,
even offline.

**How often the browser asks.** Once a minute while a session or school
time applies, or school time starts within 15 minutes; every 10 minutes
otherwise. On a network or server error it waits twice as long each time, up
to 30 minutes, and keeps applying what it knew. The 1 minute cadence makes
"end early" and a new lesson inside school time arrive within about a
minute, which is what a teacher waits for in front of a class; at 40 devices
in a lab that is under one request a second, which a small school server
handles easily. The 10 minute cadence outside school time means a session
started at an odd hour can take up to 10 minutes to arrive; teachers who
need it faster set school time. The server allows 120 requests per hour per
device.

**Offline.** The last answer for each link is kept in
`<user data dir>/Khoj Guardian/classroom.json`, with the difference between
the server's clock and the device's. School time applies without a network,
and a session ends on time offline. A session started on the dashboard
reaches only browsers that can reach the server; the dashboard says so next
to the start button.

**Enforcement.** In the existing safety throttle, after Khoj's adult list
and the guardian's list and before the daily time limit:

- while a session runs, pages open only on the session's sites, and on
  learning and mixed sites if the teacher allowed learning sites;
- otherwise, during school time, pages open only on learning and mixed sites
  and the group's sites.

Pages on mixed sites (YouTube and the like) are checked one by one, as the
time limit does (ADR 0022): every 15 seconds the learning tick classifies
the page on screen, and a page that matches no topic makes way for the block
page. The same tick moves a page that was open when a session started to the
block page. Other pages show `khoj://blocked` with the new reason `class`:
the lesson title and end time (or "School time until 14:00") and the
school's name. There is no "Ask my guardian" and no PIN: a class is the
school's decision, and the guardian's way out is unlinking the dashboard in
`khoj://guardian`. When the class ends, the block page offers the site again.
Class blocks are not counted in the daily blocked total, like time limit
blocks.

**Order.** Exam mode wins over a class: during an exam only the exam's
rules apply. Khoj's adult list and Safe Browsing always apply. A class does
not change the guardian's lists.

**Showing it.** `khoj://learning` and the new tab page show "Class:
Fractions until 11:40" or "School time until 14:00". `khoj://guardian` says,
read only, that the linked dashboard can set school time and class sessions.
`khoj://privacy` has a row for the request and one for `classroom.json`.
There is no new `khoj://` page. Android behaves the same, without toolbar UI.

**Learning time** counts as usual during a class. The daily time limit is
independent: a page a class allows can still be stopped by the limit, and
learning sites never count toward it.

**No new patch.** `ClassroomClient` (`browser/khoj/khoj_classroom.*`) is a
service started with the others. Site pattern matching is shared with exam
mode (`IsValidSitePattern` and `MatchesSitePatterns` in
`khoj_site_rules.h`) instead of copied.

## Privacy

The server learns that a linked device asked, and when; it learns nothing
about pages, tabs or the student. It does not store when a device asked:
these requests are logged only at debug level, and the request log never
names a device. Only linked devices ask. Nothing new is sent by unlinked
browsers. PRIVACY.md and `khoj://privacy` list the request and the kept
file.

## Alternatives considered

- **Push from the server (WebSocket, server-sent events, FCM).** Instant,
  but a long-lived connection from every device, a new kind of server, and
  on Android a Google service. A one-minute poll is simple, works through
  school proxies and costs little.
- **Store school time in UTC.** Simpler to compare, but wrong whenever the
  zone's offset changes, and the dashboard page would show times the teacher
  never typed. Wall clock time and a zone, with the current offset in each
  answer, keeps the page and the device honest. India has no daylight saving
  time; elsewhere a device is off by an hour until its next answer after a
  change.
- **Let the guardian PIN lift a class block.** Parents would ask for it, but
  then the class rule means nothing on a family phone the child also uses at
  school. The guardian can unlink the dashboard instead, which is visible.
- **A separate throttle or a new `khoj://class` page.** More code and a new
  patch for little gain; the safety throttle already decides what opens,
  and existing pages have room for one line.
- **Copying the exam's site matching.** Two copies drift apart. A small
  shared helper keeps exam files and class sessions reading patterns the
  same way.

## Consequences

- Teachers get a lesson-length limit from the dashboard they already run,
  with no per-device set-up beyond linking.
- Students see why a site is closed, until when and who set it, and are told
  they did nothing wrong.
- One new request goes to a dashboard the guardian already linked, carrying
  nothing new.

## Limits

- A session reaches a device only when it next asks: within a minute in
  school time, within 10 minutes otherwise, never while it is offline.
- Times use the device's clock, corrected by the server's clock at the last
  answer. A student who moves the clock after that moves the class with it,
  until the next answer corrects it.
- A school time in a zone with daylight saving time is an hour off from the
  change until the next answer.
- The rules are per browser, not per computer: another browser or app is
  outside Khoj's reach, as for exam mode.
- Tabs restored at start-up, before the services start and the saved answer
  is read, are not checked by the throttle; the learning tick catches the
  page on screen within 15 seconds.

## Follow-ups and out of scope

- **Seeing students' screens or tabs: never.** Khoj will not send screens,
  tabs, addresses or titles to a teacher.
- **Sending a link to the whole class**: maybe later, as its own decision.
- **School time from Windows policies or the registry**, for schools without
  a dashboard: later, if asked for.
- **Finding the dashboard on the school's network (LAN discovery)**: not
  now; linking stays explicit, with a pairing code.
