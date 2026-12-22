Khoj Browser {{VERSION}} Alpha (based on Chromium {{CHROMIUM}})

Khoj is an open-source, privacy-first browser for students, built on Chromium. It ships with safe defaults for learning (SafeSearch, family-safe DNS and a guardian PIN) and has no third-party telemetry.

> **This is an alpha.** Khoj is still being tested and changes quickly. Expect bugs, and please report problems in [Issues](https://github.com/roshanasingh4/khoj-browser/issues).

## Downloads

| Platform | File |
| --- | --- |
{{DOWNLOADS}}

## Opening an unsigned build

These builds are not yet code-signed, so your system will warn you the first time you open them.

- **Windows:** if Microsoft Defender SmartScreen says "Windows protected your PC", click **More info**, then **Run anyway**.
- **macOS:** open the DMG and drag Khoj to Applications. The first time you open Khoj, macOS says "Khoj" Not Opened. Click **Done**, then go to **System Settings, Privacy & Security**, scroll down to the message about Khoj and click **Open Anyway**. Enter your password, then click **Open Anyway** once more. This is needed only once.
- **Linux:** install the `.deb` with `sudo apt install ./khoj-{{VERSION}}-linux-x64.deb` (it is not in an app store yet).

Only do this for files downloaded from this page, and check the checksums below first.

## Checksums (SHA-256)

```
{{CHECKSUMS}}
```

Verify with `sha256sum -c SHA256SUMS.txt` (Linux), `shasum -a 256 <file>` (macOS) or `certutil -hashfile <file> SHA256` (Windows). See [docs/releasing.md](https://github.com/roshanasingh4/khoj-browser/blob/{{COMMIT}}/docs/releasing.md) for details.

## Network audit

{{NETWORK_AUDIT}}

## Updates

Khoj checks this release's `update.json` once a day and tells you when a new version is out. The manifest is signed (`update.json.sig`, Ed25519) and Khoj ignores it unless the signature verifies against the key built into the browser. Khoj also checks the size and SHA-256 of a downloaded installer against the signed manifest.

Built from commit [`{{COMMIT}}`](https://github.com/roshanasingh4/khoj-browser/commit/{{COMMIT}}).
