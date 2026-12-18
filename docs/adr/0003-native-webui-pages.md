# 0003. Khoj's pages are native WebUI pages

Status: Accepted, 2026-12

## Context

Khoj needs its own new tab, privacy, guardian, learning and update pages. They could be a bundled extension, a local web server, or Chromium WebUI pages.

## Decision

The pages are native Chromium WebUI pages, written in HTML, CSS and TypeScript in `webui/` with C++ message handlers in `browser/webui/khoj/`. `scripts/gen_webui.py` compiles the pages and their English and Hindi strings into one generated header, so only one patch is needed to register them.

## Consequences

- The pages can read and change browser settings safely, and cannot be removed or tampered with like an extension.
- Pages can be previewed without a browser build using the local dev server and mocks.
