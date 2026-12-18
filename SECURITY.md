# Security Policy

Khoj Browser is built on Chromium. Its users are mostly students, so security is treated as a top priority.

## Supported versions

Khoj is in early development and has no stable release yet. Once releases begin, only the latest release will receive security fixes.

## Reporting a vulnerability

Please **do not** open a public issue for security problems.

Report privately through GitHub: go to the **Security** tab of this repository and choose **Report a vulnerability**. Include steps to reproduce, the affected version and platform, and the impact you expect.

You can expect an acknowledgement within 7 days. Vulnerabilities that come from upstream Chromium should also be reported to the [Chromium project](https://www.chromium.org/Home/chromium-security/reporting-security-bugs/).

## Security model

- **Upstream security is kept.** Khoj keeps Chromium's sandbox, site isolation, certificate verification and Safe Browsing (phishing and malware protection). Privacy changes must not weaken these.
- **Small patch set.** Khoj changes Chromium through a small, reviewed set of patches so that new Chromium security releases can be adopted quickly.
- **Pinned and verified sources.** Each build uses an exact Chromium version and the depot_tools revision that Chromium itself pins. Third-party CI actions are pinned to full commit hashes.
- **Reproducible CI builds.** All official builds run on GitHub-hosted runners from this public repository. Each build publishes SHA-256 checksums.
- **No secrets in builds.** Builds from pull requests never have access to signing keys or other secrets.

## Current limitations

- Builds are **not yet code-signed**. Windows SmartScreen and macOS Gatekeeper will show warnings. Code signing is required before any school pilot.
- There is **no automatic update** mechanism yet. Users must install new versions manually until one is added.
