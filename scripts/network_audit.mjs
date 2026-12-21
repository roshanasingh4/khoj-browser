// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Network audit: which hosts does a fresh Khoj contact? (docs/adr/0031)
//
// Starts an installed Khoj build with a new, empty profile and Chromium's
// network log (--log-net-log), leaves it idle on the new tab page, opens
// every khoj:// page and one plain web page, then quits and lists every
// host the browser looked up or connected to, with counts and the reason
// when Chromium records one. Each host must be explained in
// scripts/network_audit_expected.json; an unexpected host fails the audit.
//
//   node scripts/network_audit.mjs <browser executable> [options]
//   node scripts/network_audit.mjs --netlog <file> [options]   (no browser)
//
// Options:
//   --out <dir>            where to write network-audit.json and .md
//                          (default: network-audit)
//   --idle <seconds>       idle time on the new tab page (default 180)
//   --after <seconds>      idle time after the pages (default 60)
//   --expected <file>      expected hosts (default: next to this script)
//   --annotations <file>   Chromium's tools/traffic_annotation/summary/
//                          annotations.xml, to name the reason for each
//                          request (optional)
//   --browser-arg <arg>    extra browser switch (repeatable), for example
//                          --no-sandbox when running as root in a container
//   --ignore-host <host>   leave a host out (repeatable), for example a
//                          local proxy the test machine needs
//   --keep-netlog          keep the raw net log in the output folder. It is
//                          left out by default because request addresses in
//                          it carry API keys (Safe Browsing's key=...).
//
// On Linux CI runs this under xvfb-run, so the browser runs with a normal
// window like a student's. No dependencies: needs Node 22+.

import {spawn} from 'node:child_process';
import {existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync,
  statSync, writeFileSync, copyFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';

import {Page, sleep} from './cdp.mjs';

const HERE = dirname(fileURLToPath(import.meta.url));
const REPO = resolve(HERE, '..');
const PORT = 9334;

// Khoj's own pages, opened one after another (chrome:// is what Chromium
// calls them inside; users see khoj://).
const KHOJ_PAGES = [
  'welcome', 'privacy', 'guardian', 'learning', 'students', 'exam', 'update',
  'report', 'reading', 'data', 'newtab',
];
// One plain web page, so the audit also covers what browsing a site adds.
const WEB_PAGE = 'https://example.com/';

function parseArgs(argv) {
  const opts = {
    out: 'network-audit', idle: 180, after: 60,
    expected: join(HERE, 'network_audit_expected.json'), annotations: null,
    browserArgs: [], ignore: new Set(), keepNetlog: false, browser: null,
    netlog: null,
  };
  for (let i = 0; i < argv.length; i++) {
    let a = argv[i];
    let inline = null;  // --option=value
    const eq = a.indexOf('=');
    if (a.startsWith('--') && eq > 0) {
      inline = a.slice(eq + 1);
      a = a.slice(0, eq);
    }
    const value = () => {
      if (inline !== null) return inline;
      if (i + 1 >= argv.length) usage(`${a} needs a value`);
      return argv[++i];
    };
    if (a === '--out') opts.out = value();
    else if (a === '--idle') opts.idle = Number(value());
    else if (a === '--after') opts.after = Number(value());
    else if (a === '--expected') opts.expected = value();
    else if (a === '--annotations') opts.annotations = value();
    else if (a === '--browser-arg') opts.browserArgs.push(value());
    else if (a === '--ignore-host') opts.ignore.add(value().toLowerCase());
    else if (a === '--keep-netlog') opts.keepNetlog = true;
    else if (a === '--netlog') opts.netlog = value();
    else if (a.startsWith('--')) usage(`unknown option ${a}`);
    else if (!opts.browser) opts.browser = a;
    else usage(`unexpected argument ${a}`);
  }
  if (!opts.browser && !opts.netlog) usage('give a browser executable or --netlog');
  if (!(opts.idle >= 0) || !(opts.after >= 0)) usage('bad --idle or --after');
  return opts;
}

function usage(message) {
  console.error(`network_audit: ${message}`);
  console.error('usage: node network_audit.mjs <browser> [--out dir] [--idle s] ' +
                '[--after s] [--annotations file] [--browser-arg arg]');
  process.exit(2);
}

// ---------------------------------------------------------------------------
// Running the browser

async function runBrowser(opts, netlogPath) {
  const profile = mkdtempSync(join(tmpdir(), 'khoj-audit-'));
  const args = [
    `--user-data-dir=${profile}`,
    `--log-net-log=${netlogPath}`,
    '--net-log-capture-mode=Default',
    `--remote-debugging-port=${PORT}`,
    // Stops the "make Khoj your default browser" bar; it sends nothing.
    '--no-default-browser-check',
    // Linux: no desktop keyring on a CI runner; local only.
    ...(process.platform === 'linux' ? ['--password-store=basic'] : []),
    '--lang=en-US',
    ...opts.browserArgs,
    'chrome://newtab/',
  ];
  console.log(`Starting ${opts.browser}`);
  const browser = spawn(opts.browser, args, {stdio: ['ignore', 'ignore', 'pipe']});
  let stderr = '';
  browser.stderr.on('data', (d) => { stderr = (stderr + d).slice(-4000); });
  const exited = new Promise((r) => browser.on('exit', r));
  const timeline = [];
  const note = (what) => {
    timeline.push({at: new Date().toISOString(), what});
    console.log(what);
  };

  try {
    let version;
    for (let i = 0; i < 120 && !version; i++) {
      try {
        version = await (await fetch(`http://127.0.0.1:${PORT}/json/version`)).json();
      } catch {
        await sleep(500);
      }
    }
    if (!version) throw new Error(`The browser did not start:\n${stderr}`);
    note(`Browser: ${version.Browser}`);

    note(`Idle on the new tab page for ${opts.idle} s`);
    await sleep(opts.idle * 1000);

    const target = await (await fetch(
        `http://127.0.0.1:${PORT}/json/new?about:blank`, {method: 'PUT'})).json();
    const page = await Page.open(target.webSocketDebuggerUrl);
    await page.send('Page.enable');
    for (const name of KHOJ_PAGES) {
      note(`Opening khoj://${name}`);
      await page.go(`chrome://${name}/`).catch((e) => note(`  ${e.message}`));
      await sleep(3000);
    }
    note(`Opening ${WEB_PAGE}`);
    await page.go(WEB_PAGE).catch((e) => note(`  ${e.message}`));
    await sleep(10000);
    await page.go('chrome://newtab/').catch(() => {});
    note(`Idle for ${opts.after} s`);
    await sleep(opts.after * 1000);

    // Quit cleanly so the net log is complete.
    note('Quitting');
    await page.send('Browser.close').catch(() => {});
    page.close();
    const done = await Promise.race([exited.then(() => true), sleep(30000).then(() => false)]);
    if (!done) {
      note('The browser did not quit in 30 s; stopping it');
      browser.kill();
      await exited;
    }
    return {browserVersion: version.Browser, timeline};
  } finally {
    if (browser.exitCode === null && browser.signalCode === null) {
      browser.kill();
      await exited;
    }
    await sleep(1000);
    rmSync(profile, {recursive: true, force: true, maxRetries: 5});
  }
}

// ---------------------------------------------------------------------------
// Reading the net log

// Reads a net log in Chromium's JSON format. A log cut short (the browser
// was stopped) is still read line by line: Chromium writes one event per
// line.
export function readNetLog(text) {
  try {
    const log = JSON.parse(text);
    return {constants: log.constants, events: log.events || [], complete: true};
  } catch { /* Cut short; read it line by line below. */ }
  const marker = text.search(/"events"\s*:\s*\[/);
  if (marker < 0) throw new Error('not a Chromium net log (no events)');
  const head = text.slice(0, marker).replace(/,\s*$/, '');
  const constants = JSON.parse(head + '}').constants;
  const events = [];
  const body = text.slice(text.indexOf('[', marker) + 1);
  for (let line of body.split('\n')) {
    line = line.trim().replace(/,$/, '');
    if (!line.startsWith('{')) continue;
    try {
      events.push(JSON.parse(line));
    } catch { /* The last line may be cut off. */ }
  }
  return {constants, events, complete: false};
}

// Chromium's traffic annotation hash of a unique id
// (net/traffic_annotation/network_traffic_annotation.h).
export function annotationHash(id) {
  let ret = 0;
  for (const c of Buffer.from(id, 'utf8')) {
    ret = (ret * 31 + c) % 138003713;
  }
  return ret;
}

// Maps annotation hashes to their ids, from Chromium's annotations.xml and
// from Khoj's own sources (browser/).
function loadAnnotations(xmlPath) {
  const names = new Map();
  if (xmlPath) {
    const xml = readFileSync(xmlPath, 'utf8');
    for (const m of xml.matchAll(/<item id="([^"]+)"[^>]*?file_path="([^"]*)"/g)) {
      names.set(annotationHash(m[1]), `${m[1]} (${m[2]})`);
    }
  }
  const walk = (dir) => {
    for (const name of readdirSync(dir)) {
      const path = join(dir, name);
      if (statSync(path).isDirectory()) {
        walk(path);
      } else if (/\.(cc|h|mm)$/.test(name)) {
        const text = readFileSync(path, 'utf8');
        for (const m of text.matchAll(/TrafficAnnotation\(\s*"([a-z0-9_]+)"/g)) {
          names.set(annotationHash(m[1]), `${m[1]} (Khoj: ${path.slice(REPO.length + 1)})`);
        }
      }
    }
  };
  const khoj = join(REPO, 'browser');
  if (existsSync(khoj)) walk(khoj);
  return names;
}

// "https://host:443", "host:443", "[::1]:80", "host." -> "host"
export function hostOf(value) {
  if (typeof value !== 'string' || !value) return null;
  let v = value.trim();
  const url = /^[a-z][a-z0-9+.-]*:\/\//i.test(v);
  if (url) {
    try {
      v = new URL(v).hostname;
    } catch {
      return null;
    }
  } else {
    const bracketed = v.match(/^\[([^\]]+)\](:\d+)?$/);
    if (bracketed) {
      v = bracketed[1];
    } else if ((v.match(/:/g) || []).length === 1) {
      v = v.replace(/:\d+$/, '');  // host:port; a bare IPv6 address has more colons
    }
  }
  v = v.replace(/^\[|\]$/g, '').replace(/\.$/, '').toLowerCase();
  return v || null;
}

// Socket pool group ids look like "pm/https://host <network key>", with
// prefixes such as "pm/" (privacy mode) and "dns_bootstrap/" (the
// connection to an encrypted DNS server).
export function hostOfGroup(group) {
  if (typeof group !== 'string') return null;
  const first = group.split(' ')[0];
  const url = first.match(/[a-z][a-z0-9+.-]*:\/\/.*$/i);
  return url ? hostOf(url[0]) : hostOf(first.replace(/^.*\//, ''));
}

const LOCAL = /^(localhost|127\.\d+\.\d+\.\d+|::1|0\.0\.0\.0)$/;

// Lists the hosts in a net log. Returns a Map host -> record.
export function hostsFromNetLog(log, annotations = new Map(), ignore = new Set()) {
  const typeName = new Map(Object.entries(log.constants.logEventTypes || {})
      .map(([name, id]) => [id, name]));
  const hosts = new Map();
  const record = (host, how) => {
    if (!host || LOCAL.test(host) || ignore.has(host)) return null;
    let entry = hosts.get(host);
    if (!entry) {
      entry = {host, requests: 0, lookups: 0, connections: 0, reasons: new Map(),
        paths: new Set(), methods: new Set(), notes: new Set()};
      hosts.set(host, entry);
    }
    entry[how]++;
    return entry;
  };
  const BEGIN = 1;
  // The traffic annotation is logged when a request is created, before it
  // starts; keep it by the request's source id.
  const annotationOf = new Map();
  for (const event of log.events) {
    const type = typeName.get(event.type);
    const p = event.params || {};
    if (typeof p.traffic_annotation === 'number' && event.source) {
      annotationOf.set(event.source.id, p.traffic_annotation);
    }
    // Count each piece of work once: at its start.
    if (event.phase !== undefined && event.phase !== BEGIN && event.phase !== 0) continue;
    switch (type) {
      case 'URL_REQUEST_START_JOB': {
        let url;
        try {
          url = new URL(p.url);
        } catch {
          break;
        }
        if (!/^(https?|wss?):$/.test(url.protocol)) break;
        const entry = record(hostOf(p.url), 'requests');
        if (!entry) break;
        if (p.method) entry.methods.add(p.method);
        // The path only: queries can carry keys and tokens.
        entry.paths.add(url.pathname);
        const tag = annotationOf.get(event.source?.id);
        if (typeof tag === 'number') {
          const name = annotations.get(tag) || `traffic annotation ${tag}`;
          entry.reasons.set(name, (entry.reasons.get(name) || 0) + 1);
        }
        break;
      }
      case 'HOST_RESOLVER_MANAGER_REQUEST': {
        const entry = record(hostOf(p.host), 'lookups');
        if (entry && p.is_speculative) entry.notes.add('looked up ahead of time (DNS prefetch)');
        break;
      }
      case 'DNS_TRANSACTION_QUERY':
        record(hostOf(p.qname), 'lookups');
        break;
      case 'SOCKET_POOL_CONNECT_JOB_CREATED':
        record(hostOfGroup(p.group_id), 'connections');
        break;
      case 'QUIC_SESSION':
        record(hostOf(p.host), 'connections');
        break;
      default:
        break;
    }
  }
  return hosts;
}

// ---------------------------------------------------------------------------
// Comparing with the expected hosts

function matches(rule, host) {
  if (rule.host) return rule.host === host;
  if (rule.suffix) return host === rule.suffix || host.endsWith('.' + rule.suffix);
  return false;
}

// Paths outside a rule's "paths" prefixes (a rule without "paths" allows
// any path on its host).
function unexpectedPaths(rule, paths) {
  if (!rule?.paths) return [];
  return [...paths].filter((p) => !rule.paths.some((prefix) => p.startsWith(prefix)));
}

// Shortens a path for the report: long ids are cut.
const shortPath = (p) => (p.length > 72 ? p.slice(0, 72) + '...' : p);

export function classify(hosts, expected) {
  const rows = [];
  for (const entry of [...hosts.values()].sort((a, b) => a.host.localeCompare(b.host))) {
    const rule = expected.hosts.find((r) => matches(r, entry.host)) || null;
    const badPaths = unexpectedPaths(rule, entry.paths);
    const notes = [...entry.notes];
    if (badPaths.length) {
      notes.push(`Requests outside the expected paths: ${badPaths.slice(0, 5).map(shortPath).join(', ')}`);
    }
    rows.push({
      host: entry.host,
      expected: !!rule && !badPaths.length,
      status: rule?.status ?? null,
      who: rule?.who ?? null,
      why: rule?.why ?? null,
      privacy: rule?.privacy ?? null,
      requests: entry.requests,
      lookups: entry.lookups,
      connections: entry.connections,
      methods: [...entry.methods].sort(),
      paths: [...entry.paths].sort().slice(0, 8).map(shortPath),
      path_count: entry.paths.size,
      reasons: [...entry.reasons.entries()].sort((a, b) => b[1] - a[1])
          .map(([name, count]) => ({name, count})),
      notes,
    });
  }
  const notSeen = expected.hosts
      .filter((r) => !rows.some((row) => matches(r, row.host)))
      .map((r) => r.host || `*.${r.suffix}`);
  return {rows, unexpected: rows.filter((r) => !r.expected).map((r) => r.host),
    review: rows.filter((r) => r.expected && r.status === 'review').map((r) => r.host),
    notSeen};
}

function markdown(report) {
  const lines = [];
  const who = {khoj: 'Khoj', chromium: 'Chromium', test: 'This test'};
  lines.push('# Khoj network audit', '');
  lines.push(`Browser: ${report.browser || 'unknown'}  `);
  if (report.commit) lines.push(`Commit: \`${report.commit}\`  `);
  lines.push(`Date: ${report.date}  `);
  lines.push(`Result: **${report.unexpected.length ? 'FAILED, unexpected hosts' : 'passed'}**`, '');
  lines.push('A fresh copy of Khoj, with a new profile and no guardian or school ' +
             'settings, was started with Chromium\'s network log turned on. It sat on ' +
             `the new tab page for ${report.plan.idle_seconds} seconds, opened every ` +
             `khoj:// page and ${WEB_PAGE}, waited ${report.plan.after_seconds} more ` +
             'seconds and quit. This is every host it looked up or connected to. ' +
             'How to run it yourself: ' +
             '[docs/network-audit.md](https://github.com/roshanasingh4/khoj-browser/blob/main/docs/network-audit.md).', '');
  lines.push('| Host | From | Why | Requests | Lookups | Connections |');
  lines.push('| --- | --- | --- | --- | --- | --- |');
  for (const r of report.hosts) {
    let why = r.expected ? r.why : '**Not expected**';
    if (r.expected && r.status === 'review') why += ' **Under review.**';
    lines.push(`| \`${r.host}\` | ${who[r.who] || '?'} | ${why} | ${r.requests} | ` +
               `${r.lookups} | ${r.connections} |`);
  }
  lines.push('');
  lines.push('Requests are web requests (the address path is listed below, without ' +
             'its query). Lookups are DNS lookups, including the family filter\'s ' +
             'encrypted DNS. Connections are new network connections. A host ' +
             'can be looked up without being contacted.', '');
  lines.push('## Details', '');
  for (const r of report.hosts) {
    lines.push(`### ${r.host}`, '');
    if (r.privacy) lines.push(`Explained in ${r.privacy}.`, '');
    if (r.paths.length) lines.push(`Paths: ${r.paths.map((p) => '`' + p + '`').join(', ')}`, '');
    if (r.reasons.length) {
      lines.push('Chromium\'s reason (traffic annotation): ' +
                 r.reasons.map((x) => `${x.name} x${x.count}`).join(', '), '');
    }
    for (const n of r.notes) lines.push(`Note: ${n}`, '');
  }
  if (report.not_seen.length) {
    lines.push('## Allowed but not seen in this run', '');
    lines.push('These are explained in the expected list but were not contacted ' +
               'this time (some run once a day or only after a delay):', '');
    for (const h of report.not_seen) lines.push(`- \`${h}\``);
    lines.push('');
  }
  lines.push('## Limits', '');
  lines.push('- The network log covers Chromium\'s network service, which makes ' +
             'all of the browser\'s web requests and DNS lookups. It does not see ' +
             'traffic from other programs on the computer.');
  lines.push('- This is a fresh install with default settings. A linked dashboard, ' +
             'an exam or a website request adds the connections PRIVACY.md lists ' +
             'for them, and the sites a student visits are contacted as usual.');
  lines.push(`- Run on ${report.platform}.`);
  if (!report.complete) lines.push('- The network log was cut short; it was read line by line.');
  lines.push('');
  return lines.join('\n');
}

// ---------------------------------------------------------------------------

async function main() {
  const opts = parseArgs(process.argv.slice(2));
  const expected = JSON.parse(readFileSync(opts.expected, 'utf8'));
  mkdirSync(opts.out, {recursive: true});
  const work = mkdtempSync(join(tmpdir(), 'khoj-netlog-'));
  let netlogPath = opts.netlog;
  let run = {browserVersion: null, timeline: []};
  try {
    if (!netlogPath) {
      netlogPath = join(work, 'netlog.json');
      run = await runBrowser(opts, netlogPath);
    }
    if (!existsSync(netlogPath)) throw new Error(`No net log at ${netlogPath}`);
    const log = readNetLog(readFileSync(netlogPath, 'utf8'));
    const hosts = hostsFromNetLog(log, loadAnnotations(opts.annotations), opts.ignore);
    const result = classify(hosts, expected);
    const report = {
      browser: run.browserVersion,
      commit: process.env.GITHUB_SHA || null,
      date: new Date().toISOString(),
      platform: `${process.platform} ${process.arch}`,
      plan: {idle_seconds: opts.idle, khoj_pages: KHOJ_PAGES, web_page: WEB_PAGE,
        after_seconds: opts.after},
      complete: log.complete,
      events: log.events.length,
      unexpected: result.unexpected,
      under_review: result.review,
      not_seen: result.notSeen,
      hosts: result.rows,
      timeline: run.timeline,
    };
    writeFileSync(join(opts.out, 'network-audit.json'), JSON.stringify(report, null, 2) + '\n');
    writeFileSync(join(opts.out, 'network-audit.md'), markdown(report));
    if (opts.keepNetlog && !opts.netlog) copyFileSync(netlogPath, join(opts.out, 'netlog.json'));

    console.log(`\n${log.events.length} net log events; ${result.rows.length} hosts:`);
    for (const r of result.rows) {
      console.log(`${r.expected ? 'ok  ' : 'NEW '} ${r.host.padEnd(40)} requests ${r.requests}, ` +
                  `lookups ${r.lookups}, connections ${r.connections}` +
                  (r.reasons.length ? `  [${r.reasons.map((x) => x.name.split(' ')[0]).join(', ')}]` : ''));
    }
    if (result.review.length) {
      console.log(`\nExpected but under review (Khoj plans to remove): ${result.review.join(', ')}`);
    }
    console.log(`\nWrote ${join(opts.out, 'network-audit.md')} and network-audit.json`);
    if (result.unexpected.length) {
      console.log(`\nUnexpected hosts: ${result.unexpected.join(', ')}`);
      console.log('Explain each one in scripts/network_audit_expected.json (and PRIVACY.md), ' +
                  'or stop the browser from contacting it.');
      process.exitCode = 1;
    } else {
      console.log('Every host is expected.');
    }
  } finally {
    rmSync(work, {recursive: true, force: true});
  }
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  main().catch((error) => {
    console.error(error);
    process.exit(1);
  });
}
