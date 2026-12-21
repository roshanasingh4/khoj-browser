// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://students: "Who is using Khoj?" and, with ?manage, the guardian's
// list of students. The browser side is StudentsHandler
// (browser/webui/khoj/khoj_students_handler.cc); the list itself is
// Students (browser/khoj/khoj_students.h).

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

interface Student {
  id: string;
  name: string;
  grade: number;  // 0 when not set.
  color: number;  // 0 to 7, an index into COLOURS.
  hasPin?: boolean;
  // Only while the page is unlocked with the guardian PIN:
  ownLimit?: boolean;
  weekdayMinutes?: number;
  weekendMinutes?: number;
  dashboardLinked?: boolean;
}

interface Active {
  kind: 'device'|'student'|'nobody'|'guardian';
  id?: string;
  name?: string;
  grade?: number;
  color?: number;
}

interface State {
  students: Student[];
  active: Active;
  hasGuardianPin: boolean;
  unlocked: boolean;
  maxStudents: number;
  retryAfterSeconds: number;
  guardianRetryAfterSeconds: number;
  settings: {closeTabs: boolean, clearData: boolean};
}

interface Result {
  ok: boolean;
  error?: string;
  id?: string;
  retryAfterSeconds?: number;
}

interface Dashboard {
  ok: boolean;
  linked: boolean;
  revoked: boolean;
  serverName: string;
  serverUrl: string;
  deviceName: string;
  lastReport: string;
}

// Colours of the avatars, in the order of Student.color. Every one carries
// white text at more than 4.5:1.
const COLOURS = ['blue', 'green', 'red', 'purple', 'orange', 'teal', 'pink',
                 'brown'];
const COLOUR_KEYS = ['colourBlue', 'colourGreen', 'colourRed', 'colourPurple',
                     'colourOrange', 'colourTeal', 'colourPink', 'colourBrown'];
const STUDENT_PIN = /^[0-9]{4,6}$/;
const LIMIT_MINUTES = [30, 45, 60, 90, 120, 180, 240];
const MAX_GRADE = 12;

const t = (key: string) => loadTimeData.getString(key);

function $<T extends HTMLElement>(id: string): T {
  const el = document.getElementById(id);
  if (!el) {
    throw new Error(`Missing #${id}`);
  }
  return el as T;
}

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

function errorFields(id: string): NodeListOf<HTMLElement> {
  return document.querySelectorAll<HTMLElement>(`[aria-describedby~="${id}"]`);
}

function showError(id: string, key: string, value?: string) {
  const el = $<HTMLParagraphElement>(id);
  el.textContent = value === undefined ? t(key) : t(key).replace('$1', value);
  errorFields(id).forEach(field => field.setAttribute('aria-invalid', 'true'));
  reveal(el);
}

function hideError(id: string) {
  const el = $<HTMLParagraphElement>(id);
  el.hidden = true;
  el.textContent = '';
  errorFields(id).forEach(field => field.removeAttribute('aria-invalid'));
}

function keepFocus(target: HTMLElement) {
  const active = document.activeElement as HTMLElement | null;
  if (!active || active === document.body || !active.isConnected ||
      active.closest('[hidden]') || (active as HTMLButtonElement).disabled) {
    target.focus();
  }
}

// "1 h 30 min", "45 min".
function duration(minutes: number): string {
  const hours = Math.floor(minutes / 60);
  const rest = minutes % 60;
  if (hours === 0) {
    return t('minutesShort').replace('$1', String(rest));
  }
  if (rest === 0) {
    return t('hoursShort').replace('$1', String(hours));
  }
  return t('hoursMinutesShort').replace('$1', String(hours))
      .replace('$2', String(rest));
}

// The first letter of a name as people read it, so a Hindi name with a
// vowel sign keeps it ("शि" in "शिवम्").
function initial(name: string): string {
  const segmenter = new Intl.Segmenter(document.documentElement.lang || 'en',
                                       {granularity: 'grapheme'});
  const first = segmenter.segment(name.trim())[Symbol.iterator]().next();
  return first.done ? '?' : first.value.segment.toLocaleUpperCase();
}

function avatar(el: HTMLElement, name: string, color: number) {
  el.textContent = initial(name);
  el.dataset['colour'] = COLOURS[color] ?? COLOURS[0];
}

function classLine(grade: number): string {
  return grade > 0 ? t('classShort').replace('$1', String(grade)) : '';
}

let state: State;

async function refresh(): Promise<State> {
  state = await sendWithPromise('getStudents') as State;
  return state;
}

// ---------------------------------------------------------------------------
// "Who is using Khoj?"

type Pick = {kind: 'student', student: Student}|{kind: 'guardian'};
let picking: Pick|null = null;
let pickerFrom: HTMLElement|null = null;

function card(label: string, sub: string, avatarEl: HTMLElement,
              extra: HTMLElement[], onPick: (button: HTMLButtonElement) => void,
              current: boolean) {
  const item = document.createElement('li');
  const button = document.createElement('button');
  button.type = 'button';
  button.className = 'person';
  if (current) {
    button.classList.add('current');
  }
  const name = document.createElement('span');
  name.className = 'person-name';
  name.textContent = label;
  const text = document.createElement('span');
  text.className = 'person-sub';
  text.textContent = sub;
  button.append(avatarEl, name, text, ...extra);
  button.addEventListener('click', () => onPick(button));
  item.append(button);
  return item;
}

function renderPicker() {
  const now = $('pick-now');
  const active = state.active;
  now.hidden = false;
  if (active.kind === 'student' && active.name) {
    now.textContent = t('pickNowStudent').replace('$1', active.name);
  } else if (active.kind === 'guardian') {
    now.textContent = t('pickNowGuardian');
  } else if (active.kind === 'nobody') {
    now.textContent = t('pickNowNobody');
  } else {
    now.hidden = true;
  }

  const people = $<HTMLUListElement>('people');
  const items = state.students.map(student => {
    const face = document.createElement('span');
    face.className = 'avatar avatar-large';
    face.setAttribute('aria-hidden', 'true');
    avatar(face, student.name, student.color);
    const extra: HTMLElement[] = [];
    const current = active.kind === 'student' && active.id === student.id;
    const subParts = [classLine(student.grade)];
    if (current) {
      subParts.push(t('pickCurrent'));
    }
    if (student.hasPin) {
      const lock = document.createElement('span');
      lock.className = 'cr-icon i-lock person-lock';
      lock.setAttribute('aria-hidden', 'true');
      extra.push(lock);
      subParts.push(t('pickHasPin'));
    }
    const sub = subParts.filter(Boolean).join(' · ');
    return card(student.name, sub, face, extra, button => {
      pickerFrom = button;
      pickStudent(student);
    }, current);
  });
  if (state.students.length > 0 && state.hasGuardianPin) {
    const face = document.createElement('span');
    face.className = 'avatar avatar-large avatar-guardian';
    face.setAttribute('aria-hidden', 'true');
    const icon = document.createElement('span');
    icon.className = 'cr-icon i-guardian';
    face.append(icon);
    const lock = document.createElement('span');
    lock.className = 'cr-icon i-lock person-lock';
    lock.setAttribute('aria-hidden', 'true');
    items.push(card(t('guardianCard'), t('guardianCardSub'), face, [lock],
                    button => {
                      pickerFrom = button;
                      openPin({kind: 'guardian'});
                    },
                    active.kind === 'guardian'));
  }
  people.replaceChildren(...items);
  people.hidden = items.length === 0;
  $('pick-empty').hidden = state.students.length > 0;
}

async function pickStudent(student: Student) {
  if (student.hasPin) {
    openPin({kind: 'student', student});
    return;
  }
  const result = await sendWithPromise('choose', student.id, '') as Result;
  if (result.ok) {
    await showReady({kind: 'student', student});
  }
}

function openPin(pick: Pick) {
  picking = pick;
  const input = $<HTMLInputElement>('pin-input');
  input.value = '';
  hideError('pin-error');
  const face = $('pin-avatar');
  face.className = 'avatar';
  face.replaceChildren();
  if (pick.kind === 'student') {
    avatar(face, pick.student.name, pick.student.color);
    $('pin-title').textContent =
        t('pinTitleStudent').replace('$1', pick.student.name);
    $('pin-explain').textContent = t('pinExplainStudent');
    input.maxLength = 6;
    input.autocomplete = 'off';
  } else {
    face.classList.add('avatar-guardian');
    const icon = document.createElement('span');
    icon.className = 'cr-icon i-guardian';
    face.append(icon);
    delete face.dataset['colour'];
    $('pin-title').textContent = t('pinTitleGuardian');
    $('pin-explain').textContent = t('pinExplainGuardian');
    input.maxLength = 12;
    input.autocomplete = 'current-password';
  }
  const retry = pick.kind === 'student' ? state.retryAfterSeconds :
                                          state.guardianRetryAfterSeconds;
  if (retry > 0) {
    showError('pin-error', 'tryAgainIn', String(retry));
  }
  $<HTMLDialogElement>('pin-dialog').showModal();
  input.focus();
}

function closePin() {
  $<HTMLDialogElement>('pin-dialog').close();
}

$<HTMLDialogElement>('pin-dialog').addEventListener('close', () => {
  picking = null;
  if ($('ready').hidden) {
    pickerFrom?.focus();
  }
});
$('pin-cancel').addEventListener('click', closePin);

$('pin-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const pick = picking;
  if (!pick) {
    return;
  }
  const pin = $<HTMLInputElement>('pin-input').value.trim();
  if (!/^[0-9]{4,12}$/.test(pin)) {
    showError('pin-error', 'errorPinFormat');
    return;
  }
  const button = $<HTMLButtonElement>('pin-submit');
  button.disabled = true;
  let result: Result;
  try {
    result = pick.kind === 'student' ?
        await sendWithPromise('choose', pick.student.id, pin) as Result :
        await sendWithPromise('chooseGuardian', pin) as Result;
  } finally {
    button.disabled = false;
  }
  if (!result.ok) {
    $<HTMLInputElement>('pin-input').value = '';
    if (result.retryAfterSeconds && result.retryAfterSeconds > 0) {
      showError('pin-error', 'tryAgainIn', String(result.retryAfterSeconds));
    } else {
      showError('pin-error', 'errorWrongPin');
    }
    $<HTMLInputElement>('pin-input').focus();
    return;
  }
  closePin();
  await showReady(pick);
});

async function showReady(pick: Pick) {
  await refresh();
  $('pick').hidden = true;
  $('ready').hidden = false;
  const face = $('ready-avatar');
  face.className = 'avatar avatar-large';
  face.replaceChildren();
  if (pick.kind === 'student') {
    avatar(face, pick.student.name, pick.student.color);
    $('ready-title').textContent =
        t('readyTitle').replace('$1', pick.student.name);
    $('ready-text').textContent = t('readyText');
  } else {
    face.classList.add('avatar-guardian');
    delete face.dataset['colour'];
    const icon = document.createElement('span');
    icon.className = 'cr-icon i-guardian';
    face.append(icon);
    $('ready-title').textContent = t('readyTitleGuardian');
    $('ready-text').textContent = t('readyTextGuardian');
  }
  $('ready-title').focus();
}

$('ready-start').addEventListener('click', () => {
  sendWithPromise('openNewTab');
});

$('ready-back').addEventListener('click', async () => {
  await refresh();
  renderPicker();
  $('ready').hidden = true;
  $('pick').hidden = false;
  $('pick-title').focus();
});

// ---------------------------------------------------------------------------
// The guardian's list (?manage).

// The student being changed, or '' for a new one; null when the form is shut.
let editing: string|null = null;

function fillSelects() {
  const grade = $<HTMLSelectElement>('class-select');
  const none = new Option(t('classNone'), '0');
  const options = [none];
  for (let n = 1; n <= MAX_GRADE; n++) {
    options.push(new Option(t('classOption').replace('$1', String(n)),
                            String(n)));
  }
  grade.replaceChildren(...options);
  for (const id of ['limit-weekday', 'limit-weekend']) {
    $<HTMLSelectElement>(id).replaceChildren(...LIMIT_MINUTES.map(
        minutes => new Option(duration(minutes), String(minutes))));
  }
  const colours = $('colour-options');
  colours.replaceChildren(...COLOURS.map((colour, index) => {
    const label = document.createElement('label');
    label.className = 'colour';
    const radio = document.createElement('input');
    radio.type = 'radio';
    radio.name = 'colour';
    radio.value = String(index);
    radio.setAttribute('aria-label', t(COLOUR_KEYS[index]!));
    const swatch = document.createElement('span');
    swatch.className = 'avatar avatar-small';
    swatch.dataset['colour'] = colour;
    swatch.setAttribute('aria-hidden', 'true');
    label.append(radio, swatch);
    return label;
  }));
  colours.addEventListener('change', renderSwatches);
  $('name-input').addEventListener('input', renderSwatches);
}

// The swatches show the student's initial, so the guardian sees the avatar.
function renderSwatches() {
  const name = $<HTMLInputElement>('name-input').value;
  for (const swatch of document.querySelectorAll<HTMLElement>(
           '#colour-options .avatar')) {
    swatch.textContent = name.trim() ? initial(name) : '';
  }
}

function nearestLimit(minutes: number): string {
  let best = LIMIT_MINUTES[0]!;
  for (const option of LIMIT_MINUTES) {
    if (Math.abs(option - minutes) < Math.abs(best - minutes)) {
      best = option;
    }
  }
  return String(best);
}

function renderManage() {
  const locked = state.hasGuardianPin && !state.unlocked;
  $('need-pin').hidden = state.hasGuardianPin;
  $('locked').hidden = !locked;
  const open = state.hasGuardianPin && state.unlocked;
  for (const id of ['list-section', 'switch-section', 'shared-section']) {
    $(id).hidden = !open;
  }
  if (!open) {
    $('edit-section').hidden = true;
    editing = null;
    if (locked && state.guardianRetryAfterSeconds > 0) {
      showError('unlock-error', 'tryAgainIn',
                String(state.guardianRetryAfterSeconds));
    }
    return;
  }
  $<HTMLInputElement>('close-tabs').checked = state.settings.closeTabs;
  $<HTMLInputElement>('clear-data').checked = state.settings.clearData;

  const list = $<HTMLUListElement>('student-list');
  list.replaceChildren(...state.students.map(student => {
    const item = document.createElement('li');
    item.className = 'student-row';
    const face = document.createElement('span');
    face.className = 'avatar';
    face.setAttribute('aria-hidden', 'true');
    avatar(face, student.name, student.color);
    const text = document.createElement('span');
    text.className = 'cr-row-text';
    const name = document.createElement('strong');
    name.className = 'cr-row-label';
    name.textContent = student.name;
    const facts = [student.grade > 0 ? classLine(student.grade) :
                                       t('listNoClass')];
    if (state.active.kind === 'student' && state.active.id === student.id) {
      facts.push(t('pickCurrent'));
    }
    if (student.hasPin) {
      facts.push(t('listPin'));
    }
    if (student.ownLimit) {
      facts.push(t('listOwnLimit')
          .replace('$1', duration(student.weekdayMinutes ?? 60))
          .replace('$2', duration(student.weekendMinutes ?? 60)));
    }
    if (student.dashboardLinked) {
      facts.push(t('listLinked'));
    }
    const sub = document.createElement('span');
    sub.className = 'cr-row-sub';
    sub.textContent = facts.join(' · ');
    text.append(name, sub);
    const edit = document.createElement('button');
    edit.type = 'button';
    edit.className = 'secondary';
    edit.textContent = t('editStudent');
    edit.setAttribute('aria-label',
                      t('editStudentNamed').replace('$1', student.name));
    edit.addEventListener('click', () => openEdit(student));
    const remove = document.createElement('button');
    remove.type = 'button';
    remove.className = 'text danger';
    remove.textContent = t('removeStudent');
    remove.setAttribute('aria-label',
                        t('removeStudentNamed').replace('$1', student.name));
    remove.addEventListener('click', () => removeStudent(student));
    const actions = document.createElement('span');
    actions.className = 'row-actions';
    actions.append(edit, remove);
    item.append(face, text, actions);
    return item;
  }));
  list.hidden = state.students.length === 0;
  $('list-empty').hidden = state.students.length > 0;
  const full = state.students.length >= state.maxStudents;
  $<HTMLButtonElement>('add-student').disabled = full;
  $('add-note').textContent = full ?
      t('addNoteFull').replace('$1', String(state.maxStudents)) :
      state.students.length === 0 ?
      t('firstStudentNote') :
      t('addNoteCount').replace('$1', String(state.students.length))
          .replace('$2', String(state.maxStudents));
}

function renderEditToggles() {
  $('pin-fields').hidden = !$<HTMLInputElement>('pin-toggle').checked;
  $('limit-fields').hidden = !$<HTMLInputElement>('limit-toggle').checked;
}

function openEdit(student: Student|null) {
  editing = student ? student.id : '';
  $('edit-section').hidden = false;
  hideError('edit-error');
  $('edit-title').textContent = student ?
      t('editTitleEdit').replace('$1', student.name) : t('editTitleAdd');
  $<HTMLInputElement>('name-input').value = student?.name ?? '';
  $<HTMLSelectElement>('class-select').value = String(student?.grade ?? 0);
  const used = new Set(state.students.map(s => s.color));
  const freeColour =
      COLOURS.findIndex((_, index) => !used.has(index));
  const colour = student?.color ?? Math.max(0, freeColour);
  for (const radio of document.querySelectorAll<HTMLInputElement>(
           'input[name="colour"]')) {
    radio.checked = radio.value === String(colour);
  }
  $<HTMLInputElement>('pin-toggle').checked = !!student?.hasPin;
  $<HTMLInputElement>('student-pin').value = '';
  $('student-pin-hint').textContent =
      student?.hasPin ? t('studentPinHintKeep') : t('studentPinHintNew');
  $<HTMLInputElement>('limit-toggle').checked = !!student?.ownLimit;
  $<HTMLSelectElement>('limit-weekday').value =
      nearestLimit(student?.weekdayMinutes ?? 60);
  $<HTMLSelectElement>('limit-weekend').value =
      nearestLimit(student?.weekendMinutes ?? student?.weekdayMinutes ?? 60);
  renderEditToggles();
  renderSwatches();
  $('dash-card').hidden = !student;
  if (student) {
    renderDashboard(student.id);
  }
  $('edit-title').focus();
  $('edit-section').scrollIntoView({block: 'start'});
}

function closeEdit() {
  editing = null;
  $('edit-section').hidden = true;
  keepFocus($('list-title'));
}

$('pin-toggle').addEventListener('change', renderEditToggles);
$('limit-toggle').addEventListener('change', renderEditToggles);
$('add-student').addEventListener('click', () => openEdit(null));
$('edit-cancel').addEventListener('click', () => {
  closeEdit();
  $('list-title').focus();
});

const SAVE_ERRORS: Record<string, string> = {
  name: 'errorName',
  duplicate: 'errorDuplicate',
  full: 'errorFull',
  pin: 'errorPin',
  write: 'errorWrite',
  locked: 'errorLocked',
};

$('edit-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  if (editing === null) {
    return;
  }
  const existing = state.students.find(s => s.id === editing);
  const name = $<HTMLInputElement>('name-input').value.trim();
  if (!name || name.length > 20) {
    showError('edit-error', 'errorName');
    $('name-input').focus();
    return;
  }
  const wantsPin = $<HTMLInputElement>('pin-toggle').checked;
  const pin = $<HTMLInputElement>('student-pin').value.trim();
  if (wantsPin && (pin || !existing?.hasPin) && !STUDENT_PIN.test(pin)) {
    showError('edit-error', 'errorPin');
    $('student-pin').focus();
    return;
  }
  const colour = document.querySelector<HTMLInputElement>(
      'input[name="colour"]:checked');
  const student: Record<string, unknown> = {
    name,
    grade: Number($<HTMLSelectElement>('class-select').value),
    color: Number(colour?.value ?? 0),
    ownLimit: $<HTMLInputElement>('limit-toggle').checked,
    weekdayMinutes: Number($<HTMLSelectElement>('limit-weekday').value),
    weekendMinutes: Number($<HTMLSelectElement>('limit-weekend').value),
  };
  if (editing) {
    student['id'] = editing;
  }
  if (wantsPin && pin) {
    student['pin'] = pin;
  } else if (!wantsPin && existing?.hasPin) {
    student['removePin'] = true;
  }
  const button = $<HTMLButtonElement>('edit-save');
  button.disabled = true;
  let result: Result;
  try {
    result = await sendWithPromise('saveStudent', student) as Result;
  } finally {
    button.disabled = false;
  }
  if (!result.ok) {
    showError('edit-error', SAVE_ERRORS[result.error ?? ''] ?? 'errorWrite',
              String(state.maxStudents));
    if (result.error === 'locked') {
      await refresh();
      renderManage();
    }
    return;
  }
  await refresh();
  renderManage();
  closeEdit();
  $('list-title').focus();
  reveal($('saved'));
});

async function removeStudent(student: Student) {
  if (!window.confirm(t('removeConfirm').replace('$1', student.name))) {
    return;
  }
  await sendWithPromise('removeStudent', student.id);
  if (editing === student.id) {
    editing = null;
    $('edit-section').hidden = true;
  }
  await refresh();
  renderManage();
  $('list-title').focus();
}

// The student's own dashboard link.
let dashboardFor = '';

async function renderDashboard(id: string) {
  dashboardFor = id;
  hideError('dash-error');
  const dash = await sendWithPromise('getStudentDashboard', id) as Dashboard;
  if (dashboardFor !== id) {
    return;
  }
  if (!dash.ok) {
    $('dash-card').hidden = true;
    return;
  }
  $('dash-linked').hidden = !dash.linked;
  $('dash-form').hidden = dash.linked;
  if (dash.linked) {
    let line = t('dashLinkedTo').replace('$1', dash.serverName || dash.serverUrl)
        .replace('$2', dash.deviceName);
    line += ' ' + (dash.lastReport ?
        t('dashLastReport').replace('$1', dash.lastReport) :
        t('dashNeverReported'));
    if (dash.revoked) {
      line += ' ' + t('dashRevoked');
    }
    $('dash-linked-text').textContent = line;
  } else {
    const device = $<HTMLInputElement>('dash-device');
    const student = state.students.find(s => s.id === id);
    if (!device.value && student) {
      device.value = t('dashDeviceDefault').replace('$1', student.name);
    }
  }
}

const LINK_ERRORS: Record<string, string> = {
  bad_url: 'dashErrorUrl',
  code_invalid: 'dashErrorCode',
  network: 'dashErrorNetwork',
  rate_limited: 'dashErrorRateLimited',
  locked: 'errorLocked',
};

$('dash-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const id = dashboardFor;
  const server = $<HTMLInputElement>('dash-server').value.trim();
  const code = $<HTMLInputElement>('dash-code').value.trim();
  const device = $<HTMLInputElement>('dash-device').value.trim();
  if (!/^https:\/\//i.test(server)) {
    showError('dash-error', 'dashErrorUrl');
    return;
  }
  if (!code || !device) {
    showError('dash-error', 'dashErrorMissing');
    return;
  }
  const button = $<HTMLButtonElement>('dash-link');
  button.disabled = true;
  let result: Result;
  try {
    result = await sendWithPromise('linkStudentDashboard', id, server, code,
                                   device) as Result;
  } finally {
    button.disabled = false;
  }
  if (!result.ok) {
    showError('dash-error', LINK_ERRORS[result.error ?? ''] ?? 'dashErrorServer');
    return;
  }
  $<HTMLInputElement>('dash-code').value = '';
  await renderDashboard(id);
  await refresh();
  renderManage();
  keepFocus($('dash-unlink'));
});

$('dash-unlink').addEventListener('click', async () => {
  if (!window.confirm(t('dashUnlinkConfirm'))) {
    return;
  }
  const id = dashboardFor;
  await sendWithPromise('unlinkStudentDashboard', id);
  await renderDashboard(id);
  await refresh();
  renderManage();
  keepFocus($('dash-server'));
});

async function saveSwitchSettings() {
  $('switch-saved').hidden = true;
  const result = await sendWithPromise('saveSwitchSettings', {
    closeTabs: $<HTMLInputElement>('close-tabs').checked,
    clearData: $<HTMLInputElement>('clear-data').checked,
  }) as Result;
  await refresh();
  renderManage();
  if (result.ok) {
    reveal($('switch-saved'));
  }
}

$('close-tabs').addEventListener('change', saveSwitchSettings);
$('clear-data').addEventListener('change', async () => {
  const box = $<HTMLInputElement>('clear-data');
  // Turning it on signs everyone out of websites at each switch: ask first.
  if (box.checked && !window.confirm(t('clearDataConfirm'))) {
    box.checked = false;
    return;
  }
  await saveSwitchSettings();
});

$('unlock-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const input = $<HTMLInputElement>('unlock-pin');
  const pin = input.value.trim();
  if (!/^[0-9]{4,12}$/.test(pin)) {
    showError('unlock-error', 'errorPinFormat');
    return;
  }
  const result = await sendWithPromise('unlock', pin) as Result;
  input.value = '';
  if (!result.ok) {
    if (result.retryAfterSeconds && result.retryAfterSeconds > 0) {
      showError('unlock-error', 'tryAgainIn', String(result.retryAfterSeconds));
    } else {
      showError('unlock-error', 'errorWrongPin');
    }
    input.focus();
    return;
  }
  hideError('unlock-error');
  await refresh();
  renderManage();
  $('list-title').focus();
});

$('lock').addEventListener('click', async () => {
  await sendWithPromise('lock');
  await refresh();
  renderManage();
  $('unlock-pin').focus();
});

// ---------------------------------------------------------------------------

async function main() {
  await refresh();
  const manage = new URLSearchParams(location.search).has('manage');
  if (manage) {
    document.title = t('manageTitle');
    fillSelects();
    $('manage-view').hidden = false;
    renderManage();
    return;
  }
  document.body.classList.add('picker');
  $('picker-view').hidden = false;
  renderPicker();
}

main();
