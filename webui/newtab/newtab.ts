// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Khoj new-tab page (khoj://newtab).
//
// Values that come from the browser (search URL, default shortcuts, NCERT
// classes, the bundled photos) are read from `loadTimeData`, which
// Chromium's WebUI framework provides. Today's learning time, the daily time
// limit and the guardian status come from the browser's message handlers;
// all are read on the device and nothing here is sent anywhere. The photos
// are compiled into the browser (webui/newtab/photos/) and served by
// chrome://khoj-photos, so no background is ever downloaded. The local dev
// server (webui/dev) maps these imports to mocks with the same API.

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

interface Shortcut {
  name: string;
  url: string;
}

interface LearningSummary {
  totalMinutes?: number;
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

// The string that names each photo licence.
const LICENCE_STRINGS: Record<Photo['licence'], string> = {
  'cc0': 'licenceCc0',
  'public-domain': 'licencePublicDomain',
  'cc-by-2.0': 'licenceCcBy20',
  'cc-by-3.0': 'licenceCcBy30',
  'cc-by-4.0': 'licenceCcBy40',
};

// One bundled photo (webui/newtab/photos/photos.json).
interface Photo {
  file: string;
  title: {en: string, hi: string};
  place: {en: string, hi: string};
  author: string;
  collection: string;
  licence: 'cc0'|'public-domain'|'cc-by-2.0'|'cc-by-3.0'|'cc-by-4.0';
  source: string;
}

// The background the user chose: a new photo each day, one photo, or a
// plain colour. Kept in this browser only.
type Background = {mode: 'daily'}|{mode: 'photo', file: string}|
    {mode: 'colour', id: string};

const STORAGE_KEY = 'khoj.shortcuts.v1';
const CLASS_KEY = 'khoj.ncert.class.v1';
const BACKGROUND_KEY = 'khoj.newtab.background.v1';
const MAX_SHORTCUTS = 12;

// Plain backgrounds. All are dark enough for the white clock and greeting.
const COLOURS: Array<{id: string, label: string, value: string}> = [
  {id: 'blue', label: 'colourBlue', value: '#1446a0'},
  {id: 'graphite', label: 'colourGraphite', value: '#262a31'},
  {id: 'forest', label: 'colourForest', value: '#133f3a'},
  {id: 'night', label: 'colourNight', value: '#0d1526'},
];

// Letter tiles when a site has no cached icon: a colour for each default
// shortcut, and one picked from the name for the rest.
const KNOWN_COLOURS: Record<string, string> = {
  'ncert.nic.in': '#0e6f64',
  'diksha.gov.in': '#c2410c',
  'www.khanacademy.org': '#13804f',
  'www.wikipedia.org': '#ffffff',
  'www.youtube.com': '#d3201f',
};
const LETTER_COLOURS = ['#1446a0', '#0e6f64', '#c2410c', '#13804f', '#6d28d9', '#475569'];

function $<T extends HTMLElement>(id: string): T {
  const el = document.getElementById(id);
  if (!el) {
    throw new Error(`Missing element #${id}`);
  }
  return el as T;
}

const hindi = loadTimeData.getString('language') === 'hi';

function text(key: string, ...values: Array<string|number>): string {
  return values.reduce<string>(
      (s, value, i) => s.replace(`$${i + 1}`, String(value)),
      loadTimeData.getString(key));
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

function letterColour(shortcut: Shortcut): string {
  const host = new URL(shortcut.url).hostname;
  if (KNOWN_COLOURS[host]) {
    return KNOWN_COLOURS[host];
  }
  let hash = 0;
  for (const ch of host) {
    hash = (hash * 31 + ch.charCodeAt(0)) >>> 0;
  }
  return LETTER_COLOURS[hash % LETTER_COLOURS.length];
}

// ------------------------------------------------------------- shortcuts

let editing = false;

function renderShortcuts() {
  const list = $<HTMLUListElement>('tiles');
  const editItem = $<HTMLLIElement>('edit-item');
  const template = $<HTMLTemplateElement>('tile-template');
  const shortcuts = loadShortcuts();
  list.querySelectorAll('.shortcut-item').forEach(item => item.remove());

  shortcuts.forEach((shortcut, index) => {
    const fragment = template.content.cloneNode(true) as DocumentFragment;
    const link = fragment.querySelector<HTMLAnchorElement>('.tile-link')!;
    const icon = fragment.querySelector<HTMLSpanElement>('.tile-icon')!;
    const img = fragment.querySelector<HTMLImageElement>('img')!;
    const letter = fragment.querySelector<HTMLSpanElement>('.tile-letter')!;
    const name = fragment.querySelector<HTMLSpanElement>('.tile-name')!;
    const remove = fragment.querySelector<HTMLButtonElement>('.tile-remove')!;

    link.href = shortcut.url;
    name.textContent = shortcut.name;
    letter.textContent = shortcut.name.trim().charAt(0).toUpperCase();
    const colour = letterColour(shortcut);
    const showLetter = () => {
      img.hidden = true;
      letter.hidden = false;
      icon.style.backgroundColor = colour;
      icon.classList.toggle('light', colour === '#ffffff');
    };

    const favicon = faviconUrl(shortcut.url);
    if (favicon) {
      letter.hidden = true;
      icon.classList.add('favicon');
      img.src = favicon;
      img.addEventListener('error', () => {
        icon.classList.remove('favicon');
        showLetter();
      });
    } else {
      showLetter();
    }

    remove.hidden = !editing;
    remove.setAttribute('aria-label', text('removeShortcut', shortcut.name));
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

    list.insertBefore(fragment, editItem);
  });
  list.classList.toggle('editing', editing);
}

function setEditing(value: boolean) {
  editing = value;
  const toggle = $<HTMLButtonElement>('edit-toggle');
  // The button's name changes (Edit, Done), so it reports whether the
  // editing controls are shown rather than a pressed state.
  toggle.setAttribute('aria-expanded', String(value));
  toggle.classList.toggle('done', value);
  $<HTMLSpanElement>('edit-label').textContent =
      loadTimeData.getString(value ? 'doneEditing' : 'editShortcuts');
  $<HTMLFormElement>('add-tile').hidden = !value;
  renderShortcuts();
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

// ---------------------------------------------------------------- search

function searchUrl(query: string): string {
  // `searchUrl` is the default search engine's URL with {searchTerms}.
  return loadTimeData.getString('searchUrl')
      .replace('{searchTerms}', encodeURIComponent(query));
}

function setUpSearch() {
  const form = $<HTMLFormElement>('search');
  const input = $<HTMLInputElement>('query');
  // A shorter placeholder that fits a phone-width window.
  const narrow = window.matchMedia('(max-width: 400px)');
  const setPlaceholder = () => {
    input.placeholder = loadTimeData.getString(
        narrow.matches ? 'searchPlaceholderShort' : 'searchPlaceholder');
  };
  setPlaceholder();
  narrow.addEventListener('change', setPlaceholder);
  form.addEventListener('submit', event => {
    event.preventDefault();
    const query = input.value.trim();
    if (!query) {
      return;
    }
    window.location.href = searchUrl(query);
  });
}

// ------------------------------------------------------- clock, greeting

function renderClock() {
  const now = new Date();
  const hour = now.getHours();
  const locale = hindi ? 'hi-IN' : 'en-GB';
  $<HTMLParagraphElement>('clock').textContent = new Intl.DateTimeFormat(locale, {
    hour: '2-digit',
    minute: '2-digit',
    hourCycle: 'h23',
    numberingSystem: 'latn',
  }).format(now);
  const key = hour < 12 ? 'greetingMorning' : hour < 17 ? 'greetingAfternoon' : 'greetingEvening';
  $<HTMLSpanElement>('greeting').textContent = loadTimeData.getString(key);
  $<HTMLSpanElement>('today').textContent = new Intl.DateTimeFormat(locale, {
    weekday: 'long',
    day: 'numeric',
    month: 'long',
  }).format(now);
}

// Set by the browser when a newer Khoj is available (khoj://update).
function renderUpdateNotice() {
  const version = loadTimeData.valueExists('updateVersion') ?
      loadTimeData.getString('updateVersion') :
      '';
  const notice = $<HTMLAnchorElement>('update-notice');
  notice.hidden = !version;
  if (version) {
    notice.textContent = text('updateAvailable', version);
  }
}

function formatMinutes(minutes: number): string {
  if (minutes < 60) {
    return text('minutesShort', minutes);
  }
  return text('hoursMinutesShort', Math.floor(minutes / 60), minutes % 60);
}

// --------------------------------------------- learning time, time limit

// Today's learning time, from the same on-device record as khoj://learning.
// Shown in the chip at the top (in the middle on narrow windows).
async function renderLearning() {
  let summary: LearningSummary = {};
  try {
    summary = await sendWithPromise('getLearning', 1) as LearningSummary;
  } catch {
    // Learning time is unavailable (for example in a guest window).
  }
  const minutes = summary.totalMinutes || 0;
  const label = minutes > 0 ? text('learningChip', formatMinutes(minutes)) :
                              loadTimeData.getString('learningChipEmpty');
  document.querySelectorAll('.learning-text').forEach(el => {
    el.textContent = label;
  });
}

// Time left today on sites that are not learning sites, only when a
// guardian or school set a limit. A quiet second part of the learning chip.
async function renderTimeLimit() {
  let limit: TimeLimit = {};
  try {
    limit = await sendWithPromise('getTimeLimit') as TimeLimit;
  } catch {
    return;
  }
  const label = !limit.active ? '' :
      limit.timeUp ? loadTimeData.getString('timeTodayUp') :
                     text('timeTodayLeft', formatMinutes(limit.remainingMinutes || 0));
  document.querySelectorAll<HTMLSpanElement>('.chip-limit').forEach(el => {
    el.hidden = !label;
    el.textContent = label;
    el.classList.toggle('up', !!limit.timeUp);
  });
}

// Data saver and the data budget (DataSaver::GetStatus(), khoj://data).
// A budget notice comes first; otherwise whether data saver is on.
interface DataSaverStatus {
  active?: boolean;
  reason?: 'off'|'mobile'|'always';
  notice?: string;
  percent?: number;
}

async function renderDataSaver() {
  let status: DataSaverStatus = {};
  try {
    status = await sendWithPromise('getDataSaverStatus') as DataSaverStatus;
  } catch {
    return;
  }
  const notice = status.notice || '';
  const label = notice.endsWith('100') ? loadTimeData.getString('dataBudget100') :
      notice.endsWith('80') ? text('dataBudget80', status.percent || 80) :
      !status.active ? '' :
      status.reason === 'always' ? loadTimeData.getString('dataSaverOnAlways') :
                                   loadTimeData.getString('dataSaverOnMobile');
  const el = $<HTMLAnchorElement>('data-notice');
  el.hidden = !label;
  el.textContent = label;
  el.toggleAttribute('data-budget', !!notice);
}

// "Class: Fractions until 11:40" or "School time until 14:00", from the
// school's dashboard (ClassroomClient::GetStatus()).
interface Classroom {
  active?: boolean;
  kind?: 'session'|'schoolTime';
  title?: string;
  endsAtText?: string;
}

async function renderClassroom() {
  let room: Classroom = {};
  try {
    room = await sendWithPromise('getClassroom') as Classroom;
  } catch {
    return;
  }
  const notice = $<HTMLAnchorElement>('class-notice');
  notice.hidden = !room.active;
  notice.textContent = !room.active ? '' :
      room.kind === 'session' ?
      text('classNow', room.title || '', room.endsAtText || '') :
      text('schoolTimeNow', room.endsAtText || '');
}

// "Protected by your guardian" (or school); "Protected by Khoj" otherwise.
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
                                'protectedKhoj';
  $<HTMLSpanElement>('protected-text').textContent = loadTimeData.getString(key);
  $<HTMLAnchorElement>('protected').classList.toggle('managed', key !== 'protectedKhoj');
}

// ------------------------------------------------------------------ NCERT

// NCERT subjects by class. Each subject searches the default search engine
// for that class's book; the chosen class stays in this browser.
function ncertClasses(): NcertClasses {
  return JSON.parse(loadTimeData.getString('ncertClasses')) as NcertClasses;
}

// On a shared device each student keeps their own NCERT class, starting
// from the class the guardian set for them (khoj://students).
let classKey = CLASS_KEY;
let studentGrade = 0;

function storedClass(classes: NcertClasses): number {
  const stored = Number(localStorage.getItem(classKey));
  if (classes.classes.some(c => c.class === stored)) {
    return stored;
  }
  if (classes.classes.some(c => c.class === studentGrade)) {
    return studentGrade;
  }
  return classes.classes[Math.floor(classes.classes.length / 2)]?.class ?? 0;
}

function renderNcertSubjects(classes: NcertClasses, number: number) {
  const list = $<HTMLUListElement>('ncert-subjects');
  list.replaceChildren();
  const entry = classes.classes.find(c => c.class === number);
  for (const id of entry ? entry.subjects : []) {
    const label = classes.labels[id]?.[hindi ? 'hi' : 'en'] || id;
    const item = document.createElement('li');
    const link = document.createElement('a');
    link.className = 'subject-chip';
    link.href = searchUrl(text('ncertQuery', number, label));
    link.textContent = label;
    link.setAttribute('aria-label', text('ncertSubjectLabel', label, number));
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
    input.setAttribute('aria-label', text('ncertClassLabel', entry.class));
    input.addEventListener('change', () => {
      selected = entry.class;
      localStorage.setItem(classKey, String(selected));
      renderNcertSubjects(classes, selected);
    });
    const number = document.createElement('span');
    number.textContent = String(entry.class);
    number.setAttribute('aria-hidden', 'true');
    label.append(input, number);
    options.appendChild(label);
  }
  renderNcertSubjects(classes, selected);
  const toggle = $<HTMLButtonElement>('ncert-toggle');
  const panel = $<HTMLDivElement>('ncert-panel');
  addPopover(toggle, panel);
  toggle.addEventListener('click', () => {
    if (panel.hidden) {
      return;
    }
    // Open above the shortcuts when the window is too short below them
    // and there is room above.
    panel.classList.remove('above');
    const below = panel.getBoundingClientRect();
    const tiles = $<HTMLUListElement>('tiles').getBoundingClientRect();
    if (below.bottom > window.innerHeight - 12 && tiles.top - below.height > 20) {
      panel.classList.add('above');
    }
  });
  $<HTMLButtonElement>('ncert-close').addEventListener('click', () => {
    closePopover(toggle, panel, true);
  });
}

// --------------------------------------------------------------- popovers

// The NCERT choice, the photo details and the Customise panel open from
// their buttons (aria-expanded) and take focus. Each sits in the reading
// order where Tab from it moves on down the page, and closes with Escape,
// a click elsewhere, focus moving away or the button again. Only one is
// open at a time.
const popovers: Array<[HTMLButtonElement, HTMLElement]> = [];

function closePopover(toggle: HTMLButtonElement, panel: HTMLElement, refocus: boolean) {
  if (panel.hidden) {
    return;
  }
  panel.hidden = true;
  toggle.setAttribute('aria-expanded', 'false');
  if (refocus) {
    toggle.focus();
  }
}

function addPopover(toggle: HTMLButtonElement, panel: HTMLElement) {
  popovers.push([toggle, panel]);
  toggle.addEventListener('click', () => {
    const open = panel.hidden;
    for (const [otherToggle, otherPanel] of popovers) {
      closePopover(otherToggle, otherPanel, false);
    }
    panel.hidden = !open;
    toggle.setAttribute('aria-expanded', String(open));
    if (open) {
      // The popover (a named group) takes focus, so its name is read and
      // Tab moves through it next.
      panel.focus();
    }
  });
  // Closes once focus moves somewhere else on the page.
  panel.addEventListener('focusout', event => {
    const next = event.relatedTarget as Node | null;
    if (next && !panel.contains(next) && !toggle.contains(next)) {
      closePopover(toggle, panel, false);
    }
  });
}

function setUpPopovers() {
  document.addEventListener('keydown', event => {
    if (event.key !== 'Escape') {
      return;
    }
    for (const [toggle, panel] of popovers) {
      // Focus goes back to the button only if it was inside the popover.
      closePopover(toggle, panel, panel.contains(document.activeElement));
    }
  });
  // Focus reaching any other control closes open popovers, so nothing
  // focused is ever hidden behind one.
  document.addEventListener('focusin', event => {
    const target = event.target as Node;
    for (const [toggle, panel] of popovers) {
      if (!panel.hidden && !panel.contains(target) &&
          !toggle.contains(target)) {
        closePopover(toggle, panel, false);
      }
    }
  });
  document.addEventListener('pointerdown', event => {
    const target = event.target as Node;
    for (const [toggle, panel] of popovers) {
      if (!panel.contains(target) && !toggle.contains(target)) {
        closePopover(toggle, panel, false);
      }
    }
  });
}

// ------------------------------------------------------------- background

function photos(): Photo[] {
  if (!loadTimeData.valueExists('photos')) {
    return [];
  }
  try {
    return JSON.parse(loadTimeData.getString('photos')) as Photo[];
  } catch {
    return [];
  }
}

function photoUrl(photo: Photo): string {
  return loadTimeData.getString('photoBase') + photo.file;
}

function loadBackground(list: Photo[]): Background {
  try {
    const stored = JSON.parse(localStorage.getItem(BACKGROUND_KEY) || 'null');
    if (stored?.mode === 'colour' && COLOURS.some(c => c.id === stored.id)) {
      return {mode: 'colour', id: stored.id};
    }
    if (stored?.mode === 'photo' && list.some(p => p.file === stored.file)) {
      return {mode: 'photo', file: stored.file};
    }
  } catch {
    // Corrupt storage: use the default.
  }
  // Without photos the page is Khoj blue.
  return list.length ? {mode: 'daily'} : {mode: 'colour', id: COLOURS[0].id};
}

// The same photo all day, a different one each day, in photos.json order.
function photoOfTheDay(list: Photo[]): Photo {
  const now = new Date();
  const day = Math.floor(
      (Date.UTC(now.getFullYear(), now.getMonth(), now.getDate()) -
       Date.UTC(now.getFullYear(), 0, 0)) / 86400000);
  return list[day % list.length];
}

function applyBackground(list: Photo[], choice: Background) {
  const img = $<HTMLImageElement>('bg-photo');
  const credit = $<HTMLButtonElement>('credit-button');
  if (choice.mode === 'colour') {
    const colour = COLOURS.find(c => c.id === choice.id) ?? COLOURS[0];
    document.body.classList.add('plain');
    $<HTMLDivElement>('bg').style.backgroundColor = colour.value;
    img.hidden = true;
    img.removeAttribute('src');
    credit.hidden = true;
    closePopover(credit, $('credit-card'), false);
    return;
  }
  const photo = choice.mode === 'photo' ?
      list.find(p => p.file === choice.file) ?? photoOfTheDay(list) :
      photoOfTheDay(list);
  document.body.classList.remove('plain');
  $<HTMLDivElement>('bg').style.removeProperty('background-color');
  img.src = photoUrl(photo);
  img.hidden = false;

  const lang = hindi ? 'hi' : 'en';
  const title = photo.title[lang];
  const place = photo.place[lang];
  const by = photo.author ? text('photoBy', photo.author) : text('photoFrom', photo.collection);
  credit.hidden = false;
  $<HTMLSpanElement>('credit-title').textContent = place ? `${title}, ${place}` : title;
  $<HTMLSpanElement>('credit-by').textContent = by;
  $<HTMLHeadingElement>('credit-card-title').textContent = title;
  const placeLine = $<HTMLParagraphElement>('credit-card-place');
  placeLine.hidden = !place;
  placeLine.textContent = place;
  $<HTMLParagraphElement>('credit-card-by').textContent =
      photo.author && photo.collection ?
      `${by}. ${text('photoFrom', photo.collection)}` : by;
  $<HTMLParagraphElement>('credit-card-licence').textContent = text(
      'photoLicence',
      loadTimeData.getString(LICENCE_STRINGS[photo.licence]));
  $<HTMLAnchorElement>('credit-card-source').href = photo.source;
}

function choiceInput(group: HTMLElement, label: string, checked: boolean,
                     onChoose: () => void): HTMLLabelElement {
  const wrapper = document.createElement('label');
  const input = document.createElement('input');
  input.type = 'radio';
  input.name = 'background';
  input.checked = checked;
  input.setAttribute('aria-label', label);
  input.addEventListener('change', onChoose);
  wrapper.appendChild(input);
  group.appendChild(wrapper);
  return wrapper;
}

function setUpBackground() {
  const list = photos();
  let choice = loadBackground(list);
  const choose = (next: Background) => {
    choice = next;
    localStorage.setItem(BACKGROUND_KEY, JSON.stringify(choice));
    applyBackground(list, choice);
  };

  const thumbs = $<HTMLDivElement>('thumbs');
  $<HTMLFieldSetElement>('photo-choices').hidden = list.length === 0;
  $<HTMLParagraphElement>('photos-note').hidden = list.length === 0;
  if (list.length) {
    const daily = choiceInput(thumbs, loadTimeData.getString('newEachDay'),
                              choice.mode === 'daily', () => choose({mode: 'daily'}));
    daily.className = 'thumb thumb-daily';
    const dailyText = document.createElement('span');
    dailyText.textContent = loadTimeData.getString('newEachDay');
    dailyText.setAttribute('aria-hidden', 'true');
    daily.appendChild(dailyText);
    for (const photo of list) {
      const thumb = choiceInput(
          thumbs, photo.title[hindi ? 'hi' : 'en'],
          choice.mode === 'photo' && choice.file === photo.file,
          () => choose({mode: 'photo', file: photo.file}));
      thumb.className = 'thumb';
      const img = document.createElement('img');
      img.alt = '';
      img.loading = 'lazy';
      img.decoding = 'async';
      img.src = photoUrl(photo);
      thumb.appendChild(img);
    }
  }

  const swatches = $<HTMLDivElement>('swatches');
  for (const colour of COLOURS) {
    const swatch = choiceInput(
        swatches, loadTimeData.getString(colour.label),
        choice.mode === 'colour' && choice.id === colour.id,
        () => choose({mode: 'colour', id: colour.id}));
    swatch.className = 'swatch';
    swatch.style.backgroundColor = colour.value;
  }

  applyBackground(list, choice);
  addPopover($<HTMLButtonElement>('credit-button'), $('credit-card'));
  addPopover($<HTMLButtonElement>('customise-button'), $('customise-panel'));
}

// ---------------------------------------------------------------- students

interface StudentsState {
  students: unknown[];
  active: {kind: 'device'|'student'|'nobody'|'guardian', id?: string,
           name?: string, grade?: number, color?: number};
}
const STUDENT_COLOURS = ['blue', 'green', 'red', 'purple', 'orange', 'teal',
                         'pink', 'brown'];

async function renderStudent() {
  let state: StudentsState;
  try {
    state = await sendWithPromise('getStudents') as StudentsState;
  } catch {
    return;
  }
  const chip = $<HTMLAnchorElement>('student-chip');
  chip.hidden = state.students.length === 0;
  if (chip.hidden) {
    return;
  }
  const active = state.active;
  const avatar = $('student-avatar');
  if (active.kind === 'student' && active.name) {
    const first = new Intl.Segmenter(document.documentElement.lang || 'en',
                                     {granularity: 'grapheme'})
                      .segment(active.name)[Symbol.iterator]().next();
    avatar.textContent = first.done ? '' : first.value.segment.toLocaleUpperCase();
    avatar.dataset['colour'] = STUDENT_COLOURS[active.color ?? 0] ?? 'blue';
    $('student-name').textContent = active.name;
    classKey = `${CLASS_KEY}.${active.id}`;
    studentGrade = active.grade ?? 0;
    const classes = ncertClasses();
    const selected = storedClass(classes);
    for (const input of document.querySelectorAll<HTMLInputElement>(
             'input[name="ncert-class"]')) {
      input.checked = input.value === String(selected);
    }
    renderNcertSubjects(classes, selected);
  } else {
    avatar.textContent = '';
    avatar.dataset['colour'] = active.kind === 'guardian' ? 'guardian' : 'none';
    $('student-name').textContent = active.kind === 'guardian' ?
        text('studentChipGuardian') : text('studentChipNobody');
  }
}

// On phones and tablets a focused box would bring up the keyboard over the
// page, so the student taps it first.
if (loadTimeData.getString('platform') === 'android') {
  $<HTMLInputElement>('query').blur();
}
renderClock();
setInterval(renderClock, 15000);
renderUpdateNotice();
setUpSearch();
setUpEditing();
renderShortcuts();
setUpNcert();
setUpBackground();
setUpPopovers();
renderLearning();
renderTimeLimit();
renderClassroom();
renderDataSaver();
// A class may start or end while the page is open.
setInterval(renderClassroom, 60000);
// The connection may change while the page is open.
setInterval(renderDataSaver, 60000);
renderProtection();
renderStudent();
