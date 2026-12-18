# 0006. Show khoj:// but keep chrome:// inside

Status: Accepted, 2026-12

## Context

Users should see `khoj://settings`, not `chrome://settings`. Renaming the scheme everywhere in Chromium would be a very large patch that breaks on every update.

## Decision

Internally the scheme stays `chrome:`. A small patch shows `khoj://` in the address bar and accepts typed `khoj://` addresses, turning them into `chrome://`. Khoj's own text never shows `chrome://`.

## Consequences

- Security checks, links and WebUI keep working unchanged.
- A few places deep in Chromium may still show `chrome://`; they are fixed as found.
