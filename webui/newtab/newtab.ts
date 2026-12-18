// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Khoj new-tab page (khoj://newtab).
//
// Values that come from the browser (search URL, default shortcuts) are read
// from `loadTimeData`, which Chromium's WebUI framework provides. The local
// dev server (webui/dev) maps this import to a mock with the same API.

import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

interface Shortcut {
  name: string;
  url: string;
}

const STORAGE_KEY = 'khoj.shortcuts.v1';
const MAX_SHORTCUTS = 12;

function $<T extends HTMLElement>(id: string): T {
  const el = document.getElementById(id);
  if (!el) {
    throw new Error(`Missing element #${id}`);
  }
  return el as T;
}

function defaultShortcuts(): Shortcut[] {
  return JSON.parse(loadTimeData.getString('defaultShortcuts')) as Shortcut[];
}

function isSafeUrl(value: string): boolean {
  try {
    const url = new URL(value);
    return url.protocol === 'https:' || url.protocol === 'http:';
  } catch {
    return false;
  }
}

function loadShortcuts(): Shortcut[] {
  try {
    const stored = localStorage.getItem(STORAGE_KEY);
    if (stored) {
      const parsed = JSON.parse(stored) as Shortcut[];
      if (Array.isArray(parsed)) {
        return parsed.filter(s => typeof s.name === 'string' && isSafeUrl(s.url));
      }
    }
  } catch {
    // Corrupt storage: fall back to defaults.
  }
  return defaultShortcuts();
}

function saveShortcuts(shortcuts: Shortcut[]) {
  localStorage.setItem(STORAGE_KEY, JSON.stringify(shortcuts));
}

function faviconUrl(pageUrl: string): string {
  // chrome://favicon2 serves the browser's cached favicon; no network request.
  if (loadTimeData.valueExists('faviconBase')) {
    const base = loadTimeData.getString('faviconBase');
    return `${base}?size=32&scaleFactor=2x&allowGoogleServerFallback=0&pageUrl=${
        encodeURIComponent(pageUrl)}`;
  }
  return '';
}

let editing = false;

function renderShortcuts() {
  const list = $<HTMLUListElement>('tiles');
  const template = $<HTMLTemplateElement>('tile-template');
  const shortcuts = loadShortcuts();
  list.replaceChildren();

  shortcuts.forEach((shortcut, index) => {
    const fragment = template.content.cloneNode(true) as DocumentFragment;
    const link = fragment.querySelector<HTMLAnchorElement>('.tile-link')!;
    const img = fragment.querySelector<HTMLImageElement>('img')!;
    const letter = fragment.querySelector<HTMLSpanElement>('.tile-letter')!;
    const name = fragment.querySelector<HTMLSpanElement>('.tile-name')!;
    const remove = fragment.querySelector<HTMLButtonElement>('.tile-remove')!;

    link.href = shortcut.url;
    name.textContent = shortcut.name;
    letter.textContent = shortcut.name.trim().charAt(0).toUpperCase();

    const icon = faviconUrl(shortcut.url);
    if (icon) {
      letter.hidden = true;
      img.src = icon;
      img.addEventListener('error', () => {
        img.hidden = true;
        letter.hidden = false;
      });
    } else {
      img.hidden = true;
    }

    remove.hidden = !editing;
    remove.setAttribute(
        'aria-label', loadTimeData.getString('removeShortcut').replace('$1', shortcut.name));
    remove.addEventListener('click', () => {
      const next = loadShortcuts();
      next.splice(index, 1);
      saveShortcuts(next);
      renderShortcuts();
    });

    list.appendChild(fragment);
  });
}

function setEditing(value: boolean) {
  editing = value;
  const toggle = $<HTMLButtonElement>('edit-toggle');
  toggle.setAttribute('aria-pressed', String(value));
  toggle.textContent = loadTimeData.getString(value ? 'doneEditing' : 'editShortcuts');
  $<HTMLFormElement>('add-tile').hidden = !value;
  renderShortcuts();
}

function setUpSearch() {
  const form = $<HTMLFormElement>('search');
  const input = $<HTMLInputElement>('query');
  form.addEventListener('submit', event => {
    event.preventDefault();
    const query = input.value.trim();
    if (!query) {
      return;
    }
    // `searchUrl` is the default search engine's URL with {searchTerms}.
    const template = loadTimeData.getString('searchUrl');
    window.location.href = template.replace('{searchTerms}', encodeURIComponent(query));
  });
}

function setUpEditing() {
  $<HTMLButtonElement>('edit-toggle').addEventListener('click', () => setEditing(!editing));

  $<HTMLFormElement>('add-tile').addEventListener('submit', event => {
    event.preventDefault();
    const nameInput = $<HTMLInputElement>('add-name');
    const urlInput = $<HTMLInputElement>('add-url');
    let url = urlInput.value.trim();
    if (!/^https?:\/\//i.test(url)) {
      url = `https://${url}`;
    }
    if (!isSafeUrl(url)) {
      urlInput.setCustomValidity(loadTimeData.getString('invalidUrl'));
      urlInput.reportValidity();
      return;
    }
    const shortcuts = loadShortcuts();
    if (shortcuts.length >= MAX_SHORTCUTS) {
      return;
    }
    shortcuts.push({name: nameInput.value.trim(), url});
    saveShortcuts(shortcuts);
    nameInput.value = '';
    urlInput.value = '';
    renderShortcuts();
  });

  $<HTMLInputElement>('add-url').addEventListener(
      'input', event => (event.target as HTMLInputElement).setCustomValidity(''));

  $<HTMLButtonElement>('reset-tiles').addEventListener('click', () => {
    localStorage.removeItem(STORAGE_KEY);
    renderShortcuts();
  });
}

function renderGreeting() {
  const now = new Date();
  const hour = now.getHours();
  const key = hour < 12 ? 'greetingMorning' : hour < 17 ? 'greetingAfternoon' : 'greetingEvening';
  $<HTMLHeadingElement>('greeting').textContent = loadTimeData.getString(key);

  const locale = loadTimeData.getString('language') === 'hi' ? 'hi-IN' : 'en-IN';
  $<HTMLParagraphElement>('today').textContent = new Intl.DateTimeFormat(locale, {
    weekday: 'long',
    day: 'numeric',
    month: 'long',
  }).format(now);
}

// Draws the compass bezel's degree ticks (every 5 degrees; longer every 45).
function renderBezelTicks() {
  const group = document.getElementById('bezel-ticks');
  if (!group) {
    return;
  }
  const svgNs = 'http://www.w3.org/2000/svg';
  for (let degrees = 0; degrees < 360; degrees += 5) {
    if (degrees % 90 === 0) {
      continue;  // Cardinal letters sit here.
    }
    const major = degrees % 45 === 0;
    const radians = (degrees * Math.PI) / 180;
    const outer = 284;
    const inner = major ? 266 : 276;
    const line = document.createElementNS(svgNs, 'line');
    line.setAttribute('x1', String(300 + outer * Math.sin(radians)));
    line.setAttribute('y1', String(300 - outer * Math.cos(radians)));
    line.setAttribute('x2', String(300 + inner * Math.sin(radians)));
    line.setAttribute('y2', String(300 - inner * Math.cos(radians)));
    if (major) {
      line.classList.add('major');
    }
    group.appendChild(line);
  }
}

// Set by the browser when a newer Khoj is available (khoj://update).
function renderUpdateNotice() {
  const version = loadTimeData.valueExists('updateVersion') ?
      loadTimeData.getString('updateVersion') :
      '';
  const notice = $<HTMLAnchorElement>('update-notice');
  notice.hidden = !version;
  if (version) {
    notice.textContent =
        loadTimeData.getString('updateAvailable').replace('$1', version);
  }
}

renderGreeting();
renderBezelTicks();
renderUpdateNotice();
setUpSearch();
setUpEditing();
renderShortcuts();
