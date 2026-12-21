# 0028. Reading and accessibility settings for each student

Status: Accepted, 2026-12

## Context

Indian studies put dyslexia at roughly 5 to 14% of school children (small
regional samples, so the range is wide), and UDISE+ counts about 2.2
million enrolled students with special needs. Many more students simply read
better with larger text or more space. On a shared family phone these
students borrow a browser set up for someone else.

What helps is well studied. Extra letter, word and line spacing reduces
reading errors for dyslexic readers. So-called dyslexia fonts show no benefit
over ordinary fonts in controlled studies, so Khoj does not ship one. Some
readers find a soft tint more comfortable than bright white; the evidence is
mixed, so Khoj offers tints as a comfort choice and makes no claim. A ruler
that shades the lines around the one being read helps students keep their
place, and a strong focus outline helps keyboard users.

Microsoft's Edge Kids Mode was a separate mode that children had to enter and
that did not carry their own settings; it was retired. The lesson: these
settings must apply to normal browsing, on every site, and belong to the
student.

Accessible material for Indian students exists but is hard to find: NCERT
textbooks for Classes 1 to 5 as Indian Sign Language videos (CIET-NCERT, also
on DIKSHA, more classes in progress) and Sugamya Pustakalaya, the
Government of India's free library of accessible books.

## Decision

**A page, `khoj://reading`** ("Reading and accessibility"), in the side menu
of Khoj's settings pages, with these settings:

- **Text spacing**: Normal, More or Most. Most is at least WCAG 1.4.12 (line
  height 1.8, letter spacing 0.12em, word spacing 0.16em, paragraph spacing
  2em); More is about half of that.
- **Text size**: Default, Larger (125%) or Largest (150%).
- **Colour tint**: none, cream, light blue, light green or light yellow.
- **More contrast**.
- **Reading ruler**: a band about three lines high that follows the pointer,
  a finger or the keyboard focus and shades the rest of the page.
  Alt+Shift+R (Option+Shift+R on a Mac) hides or shows it on a page.
- **Clear focus outline**: a 3 pixel yellow outline with a black inner edge,
  visible on light and dark pages.

A preview card shows English and Hindi sample text with the chosen settings
as they change. Every change is saved at once; "Back to normal" resets all
of them.

**Who chooses.** The student, for themselves, with no PIN: the settings only
change how pages look for them. While the guardian uses Khoj (after the
guardian PIN on `khoj://students`), the page offers a list of students and
the guardian can set any student's settings. While nobody has picked their
name on a shared device, the page asks them to pick it first. Incognito and
Guest windows follow the active student's settings but cannot open the page.

**Stored per student.** `<user data dir>/Khoj Guardian/reading.json` has one
entry per student, keyed by the student id, or `device` with no students. As
with learning time (ADR 0024), the first student takes over the `device`
entry. Settings at their defaults are not stored, and the file is deleted
when no entry is left. `Reading` (`browser/khoj/khoj_reading.*`) reads it at
start and applies the active learner's settings whenever `Students` reports
a change (a student picks their name, the list changes). While nobody or the
guardian is using Khoj, pages look normal.

**How the settings reach web pages.** Chromium has no per-tab "text spacing"
or "user style sheet" that works on desktop and Android, so:

- **Text size** sets the default page zoom of the tab's browser context
  (`content::HostZoomMap::SetDefaultZoomLevel`), in memory only. The user's
  own default zoom pref is not written, and comes back when the student
  chooses Default or a student with Default takes over. The chosen size is a
  minimum: if the user's own default zoom is larger, it stays. Zoom set for
  one site keeps winning, as in Chromium.
- **Everything else** is applied by a small script,
  `webui/reading/reading_page_script.js`. `ReadingTabHelper`, a
  `WebContentsObserver` attached to every `WebContents` with its first
  navigation (from `SafetyThrottle::MaybeCreateAndAdd`, so no new patch),
  runs it with `RenderFrameHost::ExecuteJavaScriptInIsolatedWorld` in
  Chrome's internal isolated world (`ISOLATED_WORLD_ID_CHROME_INTERNAL`):
  in each http, https and file frame when its document has loaded
  (`DOMContentLoaded`), again in every frame when the settings change, and
  when a page comes back from the back-forward cache or a prerendered page
  is shown. The script, run only when a setting is on (and once more to
  undo it):
  - adds one constructed style sheet (`new CSSStyleSheet()` in
    `document.adoptedStyleSheets`) with the spacing, the focus outline and
    the contrast filter. Changes made through the CSSOM are not subject to
    the page's Content Security Policy, so strict sites get the settings
    too, and nothing in the page's CSP or Trusted Types is relaxed. The
    rules sit in a cascade layer with `!important`, which wins over a page's
    own `!important` rules outside layers;
  - in the top frame only, adds one `<khoj-reading-layer>` element to the
    root element, with a closed shadow root, for the tint and the ruler. It
    has `pointer-events: none`, `aria-hidden="true"` and the highest
    z-index; it never takes a click or a tap;
  - listens (passive, in the isolated world) for pointer moves, focus and
    Alt+Shift+R. The shortcut is ignored in text fields, so typing is never
    blocked. The ruler moves without animation when the student asks for
    reduced motion.
  Page scripts cannot see the isolated world, call the script or read the
  settings. The script never reads or changes form fields and sends nothing.
- **Devanagari.** Letter spacing pulls apart the letters of a Hindi word and
  breaks the headline (shirorekha) that joins them; conjuncts and vowel signs
  stay shaped but the word no longer reads as one. CSS cannot select by
  script (`unicode-range` only picks fonts), so the script decides by
  language: Devanagari languages (`:lang(hi)`, `mr`, `ne`, `sa` and others)
  get no letter spacing, more line height (for vowel signs above and below)
  and more word spacing. Pages without a `lang` attribute count as
  Devanagari when the first part of their text has more Devanagari than
  Latin letters; parts marked `lang="en"` on such pages get the Latin values.
- **Things left alone.** Code (`pre`, `code`), icon fonts drawn from
  ligatures (Material Icons, Font Awesome, elements with "icon" in a class
  name and `aria-hidden` elements) and password fields get no letter or word
  spacing.
- **Khoj's own pages** follow the text size (zoom applies to them) and get
  the spacing and focus outline as classes on their root element: `KhojUI`
  passes them as the `readingClasses` string and `khoj_settings.js` adds
  them. The tint and ruler are for web pages only. Chromium's own pages
  follow only the text size.

**Accommodations stay on.** Exam mode and class sessions do not change the
reading settings: they are accommodations, like extra time. The exam's pages
get them as any other page does.

**Entry points.** The side menu of every settings page, the Khoj toolbar
menu on computers ("Reading settings"), a link on `khoj://learning`, a link
in the new tab's Customise panel, and one line on `khoj://welcome`.

**Learning resources** on the page link only to official landing pages,
`https://ciet.ncert.gov.in/sign` (ISL textbooks) and Sugamya Pustakalaya
(`https://depwd.gov.in/en/sugamya-pustakalaya/`); no per-chapter links that
could break. The page also explains the screen readers built into each
system (Narrator, VoiceOver, Orca, TalkBack) and Chromium's Live Caption,
neutrally: where available, Live Caption downloads Google's speech
recognition files once and then makes captions on the device. Khoj does not
turn it on.

**Android.** The same page and the same mechanisms: `HostZoomMap` and
isolated-world scripts are part of `content` on every platform, and nothing
here depends on extensions or desktop windows. The page's Android strings
mention a finger instead of a mouse and Chrome's own text scaling in
Settings, Accessibility.

## Privacy

These settings can reveal a disability. So:

- they are kept on the device only, in `reading.json`, and are never synced,
  never sent to a dashboard (no field in the dashboard protocol carries
  them) and never shown in guardian summaries;
- they are deleted with the student (`Students::RemoveStudent`);
- Khoj tells no website about them. A website could notice that its text is
  spaced or zoomed differently, as it could for anyone who zooms; that is
  the price of changing how pages look.

PRIVACY.md and `khoj://privacy` describe the file. Nothing new leaves the
device.

## Alternatives considered

- **Blink web preferences** (`WebPreferences`). They have font sizes,
  `always_show_focus`, forced colours and, on Android, `font_scale_factor`,
  but no text spacing, tint or ruler, and Chromium recomputes them from
  profile prefs on many events, so a per-tab override would not stick
  without a patch to `ChromeContentBrowserClient::OverrideWebPreferences`.
- **Chromium's prefs** (`webkit.webprefs.default_font_size`, Page colors,
  the focus highlight pref). Global per profile and persisted: switching
  students would mean rewriting the user's own settings and repairing them
  after a crash. Page zoom in memory gives the same result for text size
  without touching prefs; the page links to Chromium's own accessibility
  settings for the rest.
- **High contrast through forced colours (Page colors).** The real thing for
  low vision, but a profile pref, not available on Android, and it replaces
  every colour. Khoj's "More contrast" is a `contrast()` filter on the root
  element (a root filter does not change how fixed elements are placed); the
  tint is darkened first so the filter does not wash it out. On older
  devices a full-page filter costs some speed; the page says so.
- **Extensions' content scripts or `insertCSS`.** Not available on Android,
  and the guardian can turn extensions off.
- **A `<style>` element.** Blocked by a strict `style-src` CSP and visible
  to page scripts and frameworks.
- **A separate "reading mode".** Rejected, as above: Kids Mode showed that a
  separate mode is not used.
- **A dyslexia font.** No benefit in the studies; not shipped.

## Consequences

- One new file, one new page and no new patch beyond a line in patch 0002.
- Every web page frame gets a small script run when a student has a setting
  on; with nothing on, nothing runs.
- Students on a shared device each get their own reading settings at the
  moment they pick their name.

## Limits

- A page that replaces `document.adoptedStyleSheets` after it loads drops
  Khoj's sheet; Khoj puts it back on `load` and `pageshow`, not after every
  change.
- Line height on every element can crowd fixed-height buttons on some
  sites. WCAG requires sites to cope with these values, but not all do;
  Normal is one click away.
- The ruler follows the pointer over the top frame only; over an iframe it
  stays where it was. Pages in the browser's top layer (full screen video,
  modal dialogs) cover the tint and ruler.
- Mixed pages with Hindi paragraphs that are not marked `lang="hi"`, on an
  English page, get Latin spacing (letter spacing) for those paragraphs.
- On Android, text size relies on `HostZoomMap`'s default zoom reaching
  pages, as Chrome's own page zoom setting does. This is not yet confirmed on
  the pinned version; the Android smoke test should check it.
- PDF files open in Chromium's viewer, which is an extension page; the
  settings do not reach it.

## Follow-ups and out of scope

- A per-site "pause" for a site that breaks with extra spacing.
- Read aloud on the device (an on-device speech engine) once one fits the
  privacy rules.
- A larger mouse pointer (CSS cursors are images, which strict sites block).
