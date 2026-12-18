# 0013. Extensions: allowed by default, guardian can restrict

Status: Accepted, 2026-12

## Context

Extensions are useful for study (dictionaries, accessibility) but can also bypass filters or collect data.

## Decision

By default students can add extensions. A guardian can choose "only approved extensions" (by Chrome Web Store ID or link) or "no extensions". These use Chromium's `ExtensionInstallBlocklist` and `ExtensionInstallAllowlist` policies through the guardian policy folder (ADR 0007).

## Consequences

- Families who need no restrictions see none; those who do have a simple choice.
- Extensions already installed but not approved are disabled when restrictions are turned on.
