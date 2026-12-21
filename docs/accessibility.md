# Accessibility

Khoj's pages (`khoj://newtab`, `welcome`, `blocked`, `guardian`, `learning`,
`privacy`, `update` and `report`) aim to meet WCAG 2.1 level AA in English
and Hindi, in light and dark themes, from a 320 pixel wide phone up to a
desktop window. This file says how they are checked, what the last audit
found and what to test by hand on real builds.

## The automated audit

`scripts/a11y_check.mjs` opens every page in the dev preview
(`webui/dev/server.mjs`) with Playwright's Chromium and checks it.

### Running it

The repository adds no dependencies for the audit. You need:

- Node 22 or later.
- Playwright with its Chromium, installed anywhere Node can find it
  (for example `npm install -g playwright && npx playwright install chromium`;
  set `NODE_PATH` to the global `node_modules` folder if Node does not find
  it).
- A copy of axe-core, outside the repository:
  `npm install --prefix /tmp/axe axe-core`.

Then:

```sh
node webui/dev/server.mjs &          # preview server on port 8411
AXE_PATH=/tmp/axe/node_modules/axe-core/axe.min.js node scripts/a11y_check.mjs
```

Options:

| Option | What it does |
| --- | --- |
| `--axe <file>` | Path to `axe.min.js` (instead of `AXE_PATH`) |
| `--base <url>` | Preview server address (default `http://localhost:8411`) |
| `--pages blocked,guardian` | Only these pages |
| `--quick` | English, light theme and desktop width only (about a minute) |
| `--no-axe` | Keyboard and layout checks only, without axe-core |
| `--shots <dir>` | Save a full-page screenshot of every state checked |
| `--json <file>` | Write every finding as JSON |

A full run takes about seven minutes. The script prints the distinct
issues for each page and exits with status 1 if it found any.

### Adding a page or a state

Pages are found by listing `webui/`, so a new page is checked in its default
state (and with `?platform=android`) without any change. To cover its other
states, add them to `STATES` near the top of the script: the mock options in
`query` (see `webui/dev/cr.js`), anything to put in `sessionStorage` before
the page loads (`session`), the clicks that reach the state (`setup`, `act`)
and, for a status or error message, the element that must be announced
(`announce`).

### What it checks

For every page and state, in English and Hindi, light and dark, at 1280 and
360 pixels wide:

- **axe-core**, with the WCAG 2.0 and 2.1 A and AA rules and axe's best
  practices. axe cannot measure contrast over a background image, so
  background images on `<body>` and the new tab photo are hidden while axe
  runs. When a popover is open, text it covers is skipped (it is checked
  with the popover closed) and text inside it is checked against the
  popover's own background laid over both white and black. Contrast axe
  still cannot decide is listed as `axe-review`.
- **Text over the new tab photos** (`photo-contrast`): for every bundled
  photo, light and dark, 1280 and 360 pixels wide, the script hides the
  text, takes a screenshot and compares each text colour with the pixels
  behind it. The darkest tenth of the background must still give 4.5:1
  (3:1 for large text). `--photo-log` prints the worst margin per photo, so
  a new photo that only just passes is easy to see.
- **Headings**: one `h1`, which comes first, and no skipped levels.
- **Language**: `<html lang>` is `hi` on Hindi pages and `en` on English
  ones, and the page has a title.
- **Errors**: a shown error (`role="alert"`) is linked to its field with
  `aria-describedby`.
- **Dialogs**: an open `dialog` or `role="dialog"` has a name and holds
  focus. (The pages have no custom dialogs today; confirmations use the
  browser's own `confirm()`.)

At desktop width in English, light and dark:

- **Keyboard**: Tab reaches every visible control (a radio group counts as
  one stop, and a date or time field may take one stop per part), never
  gets stuck, and Shift+Tab moves back. Big jumps up the
  page are reported as a possible focus order problem.
- **Visible focus**: each control is captured with and without focus. No
  difference fails; a difference with less than 3:1 contrast is reported as
  `focus-contrast`.
- **Focus after an action**: after the clicks that reach a state, focus is
  still on something, not back on the page because the control was hidden
  or redrawn.

Also:

- **Announcements**: for states with `announce`, the message must sit in a
  live region (`role="status"`, `role="alert"` or `aria-live`) that was
  already in the accessibility tree before the action, or focus must move
  to it. Most screen readers stay silent when a live region appears at the
  same moment as its text.
- **Text spacing** (WCAG 1.4.12): with line height 1.5, letter spacing
  0.12em, word spacing 0.16em and paragraph spacing 2em, nothing is cut off
  or pushed out of the window.
- **Reflow and zoom** (1.4.10, 1.4.4): at 320 pixels wide and at 200% zoom
  (a 1280 pixel window is 640 CSS pixels), no text or control runs off the
  side or is clipped.
- **Reduced motion**: with `prefers-reduced-motion: reduce`, nothing keeps
  animating.

## Results of the December 2026 audit

74 page states, each in up to eight combinations. axe-core 4.14 found no
violations on any page. The script's own checks found these, by page:

| Page | Found | Fixed | Left |
| --- | --- | --- | --- |
| blocked | Errors not linked to the PIN and note fields; focus lost when the send button was disabled; "check again" result in a live region hidden while empty; radio focus not visible; text field focus ring 2.9:1 | Errors linked and fields marked invalid, repeated errors announced again, focus returned to the send button, live region wraps the result | Radio focus and focus ring contrast (CSS) |
| guardian | Five errors not linked to their fields; focus lost after unlocking, linking a dashboard and changing a website; "Saved" and website status messages in live regions that were hidden until shown; repeated messages not announced; switches announced as plain checkboxes; Change PIN button did not say it opens a form; page wider than the window at 320 and 360 pixels | Errors linked and fields marked invalid, focus moved to the controls heading or the next button, live regions present before their messages, switches use `role="switch"`, `aria-expanded` on Change PIN | Layout at narrow widths and focus ring contrast (CSS) |
| learning | Focus lost when a site's subject changed (the table is redrawn); "Saved" and "Deleted" in live regions hidden until shown; 4 pixels too wide at 320 pixels | Focus returns to that site's choice, live regions present before their messages, table named by its heading | Layout at 320 pixels and focus ring contrast on the choices (CSS) |
| newtab | Focus lost after removing a shortcut; the learning total was a live region read out on every new tab; Edit shortcuts was a pressed button whose name also changed; NCERT cards and learning time rebuilt on every shortcut change | Focus moves to the next remove button, live region removed, Edit uses `aria-expanded`, extra rebuilds removed | Shortcut names clipped with extra text spacing; focus ring contrast on text fields (CSS) |
| report | "Copied" not announced a second time; focus ring contrast on text fields | Message announced each time | Focus ring contrast (CSS) |
| update | Whole card was a live region and was rewritten on every poll; progress bar had no role; focus lost when Check now was disabled or Download hidden | Live region holds only the title and detail and changes only when they do, `role="progressbar"` with its value, progress read out at 25, 50 and 75 percent, focus moves to the next action or the status heading | None |
| privacy, welcome | None | | |

The page redesign (see [design.md](design.md)) fixed what was left:

- **Narrow windows.** `.page` uses `minmax(0, 1fr)` and the guardian
  fields use `min-width: 0`, so khoj://guardian fits 320 and 360 pixel
  windows. `.columns` on khoj://learning uses `minmax(min(300px, 100%), 1fr)`.
- **Focus on text fields.** Fields keep a 2 pixel outline in the accent
  colour on focus, and their resting border is #858c99 (3:1 on white).
- **Radio focus on khoj://blocked.** The radios have their own
  `:focus-visible` outline.
- **Shortcut names** on the new tab wrap instead of being cut off.
- **Focused headings** (the ones that take focus with `tabindex="-1"`) show
  no outline, since they are not controls.

The redesign also added popovers to the new tab (NCERT books, Customise,
photo details). Each is a named group that takes focus when opened, comes
next in the Tab order after its button, and closes with Escape, a click
outside or when focus moves elsewhere.

After the redesign the audit is clean: 81 page states, no findings. Text
on the new tab photos meets WCAG AA on every bundled photo, with at least
1.4 times the contrast needed at 1280 pixels and 1.1 times at 360 pixels.

`khoj://reading` (0.3) is clean in its five states. Its preview's reading
ruler dims the sample text on purpose, so the audit checks that text with
the ruler's shades hidden.

### The Settings look (0.1.1)

In 0.1.1 every page except the new tab moved to a frame like Chromium's
Settings ([design.md](design.md)): a toolbar, a side menu, and cards with
rows. Below 900 pixels the side menu becomes a drawer opened from the
toolbar's menu button. The drawer is a modal `<dialog>` named after the
page, the button has `aria-expanded`, focus moves to the current page's
link when it opens, and closing it (Escape, a click beside it or widening
the window) returns focus to the button. The current page's link has
`aria-current="page"`. The audit after this change found no issues in 68
page states.

## Manual checks on real builds

The preview server is not the browser. Before a release, run these on real
builds with a screen reader, in English and in Hindi.

### Every platform

1. Open each page from the address bar (`khoj://guardian` and so on) and
   move through it with Tab and Shift+Tab only. Every control is reached in
   reading order and its focus is easy to see.
2. Read each page from the top with the screen reader's reading keys. The
   page title, headings and language sound right; Hindi text is read with
   a Hindi voice.
3. Set a guardian PIN with a wrong confirmation, then a wrong PIN on the
   locked page. Each error is announced once, every time, and the field is
   reported as invalid.
4. Change a protection, block a website, and allow a request. "Saved" is
   announced each time and focus stays where you were.
5. On a blocked site, open "Ask my guardian", enter a wrong PIN, then send a
   request. The error and the request status are announced.
6. On `khoj://update`, check for updates and download one. The status is
   announced once per change, the progress at each quarter, and focus never
   falls back to the start of the page.
7. On `khoj://report`, copy the report twice. "Copied" is announced both
   times.
8. On `khoj://exam`, make an exam file with every field empty, then with a
   wrong quit code confirmation. Each error is announced and focus moves to
   the first wrong field. Start a short exam: the time left is read when you
   reach it but is not announced every second, and a wrong quit code is
   announced each time. On computers, check that the screen reader still
   works in fullscreen.
9. Make the window narrower than 900 pixels and open the menu with the
   toolbar button. Focus moves into the menu, Tab moves through its links, and
   Escape closes it and puts focus back on the button.
10. With two students added at `khoj://students/?manage` (one with a PIN),
    restart Khoj. "Who is using Khoj?" is read as the page heading, each
    student card is one button with the name and class, the PIN dialog takes
    focus and a wrong PIN is announced, and Escape closes the dialog and puts
    focus back on the card.
11. With the browser linked to a test dashboard, start a class session for
    its group and open a site that is not on the lesson's list. The block
    page reads the lesson, its end time and the school's name in order, and
    has no "Ask my guardian" button. End the lesson on the dashboard: within
    a minute the page offers "Open the site", and the screen reader reads
    the new heading when you reach it. The class line on `khoj://learning`
    is read once, as plain text.
12. On `khoj://learning`, change "Break reminder" and the 20-20-20 switch
    in the "Eye care" section. "Saved" is announced each time and focus
    stays on the control. With a short test length, the break reminder
    pop-up (on Android, the message at the top of the tab) is read by the
    screen reader, and "Remind me in 10 minutes" is reachable and named.
13. On `khoj://reading`, turn on every setting, then open an English page and
    a Hindi page (for example a Wikipedia article in each). The spacing
    grows, Hindi letters stay joined, the tint and ruler appear, and links
    and buttons still work under the ruler. Press Alt+Shift+R on desktop to
    turn the ruler off and on, and Tab through the page to see the yellow
    and black focus outline. Pick another student: their own settings
    apply at once. Start an exam: the settings stay on.
14. At `khoj://guardian` (unlocked), turn "Block trackers and ads" off and
    on, add a site to "Sites where trackers are allowed" with an empty and
    then a valid address, and remove it. The error and "Saved" are
    announced each time and focus stays on the list. On `khoj://privacy`,
    the Trackers card reads its state ("On" or "Off") and today's count as
    plain text.
15. On `khoj://data`, choose each data saver option, turn "Fewer images" on
    and press "Show images" on a site, then save a budget of 0 and then of
    2 GB. "Saved" is announced each time, the error is announced and focus
    moves to the amount, "Show images" is read as a pressed or not pressed
    toggle button with the site's name, and the budget meter is read as a
    progress bar with the percent used. The 30-day chart is read as one
    image with the total.
16. Turn on the operating system's reduce motion setting: the new tab compass
    needle and the update spinner stay still. Zoom to 200%: nothing is cut
    off.
17. On `khoj://privacy`, the "Other Chromium checks" and "Check it
    yourself" rows read as a term and its description, and "How to check"
    is read as a link and opens the network audit instructions.

### NVDA on Windows

Use NVDA with Khoj in browse mode. Press H to move by heading and check the
outline, Insert+F7 for the elements list, and F to move between form fields.
Check that switches on `khoj://guardian` are read as "switch, on" or "off".
Repeat with Windows High Contrast turned on.

### VoiceOver on macOS

Turn on VoiceOver with Command+F5. Use VO+U for the rotor (headings, form
controls, landmarks) and VO+Right Arrow to read. Check that the Hindi
pages switch to a Hindi voice (Lekha) when the system has it.

### Orca on Linux

Start Orca with Super+Alt+S. Use H for headings and Tab for controls in
browse mode. Check that live messages ("Saved", errors, update status) are
spoken; Orca is the strictest about live regions that appear late.

### TalkBack on Android

Turn on TalkBack and open each Khoj page that the Android build has. Swipe
right through every
item and double-tap controls. Check that the reading order follows the
screen, that every button has a name, that touch targets are easy to hit
and that the pages work at the largest system font size.
