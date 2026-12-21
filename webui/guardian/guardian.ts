// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://guardian: set a PIN and change Khoj's protections. The browser side
// is GuardianHandler (browser/webui/khoj/khoj_guardian_handler.cc).

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

type ExtensionMode = 'all'|'approved'|'none';

interface Settings {
  familyFilter: boolean;
  allowIncognito: boolean;
  autoInstallUpdates?: boolean;
  extensionMode: ExtensionMode;
  approvedExtensions: string[];
  // Daily limit for sites that are not learning sites
  // (browser/khoj/khoj_time_limit.h).
  timeLimit?: TimeLimitSettings;
  // Eye care breaks (browser/khoj/khoj_eye_care.h): the default for
  // students, and whether they may turn reminders off.
  eyeCare?: EyeCareSettings;
}

interface EyeCareSettings {
  breakMinutes: number;  // 0 (off), 30, 45 or 60.
  locked: boolean;
}

interface TimeLimitSettings {
  enabled: boolean;
  weekdayMinutes: number;
  weekendMinutes: number;
}

// Today's state of the limit (TimeLimit::GetStatus()).
interface TimeLimitStatus {
  source?: 'none'|'guardian'|'school'|'schoolOff';
  active?: boolean;
  limitMinutes?: number;
  extraMinutes?: number;
  usedMinutes?: number;
  remainingMinutes?: number;
  weekdayMinutes?: number;
  weekendMinutes?: number;
}

// Link to a school or family dashboard (docs/dashboard-protocol.md).
interface Dashboard {
  linked: boolean;
  revoked: boolean;
  serverName: string;
  serverUrl: string;
  deviceName: string;
  suggestedDeviceName: string;
  lastReport: string;  // Localized date, or empty if never.
  // The dashboard has class sessions and school time (read only here).
  classroom?: boolean;
}

interface LinkResult {
  ok: boolean;
  // bad_url, code_invalid, network, rate_limited, server, locked.
  error?: string;
}

interface State {
  hasPin: boolean;
  unlocked: boolean;
  settings: Settings;
  retryAfterSeconds: number;
  organisation: boolean;
  timeLimit?: TimeLimitStatus;
}

interface Result {
  ok: boolean;
  retryAfterSeconds?: number;
}

// The guardian's own website lists (browser/khoj/khoj_site_rules.h).
interface SiteRequest {
  host: string;
  note: string;
  time: string;  // Localized.
  status: 'pending'|'approved'|'denied'|'expired';
  scope: ''|'today'|'always';
  toDashboard: boolean;
  blocked: boolean;
  student?: string;  // Name of the student who asked, if any.  // Still on the blocked list, so a decision matters.
}

interface Sites {
  ok: boolean;
  error?: string;  // locked, invalid, full.
  blocked: string[];
  allowed: Array<{host: string, scope: 'today'|'always'}>;
  requests: SiteRequest[];
  maxSites: number;
}

// Tracker and ad blocking (GuardianHandler::TrackersReply(),
// browser/khoj/khoj_trackers.h).
interface Trackers {
  enabled: boolean;
  source: 'default'|'guardianOff'|'school'|'schoolOff';
  blockedToday: number;
  allowedSites?: string[];
  maxSites?: number;
  error?: string;  // locked, school, invalid, full.
}

type SiteAction =
    'block'|'unblock'|'allowToday'|'allowAlways'|'deny'|'removeApproval';

const PIN = /^[0-9]{4,12}$/;
const EXTENSION_ID = /^[a-p]{32}$/;
const MAX_APPROVED = 100;
const PRESET_MINUTES = [30, 60, 90, 120, 180];
const MIN_LIMIT = 5;
const MAX_LIMIT = 720;

// Approved extension ids, kept in sync with the browser.
let approved: string[] = [];

// Android has no browser extensions, so the extension controls are hidden.
const HAS_EXTENSIONS = loadTimeData.getString('platform') !== 'android';
// Automatic install of Khoj updates (Windows only; khoj_update.h).
const HAS_AUTO_INSTALL =
    loadTimeData.getString('autoInstallSupported') === 'true';

function $<T extends HTMLElement>(id: string): T {
  const el = document.getElementById(id);
  if (!el) {
    throw new Error(`Missing #${id}`);
  }
  return el as T;
}

// Shows an element after a short gap if it is already shown, so a live
// region announces a repeated message ("Saved." twice) again.
function reveal(el: HTMLElement) {
  if (el.hidden) {
    el.hidden = false;
    return;
  }
  el.hidden = true;
  window.setTimeout(() => {
    el.hidden = false;
  }, 100);
}

// Fields name their error in aria-describedby; they are marked invalid while
// it shows.
function errorFields(id: string): NodeListOf<HTMLElement> {
  return document.querySelectorAll<HTMLElement>(`[aria-describedby~="${id}"]`);
}

function showError(id: string, key: string, value?: string) {
  const el = $<HTMLParagraphElement>(id);
  const text = loadTimeData.getString(key);
  el.textContent = value === undefined ? text : text.replace('$1', value);
  errorFields(id).forEach(field => field.setAttribute('aria-invalid', 'true'));
  reveal(el);
}

function hideError(id: string) {
  const el = $<HTMLParagraphElement>(id);
  el.hidden = true;
  // Hidden text in aria-describedby would still be read.
  el.textContent = '';
  errorFields(id).forEach(field => field.removeAttribute('aria-invalid'));
}

// Moves focus to a heading or control when the one that had it was hidden
// or redrawn, so keyboard and screen reader users keep their place.
function keepFocus(target: HTMLElement) {
  const active = document.activeElement as HTMLElement | null;
  if (!active || active === document.body || !active.isConnected ||
      active.closest('[hidden]') || (active as HTMLButtonElement).disabled) {
    target.focus();
  }
}

// "1 h 30 min", "45 min" (localized units).
function duration(minutes: number): string {
  const hours = Math.floor(minutes / 60);
  const rest = minutes % 60;
  const t = (key: string) => loadTimeData.getString(key);
  if (hours === 0) {
    return t('minutesShort').replace('$1', String(rest));
  }
  if (rest === 0) {
    return t('hoursShort').replace('$1', String(hours));
  }
  return t('hoursMinutesShort').replace('$1', String(hours))
      .replace('$2', String(rest));
}

// The minutes chosen in one of the two limit rows, or null if the custom
// value is not between 5 and 720.
function limitMinutes(row: 'weekday'|'weekend'): number|null {
  const choice = $<HTMLSelectElement>(`time-${row}`).value;
  if (choice !== 'custom') {
    return Number(choice);
  }
  const value = Number($<HTMLInputElement>(`time-${row}-custom`).value);
  return Number.isInteger(value) && value >= MIN_LIMIT && value <= MAX_LIMIT ?
      value : null;
}

function writeLimitRow(row: 'weekday'|'weekend', minutes: number) {
  const preset = PRESET_MINUTES.includes(minutes);
  $<HTMLSelectElement>(`time-${row}`).value = preset ? String(minutes) : 'custom';
  $<HTMLInputElement>(`time-${row}-custom`).value = String(minutes);
}

function renderLimitRows() {
  const on = $<HTMLInputElement>('time-limit-on').checked;
  const different = $<HTMLInputElement>('time-weekend-different').checked;
  $('time-limit-fields').hidden = !on;
  $('time-weekend-row').hidden = !different;
  for (const row of ['weekday', 'weekend'] as const) {
    $(`time-${row}-custom-row`).hidden =
        $<HTMLSelectElement>(`time-${row}`).value !== 'custom';
  }
}

// The guardian's time limit as shown, or the saved one if a custom value
// is not usable yet.
let savedTimeLimit: TimeLimitSettings =
    {enabled: false, weekdayMinutes: 60, weekendMinutes: 60};

function readTimeLimit(): TimeLimitSettings|null {
  const weekday = limitMinutes('weekday');
  const weekend = $<HTMLInputElement>('time-weekend-different').checked ?
      limitMinutes('weekend') : weekday;
  if (weekday === null || weekend === null) {
    return null;
  }
  return {enabled: $<HTMLInputElement>('time-limit-on').checked,
          weekdayMinutes: weekday, weekendMinutes: weekend};
}

function writeTimeLimit(limit: TimeLimitSettings) {
  savedTimeLimit = {...limit};
  $<HTMLInputElement>('time-limit-on').checked = limit.enabled;
  writeLimitRow('weekday', limit.weekdayMinutes);
  writeLimitRow('weekend', limit.weekendMinutes);
  $<HTMLInputElement>('time-weekend-different').checked =
      limit.weekendMinutes !== limit.weekdayMinutes;
  $('time-limit-error').hidden = true;
  renderLimitRows();
}

// Who sets the limit, and today's time on other sites.
function renderTimeLimitStatus(status: TimeLimitStatus) {
  const school = $('time-limit-school');
  const bySchool = status.source === 'school' || status.source === 'schoolOff';
  school.hidden = !bySchool;
  if (status.source === 'school') {
    const weekday = duration(status.weekdayMinutes || 0);
    const weekend = status.weekendMinutes ?
        duration(status.weekendMinutes) :
        loadTimeData.getString('timeLimitNoLimit');
    school.textContent = loadTimeData.getString('timeLimitSchool')
        .replace('$1', weekday).replace('$2', weekend);
  } else if (status.source === 'schoolOff') {
    school.textContent = loadTimeData.getString('timeLimitSchoolOff');
  }
  $<HTMLInputElement>('time-limit-on').disabled = bySchool;
  $<HTMLFieldSetElement>('time-limit-fields').disabled = bySchool;
  const today = $('time-limit-today');
  today.hidden = !status.active;
  if (status.active) {
    let line = loadTimeData.getString('timeLimitToday')
        .replace('$1', duration(status.usedMinutes || 0))
        .replace('$2', duration(status.limitMinutes || 0));
    if (status.extraMinutes) {
      line += ' ' + loadTimeData.getString('timeLimitExtraToday')
          .replace('$1', duration(status.extraMinutes));
    }
    today.textContent = line;
  }
}

async function saveTimeLimit() {
  renderLimitRows();
  $('time-limit-saved').hidden = true;
  const limit = readTimeLimit();
  $('time-limit-error').hidden = limit !== null;
  if (limit === null) {
    return;
  }
  savedTimeLimit = limit;
  await save();
  const state = await sendWithPromise('getState') as State;
  if (state.timeLimit) {
    renderTimeLimitStatus(state.timeLimit);
  }
  $('time-limit-saved').hidden = false;
}

function extensionMode(): ExtensionMode {
  const checked = document.querySelector<HTMLInputElement>(
      'input[name="extension-mode"]:checked');
  return (checked?.value as ExtensionMode | undefined) ?? 'all';
}

function readSettings(): Settings {
  return {
    familyFilter: $<HTMLInputElement>('family-filter').checked,
    allowIncognito: $<HTMLInputElement>('allow-incognito').checked,
    autoInstallUpdates: $<HTMLInputElement>('auto-install').checked,
    extensionMode: extensionMode(),
    approvedExtensions: [...approved],
    timeLimit: readTimeLimit() ?? savedTimeLimit,
    eyeCare: readEyeCare(),
  };
}

function readEyeCare(): EyeCareSettings {
  return {breakMinutes: Number($<HTMLSelectElement>('eye-break').value),
          locked: $<HTMLInputElement>('eye-lock').checked};
}

function writeEyeCare(eye: EyeCareSettings) {
  $<HTMLSelectElement>('eye-break').value = String(eye.breakMinutes);
  $<HTMLInputElement>('eye-lock').checked = eye.locked;
  renderEyeCare();
}

// Keeping reminders on means nothing while the default is off.
function renderEyeCare() {
  const off = $<HTMLSelectElement>('eye-break').value === '0';
  const lock = $<HTMLInputElement>('eye-lock');
  lock.disabled = off;
  if (off) {
    lock.checked = false;
  }
}

function renderApproved() {
  $('approved').hidden = !HAS_EXTENSIONS || extensionMode() !== 'approved';
  $('approved-empty').hidden = approved.length > 0;
  const list = $<HTMLUListElement>('approved-list');
  list.replaceChildren(...approved.map(id => {
    const item = document.createElement('li');
    const code = document.createElement('code');
    code.textContent = id;
    const remove = document.createElement('button');
    remove.type = 'button';
    remove.className = 'text danger';
    remove.textContent = loadTimeData.getString('approvedRemove');
    remove.setAttribute(
        'aria-label', `${loadTimeData.getString('approvedRemove')} ${id}`);
    remove.addEventListener('click', async () => {
      approved = approved.filter(other => other !== id);
      renderApproved();
      await save();
    });
    item.append(code, remove);
    return item;
  }));
}

function writeSettings(settings: Settings) {
  $<HTMLInputElement>('family-filter').checked = settings.familyFilter;
  $<HTMLInputElement>('allow-incognito').checked = settings.allowIncognito;
  $<HTMLInputElement>('auto-install').checked = !!settings.autoInstallUpdates;
  for (const radio of document.querySelectorAll<HTMLInputElement>(
           'input[name="extension-mode"]')) {
    radio.checked = radio.value === settings.extensionMode;
  }
  approved = [...settings.approvedExtensions];
  renderApproved();
  writeTimeLimit(settings.timeLimit ??
                 {enabled: false, weekdayMinutes: 60, weekendMinutes: 60});
  writeEyeCare(settings.eyeCare ?? {breakMinutes: 45, locked: false});
}

// Accepts an extension id or a Chrome Web Store link
// (https://chromewebstore.google.com/detail/<name>/<id>).
function parseExtensionId(input: string): string|null {
  const text = input.trim();
  if (EXTENSION_ID.test(text)) {
    return text;
  }
  try {
    const url = new URL(text);
    const storeHosts =
        ['chromewebstore.google.com', 'chrome.google.com'];
    if (url.protocol !== 'https:' || !storeHosts.includes(url.hostname)) {
      return null;
    }
    const id = url.pathname.split('/').find(part => EXTENSION_ID.test(part));
    return id ?? null;
  } catch {
    return null;
  }
}

async function save() {
  const result = await sendWithPromise('saveSettings', readSettings()) as Result;
  if (!result.ok) {
    await render();
    return;
  }
  reveal($('saved'));
}

// Checks a new PIN and its confirmation; shows an error and returns null if
// they are not usable.
function newPin(pinId: string, confirmId: string, errorId: string): string|null {
  const pin = $<HTMLInputElement>(pinId).value;
  if (!PIN.test(pin)) {
    showError(errorId, 'pinInvalid');
    $(pinId).focus();
    return null;
  }
  if (pin !== $<HTMLInputElement>(confirmId).value) {
    showError(errorId, 'pinMismatch');
    $(confirmId).focus();
    return null;
  }
  hideError(errorId);
  return pin;
}

// Students sharing this device (StudentsHandler, read only here).
interface StudentsState {
  students: Array<{id: string, name: string}>;
  active: {kind: 'device'|'student'|'nobody'|'guardian', name?: string};
}

async function renderStudents() {
  const state = await sendWithPromise('getStudents') as StudentsState;
  const count = state.students.length;
  let summary = count === 0 ? loadTimeData.getString('studentsNone') :
                              loadTimeData.getString('studentsCount')
                                  .replace('$1', String(count));
  if (state.active.kind === 'student' && state.active.name) {
    summary += ' · ' +
        loadTimeData.getString('studentsActive').replace('$1', state.active.name);
  } else if (state.active.kind === 'guardian') {
    summary += ' · ' + loadTimeData.getString('studentsActiveGuardian');
  }
  $('students-summary').textContent = summary;
  $('students-switch').hidden = count === 0;
}

async function render() {
  const state = await sendWithPromise('getState') as State;
  $('organisation').hidden = !state.organisation;
  $('setup').hidden = state.hasPin;
  $('locked').hidden = !state.hasPin || state.unlocked;
  $('controls').hidden = !state.hasPin || !state.unlocked;
  $('dashboard').hidden = $('controls').hidden;
  $('sites').hidden = $('controls').hidden;
  $('time-limit').hidden = $('controls').hidden;
  $('eye-care').hidden = $('controls').hidden;
  $('trackers').hidden = $('controls').hidden;
  // Students can switch even while the page is locked (Android has no
  // toolbar menu for it).
  $('students').hidden = !state.hasPin;
  $('time-limit-saved').hidden = true;
  $('change-form').hidden = true;
  $('change-pin').setAttribute('aria-expanded', 'false');
  $('saved').hidden = true;
  writeSettings(state.settings);
  renderTimeLimitStatus(state.timeLimit || {});
  if (!$('students').hidden) {
    await renderStudents();
  }
  if (!$('dashboard').hidden) {
    await renderDashboard();
    await renderSites(await sendWithPromise('getSites') as Sites);
  }
  if (!$('locked').hidden) {
    $<HTMLInputElement>('unlock-pin').value = '';
    if (state.retryAfterSeconds > 0) {
      showError('unlock-error', 'tryAgainIn', String(state.retryAfterSeconds));
    }
    $<HTMLInputElement>('unlock-pin').focus();
  } else if (!$('setup').hidden) {
    $<HTMLInputElement>('setup-pin').focus();
  } else {
    // Just unlocked: start at the controls.
    keepFocus($('controls-title'));
  }
  // Last, so focus has already moved to the controls.
  if (!$('trackers').hidden) {
    renderTrackers(await sendWithPromise('getTrackers') as Trackers);
  }
}

$('setup-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const pin = newPin('setup-pin', 'setup-confirm', 'setup-error');
  if (pin === null) {
    return;
  }
  // The first PIN keeps Khoj's default protections; they can be changed
  // right after, on the unlocked page.
  const defaults: Settings = {
    familyFilter: true,
    allowIncognito: false,
    extensionMode: 'all',
    approvedExtensions: [],
    timeLimit: {enabled: false, weekdayMinutes: 60, weekendMinutes: 60},
    eyeCare: {breakMinutes: 45, locked: false},
  };
  const result = await sendWithPromise('setPin', pin, defaults) as Result;
  if (!result.ok) {
    showError('setup-error', 'saveFailed');
    return;
  }
  await render();
});

$('unlock-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const pin = $<HTMLInputElement>('unlock-pin').value;
  const result = await sendWithPromise('unlock', pin) as Result;
  if (result.ok) {
    hideError('unlock-error');
    await render();
    return;
  }
  $<HTMLInputElement>('unlock-pin').value = '';
  if (result.retryAfterSeconds && result.retryAfterSeconds > 0) {
    showError('unlock-error', 'tryAgainIn', String(result.retryAfterSeconds));
  } else {
    showError('unlock-error', 'wrongPin');
  }
});

for (const id of ['family-filter', 'allow-incognito', 'auto-install']) {
  $<HTMLInputElement>(id).addEventListener('change', save);
}

for (const id of ['time-limit-on', 'time-weekday', 'time-weekend',
                  'time-weekend-different', 'time-weekday-custom',
                  'time-weekend-custom']) {
  $(id).addEventListener('change', saveTimeLimit);
}

for (const id of ['eye-break', 'eye-lock']) {
  $(id).addEventListener('change', async () => {
    renderEyeCare();
    await save();
  });
}

for (const radio of document.querySelectorAll<HTMLInputElement>(
         'input[name="extension-mode"]')) {
  radio.addEventListener('change', async () => {
    renderApproved();
    await save();
  });
}

$('approve-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const input = $<HTMLInputElement>('approve-input');
  const id = parseExtensionId(input.value);
  if (id === null) {
    showError('approve-error', 'extensionIdInvalid');
    return;
  }
  if (!approved.includes(id)) {
    if (approved.length >= MAX_APPROVED) {
      showError('approve-error', 'approvedLimit');
      return;
    }
    approved = [...approved, id].sort();
  }
  hideError('approve-error');
  input.value = '';
  renderApproved();
  await save();
});

async function renderDashboard() {
  const state = await sendWithPromise('getDashboard') as Dashboard;
  $('dashboard-revoked').hidden = !state.revoked;
  $('dashboard-linked').hidden = !state.linked;
  $('dashboard-form').hidden = state.linked;
  if (state.linked) {
    $('dashboard-name').textContent = state.serverName;
    $('dashboard-url').textContent = state.serverUrl;
    $('dashboard-device').textContent = state.deviceName;
    $('dashboard-last').textContent = state.lastReport ||
        loadTimeData.getString('dashboardNeverReported');
    $('dashboard-classroom').hidden = !state.classroom;
  } else {
    const device = $<HTMLInputElement>('dashboard-device-input');
    if (!device.value) {
      device.value = state.suggestedDeviceName;
    }
  }
}

const LINK_ERRORS: Record<string, string> = {
  bad_url: 'dashboardErrorUrl',
  code_invalid: 'dashboardErrorCode',
  network: 'dashboardErrorNetwork',
  rate_limited: 'dashboardErrorRateLimited',
};

$('dashboard-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const server = $<HTMLInputElement>('dashboard-server-input').value.trim();
  const code = $<HTMLInputElement>('dashboard-code-input').value.trim();
  const device = $<HTMLInputElement>('dashboard-device-input').value.trim();
  if (!server.startsWith('https://') && !server.startsWith('http://')) {
    showError('dashboard-error', 'dashboardErrorUrl');
    return;
  }
  if (!code || !device) {
    showError('dashboard-error', 'dashboardErrorMissing');
    return;
  }
  const button = $<HTMLButtonElement>('dashboard-link');
  button.disabled = true;
  try {
    const result =
        await sendWithPromise('linkDashboard', server, code, device) as
        LinkResult;
    if (!result.ok) {
      if (result.error === 'locked') {
        await render();
        return;
      }
      showError('dashboard-error',
                LINK_ERRORS[result.error ?? ''] ?? 'dashboardErrorServer');
      return;
    }
    hideError('dashboard-error');
    $<HTMLInputElement>('dashboard-code-input').value = '';
    await renderDashboard();
  } finally {
    button.disabled = false;
    // A disabled button loses focus; give it back (or move to the linked
    // details once the form is gone).
    keepFocus($('dashboard-form').hidden ? $('dashboard-title') : button);
  }
});

$('dashboard-unlink').addEventListener('click', async () => {
  if (!window.confirm(loadTimeData.getString('dashboardUnlinkConfirm'))) {
    return;
  }
  const result = await sendWithPromise('unlinkDashboard') as LinkResult;
  if (!result.ok) {
    await render();
    return;
  }
  await renderDashboard();
  keepFocus($('dashboard-server-input'));
});

$('lock').addEventListener('click', async () => {
  await sendWithPromise('lock');
  await render();
});

$('change-pin').addEventListener('click', () => {
  const form = $<HTMLFormElement>('change-form');
  form.hidden = !form.hidden;
  $('change-pin').setAttribute('aria-expanded', String(!form.hidden));
  if (!form.hidden) {
    $<HTMLInputElement>('change-pin-input').focus();
  }
});

$('change-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const pin = newPin('change-pin-input', 'change-confirm', 'change-error');
  if (pin === null) {
    return;
  }
  const result =
      await sendWithPromise('setPin', pin, readSettings()) as Result;
  if (!result.ok) {
    showError('change-error', 'saveFailed');
    return;
  }
  ($('change-form') as HTMLFormElement).reset();
  $('change-form').hidden = true;
  $('change-pin').setAttribute('aria-expanded', 'false');
  $('change-pin').focus();
  reveal($('saved'));
});

$('remove-pin').addEventListener('click', async () => {
  if (!window.confirm(loadTimeData.getString('removePinConfirm'))) {
    return;
  }
  await sendWithPromise('removePin');
  await render();
});

function siteButton(key: string, host: string, action: SiteAction,
                    danger = false): HTMLButtonElement {
  const button = document.createElement('button');
  button.type = 'button';
  button.className = danger ? 'text danger' : 'text';
  button.textContent = loadTimeData.getString(key);
  // "Unblock example.com", so each button makes sense on its own.
  button.setAttribute(
      'aria-label', `${loadTimeData.getString(key)} ${host}`);
  button.addEventListener('click', () => changeSite(action, host));
  return button;
}

function hostElement(host: string): HTMLElement {
  const el = document.createElement('span');
  el.className = 'mono site-host';
  el.textContent = host;
  return el;
}

const REQUEST_STATUS: Record<SiteRequest['status'], string> = {
  pending: 'requestPending',
  approved: 'requestApproved',
  denied: 'requestDenied',
  expired: 'requestExpired',
};

function renderSites(sites: Sites) {
  if (!sites.ok && sites.error === 'locked' && !sites.blocked) {
    return;
  }
  const blocked = sites.blocked || [];
  const allowed = sites.allowed || [];
  const requests = sites.requests || [];

  $('requests-group').hidden = requests.length === 0;
  $('requests-list').replaceChildren(...requests.map(request => {
    const item = document.createElement('li');
    const text = document.createElement('div');
    text.className = 'site-text';
    const meta = document.createElement('span');
    meta.className = 'site-meta';
    const via = request.toDashboard ? 'requestViaDashboard' : 'requestOnDevice';
    meta.textContent = `${loadTimeData.getString(REQUEST_STATUS[request.status])}` +
        ` · ${request.time} · ${loadTimeData.getString(via)}`;
    if (request.student) {
      meta.textContent += ' · ' +
          loadTimeData.getString('requestByStudent').replace('$1', request.student);
    }
    text.append(hostElement(request.host), meta);
    if (request.note) {
      const note = document.createElement('q');
      note.className = 'site-note';
      note.textContent = request.note;
      text.append(note);
    }
    item.append(text);
    if (request.status === 'pending' && request.blocked) {
      const buttons = document.createElement('div');
      buttons.className = 'site-buttons';
      buttons.append(
          siteButton('allowToday', request.host, 'allowToday'),
          siteButton('allowAlways', request.host, 'allowAlways'),
          siteButton('sayNo', request.host, 'deny', true));
      item.append(buttons);
    }
    return item;
  }));

  $('blocked-empty').hidden = blocked.length > 0;
  $('blocked-list').replaceChildren(...blocked.map(host => {
    const item = document.createElement('li');
    item.append(hostElement(host), siteButton('unblock', host, 'unblock', true));
    return item;
  }));

  $('allowed-empty').hidden = allowed.length > 0;
  $('allowed-list').replaceChildren(...allowed.map(site => {
    const item = document.createElement('li');
    const text = document.createElement('div');
    text.className = 'site-text';
    const meta = document.createElement('span');
    meta.className = 'site-meta';
    meta.textContent = loadTimeData.getString(
        site.scope === 'today' ? 'allowedToday' : 'allowedAlways');
    text.append(hostElement(site.host), meta);
    item.append(text, siteButton('removeAllowed', site.host, 'removeApproval',
                                 true));
    return item;
  }));
}

async function changeSite(action: SiteAction, host: string): Promise<boolean> {
  const sites = await sendWithPromise('changeSite', action, host) as Sites;
  if (sites.error === 'locked') {
    await render();
    return false;
  }
  // The lists are redrawn; remember where focus was to put it back.
  const list = (document.activeElement as HTMLElement | null)?.closest('ul');
  const buttons = list ? [...list.querySelectorAll('button')] : [];
  const index = buttons.indexOf(document.activeElement as HTMLButtonElement);
  renderSites(sites);
  if (list && index >= 0) {
    const left = [...list.querySelectorAll('button')];
    const heading = $(list.getAttribute('aria-labelledby')!);
    keepFocus(left[Math.min(index, left.length - 1)] ?? heading);
  }
  // Cleared first so a second "Saved." is announced too.
  const status = $('sites-status');
  status.textContent = '';
  if (!sites.error) {
    window.setTimeout(() => {
      status.textContent = loadTimeData.getString('saved');
    }, 100);
  }
  if (sites.error === 'full') {
    showError('block-error', 'sitesFull', String(sites.maxSites));
  } else if (sites.error === 'invalid') {
    showError('block-error', 'siteInvalid');
  }
  return !sites.error;
}

$('block-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const input = $<HTMLInputElement>('block-input');
  const value = input.value.trim();
  hideError('block-error');
  if (!value) {
    showError('block-error', 'siteInvalid');
    return;
  }
  if (await changeSite('block', value)) {
    input.value = '';
  }
});

function renderTrackers(t: Trackers) {
  const bySchool = t.source === 'school' || t.source === 'schoolOff';
  const school = $('trackers-school');
  school.hidden = !bySchool;
  school.textContent = bySchool ?
      loadTimeData.getString(
          t.source === 'school' ? 'trackersSchoolOn' : 'trackersSchoolOff') :
      '';
  const toggle = $<HTMLInputElement>('trackers-on');
  toggle.checked = t.enabled;
  toggle.disabled = bySchool;
  $('trackers-today').textContent =
      loadTimeData.getString(t.blockedToday === 1 ? 'trackersTodayOne' :
                                                    'trackersTodayMany')
          .replace('$1', t.blockedToday.toLocaleString(
              document.documentElement.lang || undefined));
  // Allowed sites matter only while blocking is on.
  $('trackers-sites').hidden = !t.enabled;
  const sites = t.allowedSites || [];
  $('trackers-empty').hidden = sites.length > 0;
  $('trackers-list').replaceChildren(...sites.map(host => {
    const item = document.createElement('li');
    const button = document.createElement('button');
    button.type = 'button';
    button.className = 'text danger';
    button.textContent = loadTimeData.getString('removeAllowed');
    button.setAttribute(
        'aria-label', `${loadTimeData.getString('removeAllowed')} ${host}`);
    button.addEventListener('click', () => changeTrackers('remove', host));
    item.append(hostElement(host), button);
    return item;
  }));
}

async function changeTrackers(action: 'on'|'off'|'allow'|'remove',
                              host = ''): Promise<boolean> {
  const t = await sendWithPromise('changeTrackers', action, host) as Trackers;
  if (t.error === 'locked') {
    await render();
    return false;
  }
  const list = $('trackers-list');
  const buttons = [...list.querySelectorAll('button')];
  const index = buttons.indexOf(document.activeElement as HTMLButtonElement);
  renderTrackers(t);
  if (index >= 0) {
    const left = [...list.querySelectorAll('button')];
    keepFocus(left[Math.min(index, left.length - 1)] ??
              $('trackers-allowed-title'));
  }
  const status = $('trackers-status');
  status.textContent = '';
  if (!t.error) {
    window.setTimeout(() => {
      status.textContent = loadTimeData.getString('saved');
    }, 100);
  }
  if (t.error === 'full') {
    showError('trackers-error', 'trackersAllowedFull', String(t.maxSites));
  } else if (t.error === 'invalid') {
    showError('trackers-error', 'siteInvalid');
  }
  return !t.error;
}

$('trackers-on').addEventListener('change', () => {
  changeTrackers($<HTMLInputElement>('trackers-on').checked ? 'on' : 'off');
});

$('trackers-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const input = $<HTMLInputElement>('trackers-input');
  const value = input.value.trim();
  hideError('trackers-error');
  if (!value) {
    showError('trackers-error', 'siteInvalid');
    return;
  }
  if (await changeTrackers('allow', value)) {
    input.value = '';
  }
});

$('extension-mode').hidden = !HAS_EXTENSIONS;
$('auto-install-row').hidden = !HAS_AUTO_INSTALL;
render();
