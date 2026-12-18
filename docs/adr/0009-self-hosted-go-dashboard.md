# 0009. Self-hosted dashboard server in Go

Status: Accepted, 2026-12

## Context

Guardians and teachers want to see learning time across devices. Running a hosted service would mean holding many families' data and paying for servers.

## Decision

The dashboard is a single Go binary with SQLite, run by the school or family themselves (on a school computer, a small server or with Docker and Caddy). There is no Khoj-hosted service for now. Postgres may be added for large schools.

## Consequences

- No central store of students' data; each school owns its own.
- Someone at the school must run and update the server.
