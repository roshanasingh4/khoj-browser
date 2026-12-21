// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Tests for scripts/network_audit.mjs, on a small made-up net log in
// Chromium's format. Run: node --test scripts/test_network_audit.mjs

import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {dirname, join} from 'node:path';
import {test} from 'node:test';
import {fileURLToPath} from 'node:url';

import {annotationHash, classify, hostOf, hostOfGroup, hostsFromNetLog, readNetLog}
  from './network_audit.mjs';

const HERE = dirname(fileURLToPath(import.meta.url));

const TYPES = {
  REQUEST_ALIVE: 2, URL_REQUEST_START_JOB: 137, HOST_RESOLVER_MANAGER_REQUEST: 10,
  DNS_TRANSACTION_QUERY: 20, SOCKET_POOL_CONNECT_JOB_CREATED: 30, QUIC_SESSION: 40,
};

function event(type, params, id = 1, phase = 1) {
  return {type: TYPES[type], params, phase, source: {id, type: 1}, time: '1'};
}

const EVENTS = [
  event('REQUEST_ALIVE', {traffic_annotation: annotationHash('khoj_update_check')}, 7),
  event('URL_REQUEST_START_JOB', {
    method: 'GET',
    url: 'https://github.com/roshanasingh4/khoj-browser/releases/latest/download/update.json?x=1',
  }, 7),
  // The END phase of the same job is not counted again.
  event('URL_REQUEST_START_JOB', {url: 'https://github.com/x'}, 7, 2),
  event('URL_REQUEST_START_JOB', {method: 'GET', url: 'chrome://newtab/'}, 8),
  event('URL_REQUEST_START_JOB', {method: 'GET',
    url: 'https://safebrowsing.googleapis.com/v4/threatListUpdates:fetch?key=SECRET'}, 9),
  event('HOST_RESOLVER_MANAGER_REQUEST', {host: 'https://www.google.com:443', is_speculative: true}, 10),
  event('DNS_TRANSACTION_QUERY', {qname: 'update.googleapis.com.'}, 11),
  event('SOCKET_POOL_CONNECT_JOB_CREATED',
        {group_id: 'dns_bootstrap/pm/https://family.cloudflare-dns.com <null (dns over https)>'}, 12),
  event('SOCKET_POOL_CONNECT_JOB_CREATED', {group_id: 'pm/http://edgedl.me.gvt1.com <null>'}, 13),
  event('QUIC_SESSION', {host: 'www.google.com'}, 14),
  event('HOST_RESOLVER_MANAGER_REQUEST', {host: 'localhost:9334'}, 15),
];

function logText({cut = false} = {}) {
  const head = JSON.stringify({logEventTypes: TYPES});
  const lines = EVENTS.map((e) => JSON.stringify(e) + ',');
  const text = `{"constants":${head},\n"events": [\n${lines.join('\n')}\n`;
  return cut ? text + '{"phase":1,"sou' : text.replace(/,\n$/, '\n') + ']}\n';
}

test('host names from net log values', () => {
  assert.equal(hostOf('https://Dl.Google.com:443/x'), 'dl.google.com');
  assert.equal(hostOf('update.googleapis.com.'), 'update.googleapis.com');
  assert.equal(hostOf('[2001:db8::1]:443'), '2001:db8::1');
  assert.equal(hostOfGroup('pm/https://github.com <null>'), 'github.com');
  assert.equal(hostOfGroup('dns_bootstrap/pm/https://family.cloudflare-dns.com <x>'),
               'family.cloudflare-dns.com');
});

test('annotation hash matches Chromium', () => {
  // Seen in a real Khoj 159 net log for clients2.google.com/time/1/current.
  assert.equal(annotationHash('network_time_component'), 46188932);
});

for (const cut of [false, true]) {
  test(`reads a ${cut ? 'cut short' : 'complete'} net log`, () => {
    const log = readNetLog(logText({cut}));
    assert.equal(log.complete, !cut);
    const names = new Map([[annotationHash('khoj_update_check'), 'khoj_update_check (Khoj)']]);
    const hosts = hostsFromNetLog(log, names);
    assert.deepEqual([...hosts.keys()].sort(), [
      'edgedl.me.gvt1.com', 'family.cloudflare-dns.com', 'github.com',
      'safebrowsing.googleapis.com', 'update.googleapis.com', 'www.google.com',
    ]);
    const github = hosts.get('github.com');
    assert.equal(github.requests, 1);
    assert.deepEqual([...github.paths],
                     ['/roshanasingh4/khoj-browser/releases/latest/download/update.json']);
    assert.equal(github.reasons.get('khoj_update_check (Khoj)'), 1);
    // Queries (which can hold keys) are never kept.
    assert.ok(![...hosts.get('safebrowsing.googleapis.com').paths].some((p) => p.includes('SECRET')));
    assert.equal(hosts.get('www.google.com').lookups, 1);
    assert.equal(hosts.get('www.google.com').connections, 1);
  });
}

test('the expected list explains hosts and paths', () => {
  const expected = JSON.parse(readFileSync(join(HERE, 'network_audit_expected.json'), 'utf8'));
  const hosts = hostsFromNetLog(readNetLog(logText()));
  let result = classify(hosts, expected);
  assert.deepEqual(result.unexpected, []);
  // www.google.com is only expected under /dl/ (component downloads).
  hosts.get('www.google.com').paths.add('/search');
  hosts.set('tracker.example.net', {host: 'tracker.example.net', requests: 1, lookups: 0,
    connections: 0, reasons: new Map(), paths: new Set(['/']), methods: new Set(), notes: new Set()});
  result = classify(hosts, expected);
  assert.deepEqual(result.unexpected.sort(), ['tracker.example.net', 'www.google.com']);
});

test('every expected rule is explained', () => {
  const expected = JSON.parse(readFileSync(join(HERE, 'network_audit_expected.json'), 'utf8'));
  for (const rule of expected.hosts) {
    assert.ok(rule.host || rule.suffix, JSON.stringify(rule));
    assert.ok(['khoj', 'chromium', 'test'].includes(rule.who), rule.host || rule.suffix);
    assert.ok(rule.why && rule.privacy, rule.host || rule.suffix);
    assert.ok(!/\u2014/.test(rule.why), 'no em dashes');
  }
});
