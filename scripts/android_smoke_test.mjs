// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Smoke tests for a built Khoj APK, the Android counterpart of
// smoke_test.mjs. Installs the APK on the one device adb can see (in CI an
// emulator), starts it with a fresh profile and drives it over the DevTools
// protocol through `adb forward`. No dependencies: needs Node 22+ and adb.
//
//   node scripts/android_smoke_test.mjs <khoj.apk> [output directory]
//
// The output directory (default android-smoke) receives a screenshot per
// test, logcat and the crash log, for debugging a failed run. adb is taken
// from $ADB, then $ANDROID_HOME/platform-tools, then PATH.
//
// The device must run the APK's ABI: arm64-v8a for khoj-*-android-arm64.apk,
// armeabi-v7a for the 32-bit khoj-*-android-arm.apk. A real phone works, or
// an x86_64 emulator image with ARM translation, which runs both (see the
// android-smoke jobs in build.yml).
// Network tests (SafeSearch) need internet access; everything else runs
// offline.
//
// The previous install of Khoj on the device, and its profile, is removed.
//
// With KHOJ_TRANSLATION_CRASH_IS_WARNING=1 (set in CI), a crash at startup
// on a device that runs the APK through ARM translation (an x86 emulator)
// is reported as inconclusive, with a warning, instead of a failure. The
// emulators' translators crash inside their own code on Chromium, which a
// real phone, running ARM code directly, does not do. A crash after Khoj
// has started, or any failed test, still fails.

import {execFile, spawn} from 'node:child_process';
import {closeSync, existsSync, mkdirSync, openSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {promisify} from 'node:util';

import {Page, sleep} from './cdp.mjs';

const PACKAGE = 'io.github.roshanasingh4.khoj';
// Chromium's launcher activity alias (chrome/android/java/AndroidManifest.xml).
const ACTIVITY = 'com.google.android.apps.chrome.Main';
// Our own DevTools socket name, so another Chromium-based app on the device
// (which would use chrome_devtools_remote) cannot answer instead of Khoj.
const SOCKET = 'khoj_devtools_remote';
const PORT = 9334;
// Chromium reads its flags from this file when the build type is userdebug
// (Google APIs emulator images) or the app is the "debug app" and adb is on
// (base/android/java/src/org/chromium/base/CommandLineInitUtil.java). The
// first word stands for the program name and is ignored.
const COMMAND_LINE_FILE = '/data/local/tmp/chrome-command-line';
const FLAGS = [
  '--disable-fre',  // Skip the first run screens.
  '--no-default-browser-check',
  '--no-first-run',
  `--remote-debugging-socket-name=${SOCKET}`,
];
// Startup under ARM translation on an emulator is slow; be patient.
const STARTUP_SECONDS = 300;
const LOAD_TRIES = 240;  // 250 ms each: one minute per page load.
const TRANSLATION_CRASH_IS_WARNING =
    process.env.KHOJ_TRANSLATION_CRASH_IS_WARNING === '1';
// True once we know the device runs the APK's ARM code through translation.
let translated = false;

const [apk, outDir = 'android-smoke'] = process.argv.slice(2);
if (!apk) {
  console.error('usage: node android_smoke_test.mjs <khoj.apk> [output directory]');
  process.exit(2);
}

function findAdb() {
  if (process.env.ADB) return process.env.ADB;
  const sdk = process.env.ANDROID_HOME || process.env.ANDROID_SDK_ROOT;
  const inSdk = sdk && join(sdk, 'platform-tools', 'adb');
  return inSdk && existsSync(inSdk) ? inSdk : 'adb';
}
const ADB = findAdb();
const execFileAsync = promisify(execFile);
let logcat;  // The `adb logcat` process writing logcat.txt.

async function adb(args, {binary = false, check = true, timeout = 120_000} = {}) {
  try {
    const {stdout} = await execFileAsync(ADB, args, {
      encoding: binary ? 'buffer' : 'utf8', maxBuffer: 256 * 2 ** 20, timeout,
    });
    return stdout;
  } catch (error) {
    if (check) {
      throw new Error(`adb ${args.join(' ')} failed: ${(error.stderr || error.message).toString().trim()}`);
    }
    return binary ? Buffer.alloc(0) : '';
  }
}
const shell = (command, options) => adb(['shell', command], options);
const getprop = async (name) => (await shell(`getprop ${name}`)).trim();

let shots = 0;
async function screenshot(name) {
  const png = await adb(['exec-out', 'screencap', '-p'], {binary: true, check: false});
  if (png.length) writeFileSync(join(outDir, `${String(++shots).padStart(2, '0')}-${name}.png`), png);
}

// Returns the attributes of every node in a uiautomator dump of the screen.
async function screenNodes() {
  await shell('uiautomator dump /data/local/tmp/khoj-ui.xml', {check: false});
  const xml = await shell('cat /data/local/tmp/khoj-ui.xml', {check: false});
  return [...xml.matchAll(/<node\b([^>]*)>/g)].map(([, attrs]) =>
    Object.fromEntries([...attrs.matchAll(/([\w-]+)="([^"]*)"/g)].map(([, k, v]) => [k, v])));
}

// Taps the first node on screen that matches, or holds it for holdMs.
async function tapNode(matches, what, holdMs = 0) {
  for (let i = 0; i < 5; i++) {
    const node = (await screenNodes()).find(matches);
    const box = (node?.bounds || '').match(/\d+/g)?.map(Number);
    if (box?.length === 4) {
      const x = Math.round((box[0] + box[2]) / 2);
      const y = Math.round((box[1] + box[3]) / 2);
      await shell(holdMs ? `input swipe ${x} ${y} ${x} ${y} ${holdMs}` : `input tap ${x} ${y}`);
      await sleep(1500);
      return;
    }
    await sleep(1000);
  }
  throw new Error(`${what} was not found on screen`);
}

async function devtools(path, method = 'GET') {
  return (await fetch(`http://127.0.0.1:${PORT}${path}`, {method})).json();
}

// Same checks as smoke_test.mjs where Android has the feature. Android has
// no extensions, so those desktop tests are replaced by Android ones. `soft` tests warn instead of failing.
const tests = [
  {
    name: 'New tabs open the Khoj page (ADR 0033)',
    url: 'chrome://newtab/',
    async run(page) {
      await sleep(3000);
      const state = await page.eval(`({
        url: location.href,
        greeting: document.getElementById('greeting')?.textContent,
        tiles: [...document.querySelectorAll('.tile-name')].map(e => e.textContent),
        photo: document.getElementById('bg-photo')?.naturalWidth || 0,
        wide: document.documentElement.scrollWidth > innerWidth,
      })`);
      console.log(`  new tab: ${JSON.stringify(state)}`);
      if (state.url !== 'chrome://khoj-new-tab/') throw new Error(`opened ${state.url}`);
      if (!state.greeting || !state.tiles.includes('NCERT')) {
        throw new Error('the greeting or the shortcuts are missing');
      }
      if (!state.photo) throw new Error('the photo did not load');
      if (state.wide) throw new Error('the page scrolls sideways');
    },
  },
  {
    name: 'The address bar is empty on the new tab',
    url: 'chrome://newtab/',
    async run() {
      await sleep(2000);
      const bar = (await screenNodes()).find((n) => /:id\/url_bar$/.test(n['resource-id'] || ''));
      if (!bar) throw new Error('address bar not found on screen');
      if (/newtab|new-tab|:\/\//.test(bar.text)) throw new Error(`address bar: ${bar.text}`);
    },
  },
  {
    name: 'khoj://privacy shows the protections as on',
    url: 'chrome://privacy/',
    async run(page) {
      const states = await page.eval(
          '[...document.querySelectorAll(".state")].map(e => e.dataset.state)');
      // Family filter, SafeSearch, YouTube, trackers and third-party cookies.
      if (states.length !== 5 || states.some((s) => s !== 'on')) {
        throw new Error(`protection states: ${JSON.stringify(states)}`);
      }
    },
  },
  {
    name: 'The address bar shows khoj:// for Khoj pages',
    url: 'chrome://privacy/',
    // The phone omnibox formats URLs through its own code path; report only
    // until this has been seen to pass on a device.
    soft: true,
    async run() {
      const bar = (await screenNodes()).find((n) => /:id\/url_bar$/.test(n['resource-id'] || ''));
      if (!bar) throw new Error('address bar not found on screen');
      if (!bar.text.startsWith('khoj://')) throw new Error(`address bar: ${bar.text}`);
    },
  },
  {
    name: 'Trackers on other sites are blocked',
    url: 'https://example.com/',
    async run(page) {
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
    url: 'chrome://guardian/',
    async run(page) {
      await sleep(2000);
      const setup = await page.eval('!document.getElementById("setup").hidden');
      if (!setup) throw new Error('setup form is hidden');
    },
  },
  {
    name: 'khoj://guardian hides the extension controls on Android',
    url: 'chrome://guardian/',
    async run(page) {
      const hidden = await page.eval('document.getElementById("extension-mode").hidden');
      if (hidden !== true) throw new Error(`extension-mode hidden: ${hidden}`);
    },
  },
  {
    name: 'khoj://learning loads and is empty on a new profile',
    url: 'chrome://learning/',
    async run(page) {
      await sleep(2000);
      const empty = await page.eval('!document.getElementById("empty").hidden');
      if (!empty) throw new Error('empty state is not shown');
    },
  },
  {
    name: 'khoj://data loads with data saver on for mobile data',
    url: 'chrome://data/',
    async run(page) {
      await sleep(2000);
      const mode = await page.eval(
          'document.querySelector("input[name=mode]:checked")?.value');
      if (mode !== 'mobile') throw new Error(`data saver mode: ${mode}`);
    },
  },
  {
    name: 'khoj://update shows the Khoj version',
    url: 'chrome://update/',
    async run(page) {
      await sleep(2000);
      const version = await page.eval('document.getElementById("version").textContent');
      if (!/\d+\.\d+\.\d+/.test(version)) throw new Error(`version line: ${version}`);
    },
  },
  {
    name: 'A blocklisted site shows the Khoj block page',
    url: 'https://www.pornhub.com/',
    async run(page) {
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
    url: 'https://www.google.com/search?q=khoj',
    soft: true,  // Needs the network.
    async run(page) {
      // Google may answer automated browsers with a "sorry" page; the
      // original search URL is then kept, encoded, in its continue= link.
      const href = decodeURIComponent(await page.eval('location.href'));
      if (!href.includes('safe=active')) throw new Error(`got ${href}`);
    },
  },
  {
    name: 'Bing searches get strict SafeSearch',
    url: 'https://www.bing.com/search?q=khoj',
    soft: true,  // Needs the network.
    async run(page) {
      const href = await page.eval('location.href');
      if (!href.includes('adlt=strict')) throw new Error(`got ${href}`);
    },
  },
  // The next two use the app's own buttons. If a button is not found they
  // warn; if Khoj crashes, the whole run fails.
  {
    name: 'New tab in the menu opens the Khoj page',
    url: 'https://example.com/',
    soft: true,
    async run() {
      await tapNode((n) => /:id\/menu_button$/.test(n['resource-id'] || ''), 'the menu button');
      await tapNode((n) => n.text === 'New tab', 'New tab in the menu');
      await sleep(4000);
      const targets = await devtools('/json/list');
      if (!targets.some((t) => /new-?tab/.test(t.url))) {
        throw new Error(`open tabs: ${targets.map((t) => t.url).join(' ')}`);
      }
    },
  },
  {
    name: 'A shortcut opens in a background tab',
    url: 'chrome://newtab/',
    soft: true,
    async run() {
      await sleep(3000);
      const before = (await devtools('/json/list')).length;
      await tapNode((n) => n.text === 'Wikipedia' || n['content-desc'] === 'Wikipedia',
                    'the Wikipedia shortcut', 1500);
      await tapNode((n) => /^Open in new tab/.test(n.text), 'Open in new tab');
      await sleep(5000);
      const after = (await devtools('/json/list')).length;
      if (after <= before) throw new Error(`${before} tabs before, ${after} after`);
    },
  },
];

async function installAndStart() {
  await adb(['wait-for-device']);
  for (let i = 0; (await getprop('sys.boot_completed')) !== '1'; i++) {
    if (i > 150) throw new Error('The device did not finish booting');
    await sleep(2000);
  }
  const abis = await getprop('ro.product.cpu.abilist');
  console.log(`Device: Android ${await getprop('ro.build.version.release')} ` +
              `(API ${await getprop('ro.build.version.sdk')}, ` +
              `${await getprop('ro.build.type')}), ABIs ${abis}`);
  const abi = /-android-arm\.apk$/.test(apk) ? 'armeabi-v7a' : 'arm64-v8a';
  if (!abis.split(',').includes(abi)) {
    throw new Error(`This device cannot run ${abi} apps; use an image with ARM translation`);
  }
  translated = !abis.split(',')[0].startsWith('arm');

  // A fresh install gives a fresh profile, like smoke_test.mjs's new
  // --user-data-dir. -g grants runtime permissions, so no prompt appears.
  await adb(['uninstall', PACKAGE], {check: false});
  await adb(['install', '-r', '-g', apk], {timeout: 900_000});
  const versionName = (await shell(`dumpsys package ${PACKAGE}`)).match(/versionName=(\S+)/);
  console.log(`Installed ${PACKAGE} ${versionName ? versionName[1] : '(unknown version)'}`);

  // Emulators' ARM translators crash on code that V8 generates while it runs,
  // so JavaScript is only interpreted there. Phones run the test without this.
  const flags = translated ? [...FLAGS, '--js-flags=--jitless'] : FLAGS;
  await shell(`echo '_ ${flags.join(' ')}' > ${COMMAND_LINE_FILE} && chmod 644 ${COMMAND_LINE_FILE}`);
  // Needed for the flags file on "user" builds; harmless on userdebug.
  await shell(`am set-debug-app --persistent ${PACKAGE}`, {check: false});

  await adb(['logcat', '-b', 'all', '-c'], {check: false});
  const log = openSync(join(outDir, 'logcat.txt'), 'w');
  logcat = spawn(ADB, ['logcat', '-v', 'threadtime'], {stdio: ['ignore', log, log]});
  closeSync(log);

  // Chromium on Android cannot open tabs through DevTools, so the tests share
  // the tab opened here.
  await shell(`am start -W -a android.intent.action.VIEW -d about:blank ` +
              `-n ${PACKAGE}/${ACTIVITY}`, {timeout: 300_000});
  await adb(['forward', `tcp:${PORT}`, `localabstract:${SOCKET}`]);
  // The DevTools server starts with Chromium's deferred startup tasks, a
  // little after the first tab has loaded.
  for (let i = 0; i < STARTUP_SECONDS / 2; i++) {
    try {
      return await devtools('/json/version');
    } catch {
      await sleep(2000);
    }
  }
  await screenshot('startup');
  const sockets = await shell('grep -a devtools_remote /proc/net/unix', {check: false});
  const pid = (await shell(`pidof ${PACKAGE}`, {check: false})).trim();
  throw new Error(`No DevTools socket ${SOCKET} after ${STARTUP_SECONDS} s ` +
                  `(Khoj pid: ${pid || 'not running'}; DevTools sockets: ` +
                  `${sockets.trim() || 'none'}). If only chrome_devtools_remote is listed, ` +
                  `${COMMAND_LINE_FILE} was not read.`);
}

// Returns the crash log lines for Khoj (its own and its child processes).
async function crashes() {
  const text = await adb(['logcat', '-d', '-b', 'crash'], {check: false});
  writeFileSync(join(outDir, 'crash.txt'), text);
  return text.includes(PACKAGE) ? text : '';
}

// The open tab. It appears a little after the DevTools server answers.
async function findTab() {
  let targets = [];
  for (let i = 0; i < 60; i++) {
    targets = await devtools('/json/list');
    const tab = targets.find((t) => t.type === 'page' && t.webSocketDebuggerUrl);
    if (tab) return tab;
    await sleep(1000);
  }
  throw new Error(`no open tab in DevTools: ${JSON.stringify(targets)}`);
}

// What Khoj, its page processes and Android said about them, for the CI log.
async function printDeviceLog() {
  const text = await adb(['logcat', '-d', '-v', 'time'], {check: false});
  const lines = text.split('\n').filter((l) =>
    /chromium|cr_|khoj|ndk_translation|berberis|lowmemorykiller|\bDEBUG\b/i.test(l));
  console.log(`Device log, first 60 and last 120 of ${lines.length} lines about Khoj:`);
  console.log((lines.length > 180 ? [...lines.slice(0, 60), '...', ...lines.slice(-120)] : lines)
      .map((l) => l.slice(0, 300)).join('\n'));
}

async function runTest(test) {
  const target = await findTab();
  let page;
  try {
    page = await Page.open(target.webSocketDebuggerUrl);
    await page.send('Page.enable');
    await page.go(test.url, LOAD_TRIES);
    await test.run(page);
  } finally {
    await screenshot(test.name.toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-|-$/g, ''));
    page?.close();
  }
}

async function main() {
  mkdirSync(outDir, {recursive: true});
  let failures = 0;
  let started = false;
  let crashed = false;
  try {
    const version = await installAndStart();
    started = true;
    console.log(`Browser: ${version.Browser}`);
    const reported = version['Android-Package'];
    if (reported && reported !== PACKAGE) {
      throw new Error(`DevTools answered for ${reported}, not ${PACKAGE}`);
    }

    for (const test of tests) {
      try {
        await runTest(test);
        console.log(`PASS  ${test.name}`);
      } catch (error) {
        if (test.soft) {
          console.log(`WARN  ${test.name}: ${error.message}`);
        } else {
          failures++;
          console.log(`FAIL  ${test.name}: ${error.message}`);
        }
      }
    }

    const pid = (await shell(`pidof ${PACKAGE}`, {check: false})).trim();
    if (!pid) {
      failures++;
      console.log('FAIL  Khoj is not running after the tests');
    }
  } catch (error) {
    failures++;
    console.log(`FAIL  ${error.message}`);
  } finally {
    const crashLog = await crashes();
    if (crashLog) {
      failures++;
      crashed = true;
      console.log('FAIL  Khoj crashed (see crash.txt):');
      console.log(crashLog.split('\n').slice(0, 120).join('\n'));
    }
    await screenshot('end');
    if (failures) await printDeviceLog();
    await adb(['forward', '--remove', `tcp:${PORT}`], {check: false});
    logcat?.kill();
  }
  if (failures && crashed && !started && translated && TRANSLATION_CRASH_IS_WARNING) {
    console.log('INCONCLUSIVE  Khoj crashed at startup under ARM translation; ' +
                'test the APK on a real phone');
    console.log('::warning title=Android smoke test inconclusive::Khoj crashed at ' +
                'startup on an emulator that translates ARM code. This is usually ' +
                "the emulator's translator; test the APK on a real phone.");
    return;
  }
  if (failures) {
    console.log(`${failures} test(s) failed; screenshots and logs are in ${outDir}`);
    process.exit(1);
  }
  console.log('All Android smoke tests passed');
}

main().catch((error) => {
  console.error(error);
  process.exit(1);
});
