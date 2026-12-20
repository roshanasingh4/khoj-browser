# Design

How Khoj's own pages (`webui/`) look, and the rules that keep them
consistent. The new tab is calm and adult, close to what Safari, Edge and
Arc do on their start pages. Every other page looks like part of the
browser: like Chromium's own Settings. No illustrations, no paper
textures, no cartoon colours.

## Two kinds of page

- **The new tab** (`webui/newtab/`) is the only page with a photo. A
  full-window photo changes each day, with frosted glass on top: the Khoj
  pill, the learning and protection chips, a large clock with greeting and
  date, the search pill, the shortcut tiles, the photo credit and the
  Customise button. Students can pick a photo, keep "New each day" or use a
  plain colour.
- **Every other page** (privacy, guardian, learning, update, report) uses
  the Settings frame in `webui/shared/khoj_settings.css` and
  `khoj_settings.js`: a toolbar with the Khoj logo and "Khoj settings", a
  side menu (a drawer below 900 pixels), and a 680 pixel column of cards
  made of rows with thin dividers. Toggles, radios, checkboxes, buttons,
  fields and toasts are drawn like Chromium's cr-elements, with the colours
  of Chromium's `cr_shared_vars.css` (the `--cr-*` tokens) in light and
  dark. The pages cannot load `chrome://resources` themselves, because the
  local preview has no cr-elements, so the frame recreates them in CSS.
  The menu's strings are in `webui/strings/shell.*.json`.
- **Welcome** follows Chromium's first-run pages (one centred card) and
  **blocked** follows its interstitial pages, both without the side menu.
- **On Android** (`?platform=android` in the preview) these pages follow
  Chrome's Android settings: one full-width column, blue section headings,
  no toolbar, menu or floating cards.

## New tab tokens

The new tab's tokens live in `webui/shared/khoj_base.css`. The other pages
use the `--cr-*` tokens in `khoj_settings.css` instead. Pages use the
tokens, not raw colours.

| Token | Light | Dark | Use |
| --- | --- | --- | --- |
| `--accent` | #1446A0 (Khoj blue) | #3D6FD1 | Primary buttons, selected states, bars |
| `--accent-ink` | #1446A0 | #9DBCFF | Links and accent text |
| `--bg` | #F4F5F7 | #0F1115 | Page background |
| `--surface` | #FFFFFF | #181B21 | Panels |
| `--surface-2` | #EEF0F3 | #23272F | Secondary buttons, insets |
| `--text` / `--text-2` | #14171C / #565D6B | #ECEEF2 / #A5ACB9 | Body and secondary text |
| `--line` | #E2E5EA | #2A2F38 | Dividers and panel edges |
| `--field-line` | #858C99 | #6B7380 | Field borders (3:1 on the surface) |
| `--danger` / `--success` | #B42318 / #0B7A4B | #FF9B8F / #6FD3A0 | Errors and "on" states |

The new tab has its own glass tokens in `newtab.css` (`--glass-bg`,
`--glass-ink`, the scrim strengths and so on).

## Type

System fonts only, nothing bundled: `system-ui`, Segoe UI, SF Pro and
Roboto, with Nirmala UI and Noto Sans Devanagari for Hindi. Titles are
semibold with slightly tight letter spacing; body text is regular at
1rem or a little more. The new tab clock is light weight and very large.

## Shapes and spacing

- On the new tab, buttons, chips and the search box are pills. On the
  other pages, shapes follow Chromium's Settings: 8 pixel cards, pill
  buttons, 48 to 64 pixel rows.
- New tab panels have a 20 to 24 pixel radius, a 1 pixel edge and a soft shadow.
- Spacing is generous: about 32 pixels between title and content, 16
  between panels, 20 to 28 inside them.

## Glass and photos

- Glass is a translucent fill with `backdrop-filter: blur() saturate()`, a
  thin light edge and a soft shadow.
- Scrims (dark gradients at the top and bottom, and a soft shade behind
  the clock) keep white text readable on any photo. `scripts/a11y_check.mjs`
  measures the text against every bundled photo, so a new photo that makes
  text hard to read fails the audit.
- With `prefers-reduced-transparency` or `prefers-contrast: more`, glass
  becomes solid. With `prefers-reduced-motion`, nothing animates. In forced
  colours, system colours are used throughout.

Photos live in `webui/newtab/photos/` with `photos.json` and `CREDITS.md`.
Only CC0, public-domain and CC BY photos are allowed (no ShareAlike or
NonCommercial); `gen_webui.py` checks each entry. See `CREDITS.md` there to add or replace one.

## Focus

Every control shows a 2 pixel outline when focused from the keyboard: the
accent colour on light panels, white with a blue halo on the photo. Text
fields also turn their border to the accent colour.

## Words

Plain, short and respectful; students read these pages. No em dashes.
Every string is in `webui/strings/<page>.en.json` and `.hi.json`.
