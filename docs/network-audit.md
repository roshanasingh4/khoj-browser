# Network audit: check which sites Khoj contacts

Every Khoj release comes with a network audit: the list of every host a
fresh copy of Khoj contacted, and why. It is attached to each
[release](https://github.com/roshanasingh4/khoj-browser/releases) as
`khoj-<version>-network-audit.md`, and its table is in the release notes.
You do not have to trust it: you can run the same audit yourself. See
[ADR 0031](adr/0031-network-audit-and-tab-memory.md) for how it works.

## What the audit does

`scripts/network_audit.mjs`:

1. Starts Khoj with a new, empty profile and Chromium's own network log
   turned on (`--log-net-log`). The log records every web request, DNS
   lookup (including the family filter's encrypted DNS) and connection the
   browser makes.
2. Leaves Khoj on the new tab page for 3 minutes, then opens every
   `khoj://` page and `https://example.com/`, waits 1 more minute and quits.
3. Lists every host in the log, with how many requests, lookups and
   connections it got, the address paths of the requests (never the part
   after `?`, which can hold keys) and Chromium's reason for each request.
4. Compares the list with
   [scripts/network_audit_expected.json](../scripts/network_audit_expected.json),
   which explains each host and points to its row in [PRIVACY.md](../PRIVACY.md).
   A host that is not explained there makes the audit fail.

It writes `network-audit.md` (for people) and `network-audit.json` (for
programs).

## Run it yourself on Linux

You need Node.js 22 or newer, `xvfb` (for a virtual screen, or run it on
your desktop) and a Khoj `.deb`. These steps do not change your own Khoj
profile.

```sh
# 1. Get the code and the release you want to check.
git clone https://github.com/roshanasingh4/khoj-browser.git
cd khoj-browser
v=0.2.0   # the version to check
curl -LO https://github.com/roshanasingh4/khoj-browser/releases/download/v$v/khoj-$v-linux-x64.deb
curl -LO https://github.com/roshanasingh4/khoj-browser/releases/download/v$v/SHA256SUMS.txt
sha256sum --check --ignore-missing SHA256SUMS.txt

# 2. Install it (or unpack it without installing:
#    dpkg-deb -x khoj-$v-linux-x64.deb khoj-unpacked, and use
#    khoj-unpacked/opt/khoj/chrome below).
sudo apt install ./khoj-$v-linux-x64.deb

# 3. Optional: Chromium's list of request reasons, for the "Chromium's
#    reason" lines. Use the Chromium version from chromium_version.txt.
curl -Lo annotations.xml "https://raw.githubusercontent.com/chromium/chromium/$(cat chromium_version.txt)/tools/traffic_annotation/summary/annotations.xml"

# 4. Run the audit (about 5 minutes).
sudo apt install xvfb nodejs
xvfb-run -a node scripts/network_audit.mjs /opt/khoj/chrome \
  --annotations annotations.xml --out my-audit
less my-audit/network-audit.md
```

Then compare `my-audit/network-audit.md` with the one attached to the
release. Counts differ from run to run (retries, how quickly downloads
finish), but the hosts should be the same.

Notes:

- If you run it as root (for example in a container), add
  `--browser-arg=--no-sandbox`, because Chromium refuses to run as root
  with its sandbox. Never use that switch for normal browsing.
- A corporate or school proxy changes what you see: the browser then talks
  to the proxy, and blocked downloads are retried many times.
- `--idle <seconds>` and `--after <seconds>` change the waiting times.
  Some things run only after a delay (Safe Browsing's first list download
  comes 1 to 5 minutes after start), so shorter runs may show fewer hosts.
- `--keep-netlog` keeps Chromium's raw log in the output folder, for
  example to open it in Chromium's [NetLog viewer](https://netlog-viewer.appspot.com/).
  Do not share it: request addresses in it include Khoj's Safe Browsing key.

## On Windows or macOS

The release audit runs on Linux only for now. On Windows or macOS you can
still record the same log and read it with the script:

```sh
# Windows (PowerShell). To find chrome.exe, right-click the Khoj shortcut
# and choose "Open file location".
& "<folder>\chrome.exe" --user-data-dir="$env:TEMP\khoj-audit" --log-net-log="$env:TEMP\netlog.json" --net-log-capture-mode=Default

# macOS
/Applications/Khoj.app/Contents/MacOS/Khoj --user-data-dir=/tmp/khoj-audit \
  --log-net-log=/tmp/netlog.json --net-log-capture-mode=Default
```

Use the browser as you like, quit it, then:

```sh
node scripts/network_audit.mjs --netlog /tmp/netlog.json --out my-audit
```

## When the audit fails

The audit fails the Linux build when Khoj contacts a host, or a path on a
host, that `scripts/network_audit_expected.json` does not explain. That is
on purpose (see AGENTS.md, privacy rules). Either stop the browser from
contacting it, or, if it is needed, add a rule with the reason, a row in
PRIVACY.md and on `khoj://privacy`, and a decision record if it sends
anything new.

## What it does not cover

- Only Chromium's network service is logged: all of the browser's web
  requests and DNS lookups, but not other programs on the computer.
- It is a fresh install with default settings. A linked dashboard, website
  requests, class sessions and exams add the connections PRIVACY.md lists
  for them, and the websites a student visits are contacted as usual.
