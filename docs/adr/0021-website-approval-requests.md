# 0021. Students can ask a guardian to allow a blocked website

Status: Accepted, 2026-12

## Context

A blocked page used to be a dead end. Students sometimes need a site for
school work, and a guardian had no way to allow one site without turning a
whole protection off. Khoj also had no list of sites that the guardian
blocks; only Khoj's built-in adult list and the family filter (Cloudflare for
Families, ADR 0005) blocked anything.

Asking through a dashboard means sending something new off the device: the
name of a site the student wanted to open. ADR 0010 keeps dashboards to
daily totals, so this needs its own decision.

## Decision

- The guardian can keep their own **blocked websites** list at
  `khoj://guardian` (host names; subdomains included), stored in
  `<user data dir>/Khoj Guardian/sites.json` next to the PIN (ADR 0007).
- Only blocks from that list can be lifted. Safe Browsing, Khoj's built-in
  adult list and the family filter are never lifted by an approval; for those
  the block page explains why and shows no "Ask my guardian" button.
- Khoj's block page becomes a real page, `khoj://blocked`, so it can offer
  next steps: go back, open a new tab, ask the guardian. It shows the host
  and a reason category, never the full address or anything explicit.
- **With the guardian beside the student**, the guardian types their PIN on
  the block page and allows the site for today or always. Wrong PINs are
  limited exactly as on `khoj://guardian`. Nothing is sent.
- **Through a linked dashboard**, the student taps "Ask my guardian" and then
  "Send request". Only then does the browser send the site's host name and an
  optional note of up to 140 characters. Never the full address, the page
  title or anything else. The dashboard keeps requests for 30 days.
- The protocol change is optional and versioned: the server lists
  `site_requests` in `features` (docs/dashboard-protocol.md), and a browser
  linked to an older server simply does not offer to send requests.
- The guardian reviews and removes allowed sites, and answers requests, at
  `khoj://guardian`. Removing the PIN clears the lists.
- If the guardian list and the allow list both match a site, the longer
  (more specific) entry wins, and a tie allows.

## Consequences

- A student can get a needed site quickly, and the guardian stays in charge.
- The dashboard learns the name of a site, but only one the student chose to
  ask about. `PRIVACY.md` and `khoj://privacy` say so.
- Blocks that Khoj does not make itself still show Chromium's own pages: a
  school's `URLBlocklist` policy, Safe Browsing warnings and blocked
  extensions. Students ask their school or guardian in person for those.
- The family filter answers in DNS, so Khoj cannot tell its blocks apart from
  a site that does not exist. When a site fails to load and the family
  filter's answer is "blocked", Khoj shows the block page with the family
  filter as the reason; such a site cannot be asked about. A guardian who
  allows a site that the family filter also blocks will find it still blocked.
- "Today" ends at midnight in the browser's local time, counted from when the
  browser learns of the decision.
- Like the PIN, the lists are files in the user's profile; someone with
  administrator rights could edit them (ADR 0007).
