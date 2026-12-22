# 0033. Khoj's own new tab page on Android

Status: Accepted, 2026-12

## Context

Android kept Chromium's native new tab page ([ADR 0014](0014-android-app.md)).
It shows the search engine's logo and Chromium's sample sites, which are links
for browser developers. Most students in India use a phone, so the page they
see most had none of Khoj in it: no NCERT books, no learning time, no Hindi.

## Decision

- New tabs on phones and tablets open the same page as on computers,
  `khoj://newtab` (`webui/newtab/`), with its narrow layout and its photos.
- Use the switch Chromium already has for a web new tab page on desktop
  Android, and turn it on for every device (patches 0002 and 0033), rather
  than rebuild Khoj's design in Android's native views. One page to write,
  translate and test.
- Tabs saved with the old page's address open the new one.
- Incognito tabs keep Android's own page, as on computers.
- The search box is not focused when the page opens, so the keyboard does
  not cover the page.

## Consequences

- Nothing new leaves the device: the page reads only what it reads on
  computers, and its photos are inside the app (about 1.3 MB more).
- The page needs a page process, so it may appear a little later than a
  native one, mostly on phones with 1 to 2 GB of memory. To be measured on
  real phones.
- Chromium tests this switch only on desktop-sized Android. Phone code that
  expects a native page has to be checked at each Chromium update: search for
  casts to `NewTabPage` and for `isNtpUrl`.
- The emulator test (`scripts/android_smoke_test.mjs`) opens the page, a new
  tab from the menu, and a shortcut in a background tab.
