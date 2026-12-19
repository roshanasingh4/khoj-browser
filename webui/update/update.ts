// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://update: Khoj's own update check (docs/update-protocol.md). The
// browser side is UpdateHandler (browser/webui/khoj/khoj_update_handler.cc)
// and UpdateChecker (browser/khoj/khoj_update.cc).

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

type Status = 'notConfigured'|'idle'|'checking'|'upToDate'|'available'|
    'checkFailed'|'downloading'|'downloaded'|'downloadFailed';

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
}

const BUSY: Status[] = ['checking', 'downloading'];
let pollTimer = 0;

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
  }
  $('card-icon').dataset['kind'] = kind;
  $('status-title').textContent = title;
  $('status-detail').textContent = detail;

  const check = $<HTMLButtonElement>('check');
  check.hidden = state.status === 'notConfigured' ||
      ['available', 'downloading', 'downloaded'].includes(state.status);
  check.disabled = BUSY.includes(state.status);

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

  $('progress').hidden = state.status !== 'downloading';
  $('progress-fill').style.width = `${state.progress}%`;

  $('install').hidden = state.status !== 'downloaded';
  const steps = installSteps();
  $('install-steps').replaceChildren(...steps.map(key => {
    const item = document.createElement('li');
    item.textContent = text(key);
    return item;
  }));

  window.clearTimeout(pollTimer);
  if (BUSY.includes(state.status)) {
    pollTimer = window.setTimeout(refresh, 700);
  }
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
refresh();
