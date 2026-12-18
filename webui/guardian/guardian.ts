// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://guardian: set a PIN and change Khoj's protections. The browser side
// is GuardianHandler (browser/webui/khoj/khoj_guardian_handler.cc).

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

interface Settings {
  familyFilter: boolean;
  allowIncognito: boolean;
  allowExtensions: boolean;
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

function readSettings(): Settings {
  return {
    familyFilter: $<HTMLInputElement>('family-filter').checked,
    allowIncognito: $<HTMLInputElement>('allow-incognito').checked,
    allowExtensions: $<HTMLInputElement>('allow-extensions').checked,
  };
}

function writeSettings(settings: Settings) {
  $<HTMLInputElement>('family-filter').checked = settings.familyFilter;
  $<HTMLInputElement>('allow-incognito').checked = settings.allowIncognito;
  $<HTMLInputElement>('allow-extensions').checked = settings.allowExtensions;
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
  $('change-form').hidden = true;
  $('saved').hidden = true;
  writeSettings(state.settings);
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
  const defaults: Settings =
      {familyFilter: true, allowIncognito: false, allowExtensions: false};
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

for (const id of ['family-filter', 'allow-incognito', 'allow-extensions']) {
  $<HTMLInputElement>(id).addEventListener('change', async () => {
    const result =
        await sendWithPromise('saveSettings', readSettings()) as Result;
    if (!result.ok) {
      await render();
      return;
    }
    $('saved').hidden = false;
  });
}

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

render();
