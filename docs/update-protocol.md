# Khoj update protocol (v1)

Khoj checks for updates itself and tells the user when one is available. It
downloads the installer only when the user asks, checks it, and leaves
installing to the user. (Silent updates need code signing, which comes
later.)

## Where Khoj looks

Once a day, and when the user presses "Check now" in `khoj://update`, Khoj
fetches two files from the latest GitHub Release:

- `https://github.com/roshanasingh4/khoj-browser/releases/latest/download/update.json`
- `https://github.com/roshanasingh4/khoj-browser/releases/latest/download/update.json.sig`

The requests carry no cookies and no identifiers.

## update.json

```json
{
  "schema": 1,
  "version": "0.2.0",
  "chromium": "159.0.8154.113",
  "released": "2026-12-20",
  "notes_url": "https://github.com/roshanasingh4/khoj-browser/releases/tag/v0.2.0",
  "critical": false,
  "downloads": {
    "windows-x64": {
      "url": "https://github.com/roshanasingh4/khoj-browser/releases/download/v0.2.0/khoj-0.2.0-windows-x64-setup.exe",
      "sha256": "<64 lowercase hex characters>",
      "size": 123456789
    },
    "macos-arm64": {
      "url": "https://github.com/roshanasingh4/khoj-browser/releases/download/v0.2.0/khoj-0.2.0-macos-arm64.dmg",
      "sha256": "<64 lowercase hex characters>",
      "size": 123456789
    }
  }
}
```

- `version` is Khoj's own version (`khoj_version.txt`), `MAJOR.MINOR.PATCH`.
  Khoj offers an update only when it is greater than its own version.
- `downloads` keys are platforms, in this order: `windows-x64`,
  `macos-arm64`, `android-arm64`, `linux-x64` and `android-arm` (32-bit
  phones). A release may leave a platform out; Khoj then says the
  version is not available for this device yet.
- Download `url`s must start with
  `https://github.com/roshanasingh4/khoj-browser/releases/download/`.
- The file is at most 16 KiB.

## update.json.sig

The Ed25519 signature of the exact bytes of `update.json`, base64-encoded
(standard alphabet, with padding), on one line.

Khoj ships with a short list of trusted public keys built in
(`kUpdatePublicKeys` in `browser/khoj/khoj_update_key.h`). A manifest is
accepted if its signature verifies with any key on the list, so a new key can
be added in one release and the old one removed in a later release. Khoj
ignores a manifest whose signature does not verify. While the list is empty
(builds made before a key existed), the update check is switched off and
`khoj://update` says so. The private key is
the repository secret `KHOJ_UPDATE_SIGNING_KEY` (the 32-byte Ed25519 seed,
base64), used only by `.github/workflows/release.yml`.

## Downloading

When the user presses "Download", Khoj downloads the installer for its
platform to the Downloads folder, checks its size and SHA-256 against the
signed manifest, deletes it if either does not match, and otherwise shows it
in the folder.

On Android (`android-arm64` or `android-arm`), Khoj opens the APK address from the signed
manifest in the tab instead, and Android's download manager fetches it.
Android installs an APK over Khoj only if it is signed with the same key as
the installed app, so a changed or substituted file cannot replace Khoj.
