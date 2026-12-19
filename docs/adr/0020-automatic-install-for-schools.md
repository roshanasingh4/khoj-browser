# 0020. Automatic install for schools (amends 0011)

Status: Accepted, 2026-12

## Context

[ADR 0011](0011-signed-check-and-prompt-updates.md) leaves installing to the
user. In school labs nobody does, so computers stay on old versions with
known security bugs. Schools asked for updates that install themselves, as
Chrome's do. Khoj has no update server and Chromium's updater needs Google's.

## Decision

An opt-in automatic install, for Windows x64 only.

**Who turns it on.** A school, with the registry value
`HKLM\SOFTWARE\Policies\Khoj\AutoInstallUpdates` (DWORD 1 on, 0 off), or a
guardian, with the switch on `khoj://guardian` (stored with the PIN). The
school's value wins, as operating-system policies win over the guardian's
other settings ([ADR 0007](0007-guardian-policies-folder.md)). It is a Khoj
setting, not a Chromium policy, so it does not show up as an unknown policy
in `chrome://policy`. It is off by default.

**What happens.** After the daily signed check finds a newer version:

1. Khoj checks that the release has a Windows installer and a newer Chromium
   version (see below), and that this copy was installed for the current
   user by Khoj's installer (`install_static::IsSystemInstall()` is false
   and `HKCU\<clients key>\pv` names the running Chromium version).
2. It downloads the installer from the signed manifest's URL (only Khoj's
   GitHub release downloads are accepted) into
   `<user data dir>\Khoj Update\`, emptied first, with the download capped
   at the signed size.
3. It opens the file so others cannot write to it, checks the exact size and
   SHA-256 from the Ed25519-signed manifest, and only if both match runs it
   from the same open file with `--do-not-launch-chrome`, hidden. The
   signature and hash are the security boundary: any mismatch deletes the
   file without running it.
4. Chromium's installer (`mini_installer`, checked at 159.0.8154.113) does an
   in-use update for a per-user install: it installs the new version folder
   beside the running one, writes `new_chrome.exe` and registers the rename
   command under HKCU, and exits with 0. Khoj then shows "Restart to finish
   updating". On restart, or when the browser next starts, Chromium swaps in
   the new `chrome.exe` itself (`upgrade_util::SwapNewChromeExeIfPresent`);
   for per-user installs this does not need Google Update.
5. Errors (no connection, bad signature, mismatch, installer exit code,
   timeout after 20 minutes) are shown in a log on `khoj://update`. Khoj
   retries after 1, 2, 4, 8 and 16 hours, then daily. Nothing crashes or
   blocks browsing.

**What is not automatic.**

- **All-users (system-level) installs.** Installing needs administrator
  rights and the in-use swap needs Google Update's elevated service, which
  Chromium builds lack. Schools that install for all users update with their
  own deployment tools (for example `--system-level` through Group Policy).
- **Releases on the same Chromium version.** Chromium's installer names
  version folders by the Chromium version and cannot replace a running copy
  of the same version; such a release is shown for a manual install. Making
  every Khoj release carry its own installer version would fix this and is
  left for later.
- **macOS.** Replacing `/Applications/Khoj.app` needs write access that
  standard accounts lack, replacing a running app bundle breaks the running
  copy, and unsigned apps fail Gatekeeper checks after replacement. Without
  code signing and a privileged helper this cannot be done safely.
- **Linux.** Packages are installed with root rights through the system's
  package manager; Khoj does not run `sudo`.
- **Android.** Apps cannot install updates silently without device-owner
  rights. The existing APK download stays.

## Consequences

- School computers can stay current with no clicks except a restart.
- The installers are still unsigned ([ADR 0008](0008-unsigned-first-build.md)).
  Running one automatically is acceptable only because it must match the
  Ed25519-signed manifest exactly; the signing key protects every school
  that turns this on, so it must stay a repository secret.
- A new automatic connection: with the setting on, the installer is
  downloaded from GitHub without a click. Nothing about the user is sent.
  PRIVACY.md and `khoj://privacy` say so.
- ADR 0011 still describes the default.
