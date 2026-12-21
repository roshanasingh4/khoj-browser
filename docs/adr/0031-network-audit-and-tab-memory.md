# 0031. A public network audit of every release, and learning tabs kept in memory

Status: Accepted, 2026-12

## Context

**Privacy that anyone can check.** UC Browser was for years India's most
popular mobile browser. In 2015 Citizen Lab showed that it sent users'
phone numbers, location and search queries to its servers, some of it
unencrypted ([A Chatty Squirrel](https://citizenlab.ca/2015/05/a-chatty-squirrel-privacy-and-security-issues-with-uc-browser/)),
and India banned it in 2020. Every browser says it respects privacy. Khoj's
promise (PRIVACY.md) should be something a parent, a school or a journalist
can check for themselves, not just read.

Chromium can write a network log (`--log-net-log`) that records every web
request, DNS lookup and connection its network service makes, with the
reason for each request (its traffic annotation). That is exactly the
evidence needed.

**Learning tabs on 4 GB computers.** Memory Saver is on by default in Khoj
(ADR 0018), so background tabs are discarded and reload when opened. When a
student keeps a textbook chapter in one tab and YouTube in another, the
chapter should stay ready and the other tab should go first. Khoj already
classifies pages on the device (ADR 0012).

## Decision

### Part A: network audit

1. `scripts/network_audit.mjs` starts an installed Khoj with a new, empty
   profile and the network log on (`--log-net-log`,
   `--net-log-capture-mode=Default`, switches from `net/base/switches.h` and
   `services/network/public/cpp/network_switches.cc` in Chromium 159). It
   stays idle on the new tab page for 3 minutes, opens every `khoj://` page
   and `https://example.com/`, waits another minute and quits through the
   DevTools protocol so the log is complete. The audit opens no other site.
2. It reads the log and lists every host from web requests
   (`URL_REQUEST_START_JOB`), DNS lookups (`HOST_RESOLVER_MANAGER_REQUEST`,
   `DNS_TRANSACTION_QUERY`, which includes the family filter's encrypted
   DNS), new connections (`SOCKET_POOL_CONNECT_JOB_CREATED`) and QUIC
   sessions, with counts, the paths of requests (never the query, which can
   hold API keys) and Chromium's reason, worked out from the traffic
   annotation hash and Chromium's `annotations.xml` (Khoj's own annotations
   are read from `browser/`).
3. `scripts/network_audit_expected.json` explains every host Khoj may
   contact and points to its PRIVACY.md row. A rule can limit the paths
   (for example `www.google.com` only under `/dl/`, Chromium's component
   download mirror). A host or path the file does not explain fails the
   audit. A rule marked `review` is listed as "under review" and does not
   fail; it is for something Khoj has decided to remove.
4. CI runs it in the Linux build's last stage, right after the smoke tests,
   on the installed `.deb` under `xvfb-run` (a normal window, like a
   student's, not headless), and uploads `network-audit.json` and
   `network-audit.md` as `khoj-network-audit-linux-<run id>`. Fast test
   builds run it too. The raw log is not uploaded: request addresses in it
   carry the Safe Browsing key.
5. `release.yml` downloads the audit of the release's Linux build, refuses
   to release without a passing one, attaches it as
   `khoj-<version>-network-audit.md` (listed in `SHA256SUMS.txt`) and puts
   its table of hosts in the release notes.
6. PRIVACY.md and `khoj://privacy` say every release publishes it, and
   [docs/network-audit.md](../network-audit.md) shows how to run it at home.

Windows and macOS are not audited yet. Their smoke tests run headless, and
the audit should run with a window; Linux is the same Chromium network
stack and the same Khoj settings, so it covers the shared behaviour. Adding
them later only needs the `audit` command of `scripts/khoj_build.py` to run
there.

**What a first run found.** We ran the audit on the published Khoj 0.1.1
`.deb` in a container (with `--no-sandbox` because the container runs as
root, and through the container's HTTPS proxy, so many downloads failed and
were retried). Besides the expected family filter, Safe Browsing, update
check and component update hosts, it found three Chromium connections that
PRIVACY.md did not list:

- `clients2.google.com/time/1/current` (`network_time_component`): Chromium
  asks Google for the time so certificate dates are checked against the
  right clock. Security related; kept and now listed.
- `redirector.gvt1.com/edgedl/chrome/dict/` (`spellcheck_hunspell_dictionary`):
  the spelling dictionary for the browser's language, downloaded once. Kept
  and now listed.
- `accounts.google.com/ListAccounts` (`gaia_auth_list_accounts`): Chromium's
  Google account code asks which Google accounts are signed in on the web.
  With no Google cookies it learns nothing, but for a student signed in to
  Google websites it sends their Google cookies at browser start. Khoj has
  no browser sign-in, so this has no use in Khoj. It is listed in PRIVACY.md
  now and marked `review` in the expected list; removing it is a follow-up
  (below).

### Part B: learning tabs are discarded last (desktop)

`khoj::TabMemoryGuard` (`browser/khoj/khoj_tab_memory.{h,cc}`, started with
Khoj's other services) checks every tab of every normal window every 30
seconds with `khoj::Classify()` (address and title only). For a learning
tab it calls `performance_manager::PageLiveStateDecorator::SetIsAutoDiscardable(contents, false)`,
the switch behind the `chrome.tabs` `autoDiscardable` extension API, and
marks the tab with Khoj's own user data key. When the tab leaves learning
pages Khoj sets it back, and only if Khoj's mark is there, so a choice made
by an extension is never undone. No Chromium patch is needed.

In Chromium 159 (`chrome/browser/performance_manager/policies/discard_eligibility_policy.cc`):

- Memory Saver (proactive discarding) uses `IsDiscardAllowed()`, which
  skips pages that are not auto discardable. Learning tabs stay loaded.
- Under memory pressure, `CanDiscard()` returns `kProtected` for them, and
  `PageNodeSortProxy` sorts protected pages after all others, so every
  other background tab is discarded first. Urgent discarding can still take
  protected tabs when nothing else is left, so the computer never runs out
  of memory because of Khoj.

We chose this over a patch to `PageDiscardingHelper` or the sort order:
the hook is a public static API that already exists for extensions, and a
patch to the discard policy would be deep in code that changes often.

## Consequences

- Anyone can read, for each release, exactly which hosts a fresh Khoj
  contacts and why, and can run the same check on their own computer.
- A change that makes the browser contact a new host fails the Linux build
  until the expected list and PRIVACY.md explain it. This turns the privacy
  rule in AGENTS.md into a test.
- The audit covers a fresh install with default settings. Features a
  guardian or school turns on (dashboard, website requests, class sessions,
  exam key) add the connections PRIVACY.md lists for them; they are not
  part of this run. It sees only Chromium's network service, not other
  programs on the computer.
- Component update downloads come from Google servers that can vary; the
  expected list allows `gvt1.com` as a whole. A first CI run on a real
  network may show more hosts than the container run did (the proxy there
  stopped some downloads early). Each new one needs a row in the expected
  list and PRIVACY.md, or a fix.
- The Linux build stage takes about 5 minutes longer.
- Learning tabs use memory longer. On a computer with many learning tabs
  open, Memory Saver frees less; Chromium's pressure-based discarding still
  works. `khoj://discards` (Chromium's page) shows learning tabs as not
  auto discardable.
- Classification follows `Classify()` only: a student's own correction on
  `khoj://learning` ("not learning") does not change it. When a discarded
  tab is replaced by a new WebContents, Chromium copies the flag but not
  Khoj's mark; the next check marks it again if it is still learning.

## Follow-ups

- Stop `accounts.google.com/ListAccounts` (find what calls
  `IdentityManager::GetAccountsInCookieJar()` at start when sign-in is not
  possible), then remove the `review` rule and the PRIVACY.md row.
- Run the audit on Windows and macOS.
- Audit runs with a linked test dashboard, to check the dashboard
  connections against docs/dashboard-protocol.md as well.
