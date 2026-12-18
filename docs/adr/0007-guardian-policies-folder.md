# 0007. Guardian locks are Chromium policies from a folder

Status: Accepted, 2026-12

## Context

A guardian needs to lock settings (family filter, SafeSearch, Incognito, Guest mode, extensions) so a student cannot simply change them back.

## Decision

The guardian sets a PIN at `khoj://guardian`, stored only as a salted PBKDF2-HMAC-SHA256 hash. Locked settings are written as JSON policy files to `<user data dir>/Khoj Guardian/managed/`. A patch adds Chromium's standard folder policy loader for that folder, below operating-system policies, so Group Policy and MDM from a school always win.

## Consequences

- Locks use Chromium's own, well-tested policy system, and Settings shows them as managed.
- A student with administrator rights on the computer can delete the folder. Guardians who need stronger control should use operating-system policies (docs/school-setup.md).
