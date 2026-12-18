# Khoj dashboard protocol (v1)

How a Khoj browser talks to a Khoj dashboard server (`server/`). The server is
self-hosted by a school or a family. Khoj runs no server of its own.

The browser sends **daily totals only**: minutes of learning per subject per
day, and the number of pages the family filter blocked that day. It never
sends URLs, page titles, search terms or browsing history.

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
  "report_interval_hours": 6
}
```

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
- `blocked_count`: 0 to 100000.

`200 OK` `{"accepted_days": 1, "report_interval_hours": 6}`

`report_interval_hours` (1 to 24) is optional. When present, the browser uses
it from then on, so a changed server setting reaches devices that enrolled
earlier.

Errors: `400 bad_request`, `401 unauthorized` (unknown or revoked token: the
browser then forgets the link and shows that in `khoj://guardian`),
`429 rate_limited` (more than 60 reports per hour per device).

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
