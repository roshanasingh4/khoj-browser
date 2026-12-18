# 0001. Build only on free GitHub Actions runners

Status: Accepted, 2026-12

## Context

Chromium takes many hours to build and needs a powerful machine. The project has no build servers and contributors should not need one.

## Decision

All browser builds run on free GitHub-hosted runners. Because one job may run for at most 6 hours, the build is split into stages: each stage compiles until shortly before the limit, saves the tree as a checkpoint artifact, and the next stage resumes it (adapted from ungoogled-chromium-windows and ungoogled-chromium-macos). Windows and macOS build in parallel. Nobody builds Chromium locally; a separate `compile-check` workflow compiles only Khoj's own C++ for fast feedback.

## Consequences

- Free, reproducible, and anyone can see exactly how a release was built.
- A full build takes many hours of wall-clock time across several stages.
- Debug symbols and PGO are off to fit the runners.
