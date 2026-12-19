# 0019. "Report a problem" builds a report the user shares

Status: Accepted, 2026-12

## Context

Khoj sends no crash reports or usage statistics (PRIVACY.md). That leaves
the Khoj team blind to problems unless users tell them, and students and
guardians rarely know which details help. A crash reporter or an upload
endpoint would send data off the device and need a server.

## Decision

Add `khoj://report`. The user types a summary, what happened and optional
steps. Khoj adds only:

- the Khoj and Chromium versions, the operating system's name, version and
  architecture;
- whether a guardian PIN is set, the extension mode, whether a dashboard is
  linked, and whether the family filter and Safe Browsing are on.

It never adds history, addresses, cookies, file paths, the device name, the
dashboard's address or token, or approved extension ids. The page shows the
exact text. Nothing is sent by the page; the user chooses to:

- copy it to the clipboard;
- save it as `khoj-problem-report.txt`;
- open `github.com/roshanasingh4/khoj-browser/issues/new` in a new tab with
  the title and body in the address. GitHub receives the text when that page
  opens; nothing is posted until the user presses Submit. A report too long
  for an address is copied instead, and the issue asks the user to paste it.

The report text is always English so maintainers can read it; the page
explains this in Hindi. Links to the page are on `khoj://privacy`,
`khoj://update` and the new tab footer. Chromium's own "Report an issue"
menu item exists only in Google Chrome builds and adding a menu item needs
new resource strings, so the app menu is left alone for now.

## Consequences

- No new automatic connection. Data leaves the device only by the user's own
  action, and PRIVACY.md and `khoj://privacy` say so.
- Reports are public GitHub issues and need a GitHub account. The page warns
  against personal details and suggests giving the saved file to a guardian
  or teacher instead.
- Without crash dumps, some problems will be hard to diagnose. A crash
  reporter would need its own decision record.
