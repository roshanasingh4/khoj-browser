# 0008. Build 1 ships unsigned

Status: Accepted, 2026-12

## Context

Code-signing certificates for Windows and Apple developer membership cost money the project does not have yet.

## Decision

The first releases are unsigned. Installers come with SHA-256 checksums on the GitHub Release, and the release notes explain the first-launch warnings on Windows and macOS. Signing is planned once funding allows.

## Consequences

- Users see SmartScreen and Gatekeeper warnings and must allow the app by hand.
- Checksums and the open build logs let anyone check that a download is the one CI built.
