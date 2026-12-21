// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Smoke tests for a built Khoj browser. Runs it headless with a fresh
// profile and drives it over the DevTools protocol (scripts/cdp.mjs). No
// dependencies: needs Node 22+ (built-in WebSocket and fetch).
//
//   node scripts/smoke_test.mjs <path to the browser executable>
//
// Network tests (SafeSearch) need internet access; everything else runs
// offline.

import {spawn} from 'node:child_process';
import {mkdtempSync, rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';

import {Page, sleep} from './cdp.mjs';

const PORT = 9333;
const browserPath = process.argv[2];
if (!browserPath) {
  console.error('usage: node smoke_test.mjs <browser executable>');
  process.exit(2);
}

// For a failed protections test: the policies the browser sees and the
// stored SafeSearch and YouTube values, to tell a policy from a setting.
async function safetyDiagnostics(page) {
  const lines = [];
  try {
    await page.go('chrome://policy/');
    await sleep(1000);
    const text = await page.eval('document.body.innerText');
    const relevant = text.split('\n').filter(
        (l) => /SafeSearch|YouTube|No policies/i.test(l));
    lines.push(`policy: ${JSON.stringify(relevant.slice(0, 10))}`);
    await page.go('chrome://prefs-internals/');
    await sleep(1000);
    const prefs = JSON.parse(await page.eval('document.body.innerText'));
    lines.push(`prefs: ${JSON.stringify({
      safeSearch: prefs?.settings?.force_google_safesearch,
      youtube: prefs?.settings?.force_youtube_restrict,
    })}`);
  } catch (e) {
    lines.push(`diagnostics failed: ${e.message}`);
  }
  return '\n      ' + lines.join('\n      ');
}

const tests = [
  {
    name: 'New tab opens the Khoj page',
    async run(page) {
      await page.go('chrome://newtab/');
      const href = await page.eval('location.href');
      const search = await page.eval('!!document.getElementById("query")');
      if (!href.startsWith('chrome://khoj-new-tab/') || !search) {
        throw new Error(`got ${href}, search box: ${search}`);
      }
    },
  },
  {
    name: 'khoj://privacy shows the protections as on',
    async run(page) {
      await page.go('chrome://privacy/');
      const states = await page.eval(
          '[...document.querySelectorAll(".state")].map(e => e.dataset.state)');
      // Family filter, SafeSearch, YouTube, trackers and third-party cookies.
      if (states.length !== 5 || states.some((s) => s !== 'on')) {
        throw new Error(`protection states: ${JSON.stringify(states)}` +
                        await safetyDiagnostics(page));
      }
    },
  },
  {
    name: 'Trackers on other sites are blocked',
    async run(page) {
      await page.go('https://example.com/');
      await sleep(1000);
      // The first request goes to an ad network, the second to a plain site.
      const [tracker, plain] = await page.eval(`(async () => {
        const loads = (url) => fetch(url, {mode: 'no-cors', cache: 'no-store'})
            .then(() => true, () => false);
        return [await loads('https://www.googletagmanager.com/gtag/js'),
                await loads('https://www.wikipedia.org/')];
      })()`);
      if (!plain) throw new Error('a plain cross-site request failed too');
      if (tracker) throw new Error('the tracker request was not blocked');
    },
  },
  {
    name: 'khoj://guardian offers to set a PIN',
    async run(page) {
      await page.go('chrome://guardian/');
      await sleep(1000);
      const setup = await page.eval('!document.getElementById("setup").hidden');
      if (!setup) throw new Error('setup form is hidden');
    },
  },
  {
    name: 'khoj://guardian offers the three extension modes',
    async run(page) {
      await page.go('chrome://guardian/');
      const modes = await page.eval(
          '[...document.querySelectorAll("input[name=extension-mode]")].map(e => e.value)');
      if (JSON.stringify(modes) !== '["all","approved","none"]') {
        throw new Error(`extension modes: ${JSON.stringify(modes)}`);
      }
    },
  },
  {
    name: 'khoj://learning loads and is empty on a new profile',
    async run(page) {
      await page.go('chrome://learning/');
      await sleep(1000);
      const empty = await page.eval('!document.getElementById("empty").hidden');
      if (!empty) throw new Error('empty state is not shown');
    },
  },
  {
    name: 'khoj://data loads with data saver off on a computer',
    async run(page) {
      await page.go('chrome://data/');
      await sleep(1000);
      const mode = await page.eval(
          'document.querySelector("input[name=mode]:checked")?.value');
      if (mode !== 'off') throw new Error(`data saver mode: ${mode}`);
      const status = await page.eval('document.getElementById("status-title").textContent');
      if (!status) throw new Error('status line is empty');
    },
  },
  {
    name: 'Data saver "Always" makes websites see Save-Data',
    async run(page) {
      await page.go('chrome://data/');
      await sleep(1000);
      await page.eval('document.getElementById("mode-always").click()');
      await sleep(1000);
      await page.go('https://example.com/');
      await sleep(1000);
      const saveData = await page.eval('navigator.connection.saveData');
      await page.go('chrome://data/');
      await sleep(1000);
      await page.eval('document.getElementById("mode-off").click()');
      await sleep(1000);
      if (saveData !== true) throw new Error(`navigator.connection.saveData: ${saveData}`);
    },
  },
  {
    name: 'khoj://update shows the Khoj version',
    async run(page) {
      await page.go('chrome://update/');
      await sleep(1000);
      const version = await page.eval('document.getElementById("version").textContent');
      if (!/\d+\.\d+\.\d+/.test(version)) throw new Error(`version line: ${version}`);
    },
  },
  {
    name: 'khoj://report builds a report with the versions',
    async run(page) {
      await page.go('chrome://report/');
      await sleep(1000);
      const report = await page.eval('document.getElementById("preview").textContent');
      if (!/Khoj version: \d+\.\d+\.\d+/.test(report)) {
        throw new Error(`report: ${report.slice(0, 300)}`);
      }
    },
  },
  {
    name: 'A blocklisted site shows the Khoj block page',
    async run(page) {
      await page.go('https://www.pornhub.com/');
      // Khoj cancels the navigation and then opens khoj://blocked, so the
      // page can take a moment to appear.
      let text = '';
      for (let i = 0; i < 20; i++) {
        text = await page.eval('document.body ? document.body.innerText : ""')
              .catch(() => '');  // The page may be navigating.
        if (text.includes('meant for adults only')) {
          break;
        }
        await sleep(500);
      }
      if (!text.includes('This site is blocked') ||
          !text.includes('meant for adults only')) {
        throw new Error(`page text: ${text.slice(0, 200)}`);
      }
    },
  },
  {
    name: 'Google searches get SafeSearch',
    network: true,
    async run(page) {
      await page.go('https://www.google.com/search?q=khoj');
      // Google may answer automated browsers with a "sorry" page; the
      // original search URL is then kept, encoded, in its continue= link.
      const href = decodeURIComponent(await page.eval('location.href'));
      if (!href.includes('safe=active')) throw new Error(`got ${href}`);
    },
  },
  {
    name: 'Bing searches get strict SafeSearch',
    network: true,
    async run(page) {
      await page.go('https://www.bing.com/search?q=khoj');
      const href = await page.eval('location.href');
      if (!href.includes('adlt=strict')) throw new Error(`got ${href}`);
    },
  },
];

async function main() {
  const profile = mkdtempSync(join(tmpdir(), 'khoj-smoke-'));
  const browser = spawn(browserPath, [
    '--headless=new', `--remote-debugging-port=${PORT}`,
    `--user-data-dir=${profile}`, '--no-first-run',
    '--no-default-browser-check', '--lang=en-US', 'about:blank',
  ], {stdio: 'ignore'});

  let failures = 0;
  try {
    let version;
    for (let i = 0; i < 120 && !version; i++) {
      try {
        version = await (await fetch(`http://127.0.0.1:${PORT}/json/version`)).json();
      } catch {
        await sleep(500);
      }
    }
    if (!version) throw new Error('The browser did not start');
    console.log(`Browser: ${version.Browser}`);

    for (const test of tests) {
      const target = await (await fetch(
          `http://127.0.0.1:${PORT}/json/new?about:blank`, {method: 'PUT'})).json();
      const page = await Page.open(target.webSocketDebuggerUrl);
      try {
        await page.send('Page.enable');
        await test.run(page);
        console.log(`PASS  ${test.name}`);
      } catch (error) {
        // Network tests can fail for reasons outside Khoj; report but don't fail.
        if (test.network) {
          console.log(`WARN  ${test.name}: ${error.message}`);
        } else {
          failures++;
          console.log(`FAIL  ${test.name}: ${error.message}`);
        }
      } finally {
        page.close();
        await fetch(`http://127.0.0.1:${PORT}/json/close/${target.id}`).catch(() => {});
      }
    }
  } finally {
    browser.kill();
    await sleep(1000);
    rmSync(profile, {recursive: true, force: true, maxRetries: 5});
  }
  if (failures) {
    console.log(`${failures} test(s) failed`);
    process.exit(1);
  }
  console.log('All smoke tests passed');
}

main().catch((error) => {
  console.error(error);
  process.exit(1);
});
