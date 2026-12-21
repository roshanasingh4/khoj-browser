# 0027. Data meter, data budget and data saver

Status: Accepted, 2026-12

## Context

Most of Khoj's students in India use the internet on a phone with a prepaid
mobile plan: often 1.5 GB or 2 GB a day, or a monthly data pack, sometimes
shared through a hotspot with a laptop. When the data runs out, studying
stops until the plan renews or someone pays for a top-up. Students and
guardians asked three things: how much data does the browser use, which
sites use it, and can the browser use less.

Chromium removed its data saver proxy ("Lite mode") in 2022, and with it the
data use page. What remains is the plumbing for the `Save-Data` request
header, which websites can use to send lighter pages, behind
`data_saver::IsDataSaverEnabled()` in `chrome/browser/data_saver/`. On
Android that follows the system's own Data Saver; on computers it is always
off. The network service can also report the bytes of every finished request
to the browser (`OnNetworkServiceDataUseUpdate`), which Chromium's task
manager uses for its network column.

Khoj's rules apply: everything on the device, no telemetry, nothing new sent
anywhere without a decision record.

## Decision

A new page, `khoj://data` ("Data saver" in the Khoj menu), with three parts.
All state is one file per device, `<user data dir>/Khoj Guardian/data-usage.json`,
owned by a new service `khoj::DataSaver` (`browser/khoj/khoj_data_saver.cc`).

### 1. The data meter

- **What is counted.** Every network request the browser makes for any
  profile, received and sent bytes, as the network service reports them when
  the request finishes. This includes pages, pictures, video, service
  workers, downloads, Safe Browsing lists and updates. It does not include
  other programs, and the operating system's own data screen can show more.
- **Mobile data or not.** A request counts as mobile data when, at the time
  it finishes, the system reports a cellular connection or a metered network
  (`net::NetworkChangeNotifier::GetConnectionCost()` is
  `CONNECTION_COST_METERED`). Android and Windows report metered Wi-Fi such
  as a phone hotspot. macOS and Linux do not, so there a hotspot counts as
  "Wi-Fi and other"; the page says so and the budget can count all data.
- **Per site.** A request is added to the registrable domain of the page it
  belongs to (the outermost main frame), so pictures and videos from other
  sites count for the page they appear on. Requests that belong to no page
  (navigations before they commit, service workers, downloads, browser
  requests) count as "Not linked to a page". Private windows count in the
  totals, but their sites are never kept.
- **How long.** Daily totals and up to 40 sites a day (the rest added up)
  for 31 days, so a whole monthly plan period fits; the page shows 30 days
  and the top 20 sites. Older days are dropped.
- **Where it goes.** Nowhere. It is written every three minutes, and when
  settings change or the browser closes, to the file above. It is not part
  of the daily totals sent to a linked dashboard (ADR 0010) and is not in
  "Report a problem". Clearing the meter on the page deletes it. On a shared
  device (ADR 0024) the meter is for the device, and switching students with
  "clear data" forgets the site names.

The network service only sends byte counts after
`NetworkService::EnableDataUseUpdates(true)`. Khoj turns that on at start and
again every minute, because Chromium's task manager turns it off when it
closes and a restarted network service starts without it. Requests in that
gap of up to one minute are not counted.

### 2. The data budget

- **Off by default.** The user chooses "Every day" (for daily plans, starts
  again at midnight) or "Every month" (for packs and monthly plans, starts
  again on the day the plan renews, the last day on shorter months), and an
  amount in MB or GB (decimal, as plans count: 1 GB is 1000 MB). By default
  only mobile data counts; "Count Wi-Fi and other data too" is for a laptop on
  a hotspot the system does not see as metered.
- **Notices, never blocks.** At 80% and at 100% Khoj shows one notice, once a
  day for a daily budget and once a period for a monthly one. On computers
  it is the same small Chromium pop-up as the time limit's heads-up (ADR
  0022): a transient notification that needs no permission, does not cover
  the page and closes by itself. It appears when a page next uses data. On
  Android, Chromium shows no transient notifications and the Messages UI
  would need a patch, so the notice is on `khoj://data`. Computers also show
  it as a pill on the new tab page. Sites are never blocked or slowed: a
  student who has used their data still needs to open a homework link on
  Wi-Fi or on a new pack.
- **No guardian PIN.** Anyone using Khoj can change the budget and data
  saver. They are about the cost of the data plan, not about safety, and the
  student is usually the one who pays attention to it. A PIN would also make
  the student wait for a guardian to switch data saver on when their data is
  running out, which is exactly when it is needed. Guardians who want to
  limit time already have the time limit (ADR 0022).

### 3. Data saver

Three choices: **Off**, **When using mobile data** (the default on Android)
and **Always**. Computers default to Off, because most computers are on
Wi-Fi and Linux and macOS cannot tell a hotspot from Wi-Fi.

While data saver is on:

- **Save-Data.** Requests carry `Save-Data: on` and pages see
  `navigator.connection.saveData`, so sites that support it (many news,
  video and shopping sites) send smaller pictures and videos. Chromium already
  does this whenever `data_saver::IsDataSaverEnabled()` is true; patch 0019
  adds `data_saver::SetEnabledByKhoj()` so Khoj can turn it on, keeping
  Android's system Data Saver as another way to turn it on. Chromium itself
  never sends the header from private windows
  (`ChromeContentBrowserClient::IsDataSaverEnabled()` returns false there),
  and Khoj keeps that.
- **No preloading.** The same switch makes Chromium skip preloading and
  prefetching pages before they are opened.
- **Media waits for a tap.** Chromium's autoplay policy is relaxed to
  "after the user used the page" by default. While data saver is on, Khoj
  sets `kUserGestureRequired` instead, so each video or sound waits for a tap
  on it. Muted videos may still start, as Chromium has no policy against
  that; pages that a policy allows to autoplay keep that.
- **Fewer images (optional, off by default).** Pictures on websites load
  only on sites the user chose, using Chromium's existing
  `loads_images_automatically` web preference, set per tab from the site of
  its main page. The page's table of sites has a "Show images" button for
  each site, and sites can be added by name. Khoj's own pages and other
  internal pages always show pictures, and so do pages while exam mode runs
  (ADR 0025), because exam questions can be pictures. Data saver's other
  parts stay on during an exam.

Both hooks are in patch 0020 in `ChromeContentBrowserClient`: one line after
`OverrideWebPreferences` and `OverrideWebPreferencesAfterNavigation`, and one
line in `OnNetworkServiceDataUseUpdate` to give the byte counts to Khoj.
When data saver turns on or off, or "Fewer images" or a site's choice
changes, Khoj asks every open tab to recompute its web preferences.

### Where the user sees it

`khoj://data` shows a status line ("Data saver is on because you are using
mobile data"), today's mobile and other data with the budget left and a
meter, the choices above, a 30-day chart, the sites table, tips for using
less data and what the meter keeps. The desktop new tab page shows a small
pill while data saver is on ("Data saver on: mobile data") or when a budget
notice applies. `khoj://privacy` lists the Save-Data hint under what is
sent and the meter under what stays on the device.

### Alternatives considered

- **Counting per tab with `WebContentsObserver::ResourceLoadComplete` and a
  download observer.** Easy to attribute, but it misses service workers,
  browser requests and requests that fail half way, and needs a tab helper on
  every tab. The network service's counts are complete and need one line of
  patch.
- **A content setting for images (`ContentSettingsType::IMAGES`).** It would
  be stored in the profile, show up in Chromium's site settings and stay
  after data saver turns off. The web preference is temporary, can never
  affect Khoj's own pages and leaves the user's own image setting alone.
- **A data compression proxy, as Lite mode had.** It would send every page
  the student opens to a server. Not acceptable under Khoj's privacy rules.
- **Blocking when the budget is used up.** Data plans already stop or slow
  down by themselves; Khoj blocking too would stop study on Wi-Fi or after a
  top-up. A notice is enough.
- **A guardian PIN on the budget.** See above.
- **Following only Android's system Data Saver.** Still works, but most
  students never find that setting, it does not exist on computers and it
  also restricts other apps.

## Consequences

- Students see where their data goes and can save some without losing
  access to anything. Nothing new leaves the device except the `Save-Data`
  hint, which websites see while data saver is on (PRIVACY.md lists it).
- `Save-Data` tells websites that data saver is on. It is one bit, sent by
  many browsers and phones, and it is never sent from private windows.
- The meter is approximate. Requests in progress when the browser closes,
  and requests in the minute after the task manager closes, are not counted.
  A connection change counts a long download by the connection at its end.
- Requests that do not belong to a page (including downloads) cannot be
  given a site.
- "Fewer images" is decided per tab by the site of its main page, after the
  page starts loading: the first pictures of a page can load before the
  choice applies, and `data:` pictures always show. A site's pictures in a
  frame on another site follow the main page's site.
- Large downloads on mobile data get no warning yet. A warning before
  downloads over 20 MB needs a hook in the download flow and is a follow-up,
  as are a Messages UI notice on Android and an optional guardian or school
  lock for the budget.
- On Linux and macOS a hotspot counts as Wi-Fi unless the user chooses
  "Always" or counts all data.
