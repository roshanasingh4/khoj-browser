# Releasing Khoj

Khoj is built only on GitHub Actions (`.github/workflows/build.yml`). A
release takes the artifacts of finished build runs whose platforms passed and
publishes them as a GitHub Release with a signed update manifest
(`update.json`, see [update-protocol.md](update-protocol.md)).

Release assets for version `X.Y.Z` (tag `vX.Y.Z`):

| File | What it is |
| --- | --- |
| `khoj-X.Y.Z-windows-x64-setup.exe` | Windows installer (Chromium's `mini_installer`, branded Khoj) |
| `khoj-X.Y.Z-macos-arm64.dmg` | macOS disk image with `Khoj.app` and an `Applications` link |
| `khoj-X.Y.Z-linux-x64.deb` | Linux package for Ubuntu and Debian (optional, see below) |
| `khoj-windows-x64-setup.exe`, `khoj-macos-arm64.dmg`, `khoj-linux-x64.deb`, ... | The same installers under names that never change (from 0.3.0), so `releases/latest/download/<name>` always gives the newest version. The website links to these |
| `khoj-X.Y.Z-<platform>-build-info.json` | Khoj and Chromium versions, git commit, installer size and SHA-256 |
| `SHA256SUMS.txt` | SHA-256 of the installers and build-info files |
| `update.json` | Update manifest read by Khoj's update checker |
| `update.json.sig` | Ed25519 signature of `update.json` |

Builds are not code-signed yet (the macOS app has only an ad-hoc signature).
The update manifest is signed with Khoj's own update key.

Linux is optional in a release too: it is included when one of the build
runs built it (`platforms: linux` or `all`), as `khoj-X.Y.Z-linux-x64.deb`
plus its build-info file ([ADR 0017](adr/0017-linux-build.md)).

Android is optional in a release: it is included when one of the build runs
built it, as `khoj-X.Y.Z-android-arm64.apk` plus its build-info file. The
32-bit APK for budget phones (`platforms: android-arm`) is optional in the
same way, as `khoj-X.Y.Z-android-arm.apk`, and is re-signed with the same
key. Build
runs produce an APK signed with Chromium's public test key, which must never
be published, because anyone could sign an "update" with that key. The
release workflow re-signs it with Khoj's own Android key
(`scripts/release/android_signing.py`) and checks that the signer is exactly
the certificate in `scripts/release/android_cert_sha256.txt`; with no key or
no pinned certificate it stops ([ADR 0014](adr/0014-android-app.md)).

Android installs an update only if it is signed with the same key as the
installed app. The Android key can therefore never be changed or lost.

## One-time setup: the update signing key

Do this once, on a trusted computer (not in CI, not in a cloud container).

1. Install the tools:

   ```sh
   python3 -m venv ~/.khoj-release && . ~/.khoj-release/bin/activate
   pip install --require-hashes -r scripts/release/requirements.txt
   ```

2. Generate the key pair. The private seed goes to a new file with mode 0600;
   the script refuses to overwrite an existing file and never prints the
   private key.

   ```sh
   python3 scripts/release/gen_update_key.py ~/khoj-update-key.b64
   ```

3. Store the private seed as the repository secret, then delete the file
   (keep an offline backup if you want to be able to restore the secret,
   for example on an encrypted USB drive kept by a maintainer):

   ```sh
   gh secret set KHOJ_UPDATE_SIGNING_KEY --repo roshanasingh4/khoj-browser < ~/khoj-update-key.b64
   shred -u ~/khoj-update-key.b64        # macOS: rm -P ~/khoj-update-key.b64
   ```

4. Add the printed `{{0x..}},` row to `kUpdatePublicKeys` in
   `browser/khoj/khoj_update_key.h` (and raise the array size by one), put the
   base64 public key in the table below, and commit both. Browsers built from
   then on trust this key.

### Update signing keys

| Key | Public key (base64) | Trusted by | Status |
| --- | --- | --- | --- |
| 1 | `ReqFnyyLAJTG4CbqjyvaMhl9+Bey6bqT58qnadK7CnY=` | 0.1.0 and later | Active (created 2026-12-18) |

## One-time setup: the Safe Browsing key

Safe Browsing needs a Google API key ([ADR 0015](adr/0015-safe-browsing-key.md)).
In the Google Cloud console, create a project, enable the **Safe Browsing
API**, and create an API key restricted to that API only. Save it as the
repository secret `KHOJ_SAFE_BROWSING_API_KEY`
(`gh secret set KHOJ_SAFE_BROWSING_API_KEY --repo roshanasingh4/khoj-browser`,
which reads the value from the terminal). Builds without it record
`"safe_browsing": false`, and the release workflow refuses them.

## One-time setup: the Android signing key

Do this once, on a trusted computer with `gh` signed in:

```sh
python3 -m venv ~/.khoj-release && . ~/.khoj-release/bin/activate
pip install --require-hashes -r scripts/release/requirements.txt
python3 scripts/release/gen_android_key.py ~/khoj-android-key-backup
```

It creates an RSA-4096 key with a 30-year certificate, sets the
`KHOJ_ANDROID_KEYSTORE` and `KHOJ_ANDROID_KEYSTORE_PASSWORD` secrets, and
writes a backup folder (the keystore, its password and a README). It refuses
to run if the secrets already exist. GitHub secrets cannot be read back, so
the backup is the only copy that can be recovered: move it to safe offline
storage, such as a password manager and an encrypted USB drive, and delete it
from the computer. Then put the printed certificate fingerprint in
`scripts/release/android_cert_sha256.txt` and the table below, and commit.

| Certificate SHA-256 | Created | Status |
| --- | --- | --- |
| `3e996a8ec3b884fe60e03b4b22944e9a43c7d1a0612a7743148862e95f587f0d` | 2026-12-19 | Active |

## Cutting a release

Before you start, refresh the tracker list (ADR 0030): run
`python3 scripts/update_tracker_list.py`, check what it kept off the list,
run `python3 -m unittest scripts/test_tracker_list.py` and commit
`browser/khoj/trackers/trackers.txt` if it changed.

1. Set `khoj_version.txt` to the new version (`MAJOR.MINOR.PATCH`, greater
   than the last release; Khoj only offers updates to higher versions) on
   `main`.
2. Run the **build** workflow on `main` with platforms `both` (or `all` to
   include Android) and wait for it to succeed (smoke tests and, for Linux,
   the network audit included). Note
   its run ID (the number in the run's URL, `.../actions/runs/<id>`). If one
   platform had to be rebuilt, note that run's ID too.
3. Run the **release** workflow (Actions, release, Run workflow) with:
   - `build_run_ids`: the run IDs from step 2, separated by spaces. Each
     platform must come from exactly one run;
   - `leave_out`: platforms to leave out even though a run built them, for
     example `android android-arm` while the APKs are untested on a phone;
   - `version`: leave empty to use `khoj_version.txt`;
   - `draft`: leave checked;
   - `critical`: only for urgent security fixes.

   Or from the command line:

   ```sh
   gh workflow run release.yml -f build_run_ids='<id> [<id> ...]'
   ```

4. Review the draft on the Releases page (notes, assets, checksums), then
   publish it. Leave **Set as a pre-release** unchecked and **Set as the
   latest release** checked: browsers fetch
   `releases/latest/download/update.json`, and `latest` never points at a
   prerelease or a draft. Khoj is in alpha, and says so in the release title
   and notes instead of with that flag. The tag `vX.Y.Z` is created at the build's commit
   when the draft is published.

What the release workflow checks before publishing anything:

- every run is a finished run of `build.yml` in this repository whose commit
  is on the default branch, and every job of each platform taken from it
  passed: its build stages, its `Result` job and, for Android, its smoke test
  job (a platform that failed must be rebuilt or left out with `leave_out`;
  an Android startup crash under the emulator's ARM translation counts as a
  warning, not a failure); the release is tagged at the newest of their commits, and
  each other commit must be an ancestor of it; no release or conflicting tag
  `vX.Y.Z` exists;
- the `KHOJ_UPDATE_SIGNING_KEY` secret is set (it fails with a clear error
  otherwise);
- each platform artifact matches its own `SHA256SUMS.txt` and
  `build-info.json`, and was built as Khoj `X.Y.Z` from one of the runs'
  commits; Windows and macOS are present, and all platforms were built from
  the same Chromium version;
- when the release has a Linux build, that run's network audit
  (`khoj-network-audit-linux-<run id>`, [docs/network-audit.md](network-audit.md))
  exists and passed; it is attached as `khoj-X.Y.Z-network-audit.md`, listed
  in `SHA256SUMS.txt`, and its table of hosts goes into the release notes.
  A Linux build from before the audit existed must be rebuilt or left out;
- every platform's `build-info.json` says Safe Browsing works
  (`"safe_browsing": true`); builds without the Safe Browsing key, and
  Android for now, are refused;
- an Android APK is signed with Khoj's Android key, and only by the pinned
  certificate;
- `update.json` follows the protocol (URLs, sizes, SHA-256, at most 16 KiB),
  and its signature verifies; when `browser/khoj/khoj_update_key.h` exists at
  the build commit, the signing key must be one of the keys built into
  the browser.

Only the final job, which uploads the assembled files and creates the
release, has `contents: write`.

To redo a release, delete the draft (and the tag, if it was published) and
run the release workflow again. Once a version has been published and
browsers may have seen it, do not reuse its number: bump the version instead.

## Verifying downloads

Download the installer and `SHA256SUMS.txt` from the same release page, then:

- Linux: `sha256sum --check --ignore-missing SHA256SUMS.txt`
- macOS: `shasum -a 256 khoj-X.Y.Z-macos-arm64.dmg`
- Windows (Command Prompt): `certutil -hashfile khoj-X.Y.Z-windows-x64-setup.exe SHA256`
- Windows (PowerShell): `Get-FileHash .\khoj-X.Y.Z-windows-x64-setup.exe -Algorithm SHA256`

The printed hash must equal the line for that file in `SHA256SUMS.txt`.

To check the signed manifest (which also lists each installer's SHA-256 and
size), download `update.json` and `update.json.sig` and run, with the public
key from the table above:

```sh
python3 scripts/release/sign_update_manifest.py update.json --verify --public-key <base64 public key>
```

## Key rotation and compromise

Khoj trusts only the public key compiled into it, so a new key reaches users
only through a browser release, and that release must itself be signed with a
key the old browsers trust.

Planned rotation (for example yearly, or when a maintainer with access leaves):

1. Generate a new key pair as above, but do not replace the secret yet.
2. Release a version whose `khoj_update_key.h` trusts both the old and the new
   key, still signed with the old key. Wait until most users have updated
   (the update checker runs daily; allow several weeks).
3. Replace `KHOJ_UPDATE_SIGNING_KEY` with the new seed and release again; that
   manifest is signed with the new key, which the overlap release trusts.
4. In a later release, remove the old key from `khoj_update_key.h`. Update the
   table above at each step.

Browsers older than the overlap release keep trusting only the old key: they
stop seeing updates once manifests are signed with the new key, and their
users must download a new installer by hand. This is why rotation is planned
with a long overlap.

If the private key leaks (or may have leaked):

1. Remove or replace the `KHOJ_UPDATE_SIGNING_KEY` secret at once, and check
   recent releases and workflow runs for anything you did not publish.
2. An attacker with the key can sign a manifest, but browsers fetch it only
   from this repository's releases, and installers are checked against the
   manifest's SHA-256. The main risk is a manipulated manifest served through
   a compromised GitHub account or release. Rotate the GitHub credentials too
   if that is possible.
3. Generate a new key, ship a release trusting only the new key as soon as
   possible (signed with the old key one last time so existing browsers can
   see it, if the old key is still under your control), and announce in the
   README and release notes that users should update or reinstall from the
   Releases page.
4. Record the compromised key as revoked in the table above.
