// Copyright (c) 2026 The Khoj Authors. Use of this source code is governed by a BSD-style license.
//
// Zero-dependency preview server for Khoj WebUI pages.
//   node webui/dev/server.mjs            -> http://localhost:8411/newtab/?lang=en
//   http://localhost:8411/newtab/?lang=hi for Hindi
//   http://localhost:8411/welcome/ (add ?step=guardian for step 2)
// Mimics what Chromium's WebUI provides: $i18n{} substitution, loadTimeData,
// and TypeScript compiled to JS (types stripped).
import {createServer} from 'node:http';
import {readFile} from 'node:fs/promises';
import {stripTypeScriptTypes} from 'node:module';
import {extname, join, normalize, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';

const ROOT = resolve(fileURLToPath(new URL('..', import.meta.url)));
const PORT = Number(process.env.PORT || 8411);
const TYPES = {'.html': 'text/html', '.css': 'text/css', '.js': 'text/javascript',
               '.svg': 'image/svg+xml', '.json': 'application/json', '.webp': 'image/webp'};

// As ncert_classes() in scripts/gen_webui.py: subjects with NCERT topics in
// each class, for the new tab page.
async function ncertClasses() {
  const taxonomy = JSON.parse(await readFile(
      join(ROOT, '..', 'browser', 'khoj', 'ncert_taxonomy.json'), 'utf8'));
  const byClass = new Map();
  for (const topic of taxonomy.topics) {
    for (const number of topic.classes) {
      if (!byClass.has(number)) byClass.set(number, new Set());
      byClass.get(number).add(topic.subject);
    }
  }
  const used = new Set([...byClass.values()].flatMap(s => [...s]));
  return {
    classes: [...byClass.keys()].sort((a, b) => a - b).map(number => ({
      class: number,
      subjects: taxonomy.subjects.map(s => s.id).filter(id => byClass.get(number).has(id)),
    })),
    labels: Object.fromEntries(taxonomy.subjects.filter(s => used.has(s.id))
        .map(s => [s.id, {en: s.en, hi: s.hi}])),
  };
}

async function strings(page, lang, params = new URLSearchParams()) {
  // As gen_webui.py: every page but the new tab also gets the settings
  // frame's strings (strings/shell.*.json).
  const tables = page === 'newtab' ? [page] : [page, 'shell'];
  const out = {};
  for (const table of tables) {
    const en = JSON.parse(await readFile(join(ROOT, 'strings', `${table}.en.json`), 'utf8'));
    Object.assign(out, Object.fromEntries(Object.entries(en).map(([k, v]) => [k, v.text])));
  }
  if (lang !== 'en') {
    for (const table of tables) {
      Object.assign(out, JSON.parse(await readFile(join(ROOT, 'strings', `${table}.${lang}.json`), 'utf8')));
    }
  }
  out.language = lang;
  out.textdirection = 'ltr';
  // Values the browser fills in at runtime:
  out.searchUrl = 'https://www.google.com/search?q={searchTerms}';
  out.host = 'example-blocked-site.com';
  out.updateVersion = params.get('update') || '';
  out.platform = params.get('platform') === 'android' ? 'android' : 'desktop';
  // khoj://reading's classes on the settings pages, e.g. ?reading=khoj-spacing-most
  out.readingClasses = params.get('reading') || '';
  out.autoInstallSupported = out.platform === 'android' ? 'false' : 'true';
  if (out.platform === 'android') {
    // As in khoj_ui.cc: "<key>Android" replaces "<key>" on Android.
    for (const [key, value] of Object.entries(out)) {
      if (key.length > 7 && key.endsWith('Android')) out[key.slice(0, -7)] = value;
    }
  }
  out.currentVersion = (await readFile(join(ROOT, '..', 'khoj_version.txt'), 'utf8')).trim();
  out.chromiumVersion = (await readFile(join(ROOT, '..', 'chromium_version.txt'), 'utf8')).trim();
  // Privacy page protections; preview one as off with ?off=youtube etc.
  const off = (params.get('off') || '').split(',');
  for (const name of ['familyDns', 'safeSearch', 'youtube']) {
    const isOff = off.includes(name) || off.includes(name.toLowerCase());
    out[`${name}StateId`] = isOff ? 'off' : 'on';
    out[`${name}State`] = isOff ? out.stateOff : out.stateOn;
  }
  if (page === 'newtab') {
    out.ncertClasses = JSON.stringify(await ncertClasses());
    // As kNewTabPhotosJson; Android builds carry no photos (gen_webui.py
    // --no-photos). Preview that with ?platform=android or ?nophotos=1.
    const noPhotos = out.platform === 'android' || params.has('nophotos');
    out.photos = noPhotos ? '[]' : JSON.stringify(JSON.parse(
        await readFile(join(ROOT, 'newtab', 'photos', 'photos.json'), 'utf8')));
    out.photoBase = '/newtab/photos/';
  }
  try {
    out.defaultShortcuts = await readFile(join(ROOT, page, 'default_shortcuts.json'), 'utf8');
  } catch {}
  return out;
}

createServer(async (req, res) => {
  try {
    const url = new URL(req.url, `http://localhost:${PORT}`);
    // Module requests (strings.m.js) carry no query; use the page's.
    const referer = req.headers.referer ? new URL(req.headers.referer) : null;
    const lang = url.searchParams.get('lang') || referer?.searchParams.get('lang') || 'en';
    if (referer && !url.search) url.search = referer.search;
    let path = normalize(decodeURIComponent(url.pathname)).replace(/^\/+/, '');
    if (path === '' ) { res.writeHead(302, {Location: '/newtab/'}); return res.end(); }
    if (path.endsWith('/')) path += path.split('/')[0] + '.html';
    if (path === 'mock/load_time_data.js') path = 'dev/load_time_data.js';
    if (path === 'mock/cr.js') path = 'dev/cr.js';
    const page = path.split('/')[0];
    if (path.endsWith('/strings.m.js')) {
      const s = await strings(page, lang, url.searchParams);
      res.writeHead(200, {'Content-Type': 'text/javascript; charset=utf-8', 'Cache-Control': 'no-store'});
      return res.end(`import {loadTimeData} from 'chrome://resources/js/load_time_data.js';\nloadTimeData.data = ${JSON.stringify(s)};\n`);
    }
    let file = join(ROOT, path);
    // Files shared by all pages live in webui/shared/.
    try { await readFile(file); } catch {
      const shared = join(ROOT, 'shared', path.split('/').pop());
      try { await readFile(shared); file = shared; } catch {}
    }
    if (!file.startsWith(ROOT)) throw Object.assign(new Error('forbidden'), {code: 403});
    if (file.endsWith('.js')) {
      try { await readFile(file); } catch { file = file.replace(/\.js$/, '.ts'); }
    }
    let type = TYPES[extname(file)] || 'text/plain';
    if (type.startsWith('image/') && type !== 'image/svg+xml') {
      res.writeHead(200, {'Content-Type': type, 'Cache-Control': 'no-store'});
      return res.end(await readFile(file));
    }
    let body = await readFile(file, 'utf8');
    if (file.endsWith('.ts')) {
      body = stripTypeScriptTypes(body);
      type = TYPES['.js'];
    }
    if (file.endsWith('.html')) {
      const s = await strings(page, lang, url.searchParams);
      body = body.replace(/\$i18n\{(\w+)\}/g, (_, k) => {
        if (!(k in s)) throw new Error(`Missing string ${k}`);
        return String(s[k]).replace(/[&<>"]/g, c => `&#${c.charCodeAt(0)};`);
      });
      body = body.replace('<head>', `<head>
  <script type="importmap">{"imports": {"chrome://resources/js/load_time_data.js": "/mock/load_time_data.js", "chrome://resources/js/cr.js": "/mock/cr.js"}}</script>`);
    }
    res.writeHead(200, {'Content-Type': `${type}; charset=utf-8`, 'Cache-Control': 'no-store'});
    res.end(body);
  } catch (err) {
    res.writeHead(err.code === 403 ? 403 : 404, {'Content-Type': 'text/plain'});
    res.end(String(err.message));
  }
}).listen(PORT, '127.0.0.1', () => console.log(`Khoj WebUI preview: http://localhost:${PORT}/newtab/?lang=en`));
