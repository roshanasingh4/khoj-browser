# 0015. Khoj looks like its own product on computers

Status: Accepted, 2026-12

## Context

Until now Khoj on Windows and macOS looked like plain Chromium: grey colours,
Chromium's first-run screen and What's New, "Managed by your organization"
when a guardian set a PIN, and Khoj's pages reachable only by typing a
`khoj://` address. Students and guardians could not tell they were using
Khoj, and guardians had no obvious way to find the guardian settings.

Redesigning Chromium's window frame would need large patches that break on
every Chromium update ([ADR 0002](0002-upstream-chromium-small-patches.md)).

## Decision

Five small changes, each through the smallest hook available:

1. **Khoj's colours by default.** The default of Chromium's own colour pref
   (`browser.theme.user_color2`) is Khoj blue, #1446A0. It is a default, not
   a policy, so users can still choose any colour (or "Default") in
   Customize Chrome and nothing shows as managed.
2. **khoj://welcome on first start.** A new profile's first window opens
   khoj://welcome instead of Chromium's first-run screen and What's New.
   Step 1 chooses Hindi or English for Khoj's pages; step 2 asks whether a
   guardian is setting up the browser and leads to khoj://guardian or "Not
   now". The choice is a local-state pref (`khoj.page_language`) and never
   leaves the device. It changes only Khoj's pages, not Chromium's menus,
   which follow the operating system's language.
3. **A Khoj button in the toolbar.** A pinned toolbar action with the Khoj
   logo opens a menu with Learning time, Guardian settings and Privacy. It is
   pinned by default through the default of `toolbar.pinned_actions`.
4. **"Protected by your guardian or school".** Chromium's "Managed by your
   organization" strings are reworded by `scripts/apply_branding.py`, and
   the managed sign links to khoj://privacy.
5. **A new tab page for learning.** Today's learning time, NCERT subjects by
   class, a clear search box and the guardian status. All of it is read on
   the device.

Prefs are registered and defaults replaced from Khoj's code
(`browser/khoj/khoj_prefs.cc`); patches 0007 to 0010 only call into it.

### Why "guardian or school"

Chromium shows the managed sign from static strings when any policy is set.
A guardian's PIN works through policies too
([ADR 0007](0007-guardian-policies-folder.md)), so the same strings appear
whether a guardian, a school or both set the rules, and Chromium cannot tell
which. "Protected by your guardian or school" is true in every case.
"Protected" describes what the rules do for the student, and avoids the
corporate word "organization". khoj://privacy, where the sign leads, says
exactly who set rules and what they can see.

## Consequences

- No data leaves the device for any of this; PRIVACY.md lists the new
  local pref.
- Existing profiles keep their colour and see no welcome page.
- The welcome page does not open when Khoj is first started with web
  addresses on the command line.
- If a user unpins the Khoj button, it is not offered in Chromium's
  "Customize toolbar" list; the pages are still reachable from the new tab
  page and by address. Adding it there would need a larger patch.
- Android is unchanged: it has no desktop toolbar or first-run screen, and
  its own new tab page.
