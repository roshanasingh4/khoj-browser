# Khoj patches

Patches are applied in the order listed in [`series`](series), against the Chromium version in [`../chromium_version.txt`](../chromium_version.txt).

## Layout

- `branding/`: product name, icons, identifiers.
- `privacy/`: removing or disabling Google services and telemetry.
- `khoj/`: Khoj features (internal pages, `khoj://` scheme, safety).

## Patch header

Every patch starts with a header before the diff:

```
Subject: One-line summary
Purpose: Why Khoj needs this change
Origin: khoj | ungoogled-chromium <commit/path> | cromite <commit/path>
License: BSD-3-Clause (or the origin's license)
```

## Rules

- Keep patches small and focused; prefer GN args or build-time file substitution over C++ changes.
- Never weaken Chromium's security features (sandbox, site isolation, Safe Browsing, certificate checks).
- A patch that no longer applies must fail the build; never apply partially.
