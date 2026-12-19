// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://update: Khoj's own update check (docs/update-protocol.md). The
// browser side is UpdateHandler (browser/webui/khoj/khoj_update_handler.cc)
// and UpdateChecker (browser/khoj/khoj_update.cc).

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

type Status = 'notConfigured'|'idle'|'checking'|'upToDate'|'available'|
    'checkFailed'|'downloading'|'downloaded'|'downloadFailed'|'installing'|
    'restartRequired'|'installFailed';

// Automatic install for schools (docs/adr/0020-automatic-install-for-schools.md).
interface AutoInstall {
  supported: boolean;
  setting: 'off'|'guardian'|'school'|'schoolOff';
  eligibility: 'eligible'|'noDownload'|'sameChromium'|'notPerUser'|
      'unsupported';
  restartVersion: string;
  nextRetry: string;
  log: Array<{time: string, code: string}>;
}

interface State {
  status: Status;
  currentVersion: string;
  lastChecked: string;
  progress: number;
  version?: string;
  released?: string;
  notesUrl?: string;
  critical?: boolean;
  canDownload?: boolean;
  sizeMb?: number;
  fileName: string;
  autoInstall?: AutoInstall;
}

const BUSY: Status[] = ['checking', 'downloading', 'installing'];
let pollTimer = 0;
// The last quarter of progress read out (25, 50, 75).
let announcedQuarter = 0;

function $<T extends HTMLElement>(id: string): T {
  const el = document.getElementById(id);
  if (!el) {
    throw new Error(`Missing #${id}`);
  }
  return el as T;
}

function text(key: string, ...values: string[]): string {
  let out = loadTimeData.getString(key);
  values.forEach((value, i) => {
    out = out.replace(`$${i + 1}`, value);
  });
  return out;
}

function setText(el: HTMLElement, value: string) {
  if (el.textContent !== value) {
    el.textContent = value;
  }
}

function installSteps(): string[] {
  if (/Mac/i.test(navigator.platform)) {
    return ['installMac1', 'installMac2', 'installMac3'];
  }
  if (/Linux/i.test(navigator.platform)) {
    return ['installLinux1', 'installLinux2', 'installLinux3'];
  }
  return ['installWin1', 'installWin2', 'installWin3'];
}

function render(state: State) {
  const hadFocus = document.activeElement as HTMLElement | null;
  let kind = 'idle';
  let title = '';
  let detail = state.lastChecked ? text('lastChecked', state.lastChecked) : '';
  const available = state.version ?? '';
  switch (state.status) {
    case 'notConfigured':
      title = text('notConfiguredTitle');
      detail = text('notConfiguredDetail');
      break;
    case 'idle':
      title = text('idleTitle');
      break;
    case 'checking':
      kind = 'busy';
      title = text('checkingTitle');
      break;
    case 'upToDate':
      kind = 'ok';
      title = text('upToDateTitle');
      break;
    case 'available':
      kind = 'new';
      title = text(state.critical ? 'criticalTitle' : 'availableTitle',
                   available);
      detail = state.canDownload ? text('availableDetail', available) :
                                   text('noDownloadDetail');
      break;
    case 'downloading':
      kind = 'busy';
      title = text('downloadingTitle', available);
      detail = text('downloadingDetail');
      break;
    case 'downloaded':
      kind = 'ok';
      title = text('downloadedTitle', available);
      detail = text('downloadedDetail', state.fileName);
      break;
    case 'checkFailed':
      kind = 'error';
      title = text('checkFailedTitle');
      detail = text('checkFailedDetail');
      break;
    case 'downloadFailed':
      kind = 'error';
      title = text('downloadFailedTitle');
      detail = text('downloadFailedDetail');
      break;
    case 'installing':
      kind = 'busy';
      title = text('installingTitle', available);
      detail = text('installingDetail');
      break;
    case 'restartRequired':
      kind = 'ok';
      title = text('restartTitle');
      detail = text(
          'restartDetail', state.autoInstall?.restartVersion || available);
      break;
    case 'installFailed':
      kind = 'error';
      title = text('installFailedTitle');
      detail = text('installFailedDetail', state.autoInstall?.nextRetry ?? '');
      break;
  }
  renderAutoInstall(state);
  $('card-icon').dataset['kind'] = kind;
  // The page polls while busy; text is only replaced when it changes, so the
  // live region is not read out again on every poll.
  setText($('status-title'), title);
  setText($('status-detail'), detail);

  const check = $<HTMLButtonElement>('check');
  check.hidden = state.status === 'notConfigured' ||
      ['available', 'downloading', 'downloaded', 'installing',
       'restartRequired'].includes(state.status);
  check.disabled = BUSY.includes(state.status);
  check.textContent =
      text(state.status === 'installFailed' ? 'tryNow' : 'checkNow');
  $('restart').hidden = state.status !== 'restartRequired';

  const download = $<HTMLButtonElement>('download');
  download.hidden = !state.canDownload ||
      !['available', 'downloadFailed'].includes(state.status);
  download.textContent = state.status === 'downloadFailed' ?
      text('tryAgain') :
      text('download', String(state.sizeMb ?? 0));

  $('show').hidden = state.status !== 'downloaded';
  const notes = $<HTMLAnchorElement>('notes');
  notes.hidden = !state.notesUrl;
  if (state.notesUrl) {
    notes.href = state.notesUrl;
  }

  const busy = ['downloading', 'installing'].includes(state.status);
  $('progress').hidden = !busy;
  $('progress').setAttribute('aria-valuenow', String(state.progress));
  $('progress-fill').style.width = `${state.progress}%`;
  const quarter = busy ? Math.floor(state.progress / 25) : 0;
  if (quarter > announcedQuarter && quarter < 4) {
    $('progress-live').textContent = text('progressDone', String(quarter * 25));
  } else if (!busy) {
    $('progress-live').textContent = '';
  }
  announcedQuarter = quarter;

  $('install').hidden = state.status !== 'downloaded';
  const steps = installSteps();
  $('install-steps').replaceChildren(...steps.map(key => {
    const item = document.createElement('li');
    item.textContent = text(key);
    return item;
  }));

  // A button that was focused may now be hidden or disabled; keep focus on
  // the card so keyboard users do not lose their place.
  if (hadFocus?.closest('.actions') &&
      (hadFocus.hidden || (hadFocus as HTMLButtonElement).disabled ||
       document.activeElement !== hadFocus)) {
    const next = [...document.querySelectorAll<HTMLElement>('.actions > *')]
        .find(el => !el.hidden && !(el as HTMLButtonElement).disabled);
    (next ?? $('status-title')).focus();
  }

  window.clearTimeout(pollTimer);
  if (BUSY.includes(state.status)) {
    pollTimer = window.setTimeout(refresh, 700);
  }
}

// The note on who turned on automatic install, why this update is manual,
// and the log of failed attempts.
function renderAutoInstall(state: State) {
  const auto = state.autoInstall;
  const on = !!auto && (auto.setting === 'school' || auto.setting === 'guardian');
  let note = '';
  if (auto?.supported) {
    if (auto.setting === 'school') {
      note = text('autoSchool');
    } else if (auto.setting === 'guardian') {
      note = text('autoGuardian');
    } else if (auto.setting === 'schoolOff') {
      note = text('autoSchoolOff');
    }
    if (on && state.status === 'available') {
      if (auto.eligibility === 'sameChromium') {
        note += ' ' + text('autoSameChromium');
      } else if (auto.eligibility === 'notPerUser') {
        note += ' ' + text('autoNotPerUser');
      }
    }
  }
  $('auto-note').hidden = !note;
  $('auto-note').textContent = note;

  const log = auto?.log ?? [];
  $('log').hidden = log.length === 0;
  $('log-list').replaceChildren(...[...log].reverse().map(entry => {
    const item = document.createElement('li');
    const [code, number] = entry.code.split(':');
    const key = `log${code}`;
    const message = loadTimeData.valueExists(key) ?
        text(key, number ?? '') : entry.code;
    item.textContent = `${entry.time}: ${message}`;
    return item;
  }));
}

async function send(message: string) {
  render(await sendWithPromise(message) as State);
}

function refresh() {
  return send('getStatus');
}

$('version').textContent = text(
    'versionLine', loadTimeData.getString('currentVersion'),
    loadTimeData.getString('chromiumVersion'));
$('check').addEventListener('click', () => send('checkNow'));
$('download').addEventListener('click', () => send('download'));
$('show').addEventListener('click', () => send('showInFolder'));
$('restart').addEventListener('click', () => send('restart'));
refresh();
// The browser re-reads the automatic install setting when the page opens.
window.setTimeout(refresh, 1500);
