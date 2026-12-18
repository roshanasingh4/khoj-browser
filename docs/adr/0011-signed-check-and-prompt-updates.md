# 0011. Signed update check; the user installs

Status: Accepted, 2026-12

## Context

Chromium's own updater needs Google's servers. Khoj needs a way to tell users about security updates without a server of its own and without silent installs.

## Decision

Once a day Khoj downloads a small `update.json` from the latest GitHub Release and checks its Ed25519 signature against a list of public keys built into the browser. If a newer version exists, `khoj://update` and the new tab page say so. The user downloads it; Khoj checks the size and SHA-256 before offering to show the installer. Installation is done by the user. The private key is a GitHub repository secret used only by the release workflow.

## Consequences

- No update server and no data sent; GitHub sees an ordinary download.
- Users must act to install updates, so some will lag behind.
- Keys can be rotated by trusting old and new keys for one release.
