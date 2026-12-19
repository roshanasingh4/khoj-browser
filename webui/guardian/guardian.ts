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
}

interface Result {
  ok: boolean;
  retryAfterSeconds?: number;
}

const PIN = /^[0-9]{4,12}$/;
const EXTENSION_ID = /^[a-p]{32}$/;
const MAX_APPROVED = 100;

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

function showError(id: string, key: string, value?: string) {
  const el = $<HTMLParagraphElement>(id);
  const text = loadTimeData.getString(key);
  el.textContent = value === undefined ? text : text.replace('$1', value);
  el.hidden = false;
}

function hideError(id: string) {
  $<HTMLParagraphElement>(id).hidden = true;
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
  };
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
  $('saved').hidden = false;
}

// Checks a new PIN and its confirmation; shows an error and returns null if
// they are not usable.
function newPin(pinId: string, confirmId: string, errorId: string): string|null {
  const pin = $<HTMLInputElement>(pinId).value;
  if (!PIN.test(pin)) {
    showError(errorId, 'pinInvalid');
    return null;
  }
  if (pin !== $<HTMLInputElement>(confirmId).value) {
    showError(errorId, 'pinMismatch');
    return null;
  }
  hideError(errorId);
  return pin;
}

async function render() {
  const state = await sendWithPromise('getState') as State;
  $('organisation').hidden = !state.organisation;
  $('setup').hidden = state.hasPin;
  $('locked').hidden = !state.hasPin || state.unlocked;
  $('controls').hidden = !state.hasPin || !state.unlocked;
  $('dashboard').hidden = $('controls').hidden;
  $('change-form').hidden = true;
  $('saved').hidden = true;
  writeSettings(state.settings);
  if (!$('dashboard').hidden) {
    await renderDashboard();
  }
  if (!$('locked').hidden) {
    $<HTMLInputElement>('unlock-pin').value = '';
    if (state.retryAfterSeconds > 0) {
      showError('unlock-error', 'tryAgainIn', String(state.retryAfterSeconds));
    }
    $<HTMLInputElement>('unlock-pin').focus();
  } else if (!$('setup').hidden) {
    $<HTMLInputElement>('setup-pin').focus();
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
});

$('lock').addEventListener('click', async () => {
  await sendWithPromise('lock');
  await render();
});

$('change-pin').addEventListener('click', () => {
  const form = $<HTMLFormElement>('change-form');
  form.hidden = !form.hidden;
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
  $('saved').hidden = false;
});

$('remove-pin').addEventListener('click', async () => {
  if (!window.confirm(loadTimeData.getString('removePinConfirm'))) {
    return;
  }
  await sendWithPromise('removePin');
  await render();
});

$('extension-mode').hidden = !HAS_EXTENSIONS;
$('auto-install-row').hidden = !HAS_AUTO_INSTALL;
render();
