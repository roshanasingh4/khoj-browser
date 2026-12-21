# 0030. Block trackers, ad networks and third-party cookies for students

Status: Accepted, 2026-12

## Context

Most websites students open load scripts, pixels and frames from other
companies: analytics, advertising exchanges, session recorders and social
widgets. These follow a child from site to site and build a profile for
advertising. India's Digital Personal Data Protection Act, 2023, section
9(3), says a data fiduciary must not track, monitor the behaviour of, or
target advertising at children (under 18). The DPDP Rules, 2025 bring these
duties into force from about 13 May 2027. Khoj is a browser for children, so
it should block third-party tracking by default rather than leave it to each
website. Blocking also saves mobile data on prepaid plans.

Requirements:

- On by default on every platform Khoj supports, Android included.
- Pages always open. Only requests a page makes to tracker domains of other
  sites are blocked; nothing from the site itself.
- Learning sites, video playback, sign-in, payments and Khoj's own
  connections keep working.
- Safe Browsing, certificate checks, site isolation and the family DNS are
  not touched (ADR 0004, ADR 0005).
- Nothing new is sent. The list is part of Khoj and updates with Khoj's
  signed releases (ADR 0011); the browser never fetches it on its own.
- Students cannot turn it off. A guardian can, with the PIN, and can allow a
  site where it breaks something. A school can turn it on or off.

## Decision

### Third-party cookies

Khoj changes the default of Chromium's `profile.cookie_controls_mode`
(`prefs::kCookieControlsMode`) to `1`, `CookieControlsMode::kBlockThirdParty`
(`khoj_prefs.cc`, through patch 0008's existing hook). In Chromium 159,
Google's plan to remove third-party cookies has been dropped and the default
is `kIncognitoOnly`, so the browser still has to choose. It is a default, not
a policy: sites can be allowed in Chromium's cookie settings, and nothing
shows as managed.

While a guardian PIN is set and tracker blocking is on, Khoj also writes
`<user data dir>/Khoj Guardian/managed/trackers.json` with Chromium's
`BlockThirdPartyCookies` policy set to `true`, so a student cannot change it
in Settings. The file is removed when the PIN is removed or the guardian
turns tracker blocking off. A school can set `BlockThirdPartyCookies` itself
through Group Policy or MDM.

Khoj's own connections are not affected: the update check, the dashboard
link and class sessions are made by the browser process with
`SimpleURLLoader` and use no cookies.

### Tracker and ad network blocking

A domain list and a small `URLLoaderFactory` proxy, in Khoj's own code
(`browser/khoj/khoj_trackers.*`), hooked in by patch 0025:

- **Subresources.** `ChromeContentBrowserClient::WillCreateURLLoaderFactory`
  calls `khoj::MaybeProxyURLLoaderFactoryForTrackers()`. For subresource
  factories of documents, dedicated and shared workers and service workers
  whose top frame is an `http` or `https` page, it appends a
  `network::SelfDeletingURLLoaderFactory` to Chromium's
  `URLLoaderFactoryBuilder` chain, the way Chromium's own header injection
  and sign-in proxies do. For each request it checks the URL: if the host or
  one of its parent domains is on the list, and the host is not the same
  site (registrable domain, or host) as the top frame, the request fails at
  once with `ERR_BLOCKED_BY_CLIENT` and never leaves the device. Otherwise
  the request is passed on untouched; the proxy never sees the response.
  Khoj's and Chromium's own pages and extensions get no proxy.
- **Frames.** `khoj::TrackerThrottle`, a navigation throttle for navigations
  that are not in an outermost main frame (iframes and fenced frames),
  applies the same rule and returns `BLOCK_REQUEST_AND_COLLAPSE`, so an ad
  frame disappears as it does with Chromium's own ad filter. Top-level
  navigations are never checked, so every page opens.
- **The list** is `browser/khoj/trackers/trackers.txt`: about 3,900 domains,
  sorted, embedded by `scripts/gen_webui.py` as `kTrackerDomains` and looked
  up with a binary search, about 80 KB in the browser.
  `scripts/update_tracker_list.py` rebuilds it from the sources below,
  removes anything that would block a host in `keep.txt` or a learning or
  mixed site in the NCERT taxonomy, and removes entries a parent domain
  already covers. `scripts/test_tracker_list.py` checks the result against
  the taxonomy's learning domains and the hosts NCERT, DIKSHA, Khan Academy,
  Wikipedia and YouTube playback need. Both run in `lint.yml`.

### Sources and licences

| Source | Licence | Used |
|---|---|---|
| AdAway default hosts file | CC BY 3.0 | Yes: about 6,500 ad and analytics hosts. Attribution and the list of changes are in `browser/khoj/trackers/CREDITS.md` and on `khoj://privacy`. |
| Khoj's own `additions.txt` | BSD-3-Clause | Yes: common trackers AdAway misses, such as Google Tag Manager, the Meta pixel and Indian ad networks. |
| EasyPrivacy, EasyList | GPLv3 or CC BY-SA 3.0 | No. Share-alike, and in filter syntax with page and path rules a domain list cannot express. |
| Disconnect tracking protection list | CC BY-NC-SA 4.0 | No. Non-commercial. |
| DuckDuckGo Tracker Radar | CC BY-NC-SA 4.0 | No. Non-commercial. |
| Ghostery TrackerDB | CC BY-NC-SA 4.0 | No. Non-commercial. |
| AdGuard DNS filter, HaGeZi, OISD | GPLv3 | No. Copyleft for a list compiled into a BSD-3 binary. |
| Peter Lowe's ad and tracking server list | Custom licence that forbids commercial use | No. |

AdAway's CC BY 3.0 asks for credit and a note of changes, which `CREDITS.md`
gives; it is not share-alike, so the filtered list can be compiled into the
browser alongside Khoj's BSD-3 code. The refresh script stops if the hosts
file stops stating that licence.

### Settings

- **Default:** on, for every profile, Incognito and Guest included.
- **Guardian (with the PIN), at `khoj://guardian`:** turn blocking off for
  the device, and keep a list of up to 100 sites where trackers are allowed
  ("This site does not work", for example a school's payment page). A site
  on the list is matched against the page's top frame, subdomains included.
  Like the guardian's other settings, both apply only while a PIN is set,
  and both are cleared when the PIN is removed. Stored in
  `<user data dir>/Khoj Guardian/trackers.json`.
- **School:** on Windows, the DWORD `TrackerBlocking` under
  `HKLM\SOFTWARE\Policies\Khoj` (1 on, 0 off) wins over the guardian, as the
  school's time limit does (ADR 0022). Other platforms have no Khoj policy
  key yet; schools there can still lock third-party cookies with
  `BlockThirdPartyCookies`.
- **Students:** no control. `khoj://privacy` shows whether blocking is on and
  who decided.
- **Exam mode and class sessions** (ADR 0025, ADR 0026) leave blocking on;
  neither changes it.

### Counting

`TrackerBlocker` counts blocked requests and frames for the current local
day, for the device as a whole, and keeps only that number and its date in
`trackers.json` (written at most once a minute and at shutdown). It is shown
on `khoj://privacy` and `khoj://guardian`. It is not sent to a dashboard or
anywhere else, and it does not record which sites or trackers were blocked.

## Alternatives considered

- **Chromium's subresource filter** (`components/subresource_filter`), the
  engine Chrome uses for abusive-ad filtering. It understands filter syntax
  and runs in the renderer, but: its ruleset is normally delivered by the
  component updater from Google, which Khoj must not use; providing our own
  means indexing a bundled ruleset at first run and patching the ruleset
  service; it only activates on pages that Safe Browsing's lists flag unless
  its feature configuration is changed to all sites; and it shows Chrome's
  "Intrusive ads blocked" messages. Several patches for little gain over a
  domain list. Rejected for now; worth revisiting if path rules are needed.
- **Chromium's fingerprinting protection filter**, which reuses the same
  engine for Incognito. Also delivered by the component updater and tied to
  feature flags that change between releases. Rejected for the same reasons.
- **A navigation throttle only.** Simple, but it sees only page and frame
  navigations, not scripts, images, beacons or fetches, which is where most
  tracking happens. Kept for frames only.
- **A renderer-side `URLLoaderThrottle`.** Would need a new renderer hook
  and a way to send the list and settings to every renderer. The browser
  side proxy needs one hook and keeps the list in one place.
- **Brave's adblock-rust** or a similar engine. A large Rust dependency and
  its own filter lists (with the licences above). Rejected as too heavy for
  what a domain list already gives.
- **DNS-level blocking** through a filtering resolver. Would send every
  domain looked up to another service, would also block the trackers' own
  sites when visited, and cannot tell first-party from third-party.
  Rejected.

## Consequences

- Pages make fewer requests and use less data. Some sites will look
  different: ad slots stay empty, "Sign in with Facebook" buttons and
  comment widgets from blocked domains do not load, and a few sites that
  wait for an analytics script may break. The guardian can allow such a
  site; a school can turn blocking off.
- Requests that bypass `URLLoaderFactory` are not covered: WebSocket and
  WebTransport connections, and requests made from the browser process for
  a page (for example some prefetches and downloads). These are rarely used
  for tracking.
- Only whole domains are blocked. A tracker served from the site's own
  domain (first-party analytics) or from a shared content network is not
  blocked.
- Until the settings file is read at start (a moment), blocking is on with
  no allowed sites, so a site the guardian allowed may lose its trackers on
  a tab restored at start-up until it is reloaded. Changes the guardian
  makes apply to new requests at once; pages already open keep the frames
  they have.
- The list is about a release old when a student gets it, since it updates
  only with Khoj. Run `scripts/update_tracker_list.py` before each release
  (docs/releasing.md).
- `PRIVACY.md` and `khoj://privacy` describe the feature. It sends nothing
  new; it reduces what pages send.
