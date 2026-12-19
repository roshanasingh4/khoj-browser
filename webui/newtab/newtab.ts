// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Khoj new-tab page (khoj://newtab).
//
// Values that come from the browser (search URL, default shortcuts, NCERT
// classes) are read from `loadTimeData`, which Chromium's WebUI framework
// provides. Today's learning time and the guardian status come from the
// browser's message handlers; both are read on the device and nothing here
// is sent anywhere. The local dev server (webui/dev) maps these imports to
// mocks with the same API.

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

interface Shortcut {
  name: string;
  url: string;
}

interface LearningSummary {
  totalMinutes?: number;
  subjects?: Array<{id: string, label: string, minutes: number}>;
}

// The daily limit for sites that are not learning sites
// (browser/khoj/khoj_time_limit.h).
interface TimeLimit {
  active?: boolean;
  remainingMinutes?: number;
  timeUp?: boolean;
}

interface Management {
  guardian: boolean;
  organisation: boolean;
}

interface NcertClasses {
  classes: Array<{class: number, subjects: string[]}>;
  labels: Record<string, {en: string, hi: string}>;
}

const STORAGE_KEY = 'khoj.shortcuts.v1';
const CLASS_KEY = 'khoj.ncert.class.v1';
const MAX_SUBJECT_BARS = 3;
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
      // The removed tile's button is gone: move to the next one, or back
      // to the edit button when none are left.
      const left = document.querySelectorAll<HTMLButtonElement>('.tile-remove');
      (left[Math.min(index, left.length - 1)] ?? $('edit-toggle')).focus();
    });

    list.appendChild(fragment);
  });
}

function setEditing(value: boolean) {
  editing = value;
  const toggle = $<HTMLButtonElement>('edit-toggle');
  // The button's name changes (Edit, Done), so it reports whether the
  // editing controls are shown rather than a pressed state.
  toggle.setAttribute('aria-expanded', String(value));
  toggle.textContent = loadTimeData.getString(value ? 'doneEditing' : 'editShortcuts');
  $<HTMLFormElement>('add-tile').hidden = !value;
  renderShortcuts();
}

function searchUrl(query: string): string {
  // `searchUrl` is the default search engine's URL with {searchTerms}.
  return loadTimeData.getString('searchUrl')
      .replace('{searchTerms}', encodeURIComponent(query));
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
    window.location.href = searchUrl(query);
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

function formatMinutes(minutes: number): string {
  if (minutes < 60) {
    return loadTimeData.getString('minutesShort').replace('$1', String(minutes));
  }
  return loadTimeData.getString('hoursMinutesShort')
      .replace('$1', String(Math.floor(minutes / 60)))
      .replace('$2', String(minutes % 60));
}

// Today's learning time, from the same on-device record as khoj://learning.
async function renderLearning() {
  const total = $<HTMLParagraphElement>('learning-total');
  const bars = $<HTMLUListElement>('subject-bars');
  const empty = $<HTMLParagraphElement>('learning-empty');
  let summary: LearningSummary = {};
  try {
    summary = await sendWithPromise('getLearning', 1) as LearningSummary;
  } catch {
    // Learning time is unavailable (for example in a guest window).
  }
  const minutes = summary.totalMinutes || 0;
  const subjects = (summary.subjects || []).slice(0, MAX_SUBJECT_BARS);
  total.textContent = formatMinutes(minutes);
  total.setAttribute(
      'aria-label',
      loadTimeData.getString('learningTotalLabel').replace('$1', formatMinutes(minutes)));
  empty.hidden = minutes > 0;
  bars.hidden = subjects.length === 0;
  bars.replaceChildren();
  const template = $<HTMLTemplateElement>('bar-template');
  const largest = Math.max(1, ...subjects.map(s => s.minutes));
  for (const subject of subjects) {
    const fragment = template.content.cloneNode(true) as DocumentFragment;
    fragment.querySelector('.bar-label')!.textContent = subject.label;
    fragment.querySelector('.bar-minutes')!.textContent = formatMinutes(subject.minutes);
    fragment.querySelector<HTMLElement>('.bar-fill')!.style.inlineSize =
        `${Math.max(6, Math.round((subject.minutes / largest) * 100))}%`;
    bars.appendChild(fragment);
  }
}

// Time left today on sites that are not learning sites, only when a
// guardian or school set a limit. One quiet line in the learning card.
async function renderTimeLimit() {
  let limit: TimeLimit = {};
  try {
    limit = await sendWithPromise('getTimeLimit') as TimeLimit;
  } catch {
    return;
  }
  const note = $<HTMLParagraphElement>('time-today');
  note.hidden = !limit.active;
  if (limit.active) {
    note.textContent = limit.timeUp ?
        loadTimeData.getString('timeTodayUp') :
        loadTimeData.getString('timeTodayLeft')
            .replace('$1', formatMinutes(limit.remainingMinutes || 0));
  }
}

// NCERT subjects by class. Each subject searches the default search engine
// for that class's book; the chosen class stays in this browser.
function ncertClasses(): NcertClasses {
  return JSON.parse(loadTimeData.getString('ncertClasses')) as NcertClasses;
}

function storedClass(classes: NcertClasses): number {
  const stored = Number(localStorage.getItem(CLASS_KEY));
  if (classes.classes.some(c => c.class === stored)) {
    return stored;
  }
  return classes.classes[Math.floor(classes.classes.length / 2)]?.class ?? 0;
}

function renderNcertSubjects(classes: NcertClasses, number: number) {
  const list = $<HTMLUListElement>('ncert-subjects');
  const hindi = loadTimeData.getString('language') === 'hi';
  list.replaceChildren();
  const entry = classes.classes.find(c => c.class === number);
  for (const id of entry ? entry.subjects : []) {
    const label = classes.labels[id]?.[hindi ? 'hi' : 'en'] || id;
    const item = document.createElement('li');
    const link = document.createElement('a');
    link.className = 'subject-chip';
    link.href = searchUrl(loadTimeData.getString('ncertQuery')
                              .replace('$1', String(number))
                              .replace('$2', label));
    link.textContent = label;
    link.setAttribute(
        'aria-label',
        loadTimeData.getString('ncertSubjectLabel')
            .replace('$1', label)
            .replace('$2', String(number)));
    item.appendChild(link);
    list.appendChild(item);
  }
}

function setUpNcert() {
  const classes = ncertClasses();
  const options = $<HTMLDivElement>('class-options');
  let selected = storedClass(classes);
  options.replaceChildren();
  for (const entry of classes.classes) {
    const label = document.createElement('label');
    label.className = 'class-option';
    const input = document.createElement('input');
    input.type = 'radio';
    input.name = 'ncert-class';
    input.value = String(entry.class);
    input.checked = entry.class === selected;
    input.addEventListener('change', () => {
      selected = entry.class;
      localStorage.setItem(CLASS_KEY, String(selected));
      renderNcertSubjects(classes, selected);
    });
    const text = document.createElement('span');
    text.textContent = String(entry.class);
    text.setAttribute(
        'aria-label',
        loadTimeData.getString('ncertClassLabel').replace('$1', String(entry.class)));
    label.append(input, text);
    options.appendChild(label);
  }
  renderNcertSubjects(classes, selected);
}

// "Protected by your guardian" (or school) beside the logo, when it is true.
async function renderProtection() {
  let management: Management = {guardian: false, organisation: false};
  try {
    management = await sendWithPromise('getManagement') as Management;
  } catch {
    return;
  }
  const key = management.guardian && management.organisation ?
      'protectedBoth' :
      management.guardian ? 'protectedGuardian' :
      management.organisation ? 'protectedSchool' :
                                '';
  const badge = $<HTMLAnchorElement>('protected');
  badge.hidden = !key;
  if (key) {
    $<HTMLSpanElement>('protected-text').textContent = loadTimeData.getString(key);
  }
}

renderGreeting();
renderBezelTicks();
renderUpdateNotice();
setUpSearch();
setUpEditing();
renderShortcuts();
setUpNcert();
renderLearning();
renderTimeLimit();
renderProtection();
