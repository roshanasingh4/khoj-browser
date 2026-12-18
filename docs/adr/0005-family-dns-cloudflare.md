# 0005. Cloudflare for Families as the default secure DNS

Status: Accepted, 2026-12

## Context

Khoj needs a filter for adult and harmful sites that works on every site, costs nothing and does not need an account.

## Decision

Secure DNS (DNS over HTTPS) defaults to Cloudflare for Families (`family.cloudflare-dns.com`, 1.1.1.3), which blocks adult content and malware. A short built-in blocklist is also checked on the device, so the most common adult sites are blocked even when secure DNS is off.

## Consequences

- Filtering works without any Khoj server.
- Cloudflare sees the names of the sites a student visits; this is disclosed.
- Chromium turns secure DNS off on some managed Windows PCs; schools can turn it on with policies.
