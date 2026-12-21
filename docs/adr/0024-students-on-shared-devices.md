# 0024. Students on a shared family device

Status: Accepted, 2026-12

## Context

In many Indian homes one phone or one computer is shared by two or three
brothers and sisters. Until now Khoj kept one learning record, one time limit
and one dashboard link per device, so a guardian saw the total of everyone,
an older student could use up a younger one's time, and a school dashboard
could not tell the students apart.

Chromium has profiles for this on computers ("Who is using Chrome?"). They
do not help here:

- **Android Chromium has no profiles.** It has one regular profile and an
  incognito one. Most Khoj students use Android phones.
- **Desktop profiles split everything.** Each profile has its own policies,
  extension settings, history and Khoj files. A guardian would set the PIN,
  website lists and protections once per profile, and a student could add a
  fresh profile with none of them. Chromium can lock profile creation with
  policy, but then the guardian cannot add a student either.
- **Android work profiles and operating-system users** are outside Khoj's
  control. Many budget phones hide them, and a guardian would have to set
  Khoj up again in each.

## Decision

**Students live inside one profile.** A guardian (with the PIN) adds up to
six students at `khoj://students/?manage`. Each student has a short name (up
to 20 letters), an optional class from 1 to 12, one of eight avatar colours,
an optional PIN of their own (4 to 6 digits) and an optional daily time limit
of their own. The list is stored in
`<user data dir>/Khoj Guardian/students.json`, next to the guardian PIN (ADR
0007). Student PINs are stored as PBKDF2 hashes with their own salt, like the
guardian PIN, and wrong student PINs share one wait (5 tries, then 30 seconds
doubling to an hour), separate from the guardian PIN's.

**With no students, nothing changes.** Khoj keeps one record for the device,
as before.

**The first student keeps what is there.** The first student added owns the
existing `learning.json` (in each profile) and `time-limit.json` in place, so
nothing is moved or lost. Every other student gets their own files:
`Khoj Learning/learning-<id>.json` in each profile and
`Khoj Guardian/time-limit-<id>.json`. A student's own dashboard link, for
every student including the first, is `Khoj Guardian/dashboard-<id>.json`;
the device's link in `dashboard.json` stays the device's. Removing a student
deletes their files.

**Who is using Khoj.** The active student is kept in memory only, never on
disk:

- With two or more students, Khoj opens `khoj://students` at start: "Who is
  using Khoj?", large cards with each student's initial and colour, laid out
  as Chromium's profile picker. A student with a PIN types it.
- Until someone picks, browsing works but nothing is added to any student's
  learning record, time counts for every student, and the strictest limit
  applies: the time is up as soon as any student's time is up. This stops a
  student from skipping the picker to get more time.
- A "Guardian" card (guardian PIN) pauses all counting until a student picks
  or Khoj restarts.
- With one student, that student is picked at start.
- "Switch student" is in Khoj's toolbar menu on computers, on the new tab
  page (a chip with the student's initial and name), on `khoj://learning` and,
  on Android, on `khoj://learning` and `khoj://guardian`.

**What is per student.** The learning record, today's time against the limit,
the time limit itself (if the guardian set one for the student), the NCERT
class on the new tab page (starting from the student's class) and the
dashboard link.

**Time limits.** A student's own limit replaces the guardian's device limit
for that student. A school's registry limit (ADR 0022) always wins over both,
and a school that turned limits off turns off students' limits too. Own
limits apply only while a guardian PIN is set, like the guardian's limit.

**What stays shared.** Everything else in the browser: history, bookmarks,
saved passwords, website sign-ins, downloads, the guardian's blocked and
allowed websites and all protections. Website requests (ADR 0021) record
which student asked, and the guardian sees the name; the lists themselves
stay device-wide. `khoj://students/?manage` says this plainly in "What
students share".

**When students switch** (guardian settings):

- "Close tabs when switching", on by default: when a different student
  picks, Khoj closes the tabs left open (in every window, including private
  ones), apart from the picker itself.
- "Clear history and site data when switching", off by default: Khoj also
  clears history, cookies and site data, cache, saved form entries and the
  downloads list with Chromium's `BrowsingDataRemover`, for all time. The
  guardian confirms first, because it signs everyone out of every website at
  each switch. Khoj's own files are not touched.

**Dashboards.** Each student can be linked to a dashboard on their own, with
a pairing code of their own. The dashboard sees the student as one more
device, with its own token, and gets only that student's daily totals (ADR
0010). No server or protocol change is needed. A link made on
`khoj://guardian` keeps working and reports the totals of all students
together, so existing setups see no change. A website request goes to the
asking student's own link if they have one, else to the device link.

**Privacy.** Nothing new leaves the device: a student's own link sends the
same daily totals a device link sends, only fewer of them. The name the
guardian gives the link (suggested as "<name> on Khoj") is the device name
the dashboard already receives. `PRIVACY.md` and `khoj://privacy` describe
the new on-device file.

## Consequences

- Brothers and sisters get their own learning records and limits on one
  phone, and a school can see each one, with no change to dashboards.
- This is not a lock between students. Without student PINs, anyone can pick
  any name; a student who knows another's PIN can use their time. Shared
  history and sign-ins are only cleared if the guardian turns that on.
- Like the other Khoj files, `students.json` is a file in the profile.
  Someone who can edit files can change it; the PIN hashes are safe to keep
  there, the rest is not secret.
- Desktop windows from other Chromium profiles still record to the active
  student, as learning time always covered every profile.
- The picker opens as a tab at start, after session restore. A student can
  close it and browse; then the strictest limit applies and nothing is
  recorded for anyone, which is the point.

## Follow-ups

- Website lists of their own for each student.
- On computers, one Chromium profile per student, created and locked by
  Khoj, for those who want history and sign-ins kept apart too.
- A dashboard screen that groups the links of one family's students.
