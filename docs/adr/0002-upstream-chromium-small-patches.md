# 0002. Upstream Chromium with a small set of Khoj patches

Status: Accepted, 2026-12

## Context

Khoj could fork Chromium, or build on a privacy fork such as ungoogled-chromium or Cromite. Forks lag behind Chromium security releases and are hard to keep up to date.

## Decision

Khoj builds on upstream Chromium at a pinned release (`chromium_version.txt`). Privacy changes are made with GN build arguments where possible. Khoj's features live in its own folders, copied into the tree at build time, and a handful of small patches hook them in. Ideas and patches from ungoogled-chromium and Cromite may be cherry-picked, with their origin and license recorded in the patch header.

## Consequences

- Security updates can be taken quickly: usually only the version number and a few patch hunks change.
- Some Google services stay compiled in and are switched off by settings rather than removed.
