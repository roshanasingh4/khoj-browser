# 0015. Safe Browsing gets its own Google API key

Status: Accepted, 2026-12

## Context

[ADR 0004](0004-keep-safe-browsing.md) keeps Google Safe Browsing on. In
practice it did not work: Google's Safe Browsing servers answer
`403 Permission denied` to requests without an API key, and Khoj is built
with no Google API key (`flags/common.gn`), so Safe Browsing never downloaded
its lists. Setting Chromium's general `google_api_key` would fix it but would
also switch on other Google services that check for a key.

On Android, Chromium checks pages through Google Play services' private
Safe Browsing code, which only Google's own Chrome includes. Without it,
Chromium treats every page as safe. A key does not change that.

We looked at alternatives: a relay we run (like Brave's), Yandex's Safe
Browsing, protective DNS such as Quad9, and open threat lists checked on the
device. Khoj already has protective DNS (Cloudflare for Families,
[ADR 0005](0005-family-dns-cloudflare.md)), which blocks known malware
domains but shows no warning and cannot block a single bad page. None of the
others match Google's coverage of new phishing pages.

## Decision

- Khoj uses a Google Cloud API key that is restricted to the Safe Browsing
  API. It is the repository secret `KHOJ_SAFE_BROWSING_API_KEY`.
- Patch 0007 makes Safe Browsing read that key from a header that
  `scripts/khoj_build.py` writes during the patch step. Chromium's general
  Google API key stays empty, so no other Google service is turned on.
- Only the patch step of a build sees the secret. The key is built into the
  browser, as every browser's Safe Browsing key is, so it is not secret from
  users; restricting it to the Safe Browsing API limits what it can be used
  for.
- Each build records `"safe_browsing": true|false` in `build-info.json`. The
  release workflow refuses any platform where it is false. Android is always
  false until it has a working Safe Browsing, so Android is not released yet.
- Google's terms allow the Safe Browsing API for non-commercial use. Khoj is
  free and non-commercial; if that changes, Khoj must move to Google's paid
  Web Risk API or another provider first.

## Consequences

- Students on Windows and macOS get Google's phishing and malware warnings.
- What is sent is what PRIVACY.md already lists: list updates, and short
  hashed URL prefixes when a page matches the downloaded list. Nothing new
  leaves the device compared with ADR 0004.
- Every Khoj install shares one key and its request quota. As Khoj grows,
  the quota must be watched in Google Cloud and raised on request.
- Android needs a separate solution before it can be released normally. The
  0.2.0 apps are an experimental exception ([ADR 0032](0032-android-experimental.md)).
