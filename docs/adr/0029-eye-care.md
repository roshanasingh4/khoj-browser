# 0029. Eye care breaks

Status: Accepted, 2026-12

## Context

Students in India now spend long stretches on screens for school work, and
short sight (myopia) is common and often uncorrected. In a study of Delhi
school children, 13.1% were myopic and only 24.7% of those wore the right
glasses ([PubMed 25719391](https://pubmed.ncbi.nlm.nih.gov/25719391/)).

What helps, and how strong is the evidence:

- **Time outdoors** has the best evidence for prevention. In a randomised
  trial in Guangzhou schools, 40 extra minutes outdoors each school day cut
  the 3-year incidence of myopia from 39.5% to 30.4%
  ([JAMA 2015](https://jamanetwork.com/journals/jama/article-abstract/2441261)).
- **The 20-20-20 rule** (every 20 minutes, look 20 feet away for 20 seconds)
  has only small, uncontrolled studies in adults, about eye strain
  ([PubMed 35963776](https://pubmed.ncbi.nlm.nih.gov/35963776/)). It can make
  tired eyes more comfortable; it is not a cure or a prevention.
- **The right glasses** matter. India's school eye screening, part of the
  national programme for control of blindness and visual impairment since
  1994, gives free spectacles to school children who need them, and the
  Rashtriya Bal Swasthya Karyakram (RBSK) screens children for vision
  problems ([NPCB overview on Vikaspedia](https://en.vikaspedia.in/viewcontent/health/nrhm/national-health-programmes-1/national-programme-for-control-of-blindness?lgn=en)).
  Coverage varies by state and school, so Khoj says "often free".

Khoj already measures active screen time on the device every 15 seconds
(the learning tracker, ADR 0012) for learning time and the daily time limit
(ADR 0022). It can use the same ticks for break reminders without any new
data leaving the device.

## Decision

**Break reminders, on by default.** The learning tracker's ticks (a normal,
non-private Khoj window in front and the student active, or a video playing;
on Android the tab on screen) count as screen time on any page, Khoj's own
pages included. Five minutes without a tick is a break. After a stretch of
the chosen length (45 minutes by default; 30, 45, 60 minutes or off), Khoj
shows a small, quiet message: "Time for a break. Look out of a window or
step outside for a few minutes."

- On computers it is the same kind of pop-up as the time limit's heads-up: a
  Chromium transient notification in the corner of the screen, silent, that
  closes on its own. It needs no notification permission and is not an
  operating-system notification.
- On Android the time limit shows nothing (ADR 0022). For eye care, Khoj
  uses one of Chromium's messages, the small banner at the top of the tab
  that closes on its own or with a swipe. Messages need an identifier, so
  patch 0023 adds `KHOJ_EYE_CARE` to `MessageIdentifier`. A full page such as
  `khoj://blocked` would be too strong for a reminder.
- "Remind me in 10 minutes" is offered once per stretch. If the student
  carries on, the next reminder comes after another full stretch.
- It never blocks or covers a page.
- It is not shown during an exam (ADR 0025) or while a class session or
  school time applies (ADR 0026), so tests and lessons are not interrupted.
  The time still counts, and a reminder that fell due comes once the exam or
  lesson ends. School time is included because during school time the
  teacher runs the class and its breaks.
- A break is counted only after a stretch of at least 10 minutes, so a quick
  look at the screen is not a break of its own.

**20-20-20, off by default.** A student can turn on a reminder every 20
minutes of continuous use: "Rest your eyes. Look at something far away for
20 seconds." It is described as comfort for tired eyes, not as treatment. It
is skipped when a break reminder is shown at the same moment.

**Outdoor time on "My learning".** `khoj://learning` gets an "Eye care"
section: today's longest time on screen without a break, the breaks taken
today, and a daily tip that daylight is good for growing eyes and to spend
some time outdoors every day. No new page: the student's own page is where
they already look at their time.

**"Check your eyes" suggestion.** Students who struggle to see often make
pages bigger. When a page on screen is zoomed above 125% (Chromium's
`HostZoomMap`, which includes the default zoom in Settings and, on Android,
the Accessibility page zoom), Khoj notes the site for today as a 32-bit hash
of its registrable domain. A day with 3 or more such sites is a zoomed day;
3 zoomed days in the last 14 days show a kind card on `khoj://learning`:
"Is it hard to see the screen?", that many students need glasses, that the
right glasses make reading easier, and that eye checks and glasses are often
free through the school health programme (RBSK). "Hide this" keeps it away
for 90 days and forgets the zoomed days, so it returns only if the signal is
seen again. Large text from the reading settings (ADR 0028) is not used, so
this feature does not depend on it.

**Settings.** The student chooses on `khoj://learning`: break length and
the 20-20-20 reminder. A guardian (with the PIN, ADR 0007) sets the default
length for every student on `khoj://guardian`, and can choose "Keep break
reminders on": students can still pick 30, 45 or 60 minutes but not "off".
The guardian's setting is stored with the PIN, like the time limit, and
applies only while a PIN is set. A student's own choice wins over the
default, except that "off" is ignored while reminders are kept on.

The student's choices are kept in Khoj's own file, not in `students.json`:
that list belongs to the guardian and changes only with the guardian PIN,
while a student changes their own break length without it.

## Privacy

Everything stays on the device. Khoj keeps, in
`<user data dir>/Khoj Guardian/eye-care.json`, per learner (the device, or
each student on a shared device, ADR 0024; the first student keeps the
device's entry, as with learning time):

- the student's break length and 20-20-20 choice;
- today's longest stretch and number of breaks (reset each day);
- the zoomed days of the last 14 days, up to three site hashes for today
  only, and the date until which the card is hidden.

The current stretch is in memory only. Nothing is sent to a dashboard.

The zoom signal is a health inference. It is shown only to the student, on
their own page. The new tab page, `khoj://guardian`, the dashboards and the
guardian's student list never receive it; only `LearningHandler` on
`khoj://learning` registers the eye care messages. The guardian's page says
that guardians do not see screen time or anything about the student's eyes.
`khoj://privacy` and PRIVACY.md list what is kept.

While nobody has picked their name on a shared device, or the guardian is
using Khoj, nothing is counted and nothing is shown.

## Alternatives considered

- **Camera-based screen distance**, as Apple's Screen Distance does (on by
  default for children under 13,
  [Apple support 105007](https://support.apple.com/105007)). Rejected: Khoj
  will not use the camera. Even processed on the device, a browser that
  watches a child's face is the wrong trade, and many school computers have
  no camera.
- **Blocking the screen for the break.** Rejected: students lose their
  place in a lesson or a video, and a forced break invites workarounds. A
  gentle reminder respects the student.
- **Sending break data to guardians or dashboards.** Rejected: ADR 0010 keeps
  dashboards to daily learning totals, and the eye signal is health data.
- **Operating-system notifications.** Rejected for the same reasons as
  ADR 0022: they need a permission and are easy to miss or turn off.
- **Using the reading settings' large text** (ADR 0028) as a signal. Left
  out to keep the features independent; page zoom alone is enough for a
  gentle suggestion.

## Consequences

- One new service, `EyeCare` (`browser/khoj/khoj_eye_care.*`), fed by the
  learning tracker's tick, owned by `khoj::StartServices()`.
- A guardian setting (`eyeCare` in the guardian's settings) and an "Eye care
  breaks" card on `khoj://guardian`.
- An "Eye care" section on `khoj://learning`, in English and Hindi.
- Patch 0023 adds one Android message identifier.

## Limits

- Ticks stop when Khoj is not in front, so time in other apps or browsers
  counts as a break. Khoj cannot see screen time outside itself.
- Private and guest windows are not measured, as for learning time.
- On computers, the pop-up appears only if Chromium's own notification
  pop-ups can show; on Android the message shows on the tab on screen.
- A restart starts a new stretch.
- Page zoom is a weak signal: some students zoom for comfort or on a small
  screen. The card is worded as a suggestion and can be hidden.
- The site hashes use `base::PersistentHash`, which is not a secret; someone
  with the file could guess which common sites were zoomed today. They are
  kept for one day only and never leave the device.
