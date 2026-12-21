# Khoj dashboard protocol (v1)

How a Khoj browser talks to a Khoj dashboard server (`server/`). The server is
self-hosted by a school or a family. Khoj runs no server of its own.

The browser sends **daily totals only**: minutes of learning per subject per
day, and the number of pages the family filter blocked that day. It never
sends URLs, page titles, search terms or browsing history. The one exception
is a [website request](#website-requests): when a student taps "Ask my
guardian" on a blocked page and sends the request, the browser sends that
site's host name and an optional short note.

## Transport

- The server URL is entered by a guardian in `khoj://guardian`.
- It must be `https://`. Plain `http://` is accepted only for loopback hosts
  (`localhost`, `127.0.0.1`, `[::1]`), for testing.
- Every request and response body is JSON (`Content-Type: application/json`),
  UTF-8, at most 64 KiB.
- Errors are `{"error": "<code>"}` with a matching HTTP status.

## Linking a browser (enrollment)

A dashboard admin creates a **pairing code** for a group (a class or a
family) and a nickname for the student. Codes are 8 characters from
`ABCDEFGHJKMNPQRSTVWXYZ23456789`, shown as `ABCD-EFGH`, valid for 24 hours,
and work once. The server stores only a hash of each code.

On a shared device (ADR 0024) a guardian can also link each student on
their own, with a pairing code of their own. Each such link is a separate
enrolment with its own token, so the server sees each student as one more
device and needs no change; the link reports only that student's totals,
and website requests from that student go through it. A link made for the
whole device keeps reporting the totals of all students together. Give each
student their own code (and nickname) on the dashboard.

`POST /api/v1/enroll`

```json
{
  "pairing_code": "ABCD-EFGH",
  "device_name": "Ravi's laptop",
  "platform": "windows",
  "khoj_version": "0.1.0"
}
```

- `pairing_code`: case-insensitive; `-` and spaces are ignored.
- `device_name`: 1 to 64 characters. Suggested by the browser, editable by the guardian.
- `platform`: `windows`, `macos`, `linux` or `android`.

`201 Created`

```json
{
  "device_id": "0f9e0f8a-5c1e-4f53-9d0e-2b7b1f0c9a11",
  "device_token": "<43 characters, base64url, 32 random bytes>",
  "server_name": "Sunrise Public School",
  "report_interval_hours": 6,
  "features": ["site_requests"]
}
```

`features` lists optional parts of the protocol that this server supports
(see [Versioning](#versioning)). It may be missing.

The server stores only the SHA-256 of `device_token`. The browser stores the
token in its profile and sends it as `Authorization: Bearer <token>`.

Errors: `400 bad_request`, `404 code_invalid` (unknown, expired or used),
`429 rate_limited` (too many attempts from one address; at most 10 per
15 minutes).

## Reporting daily totals

`POST /api/v1/report` with `Authorization: Bearer <device_token>`

```json
{
  "schema": 1,
  "days": [
    {
      "date": "2026-12-18",
      "learning_minutes": {"maths": 34, "science": 12, "general": 5},
      "blocked_count": 3
    }
  ]
}
```

- `days`: 1 to 31 entries, dates in the browser's local time zone, not in the
  future (one day of slack for time zones), not older than 60 days.
- Each day **replaces** what the server holds for that device and date, so
  sending the same day again is safe. The browser sends today and every day
  since its last successful report.
- `learning_minutes`: keys are subject ids (below), values 0 to 1440.
  Unknown subject ids are rejected (`400 bad_request`), so the lists in the
  browser and the server must match.
- `blocked_count`: 0 to 100000. Pages stopped by the daily time limit
  ([ADR 0022](adr/0022-daily-time-limits.md)) are not counted; nothing about
  the time limit is sent.

`200 OK` `{"accepted_days": 1, "report_interval_hours": 6, "features": ["site_requests"]}`

`report_interval_hours` (1 to 24) is optional. When present, the browser uses
it from then on, so a changed server setting reaches devices that enrolled
earlier. `features` (optional) is as in the enrollment reply; the browser
keeps the latest list, so a server upgrade reaches devices that enrolled
earlier.

Errors: `400 bad_request`, `401 unauthorized` (unknown or revoked token: the
browser then forgets the link and shows that in `khoj://guardian`),
`429 rate_limited` (more than 60 reports per hour per device).

## Website requests

Optional feature `site_requests`. A student who opens a site that the
**guardian's own blocked list** stops can ask for it. Only those blocks can be
asked about: Safe Browsing, Khoj's built-in adult list and the family filter
are never lifted by a request.

The browser sends a request only when the student taps "Ask my guardian" and
then "Send request". It sends the host name, never the full address.

`POST /api/v1/site-requests` with `Authorization: Bearer <device_token>`

```json
{"host": "www.example.com", "note": "For my science project"}
```

- `host`: lowercase ASCII host name (punycode for other scripts), 3 to 253
  characters, at least two labels, no trailing dot, no port, not an IP
  address.
- `note`: optional, at most 140 characters, no control characters.

`201 Created` `{"request_id": "<uuid>", "status": "pending"}`

If the same device already has a pending request for the same host, the
server updates its note and time and returns the same `request_id`.

Errors: `400 bad_request`, `401 unauthorized`, `429 rate_limited` (more than
20 requests per hour per device, or 20 pending requests on the device).

`POST /api/v1/site-requests/status` with `Authorization: Bearer <device_token>`

```json
{"request_ids": ["<uuid>", "<uuid>"]}
```

1 to 50 ids. `200 OK`:

```json
{"requests": [
  {"request_id": "<uuid>", "status": "approved", "scope": "today"},
  {"request_id": "<uuid>", "status": "pending"}
]}
```

- `status`: `pending`, `approved`, `denied`, or `expired` (unknown, deleted,
  or belonging to another device).
- `scope`: only when approved. `today` (until the end of the day, in the
  browser's local time, when the browser learns the decision) or `always`.

The browser asks while a request is pending, at most every few minutes, and
after each report. Errors: `400 bad_request`, `401 unauthorized`,
`429 rate_limited` (more than 120 status checks per hour per device).

The server deletes requests 30 days after they were made. A guardian or
admin decides on the dashboard; the browser applies the decision to its own
allow list, which the guardian can review and change at `khoj://guardian`.

## Versioning

This is protocol v1. New optional parts are added without changing the
version:

- The server lists what it supports in `features`. A browser uses an
  optional part only if the server listed it. A server without the
  `features` field supports none.
- A browser that does not know a feature ignores it, and unknown fields in
  any reply are ignored.
- An older server answers `404` to an endpoint it does not have; the browser
  then treats the feature as unsupported.

| Feature | Since | Adds |
|---|---|---|
| `site_requests` | Khoj 0.2.0 (browser and server) | [Website requests](#website-requests) |

## Unlinking

`POST /api/v1/unenroll` with `Authorization: Bearer <device_token>`:
`204 No Content`. The server deletes the device and all its data. A guardian
can also remove a device from the dashboard; the browser learns this from the
next `401`.

## Subject ids

NCERT subjects, Classes 6 to 12. `general` is learning that could not be
matched to a subject.

| id | English | हिन्दी |
|---|---|---|
| `maths` | Mathematics | गणित |
| `science` | Science | विज्ञान |
| `physics` | Physics | भौतिकी |
| `chemistry` | Chemistry | रसायन विज्ञान |
| `biology` | Biology | जीव विज्ञान |
| `history` | History | इतिहास |
| `geography` | Geography | भूगोल |
| `political_science` | Political Science | राजनीति विज्ञान |
| `economics` | Economics | अर्थशास्त्र |
| `english` | English | अंग्रेज़ी |
| `hindi` | Hindi | हिन्दी |
| `sanskrit` | Sanskrit | संस्कृत |
| `computer_science` | Computer Science | कंप्यूटर विज्ञान |
| `accountancy` | Accountancy | लेखाशास्त्र |
| `business_studies` | Business Studies | व्यवसाय अध्ययन |
| `general` | General learning | सामान्य अध्ययन |
