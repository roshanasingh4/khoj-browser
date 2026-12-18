# 0004. Keep Google Safe Browsing on

Status: Accepted, 2026-12

## Context

Many privacy browsers turn off Safe Browsing because it talks to Google. Khoj's users are students, who are frequent targets of phishing and malware.

## Decision

Safe Browsing stays on by default in its standard mode, which sends only hashed URL prefixes. Users can turn it off in Settings. It is listed on `khoj://privacy` and in PRIVACY.md.

## Consequences

- Students are protected from known phishing and malware sites.
- Khoj makes a connection to Google that some privacy users will not want; it is disclosed and can be switched off.
