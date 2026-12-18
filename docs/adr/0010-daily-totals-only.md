# 0010. Dashboards receive daily totals only

Status: Accepted, 2026-12

## Context

A dashboard could receive anything from full browsing history to nothing. Students deserve privacy, and less data means less to leak.

## Decision

A linked browser sends, per day, only minutes per subject and the number of blocked pages. No addresses, titles, searches, contents or times of day. The format is public (docs/dashboard-protocol.md) and the server rejects anything else. Linking needs the guardian PIN and a one-time pairing code; the student can see that a dashboard is linked and its name.

## Consequences

- Guardians get a useful overview without surveillance.
- Guardians cannot see which sites a student visited; that is deliberate.
