// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://exam: exam mode (ExamHandler, browser/webui/khoj/khoj_exam_handler.cc;
// docs/adr/0025-exam-mode.md). Shows the running exam's time left and the
// forms to finish it, the finish screen, and, while no exam runs, starting
// an exam file and making one. Exam files are made here with WebCrypto:
// nothing about making one reaches the browser or leaves the device. The
// format is in docs/exam-file.md.

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

interface ExamResult {
  title: string;
  reason: 'time'|'quitCode'|'guardian';
  startedAt: number;
  endedAt: number;
  leftCount: number;
}

interface ExamState {
  active: boolean;
  title?: string;
  startUrl?: string;
  sites?: string[];
  startedAt?: number;
  endsAt?: number;
  remainingSeconds?: number;
  leftCount?: number;
  configKey?: string;
  retryAfterSeconds?: number;
  result?: ExamResult;
  hasPin: boolean;
  pinRetryAfterSeconds: number;
}

interface ExamSummary {
  title: string;
  startUrl: string;
  sites: string[];
  durationMinutes: number;
  endTime?: number;
  endsAt: number;
  allowPrinting: boolean;
  clearSiteData: boolean;
  configKey: string;
}

interface Reply {
  ok: boolean;
  error?: string;
  retryAfterSeconds?: number;
  exam?: ExamSummary;
}

const ANDROID = loadTimeData.getString('platform') === 'android';
const LOCALE = loadTimeData.getString('language') === 'hi' ? 'hi-IN' : 'en-IN';
// As khoj_exam.h.
const MAX_FILE_BYTES = 64 * 1024;
const MIN_MINUTES = 5;
const MAX_MINUTES = 300;
const MAX_SITES = 100;
const MAX_TITLE = 120;
const ITERATIONS = 200000;

const FILE_ERRORS: Record<string, string> = {
  too_large: 'errTooLarge',
  not_json: 'errNotJson',
  version: 'errVersion',
  unknown_key: 'errUnknownKey',
  title: 'errTitle',
  start_url: 'errStartUrl',
  sites: 'errSites',
  duration: 'errDuration',
  end_time: 'errEndTime',
  ended: 'errEnded',
  quit_code: 'errQuitCode',
  options: 'errOptions',
  running: 'errRunning',
};

let state: ExamState|null = null;
let chosenText = '';
let madeFile: {name: string, text: string}|null = null;
let ticks = 0;
let announced = new Set<number>();

function $<T extends HTMLElement>(id: string): T {
  const el = document.getElementById(id);
  if (!el) {
    throw new Error(`Missing #${id}`);
  }
  return el as T;
}

function text(key: string, ...subs: Array<string|number>): string {
  let value = loadTimeData.getString(key);
  subs.forEach((sub, i) => {
    value = value.replace(`$${i + 1}`, String(sub));
  });
  return value;
}

function showError(id: string, message: string) {
  const el = $(id);
  el.textContent = message;
  el.hidden = !message;
}

function invalid(input: HTMLElement, bad: boolean) {
  if (bad) {
    input.setAttribute('aria-invalid', 'true');
  } else {
    input.removeAttribute('aria-invalid');
  }
}

function formatTime(ms: number): string {
  return new Intl.DateTimeFormat(LOCALE, {hour: 'numeric', minute: '2-digit'})
      .format(new Date(ms));
}

function formatDateTime(ms: number): string {
  return new Intl.DateTimeFormat(LOCALE, {dateStyle: 'medium', timeStyle: 'short'})
      .format(new Date(ms));
}

function formatClock(seconds: number): string {
  const s = Math.max(0, Math.floor(seconds));
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  const sec = s % 60;
  const two = (n: number) => String(n).padStart(2, '0');
  return h > 0 ? `${h}:${two(m)}:${two(sec)}` : `${two(m)}:${two(sec)}`;
}

function leftCountText(count: number): string {
  if (count === 0) {
    return text('leftNone');
  }
  return count === 1 ? text('leftOne') : text('leftMany', count);
}

function retryText(seconds: number): string {
  return text('retryWait', Math.max(1, seconds));
}

// ------------------------------------------------------------ the views

function render() {
  if (!state) {
    return;
  }
  const active = state.active;
  $('running').hidden = !active;
  $('finish').hidden = !active;
  $('start').hidden = active;
  $('make').hidden = active;
  $('result').hidden = active || !state.result;
  if (active) {
    renderRunning();
  } else if (state.result) {
    renderResult(state.result);
  }
}

function renderRunning() {
  if (!state) {
    return;
  }
  $('running-exam').textContent = state.title || '';
  $('ends-at').textContent = state.endsAt ? formatTime(state.endsAt) : '';
  $('left-count').textContent = leftCountText(state.leftCount || 0);
  const link = $<HTMLAnchorElement>('open-test');
  link.href = state.startUrl || '#';
  // On a computer the test opens next to this tab, which keeps the clock.
  if (!ANDROID) {
    link.target = '_blank';
  }
  $('pin-toggle-row').hidden = !state.hasPin;
  if (!state.hasPin) {
    $('pin-form').hidden = true;
  }
  const blocked = new URLSearchParams(location.search).get('blocked');
  const notice = $('blocked-notice');
  if (new URLSearchParams(location.search).has('blocked')) {
    notice.textContent =
        blocked ? text('blockedNotice', blocked) : text('blockedNoticeGeneric');
    notice.hidden = false;
  }
  updateClock();
}

function remainingSeconds(): number {
  if (!state || !state.endsAt) {
    return 0;
  }
  return Math.max(0, Math.round((state.endsAt - Date.now()) / 1000));
}

function updateClock() {
  const left = remainingSeconds();
  const clock = $('time-left');
  clock.textContent = formatClock(left);
  clock.dataset['ending'] = String(left <= 5 * 60);
  // Screen readers hear the time at 10, 5 and 1 minutes left, not every
  // second.
  for (const minutes of [10, 5, 1]) {
    if (left <= minutes * 60 && left > minutes * 60 - 30 && !announced.has(minutes)) {
      announced.add(minutes);
      $('announce').textContent = minutes === 1 ? text('announceOneMinute') :
                                                  text('announceMinutes', minutes);
    }
  }
}

function renderResult(result: ExamResult) {
  const title = $('result-title');
  title.textContent =
      text(result.reason === 'time' ? 'resultTitleTime' : 'resultTitleEnded');
  const count = result.leftCount;
  $('result-left').textContent = count === 0 ? text('resultLeftNone') :
      count === 1 ? text('resultLeftOne') : text('resultLeftMany', count);
  $('result-exam').textContent = result.title;
  $('result-started').textContent = formatDateTime(result.startedAt);
  $('result-ended').textContent = formatDateTime(result.endedAt);
  $('result-by').textContent = text(
      result.reason === 'time' ? 'endedByTime' :
      result.reason === 'quitCode' ? 'endedByQuitCode' : 'endedByGuardian');
}

async function refresh(focusResult = false) {
  try {
    const wasActive = state?.active;
    state = await sendWithPromise('getExamState') as ExamState;
    $('load-error').hidden = true;
    render();
    if ((focusResult || wasActive) && !state.active && state.result) {
      $('result-title').focus();
    }
  } catch {
    $('load-error').hidden = false;
  }
}

function onTick() {
  if (!state) {
    return;
  }
  ++ticks;
  if (state.active) {
    updateClock();
    // The browser ends the exam on time; ask it again once the time is up,
    // and every few seconds for the "left the window" count.
    if (remainingSeconds() === 0 || ticks % 5 === 0) {
      refresh();
    }
  }
}

// ------------------------------------------------------- finishing early

$('code-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const input = $<HTMLInputElement>('quit-code');
  if (!input.value) {
    invalid(input, true);
    showError('code-error', text('wrongCode'));
    input.focus();
    return;
  }
  const reply = await sendWithPromise('finishWithCode', input.value) as Reply;
  input.value = '';
  if (reply.ok) {
    invalid(input, false);
    showError('code-error', '');
    await refresh(true);
    return;
  }
  invalid(input, true);
  showError('code-error', reply.error === 'retry' ? retryText(reply.retryAfterSeconds || 0) :
                          reply.error === 'wrong_code' ?
                          (reply.retryAfterSeconds ? retryText(reply.retryAfterSeconds) :
                                                     text('wrongCode')) :
                          text('finishFailed'));
  input.focus();
  if (reply.error === 'not_running') {
    refresh();
  }
});

$('pin-toggle').addEventListener('click', () => {
  const form = $('pin-form');
  form.hidden = !form.hidden;
  $('pin-toggle').setAttribute('aria-expanded', String(!form.hidden));
  if (!form.hidden) {
    $('guardian-pin').focus();
  }
});

$('pin-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const input = $<HTMLInputElement>('guardian-pin');
  const reply = await sendWithPromise('finishWithPin', input.value) as Reply;
  input.value = '';
  if (reply.ok) {
    invalid(input, false);
    showError('pin-error', '');
    await refresh(true);
    return;
  }
  invalid(input, true);
  showError('pin-error', reply.error === 'retry' || (reply.retryAfterSeconds || 0) > 0 ?
                         retryText(reply.retryAfterSeconds || 0) :
                         reply.error === 'wrong_pin' ? text('wrongPin') :
                                                       text('finishFailed'));
  input.focus();
});

$('result-done').addEventListener('click', async () => {
  await sendWithPromise('clearExamResult');
  await refresh();
  $('exam-file').focus();
});

// ------------------------------------------------------- starting a file

function resetStart() {
  chosenText = '';
  $('confirm').hidden = true;
  $<HTMLInputElement>('exam-file').value = '';
  showError('start-error', '');
}

function fileError(key: string) {
  const input = $('exam-file');
  invalid(input, true);
  showError('file-error', text(key));
  $('confirm').hidden = true;
  chosenText = '';
}

// The exact text of the file, or null. Exam files are UTF-8 without a byte
// order mark, so the text is the file's bytes and its hash is the exam key.
async function readExamFile(file: File): Promise<string|null> {
  if (file.size > MAX_FILE_BYTES) {
    fileError('errTooLarge');
    return null;
  }
  let bytes: Uint8Array;
  try {
    bytes = new Uint8Array(await file.arrayBuffer());
  } catch {
    fileError('errRead');
    return null;
  }
  if (bytes[0] === 0xef && bytes[1] === 0xbb && bytes[2] === 0xbf) {
    fileError('errNotJson');
    return null;
  }
  try {
    return new TextDecoder('utf-8', {fatal: true, ignoreBOM: true}).decode(bytes);
  } catch {
    fileError('errNotJson');
    return null;
  }
}

function showSummary(exam: ExamSummary) {
  $('sum-title').textContent = exam.title;
  $('sum-start').textContent = exam.startUrl;
  $('sum-sites').textContent =
      exam.sites.length ? exam.sites.join(', ') : text('summarySitesNone');
  const minutes = Math.max(1, Math.round((exam.endsAt - Date.now()) / 60000));
  $('sum-ends').textContent = text('summaryEndsValue', formatTime(exam.endsAt), minutes);
  $('sum-print').textContent = text(exam.allowPrinting ? 'printAllowed' : 'printNotAllowed');
  $('sum-data').textContent = text(exam.clearSiteData ? 'dataCleared' : 'dataKept');
  $('sum-key').textContent = exam.configKey;
  $('confirm').hidden = false;
  $('confirm-title').focus();
}

$('exam-file').addEventListener('change', async () => {
  const input = $<HTMLInputElement>('exam-file');
  invalid(input, false);
  showError('file-error', '');
  showError('start-error', '');
  const file = input.files?.[0];
  if (!file) {
    $('confirm').hidden = true;
    return;
  }
  const fileText = await readExamFile(file);
  if (fileText === null) {
    return;
  }
  const reply = await sendWithPromise('checkExamFile', fileText) as Reply;
  if (!reply.ok || !reply.exam) {
    fileError(FILE_ERRORS[reply.error || ''] || 'errNotJson');
    return;
  }
  chosenText = fileText;
  showSummary(reply.exam);
});

$('cancel-start').addEventListener('click', () => {
  resetStart();
  $('exam-file').focus();
});

$('start-exam').addEventListener('click', async () => {
  if (!chosenText) {
    return;
  }
  const reply = await sendWithPromise('startExam', chosenText) as Reply;
  if (!reply.ok) {
    showError('start-error', text(FILE_ERRORS[reply.error || ''] || 'errNotJson'));
    return;
  }
  resetStart();
  announced = new Set();
  await refresh();
  $('running-title').setAttribute('tabindex', '-1');
  $('running-title').focus();
});

// --------------------------------------------------------- making a file

// A site name as Khoj's C++ accepts it (NormalizeSiteHost in
// khoj_site_rules.cc): lower case, international names as xn--, at least
// two labels, not an IP address. Accepts an address too. Null if invalid.
function normalizeHost(input: string): string|null {
  const value = input.trim();
  if (!value || value.length > 2048) {
    return null;
  }
  let url: URL;
  try {
    url = new URL(value.includes('://') ? value : `https://${value}`);
  } catch {
    return null;
  }
  if (url.protocol !== 'https:' && url.protocol !== 'http:') {
    return null;
  }
  const host = url.hostname.replace(/\.$/, '');
  if (host.length < 3 || host.length > 253 || !host.includes('.') ||
      host.startsWith('.') || host.includes('..') || !/^[a-z0-9.-]+$/.test(host) ||
      /^\d+(\.\d+){3}$/.test(host) || host.startsWith('[')) {
    return null;
  }
  return host;
}

function normalizeSite(input: string): string|null {
  const value = input.trim().toLowerCase();
  if (value.startsWith('*.')) {
    const host = normalizeHost(value.slice(2));
    return host ? `*.${host}` : null;
  }
  return normalizeHost(value);
}

function base64(bytes: Uint8Array): string {
  let binary = '';
  for (const b of bytes) {
    binary += String.fromCharCode(b);
  }
  return btoa(binary);
}

async function sha256Hex(textValue: string): Promise<string> {
  const digest = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(textValue));
  return [...new Uint8Array(digest)].map(b => b.toString(16).padStart(2, '0')).join('');
}

async function hashQuitCode(code: string, salt: BufferSource): Promise<Uint8Array> {
  const key = await crypto.subtle.importKey(
      'raw', new TextEncoder().encode(code), 'PBKDF2', false, ['deriveBits']);
  const bits = await crypto.subtle.deriveBits(
      {name: 'PBKDF2', hash: 'SHA-256', salt, iterations: ITERATIONS}, key, 256);
  return new Uint8Array(bits);
}

function fileName(title: string): string {
  const slug = title.toLowerCase().normalize('NFKD').replace(/[^a-z0-9]+/g, '-')
                   .replace(/^-+|-+$/g, '').slice(0, 60);
  return `${slug || 'exam'}.khojexam`;
}

function download(name: string, content: string) {
  const blob = new Blob([content], {type: 'application/json'});
  const url = URL.createObjectURL(blob);
  const link = document.createElement('a');
  link.href = url;
  link.download = name;
  document.body.append(link);
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(url), 10000);
}

// Checks the form; shows each problem under its field. The exam file's
// fields in the order docs/exam-file.md lists them, or null.
function readMakeForm(): Record<string, unknown>|null {
  const errors: Array<[string, HTMLElement, string]> = [];
  const nameInput = $<HTMLInputElement>('make-name');
  const title = nameInput.value.replace(/\s+/g, ' ').trim();
  if (!title || title.length > MAX_TITLE) {
    errors.push(['make-name-error', nameInput, text('makeErrTitle')]);
  }

  const startInput = $<HTMLInputElement>('make-start');
  let startUrl = '';
  try {
    const url = new URL(startInput.value.trim());
    if (url.protocol === 'https:' && !url.username && !url.password &&
        normalizeHost(url.hostname) === url.hostname.replace(/\.$/, '')) {
      startUrl = url.href;
    }
  } catch {
    // Reported below.
  }
  if (!startUrl) {
    errors.push(['make-start-error', startInput, text('makeErrStart')]);
  }

  const sitesInput = $<HTMLTextAreaElement>('make-sites');
  const sites: string[] = [];
  for (const line of sitesInput.value.split(/[\n,]/)) {
    if (!line.trim()) {
      continue;
    }
    const site = normalizeSite(line);
    if (!site) {
      errors.push(['make-sites-error', sitesInput, text('makeErrSites', line.trim())]);
      break;
    }
    if (!sites.includes(site)) {
      sites.push(site);
    }
  }
  if (sites.length > MAX_SITES) {
    errors.push(['make-sites-error', sitesInput, text('makeErrSitesMany')]);
  }

  const durationInput = $<HTMLInputElement>('make-duration');
  const endInput = $<HTMLInputElement>('make-end');
  const durationText = durationInput.value.trim();
  const duration = Number(durationText);
  let endTime = '';
  if (endInput.value) {
    const end = new Date(endInput.value);
    if (isNaN(end.getTime()) || end.getTime() <= Date.now()) {
      errors.push(['make-duration-error', endInput, text('makeErrEnd')]);
    } else {
      endTime = end.toISOString().replace(/\.\d{3}Z$/, 'Z');
    }
  }
  const durationOk = durationText === '' ? !!endInput.value :
      Number.isInteger(duration) && duration >= MIN_MINUTES && duration <= MAX_MINUTES;
  if (!durationOk) {
    errors.push(['make-duration-error', durationInput, text('makeErrDuration')]);
  }

  const codeInput = $<HTMLInputElement>('make-code');
  const confirmInput = $<HTMLInputElement>('make-confirm');
  const code = codeInput.value;
  if (code.length < 4 || code.length > 32) {
    errors.push(['make-code-error', codeInput, text('makeErrCode')]);
  } else if (code !== confirmInput.value) {
    errors.push(['make-code-error', confirmInput, text('makeErrConfirm')]);
  }

  for (const id of ['make-name-error', 'make-start-error', 'make-sites-error',
                    'make-duration-error', 'make-code-error', 'make-error']) {
    showError(id, '');
  }
  for (const input of [nameInput, startInput, sitesInput, durationInput, endInput,
                       codeInput, confirmInput]) {
    invalid(input, false);
  }
  for (const [id, input, message] of errors) {
    if ($(id).hidden) {
      showError(id, message);
    }
    invalid(input, true);
  }
  if (errors.length) {
    errors[0][1].focus();
    return null;
  }
  const exam: Record<string, unknown> = {
    khojExam: 1,
    title,
    startUrl,
    allowedSites: sites,
  };
  if (durationText !== '') {
    exam['durationMinutes'] = duration;
  }
  if (endTime) {
    exam['endTime'] = endTime;
  }
  exam['code'] = code;
  exam['allowPrinting'] = $<HTMLInputElement>('make-print').checked;
  exam['clearSiteData'] = $<HTMLInputElement>('make-clear').checked;
  return exam;
}

$('make-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const exam = readMakeForm();
  if (!exam) {
    return;
  }
  const button = $<HTMLButtonElement>('make-submit');
  button.disabled = true;
  try {
    const code = String(exam['code']);
    delete exam['code'];
    const salt = crypto.getRandomValues(new Uint8Array(16));
    const hash = await hashQuitCode(code, salt);
    const ordered: Record<string, unknown> = {};
    for (const key of ['khojExam', 'title', 'startUrl', 'allowedSites',
                       'durationMinutes', 'endTime']) {
      if (key in exam) {
        ordered[key] = exam[key];
      }
    }
    ordered['quitCode'] = {
      algorithm: 'PBKDF2-SHA256',
      iterations: ITERATIONS,
      salt: base64(salt),
      hash: base64(hash),
    };
    ordered['allowPrinting'] = exam['allowPrinting'];
    ordered['clearSiteData'] = exam['clearSiteData'];
    const fileText = JSON.stringify(ordered, null, 2) + '\n';
    const name = fileName(String(ordered['title']));
    madeFile = {name, text: fileText};
    download(name, fileText);
    $<HTMLInputElement>('made-key').value = await sha256Hex(fileText);
    $('made-explain').textContent = text('madeExplain', name);
    $('copy-status').textContent = '';
    $<HTMLInputElement>('make-code').value = '';
    $<HTMLInputElement>('make-confirm').value = '';
    $('made').hidden = false;
    $('made-title').focus();
  } catch {
    showError('make-error', text('makeErrFailed'));
  } finally {
    button.disabled = false;
  }
});

$('save-again').addEventListener('click', () => {
  if (madeFile) {
    download(madeFile.name, madeFile.text);
  }
});

$('copy-key').addEventListener('click', async () => {
  const status = $('copy-status');
  status.textContent = '';
  try {
    await navigator.clipboard.writeText($<HTMLInputElement>('made-key').value);
    setTimeout(() => {
      status.textContent = text('copied');
    }, 100);
  } catch {
    setTimeout(() => {
      status.textContent = text('copyFailed');
    }, 100);
  }
});

refresh();
setInterval(onTick, 1000);
