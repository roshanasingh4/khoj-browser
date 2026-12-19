# 0022. Daily time limits for sites that are not learning sites

Status: Accepted, 2026-12

## Context

Guardians asked for a way to limit time on games, videos and social sites
without limiting study. Khoj already measures active time on the device and
classifies each page against NCERT (ADR 0012), so it can tell learning time
from other time without sending anything anywhere. Schools asked for the same
on lab computers.

## Decision

**Off by default.** A guardian turns the limit on at `khoj://guardian`
(behind the PIN) and chooses minutes per day: 30, 60, 90, 120, 180 or any
value from 5 to 720, with an optional different value for Saturday and
Sunday. It is stored with the PIN (ADR 0007) and applies only while a PIN is
set. It is a Khoj setting, not a Chromium policy.

**Schools.** On Windows, a school sets the DWORD values
`DailyTimeLimitMinutes` (0 turns limits off, even a guardian's; 5 to 720 sets
the limit) and optionally `WeekendTimeLimitMinutes` (0 means no limit on
Saturday and Sunday; missing means the same as weekdays) under
`HKLM\SOFTWARE\Policies\Khoj`, the key Khoj already reads for
`AutoInstallUpdates` (ADR 0020). The school's values win over the
guardian's, as operating-system policies do. Other platforms have no Khoj
policy key yet; there a guardian sets the limit with the PIN.

**What counts.** Exactly the time that learning time measures (a normal,
non-private window in front, the student active in the last 90 seconds or
the tab playing sound, 15-second ticks; on Android the tab on screen), on an
`http` or `https` page that the classifier did not find to be learning. Khoj's
own pages, the new tab page and the block page never count. Time is counted
once per device across every profile, since the guardian's settings also
cover every profile.

- **Learning sites** (the taxonomy's learning domains) never count.
- **Mixed sites** such as YouTube: a page counts only when the classifier did
  not match a topic, so a Class 9 photosynthesis video does not count and a
  music video does. This is the classifier's existing "mixed with match"
  rule, applied tick by tick using the current title.
- **The student's corrections** on `khoj://learning` change their own
  learning statistics only. Marking a site as a subject does not exempt it
  from the limit; otherwise a student could lift the limit for any site.

**When the time is used up.**

- New navigations to sites that are neither learning nor mixed sites open
  `khoj://blocked?host=<host>&reason=timelimit` from the safety throttle, as
  for other blocks.
- Mixed sites still open, because at the start of a navigation the page
  title is not known. Their pages are checked on every tick: a page that is
  not learning makes way for the block page within 15 seconds.
- A tab that is already open on a non-learning page is moved to the block
  page on the next tick in which it is on screen. Background tabs are not
  checked, because they do not count either; they are checked as soon as
  they are shown.
- Incognito windows (when a guardian allows them) are not counted, as for
  learning time, but the throttle still blocks non-learning sites there once
  the time is up.
- The block page is kind: "Time's up for today", learning sites still open,
  the time starts again at midnight. A guardian can type the PIN there to add
  15 or 30 minutes for today (at most 240 extra minutes a day). Wrong PINs
  share the existing limit (5 tries, then a growing wait). For a school's
  limit, no time can be added on the page.
- Pages stopped by the time limit are not added to the daily blocked-page
  count, which stays about safety blocks.

**Midnight.** "Today" is the device's local date, as for learning time and
"allow today" approvals (ADR 0021). At the first tick or navigation after
midnight, the used time and extra time go back to zero.

**Heads-up.** When 5 minutes are left, Khoj shows one small Chromium pop-up
("5 minutes left today") on computers, a transient notification from
Chromium's own message centre. It needs no permission, does not cover the
page, closes by itself and appears once a day (again after time is added).
Alternatives were weighed:

- An infobar would sit in the tab, but desktop infobars now need an entry in
  Chromium's `ConfirmInfoBarCreationAllowlist` and a new
  `InfoBarIdentifier`, which is two patches into code Chromium is migrating,
  and Android has replaced infobars with its Messages UI.
- Opening the block page early, or a dialog, would interrupt the student and
  could lose what they were typing.

On Android, Chromium does not show transient notifications, and the Messages
UI would need a patch for a new message identifier. Android therefore shows
no pop-up for now; the time left is on `khoj://learning`. A Messages UI
heads-up is a candidate for a later patch.

**Where the student sees it.** `khoj://learning` shows one calm line ("Other
sites today: 35 min left of 1 h") with a thin bar, and the new tab page's
learning card shows one quiet line. Both appear only when a limit applies
today.

**Storage.** Only today's total is kept, in
`<user data dir>/Khoj Guardian/time-limit.json`: the date, seconds used,
extra minutes and whether the heads-up was shown. No sites, no history. The
file is removed when there is nothing to keep.

**No dashboard change.** "Ask for more time" through a linked dashboard is
not offered. The `site_requests` feature is about a host and its approval
adds that host to the allow list; reusing it for minutes would overload its
meaning (a fake host, a new kind of `scope`) and older dashboards would show
nonsense. A clean version needs a new optional feature (for example
`time_requests`) with its own endpoints, storage and dashboard screens, and
it sends something new off the device (that a student ran out of time and
when). That deserves its own decision. Until then the guardian adds time with
the PIN on the device, and daily totals sent to dashboards are unchanged
(ADR 0010).

## Consequences

- Guardians and schools get a simple, private limit that never gets in the
  way of study.
- The classifier's mistakes now matter more: a learning page it misses
  counts toward the limit. The student cannot correct that on
  `khoj://learning`; the guardian can add time, and the taxonomy can grow.
- Mixed sites are judged by title, so a non-learning YouTube page can stay
  on screen for up to one tick (15 seconds) after the time is up.
- Like the PIN and the website lists, `time-limit.json` is a file in the
  user's profile, and the date comes from the device clock. Someone who can
  edit files or change the clock can get around the limit; schools should
  use standard accounts and the registry policy.
- Audio playing in a background tab is neither counted nor stopped.
- `PRIVACY.md` and `khoj://privacy` describe the new on-device record.
