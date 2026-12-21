// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Accessibility audit of Khoj's web pages, run against the dev preview
// server (webui/dev/server.mjs). See docs/accessibility.md.
//
//   node webui/dev/server.mjs &
//   AXE_PATH=/path/to/axe.min.js node scripts/a11y_check.mjs
//
// Options:
//   --axe <file>       axe.min.js from axe-core (or set AXE_PATH)
//   --base <url>       dev server address (default http://localhost:8411)
//   --pages a,b        only these pages (default: every webui/<page>/<page>.html)
//   --quick            English, light theme, desktop width only
//   --no-axe           skip axe; run the keyboard and layout checks only
//   --shots <dir>      save a screenshot of every state checked
//   --json <file>      write every finding as JSON
//   --photo-log        print the lowest text contrast over each new tab photo
//
// The repository adds no dependencies for this. It needs Playwright with its
// Chromium (resolved like any Node module, NODE_PATH included) and a copy of
// axe-core, for example: npm install --prefix /tmp/axe axe-core, then
// AXE_PATH=/tmp/axe/node_modules/axe-core/axe.min.js.
//
// Pages are found by listing webui/. A page with no entry in STATES below is
// checked in its default state, so new pages are covered at once; add their
// states (mock options and the clicks that reach them) to STATES.

import {existsSync, mkdirSync, readdirSync, readFileSync, writeFileSync} from 'node:fs';
import {createRequire} from 'node:module';
import {dirname, join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const require = createRequire(import.meta.url);

// ---------------------------------------------------------------- options
const args = process.argv.slice(2);
function option(name) {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : undefined;
}
const flag = name => args.includes(name);
const AXE = option('--axe') || process.env.AXE_PATH;
const BASE = (option('--base') || 'http://localhost:8411').replace(/\/$/, '');
const QUICK = flag('--quick');
const NO_AXE = flag('--no-axe');
const SHOTS = option('--shots');
const JSON_OUT = option('--json');
const PHOTO_LOG = flag('--photo-log');
if (!NO_AXE && (!AXE || !existsSync(AXE))) {
  console.error('Needs axe-core: pass --axe <axe.min.js> or set AXE_PATH ' +
                '(npm install --prefix /tmp/axe axe-core). Use --no-axe to skip it.');
  process.exit(2);
}
let playwright;
try {
  playwright = require('playwright');
} catch {
  console.error('Needs Playwright (npm install -g playwright && npx playwright install chromium).');
  process.exit(2);
}

// ---------------------------------------------------------------- states
const GUARDIAN_KEY = 'khoj.dev.guardian';
const DASHBOARD_KEY = 'khoj.dev.dashboard';
const SETTINGS = {familyFilter: true, allowIncognito: false, extensionMode: 'all',
                  approvedExtensions: []};
const withPin = (settings = SETTINGS) =>
    ({[GUARDIAN_KEY]: {pin: '1234', settings, failures: 0}});
async function unlock(page) {
  await page.fill('#unlock-pin', '1234');
  await page.press('#unlock-pin', 'Enter');
  await page.waitForSelector('#controls:not([hidden])');
}

// Each state: name, query (mock options), session (sessionStorage before
// load), setup and act (clicks that reach it; with announce, act is the
// final step) and announce (an element whose new text must be inside a live
// region that was on the page before act, so screen readers hear it).
const DASHBOARD = {serverName: 'Sunrise Public School', serverUrl: 'https://dash.example',
                   deviceName: 'Laptop', lastReport: ''};

const STATES = {
  newtab: [
    {name: 'default'},
    {name: 'update notice', query: 'update=0.2.0'},
    {name: 'school managed', query: 'org=1'},
    {name: 'time limit', query: 'limit=guardian'},
    {name: 'time up', query: 'limit=school&up=1'},
    {name: 'shared device', query: 'students=2&active=0'},
    {name: 'class session', query: 'class=session&update=0.2.0'},
    {name: 'school time', query: 'class=school'},
    {name: 'data saver on', query: 'mode=always'},
    {name: 'data budget notice', query: 'budget=daily&dataUsed=1300'},
    {name: 'no photos (Android)', query: 'platform=android'},
    {name: 'NCERT books open', act: p => p.click('#ncert-toggle')},
    {name: 'customise open', act: p => p.click('#customise-button')},
    {name: 'photo details open', act: p => p.click('#credit-button')},
    {name: 'plain colour', act: async p => {
      await p.click('#customise-button');
      await p.check('.swatch input >> nth=1');
    }},
    {name: 'editing shortcuts', act: p => p.click('#edit-toggle')},
    {name: 'shortcut removed', act: async p => {
      await p.click('#edit-toggle');
      await p.click('.tile-remove');
    }},
  ],
  welcome: [
    {name: 'language'},
    {name: 'guardian step', query: 'step=guardian'},
  ],
  blocked: [
    {name: 'guardian list'},
    ...['adult', 'filter', 'allowed', 'unknown'].map(reason =>
        ({name: `reason ${reason}`, query: `reason=${reason}`})),
    ...['pending', 'unsent', 'approved', 'denied', 'expired'].map(request =>
        ({name: `request ${request}`, query: `request=${request}`})),
    {name: 'no PIN, no dashboard', query: 'nopin=1&dash=none'},
    {name: 'old dashboard', query: 'dash=old'},
    {name: 'no back', query: 'noback=1'},
    {name: 'time up, nobody picked', query: 'reason=timelimit&nobody=1'},
    ...['session', 'learning', 'school', 'none'].map(c =>
        ({name: `class ${c}`, query: `reason=class&class=${c}`})),
    {name: 'ask panel', act: p => p.click('#ask')},
    {name: 'ask panel, no PIN', query: 'nopin=1', act: p => p.click('#ask')},
    {name: 'wrong PIN', announce: '#pin-error', setup: p => p.click('#ask'), act: async p => {
      await p.fill('#pin', '9999'); await p.press('#pin', 'Enter');
      await p.waitForSelector('#pin-error:not([hidden])');
    }},
    {name: 'send failed', announce: '#send-error', setup: p => p.click('#ask'), act: async p => {
      await p.fill('#note', 'offline'); await p.click('#send');
      await p.waitForSelector('#send-error:not([hidden])');
    }},
    {name: 'request sent', announce: '#status-title', setup: p => p.click('#ask'), act: async p => {
      await p.fill('#note', 'For homework'); await p.click('#send');
      await p.waitForSelector('#status:not([hidden])');
    }},
    {name: 'checked again', query: 'request=pending', announce: '#check-result', act: async p => {
      await p.click('#check-again'); await p.waitForTimeout(300);
    }},
  ],
  privacy: [
    {name: 'default'},
    {name: 'protection off', query: 'off=youtube'},
    {name: 'trackers off', query: 'trackers=off&cookies=off'},
    {name: 'school managed', query: 'org=1'},
    {name: 'guardian and dashboard', session: {...withPin(), [DASHBOARD_KEY]: DASHBOARD}},
  ],
  guardian: [
    {name: 'set up PIN'},
    {name: 'set up error', announce: '#setup-error', act: async p => {
      await p.fill('#setup-pin', '12'); await p.press('#setup-pin', 'Enter');
    }},
    {name: 'school managed', query: 'org=1'},
    {name: 'locked', session: withPin()},
    {name: 'wrong PIN', session: withPin(), announce: '#unlock-error', act: async p => {
      await p.fill('#unlock-pin', '9999'); await p.press('#unlock-pin', 'Enter');
      await p.waitForSelector('#unlock-error:not([hidden])');
    }},
    {name: 'unlocked', session: withPin(), act: unlock},
    {name: 'unlocked, shared device', query: 'students=3&active=0', session: withPin(), act: unlock},
    {name: 'saved', session: withPin(), announce: '#saved', setup: unlock, act: async p => {
      await p.click('#allow-incognito');
      await p.waitForSelector('#saved:not([hidden])');
    }},
    {name: 'approved extensions', session: withPin({...SETTINGS, extensionMode: 'approved',
      approvedExtensions: ['abcdefghijklmnopabcdefghijklmnop']}), act: unlock},
    {name: 'extension id error', session: withPin({...SETTINGS, extensionMode: 'approved'}),
     announce: '#approve-error', setup: unlock, act: async p => {
      await p.fill('#approve-input', 'nope'); await p.press('#approve-input', 'Enter');
    }},
    {name: 'change PIN form', session: withPin(), act: async p => {
      await unlock(p); await p.click('#change-pin');
    }},
    {name: 'tracker site allowed', session: withPin(), announce: '#trackers-status', setup: unlock,
     act: async p => {
      await p.fill('#trackers-input', 'pay.example.in'); await p.press('#trackers-input', 'Enter');
    }},
    {name: 'tracker site error', session: withPin(), announce: '#trackers-error', setup: unlock,
     act: async p => {
      await p.fill('#trackers-input', 'nope'); await p.press('#trackers-input', 'Enter');
    }},
    {name: 'trackers by school', query: 'trackers=school', session: withPin(), act: unlock},
    {name: 'site blocked', session: withPin(), announce: '#sites-status', setup: unlock, act: async p => {
      await p.fill('#block-input', 'example.org'); await p.press('#block-input', 'Enter');
      await p.waitForTimeout(300);
    }},
    {name: 'site error', session: withPin(), announce: '#block-error', setup: unlock, act: async p => {
      await p.fill('#block-input', 'not a site'); await p.press('#block-input', 'Enter');
      await p.waitForSelector('#block-error:not([hidden])');
    }},
    {name: 'request allowed', session: withPin(), announce: '#sites-status', setup: unlock, act: async p => {
      await p.click('#requests-list button'); await p.waitForTimeout(300);
    }},
    {name: 'dashboard error', session: withPin(), announce: '#dashboard-error', setup: unlock, act: async p => {
      await p.fill('#dashboard-server-input', 'https://dash.example');
      await p.fill('#dashboard-code-input', 'BADC-ODE1');
      await p.click('#dashboard-link');
      await p.waitForSelector('#dashboard-error:not([hidden])');
    }},
    {name: 'dashboard linked', session: {...withPin(), [DASHBOARD_KEY]: DASHBOARD}, act: unlock},
    {name: 'dashboard with classes', query: 'class=none',
     session: {...withPin(), [DASHBOARD_KEY]: DASHBOARD}, act: unlock},
  ],
  data: [
    {name: 'default'},
    {name: 'on mobile data (Android)', query: 'platform=android'},
    {name: 'daily budget at 86%', query: 'budget=daily&dataUsed=1300'},
    {name: 'daily budget used up', query: 'budget=daily&dataUsed=1700&mode=always'},
    {name: 'monthly budget', query: 'budget=monthly'},
    {name: 'fewer images', query: 'fewer=1'},
    {name: 'exam running', query: 'fewer=1&examRunning=1'},
    {name: 'on Wi-Fi, metered unknown', query: 'wifi=1&unmetered=1&mode=mobile'},
    {name: 'empty', query: 'empty=1'},
    {name: 'mode changed', announce: '#toast', act: async p => {
      await p.click('#mode-always');
      await p.waitForSelector('#toast:not([hidden])');
    }},
    {name: 'budget error', act: async p => {
      await p.click('input[name="budget"][value="daily"]');
      await p.fill('#budget-amount', '0');
      await p.click('#budget-save');
      await p.waitForSelector('#budget-error:not([hidden])');
    }},
    {name: 'budget saved', announce: '#toast', act: async p => {
      await p.click('input[name="budget"][value="monthly"]');
      await p.fill('#budget-amount', '2');
      await p.click('#budget-save');
      await p.waitForSelector('#toast:not([hidden])');
    }},
    {name: 'site shows images', query: 'fewer=1', announce: '#toast', act: async p => {
      await p.click('#sites tr:first-child .show-images');
      await p.waitForSelector('#toast:not([hidden])');
    }},
    {name: 'site name error', query: 'fewer=1', act: async p => {
      await p.fill('#image-site-input', 'not a site');
      await p.click('#image-site-form button[type="submit"]');
      await p.waitForSelector('#image-site-error:not([hidden])');
    }},
    {name: 'meter cleared', announce: '#toast', act: async p => {
      p.once('dialog', d => d.accept());
      await p.click('#clear');
      await p.waitForSelector('#toast:not([hidden])');
    }},
  ],
  learning: [
    {name: 'default'},
    {name: '30 days', act: async p => {
      await p.click('[data-days="30"]'); await p.waitForTimeout(300);
    }},
    {name: 'empty', query: 'empty=1'},
    {name: 'shared with school', query: 'linked=1'},
    {name: 'class session', query: 'class=session'},
    {name: 'school time', query: 'class=school'},
    {name: 'shared device', query: 'students=2&active=1'},
    {name: 'shared device, nobody picked', query: 'students=2'},
    {name: 'check your eyes', query: 'eyecheck=1'},
    {name: 'eye care kept on', query: 'eyelock=1'},
    {name: 'eye care saved', announce: '#eye-saved', act: async p => {
      await p.selectOption('#eye-break', '30');
      await p.waitForSelector('#eye-saved:not([hidden])');
    }},
    {name: 'subject changed', announce: '#saved', act: async p => {
      await p.selectOption('#sites tr:first-child select', 'not_learning');
      await p.waitForSelector('#saved:not([hidden])');
    }},
    {name: 'history cleared', announce: '#cleared', act: async p => {
      p.once('dialog', d => d.accept());
      await p.click('#clear');
      await p.waitForSelector('#cleared:not([hidden])');
    }},
  ],
  report: [
    {name: 'default'},
    {name: 'guardian', query: 'guardian=1'},
    {name: 'copied', announce: '#status', setup: p => p.fill('#summary', 'Pages load slowly'),
     act: async p => {
      await p.click('#copy'); await p.waitForTimeout(300);
    }},
  ],
  exam: [
    {name: 'default'},
    {name: 'running', query: 'exam=running&pin=1&blocked=www.example.com'},
    {name: 'ending', query: 'exam=ending'},
    {name: 'finished', query: 'exam=done'},
    {name: 'wrong quit code', query: 'exam=running', announce: '#code-error', act: async p => {
      await p.fill('#quit-code', '9999'); await p.press('#quit-code', 'Enter');
      await p.waitForSelector('#code-error:not([hidden])');
    }},
    {name: 'make errors', announce: '#make-name-error', act: async p => {
      await p.click('#make-submit'); await p.waitForSelector('#make-name-error:not([hidden])');
    }},
  ],
  students: [
    {name: 'picker', session: withPin()},
    {name: 'no students', query: 'students=0'},
    {name: 'student PIN', session: withPin(), act: p => p.click('#people li:first-child button')},
    {name: 'wrong student PIN', session: withPin(), announce: '#pin-error',
     setup: p => p.click('#people li:first-child button'), act: async p => {
      await p.fill('#pin-input', '9999'); await p.press('#pin-input', 'Enter');
      await p.waitForSelector('#pin-error:not([hidden])');
    }},
    {name: 'picked', session: withPin(), act: async p => {
      await p.click('#people li:nth-child(2) button'); await p.waitForSelector('#ready:not([hidden])');
    }},
    {name: 'manage, no PIN', query: 'manage'},
    {name: 'manage, locked', query: 'manage', session: withPin()},
    {name: 'manage', query: 'manage&unlocked=1', session: withPin()},
    {name: 'edit student', query: 'manage&unlocked=1', session: withPin(), act: async p => {
      await p.click('#student-list li:first-child button.secondary'); await p.waitForTimeout(300);
    }},
    {name: 'add student error', query: 'manage&unlocked=1', session: withPin(), announce: '#edit-error',
     setup: p => p.click('#add-student'), act: async p => {
      await p.click('#edit-save'); await p.waitForSelector('#edit-error:not([hidden])');
    }},
  ],
  reading: [
    {name: 'all settings on', query: 'spacing=most&size=larger&tint=cream&contrast=1&ruler=1&focus=1'},
    {name: 'shared device', query: 'students=2&active=0&spacing=more'},
    {name: 'nobody picked', query: 'students=2'},
    {name: 'guardian', query: 'students=3&active=guardian'},
    {name: 'saved', query: 'tint=blue', announce: '#saved', act: async p => {
      await p.click('input[name="spacing"][value="most"]'); await p.waitForSelector('#saved:not([hidden])');
    }},
  ],
  update: [
    ...['available', 'upToDate', 'notConfigured', 'checkFailed', 'downloadFailed', 'downloaded',
        'installing', 'restartRequired', 'installFailed'].map(state =>
        ({name: state, query: `state=${state}`})),
    {name: 'guardian auto install, manual update', query: 'state=available&auto=guardian&eligibility=sameChromium'},
    {name: 'checking', query: 'state=upToDate', announce: '#status-title', act: async p => {
      await p.click('#check'); await p.waitForTimeout(150);
    }},
    {name: 'downloading', query: 'state=available', announce: '#status-title', act: async p => {
      await p.click('#download'); await p.waitForTimeout(1000);
    }},
  ],
};

// Every page is also checked as Android shows it.
for (const list of Object.values(STATES)) {
  list.push({...list[0], name: `${list[0].name}, Android`,
             query: [list[0].query, 'platform=android'].filter(Boolean).join('&')});
}

function pages() {
  const wanted = option('--pages')?.split(',');
  return readdirSync(join(ROOT, 'webui'), {withFileTypes: true})
      .filter(d => d.isDirectory() && existsSync(join(ROOT, 'webui', d.name, `${d.name}.html`)))
      .map(d => d.name)
      .filter(name => !wanted || wanted.includes(name));
}

// ---------------------------------------------------------------- browser helpers
const findings = [];
function report(page, state, where, check, message, targets = []) {
  findings.push({page, state, where, check, message, targets});
}

async function open(browser, page, state, {lang = 'en', scheme = 'light', width = 1280,
                                         height = 900, scale = 1, motion = 'no-preference'} = {}) {
  const context = await browser.newContext({
    viewport: {width, height}, deviceScaleFactor: scale, colorScheme: scheme,
    reducedMotion: motion, locale: lang === 'hi' ? 'hi-IN' : 'en-IN'});
  if (state.session) {
    await context.addInitScript(session => {
      for (const [key, value] of Object.entries(session)) {
        if (!sessionStorage.getItem(key)) sessionStorage.setItem(key, JSON.stringify(value));
      }
    }, state.session);
  }
  const tab = await context.newPage();
  const errors = [];
  tab.on('pageerror', e => errors.push(String(e)));
  const query = [`lang=${lang}`, state.query].filter(Boolean).join('&');
  await tab.goto(`${BASE}/${page}/?${query}`);
  await tab.waitForLoadState('networkidle');
  await tab.waitForTimeout(250);  // Mock round trips take 120 ms.
  if (state.setup) await state.setup(tab);
  if (state.act) await state.act(tab);
  await tab.waitForTimeout(400);
  // After a click or key press focus should stay on something, not fall
  // back to the page because the control was hidden or redrawn.
  const lostFocus = !!(state.setup || state.act) &&
      await tab.evaluate(() => document.activeElement === document.body);
  return {context, tab, errors, lostFocus};
}

const label = (state, o) =>
    `${state.name} | ${o.lang || 'en'} ${o.scheme || 'light'} ${o.width || 1280}px`;

// ---------------------------------------------------------------- axe
// axe cannot measure text contrast over a background image. The pages'
// soft tint on <body> is removed for the run, and so is the new tab photo,
// whose contrast checkPhotoContrast() measures from the pixels instead.
// The reading ruler's shades on khoj://reading dim the sample text on
// purpose, so that text is checked without them.
// Anything axe still cannot decide is listed as "axe-review".
async function runAxe(tab) {
  const grid = await tab.addStyleTag({content: 'body { background-image: none !important; } ' +
                                               '.bg-photo, .hero::before, .preview-ruler { visibility: hidden !important; }'});
  await tab.addScriptTag({path: AXE});
  const result = await tab.evaluate(photoText => window.axe.run(document, {
    runOnly: {type: 'tag', values: ['wcag2a', 'wcag2aa', 'wcag21a', 'wcag21aa', 'best-practice']},
    resultTypes: ['violations', 'incomplete'],
  }).then(r => {
    const brief = (v, review) => ({
      id: v.id, impact: v.impact, help: v.help, review,
      nodes: v.nodes.map(n => ({target: n.target.join(' '),
        summary: (n.failureSummary || n.any?.[0]?.message || '').split('\n')
                     .filter(line => line && !/^Fix (any|all)/.test(line))[0]?.trim() || ''})),
    });
    return [...r.violations.map(v => brief(v, false)),
            // Text inside decorative, aria-hidden drawings is not read.
            ...r.incomplete.filter(v => v.id === 'color-contrast').map(v => ({
              ...v, nodes: v.nodes.filter(n => {
                const el = document.querySelector(n.target.join(' '));
                // Text straight on the new tab photo is measured against
                // every photo by checkPhotoContrast instead.
                return el && !el.closest('[aria-hidden="true"]') &&
                    !(document.querySelector('.bg-photo') && el.matches(photoText)) &&
                    !popoverResolves(el);
              }),
            })).filter(v => v.nodes.length).map(v => brief(v, true))];

    // An open popover sits over the page, so axe cannot work out the
    // background of text in it or under it. Text covered by the popover is
    // not seen (it is checked with the popover closed). Text in the popover
    // is checked here against the popover's own background, laid over both
    // white and black, so it passes whatever is behind the glass.
    function popoverResolves(el) {
      const open = [...document.querySelectorAll('.popover:not([hidden])')];
      if (!open.length) return false;
      const panel = open.find(p => p.contains(el));
      if (!panel) {
        const r = el.getBoundingClientRect();
        const x = r.left + r.width / 2, y = r.top + r.height / 2;
        return document.elementsFromPoint(x, y).some(e => open.some(p => p.contains(e)));
      }
      const rgba = c => (c.match(/[\d.]+/g) || []).map(Number);
      let [br, bg, bb, ba = 1] = rgba(getComputedStyle(panel).backgroundColor);
      const [fr, fg, fb] = rgba(getComputedStyle(el).color);
      const lum = (r, g, b) => [r, g, b].map(c => {
        c /= 255;
        return c <= 0.03928 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4;
      }).reduce((a, c, i) => a + c * [0.2126, 0.7152, 0.0722][i], 0);
      const ratio = (a, b) => (Math.max(a, b) + 0.05) / (Math.min(a, b) + 0.05);
      const text = lum(fr, fg, fb);
      const size = parseFloat(getComputedStyle(el).fontSize);
      const bold = Number(getComputedStyle(el).fontWeight) >= 700;
      const need = size >= 24 || (bold && size >= 18.66) ? 3 : 4.5;
      return [0, 255].every(under => ratio(text, lum(
          br * ba + under * (1 - ba), bg * ba + under * (1 - ba),
          bb * ba + under * (1 - ba))) >= need);
    }
  }), PHOTO_TEXT);
  await grid.evaluate(el => el.remove());
  return result;
}

// ---------------------------------------------------------------- in-page checks
// Shared page-side helpers, injected as a string so they run in the page.
const PAGE_HELPERS = `
window.__a11y = {
  // In the accessibility tree: not display:none, visibility:hidden or
  // inside [hidden]. An empty live region has no size but still counts.
  rendered(el) {
    if (!el.isConnected || el.closest('[hidden],[inert],[aria-hidden=true]')) return false;
    for (let e = el; e; e = e.parentElement) {
      if (getComputedStyle(e).display === 'none') return false;
    }
    return getComputedStyle(el).visibility !== 'hidden';
  },
  visible(el) {
    if (!el.isConnected) return false;
    const s = getComputedStyle(el);
    if (s.visibility === 'hidden' || s.display === 'none') return false;
    const r = el.getBoundingClientRect();
    // An open modal dialog makes the rest of the page inert.
    const modal = document.querySelector('dialog:modal');
    if (modal && !modal.contains(el)) return false;
    return r.width > 0 && r.height > 0 && !el.closest('[hidden],[inert]');
  },
  describe(el) {
    if (!el || el === document.body) return 'body';
    let s = el.tagName.toLowerCase();
    if (el.id) s += '#' + el.id;
    else if (el.className && typeof el.className === 'string') s += '.' + el.className.split(' ')[0];
    const t = (el.getAttribute('aria-label') || el.textContent || el.value || '').trim().slice(0, 30);
    return t ? s + ' "' + t + '"' : s;
  },
  focusables() {
    const sel = 'a[href],button,input:not([type=hidden]),select,textarea,summary,[tabindex],[contenteditable=""],[contenteditable=true]';
    const seen = new Set();
    return [...document.querySelectorAll(sel)].filter(el => {
      if (el.disabled || el.tabIndex < 0 || !this.visible(el)) return false;
      // A radio group is one Tab stop: its checked radio, else its first.
      if (el.type === 'radio' && el.name) {
        if (seen.has(el.name)) return false;
        const group = [...document.getElementsByName(el.name)];
        const checked = group.find(r => r.checked);
        if (checked && checked !== el) return false;
        seen.add(el.name);
      }
      return true;
    });
  },
};`;

async function helpers(tab) {
  await tab.evaluate(PAGE_HELPERS);
}

// Contrast between pixels of two screenshots of the same box, decoded with a
// canvas in a scratch page.
async function focusDelta(scratch, before, after) {
  return scratch.evaluate(async ([a, b]) => {
    const load = async src => {
      const img = await createImageBitmap(await (await fetch('data:image/png;base64,' + src)).blob());
      const c = new OffscreenCanvas(img.width, img.height);
      const x = c.getContext('2d');
      x.drawImage(img, 0, 0);
      return x.getImageData(0, 0, img.width, img.height).data;
    };
    const [p, q] = [await load(a), await load(b)];
    const lum = (d, i) => {
      const f = v => { v /= 255; return v <= 0.03928 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4; };
      return 0.2126 * f(d[i]) + 0.7152 * f(d[i + 1]) + 0.0722 * f(d[i + 2]);
    };
    let changed = 0, strong = 0, best = 1;
    for (let i = 0; i < Math.min(p.length, q.length); i += 4) {
      if (p[i] === q[i] && p[i + 1] === q[i + 1] && p[i + 2] === q[i + 2]) continue;
      changed++;
      const [l1, l2] = [lum(p, i), lum(q, i)];
      const ratio = (Math.max(l1, l2) + 0.05) / (Math.min(l1, l2) + 0.05);
      best = Math.max(best, ratio);
      if (ratio >= 3) strong++;
    }
    return {changed, strong, best: Math.round(best * 100) / 100};
  }, [before.toString('base64'), after.toString('base64')]);
}

// Native date and time fields take one Tab stop per part (day, month, year,
// hours, minutes, AM/PM), so focus stays on them for a few presses.
const FIELD_PARTS = 'input[type=date], input[type=time], input[type=datetime-local], ' +
    'input[type=month], input[type=week]';
const MAX_PARTS = 8;

// Tab through the page: reachability, traps, order and visible focus.
async function checkKeyboard(tab, scratch, page, state, where) {
  await helpers(tab);
  const expected = await tab.evaluate(() => __a11y.focusables().map(el => __a11y.describe(el)));
  const start = await tab.evaluate(() => __a11y.describe(document.activeElement));
  const visited = [];
  const rects = [];
  let previous = start;
  let same = 0;
  let outside = 0;  // Times focus left the page (it wraps round after).
  for (let i = 0; i < expected.length * 2 + 6 + MAX_PARTS; i++) {
    await tab.keyboard.press('Tab');
    const info = await tab.evaluate(parts => {
      const el = document.activeElement;
      const r = el.getBoundingClientRect();
      return {d: __a11y.describe(el), top: r.top + scrollY, left: r.left, right: r.right,
              body: el === document.body || el === document.documentElement,
              parts: el.matches(parts)};
    }, FIELD_PARTS);
    if (info.body) {
      if (++outside >= 2) break;
      previous = 'body';
      rects.push(null);  // No order check across the wrap.
      continue;
    }
    if (info.d === previous) {
      if (++same >= (info.parts ? MAX_PARTS : 2)) {
        report(page, state, where, 'keyboard-trap', `Tab stays on ${info.d}`);
        break;
      }
    } else {
      same = 0;
    }
    if (visited.includes(info.d) && info.d === visited[0]) break;  // Wrapped.
    previous = info.d;
    if (!visited.includes(info.d)) {
      visited.push(info.d);
      rects.push(info);
      // Visible focus: the same box with and without focus.
      const box = await tab.evaluate(() => {
        const r = document.activeElement.getBoundingClientRect();
        const pad = 8;
        const x = Math.max(0, r.left - pad), y = Math.max(0, r.top - pad);
        return {x, y, width: Math.min(innerWidth - x, r.width + pad * 2),
                height: Math.min(innerHeight - y, r.height + pad * 2)};
      });
      if (box.width > 0 && box.height > 0) {
        const focused = await tab.screenshot({clip: box, animations: 'disabled'});
        const handle = await tab.evaluateHandle(() => document.activeElement);
        await tab.evaluate(el => el.blur(), handle);
        const blurred = await tab.screenshot({clip: box, animations: 'disabled'});
        await tab.evaluate(el => el.focus(), handle);
        const delta = await focusDelta(scratch, focused, blurred);
        if (delta.changed < 10) {
          report(page, state, where, 'focus-visible', `No visible focus indicator on ${info.d}`);
        } else if (delta.strong < 10) {
          report(page, state, where, 'focus-contrast',
                 `Focus indicator on ${info.d} has contrast ${delta.best}:1 (needs 3:1)`);
        }
      }
    }
  }
  if (start !== 'body' && !visited.includes(start)) visited.unshift(start);
  for (const want of expected) {
    if (!visited.includes(want)) {
      report(page, state, where, 'focus-unreachable', `Cannot reach ${want} with Tab`);
    }
  }
  // Order: flag big upward jumps that are not a move to a new column.
  for (let i = 1; i < rects.length; i++) {
    const [a, b] = [rects[i - 1], rects[i]];
    if (!a || !b) continue;
    if (b.top < a.top - 60 && b.left < a.right) {
      report(page, state, where, 'focus-order', `Focus moves up from ${a.d} to ${b.d}`);
    }
  }
  // Shift+Tab must also move.
  const here = await tab.evaluate(() => __a11y.describe(document.activeElement));
  if (here !== 'body') {
    const parts = await tab.evaluate(sel => document.activeElement.matches(sel), FIELD_PARTS);
    let back = here;
    for (let i = 0; i < (parts ? MAX_PARTS : 1) && back === here; i++) {
      await tab.keyboard.press('Shift+Tab');
      back = await tab.evaluate(() => __a11y.describe(document.activeElement));
    }
    if (back === here) report(page, state, where, 'keyboard-trap', `Shift+Tab stays on ${here}`);
  }
}

// Headings, lang, dialogs, error links and page errors.
async function checkStructure(tab, page, state, where, lang) {
  await helpers(tab);
  const r = await tab.evaluate(() => {
    const heads = [...document.querySelectorAll('h1,h2,h3,h4,h5,h6,[role=heading]')]
        .filter(h => !h.closest('[hidden]') && getComputedStyle(h).display !== 'none')
        .map(h => ({level: Number(h.getAttribute('aria-level') || h.tagName[1]),
                    text: h.textContent.trim().slice(0, 40)}));
    const dialogs = [...document.querySelectorAll('dialog[open],[role=dialog],[role=alertdialog]')]
        .filter(d => __a11y.visible(d))
        .map(d => ({d: __a11y.describe(d), hasFocus: d.contains(document.activeElement),
                    named: !!(d.getAttribute('aria-label') || d.getAttribute('aria-labelledby'))}));
    const errors = [...document.querySelectorAll('[role=alert]')].filter(e => __a11y.visible(e) && e.id)
        .filter(e => {
          const form = e.closest('form') || e.parentElement;
          return ![...form.querySelectorAll('input,select,textarea')].some(f =>
              (f.getAttribute('aria-describedby') || '').split(' ').includes(e.id) ||
              f.getAttribute('aria-errormessage') === e.id);
        }).map(e => __a11y.describe(e));
    return {heads, dialogs, errors, lang: document.documentElement.lang, title: document.title};
  });
  if (r.lang !== lang) report(page, state, where, 'lang', `<html lang="${r.lang}">, expected "${lang}"`);
  if (!r.title.trim()) report(page, state, where, 'title', 'Empty page title');
  const h1 = r.heads.filter(h => h.level === 1);
  if (h1.length !== 1) report(page, state, where, 'headings', `${h1.length} h1 elements (want 1)`);
  if (r.heads.length && r.heads[0].level !== 1) {
    report(page, state, where, 'headings', `First heading is h${r.heads[0].level}`);
  }
  for (let i = 1; i < r.heads.length; i++) {
    if (r.heads[i].level > r.heads[i - 1].level + 1) {
      report(page, state, where, 'headings',
             `Heading level skips from h${r.heads[i - 1].level} to h${r.heads[i].level} at "${r.heads[i].text}"`);
    }
  }
  for (const d of r.dialogs) {
    if (!d.hasFocus) report(page, state, where, 'dialog-focus', `Focus is not inside ${d.d}`);
    if (!d.named) report(page, state, where, 'dialog-name', `${d.d} has no accessible name`);
  }
  for (const e of r.errors) {
    report(page, state, where, 'error-link', `Error ${e} is not linked to its field (aria-describedby)`);
  }
}

// Content cut off or pushed off screen (reflow, text spacing, zoom).
async function checkClipping(tab, page, state, where, check) {
  await helpers(tab);
  const cut = await tab.evaluate(() => {
    const out = [];
    const vw = document.documentElement.clientWidth;
    const hasText = el => [...el.childNodes].some(n => n.nodeType === 3 && n.textContent.trim());
    for (const el of document.querySelectorAll('body *')) {
      if (!__a11y.visible(el) || el.closest('[aria-hidden=true],.visually-hidden,svg,option')) continue;
      const s = getComputedStyle(el);
      const r = el.getBoundingClientRect();
      const control = /^(INPUT|BUTTON|SELECT|TEXTAREA|IMG|A)$/.test(el.tagName);
      if ((hasText(el) || control) && (r.right > vw + 1 || r.left < -1)) {
        out.push(`${__a11y.describe(el)} runs off the side of the window`);
        continue;
      }
      if (/^(INPUT|SELECT|TEXTAREA)$/.test(el.tagName)) continue;
      const clipX = /hidden|clip/.test(s.overflowX) && el.scrollWidth > el.clientWidth + 1;
      const clipY = /hidden|clip/.test(s.overflowY) && el.scrollHeight > el.clientHeight + 1;
      if ((clipX || clipY) && el !== document.body) out.push(`${__a11y.describe(el)} clips its content`);
    }
    if (document.body.scrollWidth > vw + 1) out.push(`Page is ${document.body.scrollWidth}px wide in a ${vw}px window`);
    return [...new Set(out)];
  });
  for (const c of cut) report(page, state, where, check, c);
}

const TEXT_SPACING = `* { line-height: 1.5 !important; letter-spacing: 0.12em !important;
  word-spacing: 0.16em !important; } p, li, dd { margin-bottom: 2em !important; }`;

// Anything still animating with reduced motion on.
async function checkMotion(tab, page, state, where) {
  const moving = await tab.evaluate(() => document.getAnimations()
      .filter(a => a.playState === 'running')
      .map(a => {
        const t = a.effect?.getTiming?.() || {};
        return {name: a.animationName || a.transitionProperty || 'animation',
                el: a.effect?.target?.id || a.effect?.target?.className?.baseVal ||
                    a.effect?.target?.className || a.effect?.target?.tagName,
                long: t.iterations === Infinity || Number(t.duration) > 200};
      }).filter(a => a.long));
  for (const m of moving) {
    report(page, state, where, 'reduced-motion', `"${m.name}" on ${m.el} runs with reduced motion on`);
  }
}

// The announced element must sit in a live region that was already on the
// page (role=alert may appear with its text; other live regions must exist
// first or most screen readers stay silent).
async function checkAnnounce(browser, page, state, where) {
  const plain = {...state, act: undefined};
  const {context, tab} = await open(browser, page, plain);
  await helpers(tab);
  await tab.evaluate(() => {
    for (const el of document.querySelectorAll('[aria-live],[role=status],[role=alert],[role=log],[role=progressbar],output')) {
      if (__a11y.rendered(el)) el.dataset.a11yLiveBefore = '1';
    }
  });
  if (state.act) await state.act(tab);
  await tab.waitForTimeout(400);
  const r = await tab.evaluate(selector => {
    const el = document.querySelector(selector);
    if (!el || !__a11y.visible(el)) return {missing: true};
    const region = el.closest('[aria-live],[role=status],[role=alert],[role=log],output');
    if (!region) return {none: true};
    const live = region.getAttribute('aria-live') ||
        (region.getAttribute('role') === 'alert' ? 'assertive' : 'polite');
    // Focus moved onto the new text (or its region) also makes it heard.
    const focused = region.contains(document.activeElement) || el.contains(document.activeElement);
    return {live, alert: region.getAttribute('role') === 'alert', off: live === 'off',
            before: !!region.dataset.a11yLiveBefore || focused};
  }, state.announce);
  if (r.missing) report(page, state.name, where, 'announce', `${state.announce} did not appear`);
  else if (r.none || r.off) report(page, state.name, where, 'announce', `${state.announce} is not in a live region`);
  else if (!r.before && !r.alert) {
    report(page, state.name, where, 'announce',
           `${state.announce} is in a live region that was hidden until the change, so it may not be announced`);
  }
  await context.close();
}

// ---------------------------------------------------------------- photo contrast
// The new tab shows a bundled photo behind white text (clock, greeting,
// photo credit) and frosted glass. For every photo, light and dark, wide
// and narrow, this hides the text, takes a screenshot and measures each
// text line against the pixels behind it: the 10th percentile pixel must
// still reach 4.5:1 (3:1 for large text). Text shadows are not counted.
const PHOTO_TEXT = '.clock, .greeting span, .credit-title, .credit-by, .brand-name, ' +
    '.chip span, .tile-name, .customise-text, .update-notice';

async function checkPhotoContrast(browser) {
  const photos = JSON.parse(readFileSync(join(ROOT, 'webui', 'newtab', 'photos', 'photos.json'), 'utf8'));
  for (const photo of photos) {
    for (const scheme of QUICK ? ['light'] : ['light', 'dark']) {
      for (const width of QUICK ? [1280] : [1280, 360]) {
        const where = `${photo.file} | en ${scheme} ${width}px`;
        const state = {name: `photo ${photo.file}`, query: 'update=0.2.0&limit=guardian'};
        const context = await browser.newContext({viewport: {width, height: width < 500 ? 780 : 800},
                                                  colorScheme: scheme});
        await context.addInitScript(file => localStorage.setItem(
            'khoj.newtab.background.v1', JSON.stringify({mode: 'photo', file})), photo.file);
        const tab = await context.newPage();
        await tab.goto(`${BASE}/newtab/?lang=en&${state.query}`);
        await tab.waitForLoadState('networkidle');
        await tab.waitForTimeout(400);
        await tab.evaluate(() => document.activeElement?.blur());
        const lines = await tab.evaluate(selector => {
          const out = [];
          for (const el of document.querySelectorAll(selector)) {
            const style = getComputedStyle(el);
            if (!el.getClientRects().length || style.visibility === 'hidden' ||
                el.closest('.visually-hidden')) continue;
            const range = document.createRange();
            range.selectNodeContents(el);
            const size = parseFloat(style.fontSize);
            const large = size >= 24 || (size >= 18.66 && Number(style.fontWeight) >= 700);
            const rgb = style.color.match(/[\d.]+/g).map(Number);
            for (const r of range.getClientRects()) {
              if (r.width < 2 || r.height < 2) continue;
              out.push({name: el.className || el.id || el.tagName, text: el.textContent.trim().slice(0, 30),
                        rgb, large, x: r.x, y: r.y, w: r.width, h: r.height});
            }
          }
          return out;
        }, PHOTO_TEXT);
        await tab.addStyleTag({content: '* { color: transparent !important; text-shadow: none !important; ' +
                                        'caret-color: transparent !important; }'});
        await tab.waitForTimeout(100);
        const shot = (await tab.screenshot()).toString('base64');
        const worst = await tab.evaluate(async ({shot, lines}) => {
          const img = new Image();
          img.src = `data:image/png;base64,${shot}`;
          await img.decode();
          const canvas = new OffscreenCanvas(img.width, img.height);
          const ctx = canvas.getContext('2d');
          ctx.drawImage(img, 0, 0);
          const lum = ([r, g, b]) => {
            const c = v => { v /= 255; return v <= 0.03928 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4; };
            return 0.2126 * c(r) + 0.7152 * c(g) + 0.0722 * c(b);
          };
          const results = [];
          for (const line of lines) {
            const x = Math.max(0, Math.floor(line.x)), y = Math.max(0, Math.floor(line.y));
            const w = Math.min(img.width - x, Math.ceil(line.w)), h = Math.min(img.height - y, Math.ceil(line.h));
            if (w < 1 || h < 1) continue;
            const data = ctx.getImageData(x, y, w, h).data;
            const text = lum(line.rgb);
            const ratios = [];
            for (let i = 0; i < data.length; i += 4) {
              const bg = lum([data[i], data[i + 1], data[i + 2]]);
              ratios.push((Math.max(text, bg) + 0.05) / (Math.min(text, bg) + 0.05));
            }
            ratios.sort((a, b) => a - b);
            const p10 = ratios[Math.floor(ratios.length * 0.1)];
            results.push({...line, p10, need: line.large ? 3 : 4.5});
          }
          return results;
        }, {shot, lines});
        for (const r of worst) {
          if (r.p10 < r.need) {
            report('newtab', state.name, where, 'photo-contrast',
                   `"${r.text}" (${r.name}) is ${r.p10.toFixed(2)}:1 over the photo; needs ${r.need}:1`);
          }
        }
        if (PHOTO_LOG) {
          const min = worst.reduce((m, r) => Math.min(m, r.p10 / r.need), Infinity);
          console.log(`photo contrast ${where}: lowest ${min.toFixed(2)}x of the minimum`);
        }
        await context.close();
      }
    }
  }
}

// ---------------------------------------------------------------- run
async function pool(items, size, fn) {
  const queue = [...items];
  await Promise.all(Array.from({length: size}, async () => {
    while (queue.length) await fn(queue.shift());
  }));
}

const browser = await playwright.chromium.launch();
const scratchContext = await browser.newContext();
const scratch = await scratchContext.newPage();
await scratch.goto('about:blank');
if (SHOTS) mkdirSync(SHOTS, {recursive: true});

const jobs = [];
for (const page of pages()) {
  const states = STATES[page] ||
      [{name: 'default'}, {name: 'default, Android', query: 'platform=android'}];
  for (const state of states) {
    const combos = [];
    for (const lang of QUICK ? ['en'] : ['en', 'hi']) {
      for (const scheme of QUICK ? ['light'] : ['light', 'dark']) {
        for (const width of QUICK ? [1280] : [1280, 360]) combos.push({lang, scheme, width});
      }
    }
    jobs.push({page, state, combos});
  }
}

await pool(jobs, 4, async ({page, state, combos}) => {
  for (const o of combos) {
    const where = label(state, o);
    const {context, tab, errors, lostFocus} = await open(browser, page, state, o);
    for (const e of errors) report(page, state.name, where, 'script-error', e);
    if (lostFocus && o.width === 1280 && o.scheme === 'light') {
      report(page, state.name, where, 'focus-lost', 'Focus went back to the page after the action');
    }
    if (SHOTS) {
      await tab.screenshot({fullPage: true, path: join(SHOTS,
          `${page}-${state.name.replace(/\W+/g, '-')}-${o.lang}-${o.scheme}-${o.width}.png`)});
    }
    if (!NO_AXE) {
      for (const v of await runAxe(tab)) {
        report(page, state.name, where, `${v.review ? 'axe-review' : 'axe'}:${v.id}`,
               `${v.help}${v.impact ? ` (${v.impact})` : ''}`,
               v.nodes.map(n => `${n.target}${n.summary ? ': ' + n.summary : ''}`));
      }
    }
    if (o.width === 1280) {
      await checkStructure(tab, page, state.name, where, o.lang);
      if (o.lang === 'en') await checkKeyboard(tab, scratch, page, state.name, where);
    }
    if (o.scheme === 'light') {
      await tab.addStyleTag({content: TEXT_SPACING});
      await tab.waitForTimeout(50);
      await checkClipping(tab, page, state.name, `${where} text spacing`, 'text-spacing');
    }
    await context.close();
  }
  // Reflow at 320px, 200% zoom (1280px window at 200% is 640 CSS px) and
  // reduced motion, in English and Hindi.
  for (const lang of QUICK ? ['en'] : ['en', 'hi']) {
    for (const [name, opts] of [['reflow 320px', {width: 320, height: 640}],
                                ['zoom 200%', {width: 640, height: 450, scale: 2}]]) {
      const {context, tab} = await open(browser, page, state, {lang, ...opts});
      await checkClipping(tab, page, state.name, `${state.name} | ${lang} ${name}`, 'reflow');
      await context.close();
    }
    const {context, tab} = await open(browser, page, state, {lang, motion: 'reduce'});
    await checkMotion(tab, page, state.name, `${state.name} | ${lang} reduced motion`);
    await context.close();
  }
  if (state.announce) await checkAnnounce(browser, page, state, `${state.name} | en`);
});
if (pages().includes('newtab')) await checkPhotoContrast(browser);
await browser.close();

// ---------------------------------------------------------------- report
const byPage = {};
for (const f of findings) {
  const key = `${f.check}: ${f.message}`;
  const page = (byPage[f.page] ??= {});
  const entry = (page[key] ??= {count: 0, where: new Set(), targets: new Set()});
  entry.count++;
  entry.where.add(f.where);
  for (const t of f.targets) entry.targets.add(t);
}
for (const page of pages()) {
  const issues = byPage[page] || {};
  const keys = Object.keys(issues).sort();
  console.log(`\n${page}: ${keys.length ? `${keys.length} distinct issues` : 'clean'}`);
  for (const key of keys) {
    const e = issues[key];
    console.log(`  ${key}  [${e.count}x, e.g. ${[...e.where][0]}]`);
    for (const t of [...e.targets].slice(0, 4)) console.log(`      ${t}`);
  }
}
if (JSON_OUT) writeFileSync(JSON_OUT, JSON.stringify(findings, null, 2));
console.log(`\n${findings.length} findings in ${jobs.length} page states.`);
process.exit(findings.length ? 1 : 0);
