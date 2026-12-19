# Security Policy

Khoj Browser is built on Chromium. Its users are mostly students, so security is treated as a top priority.

## Supported versions

Only the latest Khoj release receives security fixes. Each release follows a recent stable Chromium version, so older Khoj versions quickly miss Chromium's security fixes; please update when `khoj://update` says a new version is ready.

| Version | Supported |
|---|---|
| Latest release on the [Releases page](https://github.com/roshanasingh4/khoj-browser/releases/latest) | Yes |
| Any earlier release | No |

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
- **Updates are a signed check.** Once a day Khoj fetches a release manifest signed with Ed25519 and checks every downloaded installer's size and SHA-256 against it (see [docs/update-protocol.md](docs/update-protocol.md)). By default users install updates themselves. On Windows, a school or guardian can turn on automatic install for per-user installs; Khoj runs an installer only if it matches the signed manifest exactly ([ADR 0020](docs/adr/0020-automatic-install-for-schools.md)). The update signing key is a repository secret. macOS, Linux and Android updates are installed by the user.
