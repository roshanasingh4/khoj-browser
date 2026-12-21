// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://learning: the student's own learning time, measured on this
// computer, with corrections. The browser side is LearningHandler
// (browser/webui/khoj/khoj_learning_handler.cc) and LearningTracker
// (browser/khoj/khoj_learning.cc).

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

interface Day {
  date: string;  // YYYY-MM-DD
  minutes: number;
}

interface Subject {
  id: string;
  label: string;
  minutes: number;
}

interface Topic {
  id: string;
  label: string;
  subjectLabel: string;
  minutes: number;
}

interface Site {
  domain: string;
  minutes: number;
  autoSubject: string;
  autoSubjectLabel: string;
  override: string;  // '', a subject id or 'not_learning'.
}

interface Summary {
  days: number;
  totalMinutes: number;
  daily: Day[];
  subjects: Subject[];
  topics: Topic[];
  sites: Site[];
  subjectOptions: Array<{id: string, label: string}>;
}

interface Sharing {
  linked: boolean;
  serverName: string;
}

interface Result {
  ok: boolean;
}

// The daily limit for sites that are not learning sites
// (browser/khoj/khoj_time_limit.h).
interface TimeLimit {
  active?: boolean;
  limitMinutes?: number;
  usedMinutes?: number;
  remainingMinutes?: number;
  timeUp?: boolean;
}

const NOT_LEARNING = 'not_learning';
let days = 7;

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

// "2 h 5 min", "45 min" (localized units).
function duration(minutes: number): string {
  const hours = Math.floor(minutes / 60);
  const rest = minutes % 60;
  if (hours === 0) {
    return text('minutesShort', String(rest));
  }
  if (rest === 0) {
    return text('hoursShort', String(hours));
  }
  return text('hoursMinutesShort', String(hours), String(rest));
}

function dayLabel(date: string, long: boolean): string {
  const [y, m, d] = date.split('-').map(Number);
  const value = new Date(y!, m! - 1, d!);
  const language = document.documentElement.lang || 'en';
  return new Intl.DateTimeFormat(
             language,
             long ? {weekday: 'long', day: 'numeric', month: 'long'} :
                    (days <= 7 ? {weekday: 'short'} :
                                 {day: 'numeric', month: 'short'}))
      .format(value);
}

// Shows a status message in its live region; if it is already shown, after
// a short gap, so a repeated message is announced again.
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

function element<K extends keyof HTMLElementTagNameMap>(
    tag: K, className?: string, content?: string): HTMLElementTagNameMap[K] {
  const el = document.createElement(tag);
  if (className) {
    el.className = className;
  }
  if (content !== undefined) {
    el.textContent = content;
  }
  return el;
}

function renderChart(daily: Day[]) {
  const chart = $('daily-chart');
  const max = Math.max(1, ...daily.map(day => day.minutes));
  chart.toggleAttribute('data-dense', daily.length > 10);
  chart.setAttribute(
      'aria-label',
      daily.map(day => `${dayLabel(day.date, true)}: ${duration(day.minutes)}`)
          .join('; '));
  chart.replaceChildren(...daily.map((day, i) => {
    const column = element('div', 'day');
    column.title = `${dayLabel(day.date, true)}: ${duration(day.minutes)}`;
    const bar = element('div', 'day-bar');
    bar.style.height = `${Math.round(day.minutes / max * 100)}%`;
    bar.toggleAttribute('data-zero', day.minutes === 0);
    const label = element('span', 'day-label', dayLabel(day.date, false));
    // On 30 days, label every 5th day and today.
    label.toggleAttribute('data-show', i % 5 === 0 || i === daily.length - 1);
    label.setAttribute('aria-hidden', 'true');
    column.append(bar, label);
    return column;
  }));
}

function renderSubjects(subjects: Subject[]) {
  const max = Math.max(1, ...subjects.map(s => s.minutes));
  $('subjects').replaceChildren(...subjects.map(subject => {
    const item = element('li');
    const track = element('div', 'track');
    const fill = element('div', 'fill');
    fill.style.width = `${Math.max(2, Math.round(subject.minutes / max * 100))}%`;
    track.append(fill);
    track.setAttribute('aria-hidden', 'true');
    item.append(element('span', 'name', subject.label),
                element('span', 'value', duration(subject.minutes)), track);
    return item;
  }));
}

function renderTopics(topics: Topic[]) {
  $('topics-empty').hidden = topics.length > 0;
  $('topics').replaceChildren(...topics.map(topic => {
    const item = element('li');
    item.append(element('span', 'name', topic.label),
                element('span', 'value', duration(topic.minutes)),
                element('span', 'subject', topic.subjectLabel));
    return item;
  }));
}

function renderSites(summary: Summary) {
  $('sites').replaceChildren(...summary.sites.map(site => {
    const row = element('tr');
    row.toggleAttribute('data-excluded', site.override === NOT_LEARNING);
    const select = element('select');
    select.setAttribute('aria-label', text('countsAsFor', site.domain));
    const automatic = element(
        'option', undefined,
        site.autoSubjectLabel ? text('automatic', site.autoSubjectLabel) :
                                text('automaticNone'));
    automatic.value = '';
    select.append(automatic);
    for (const option of summary.subjectOptions) {
      const el = element('option', undefined, option.label);
      el.value = option.id;
      select.append(el);
    }
    const notLearning = element('option', undefined, text('notLearning'));
    notLearning.value = NOT_LEARNING;
    select.append(notLearning);
    select.value = site.override;
    select.dataset['domain'] = site.domain;
    select.addEventListener('change', async () => {
      const result = await sendWithPromise(
                         'setSiteSubject', site.domain, select.value) as Result;
      if (result.ok) {
        await render();
        // The table was redrawn: return focus to this site's choice.
        document
            .querySelector<HTMLSelectElement>(
                `#sites select[data-domain="${CSS.escape(site.domain)}"]`)
            ?.focus();
        reveal($('saved'));
      }
    });
    const domain = element('td', 'domain', site.domain);
    const time = element('td', 'num', duration(site.minutes));
    const control = element('td');
    control.append(select);
    row.append(domain, time, control);
    return row;
  }));
}

async function renderSharing() {
  const sharing = await sendWithPromise('getSharing') as Sharing;
  const el = $('sharing');
  el.dataset['linked'] = String(!!sharing.linked);
  el.textContent = sharing.linked ? text('sharedWith', sharing.serverName) :
                                    text('notShared');
}

async function render() {
  const summary = await sendWithPromise('getLearning', days) as Summary;
  const hasData = summary.totalMinutes > 0 || summary.sites?.length > 0;
  $('empty').hidden = hasData;
  $('content').hidden = !hasData;
  $('saved').hidden = true;
  if (!hasData) {
    return;
  }
  $('stat-total').textContent = duration(summary.totalMinutes);
  $('stat-average').textContent =
      duration(Math.round(summary.totalMinutes / summary.days));
  $('stat-top').textContent =
      summary.subjects[0]?.label ?? text('noneYet');
  renderChart(summary.daily);
  renderSubjects(summary.subjects);
  renderTopics(summary.topics);
  renderSites(summary);
}

for (const button of document.querySelectorAll<HTMLButtonElement>(
         '.range button')) {
  button.addEventListener('click', async () => {
    days = Number(button.dataset['days']);
    for (const other of document.querySelectorAll('.range button')) {
      other.setAttribute('aria-pressed', String(other === button));
    }
    await render();
  });
}

$('clear').addEventListener('click', async () => {
  if (!window.confirm(text('clearConfirm'))) {
    return;
  }
  const result = await sendWithPromise('clearHistory') as Result;
  if (result.ok) {
    await render();
    reveal($('cleared'));
  }
});

// Shown only when a guardian or school set a limit for today.
async function renderTimeLimit() {
  const limit = await sendWithPromise('getTimeLimit') as TimeLimit;
  const box = $('time-today');
  box.hidden = !limit.active;
  if (!limit.active) {
    return;
  }
  const total = limit.limitMinutes || 0;
  const used = Math.min(total, limit.usedMinutes || 0);
  box.toggleAttribute('data-up', !!limit.timeUp);
  $('time-today-text').textContent = limit.timeUp ?
      text('timeTodayUp', duration(total)) :
      text('timeTodayLeft', duration(limit.remainingMinutes || 0),
           duration(total));
  $('time-fill').style.width =
      `${total > 0 ? Math.round(used / total * 100) : 0}%`;
}

// A class session or school time from the school's dashboard
// (ClassroomClient::GetStatus()), read only.
interface Classroom {
  active?: boolean;
  kind?: 'session'|'schoolTime';
  title?: string;
  endsAtText?: string;
  learningSites?: boolean;
}

async function renderClassroom() {
  const room = await sendWithPromise('getClassroom') as Classroom;
  const box = $('class-now');
  box.hidden = !room.active;
  if (!room.active) {
    return;
  }
  const session = room.kind === 'session';
  $('class-now-title').textContent = session ?
      text('classNow', room.title || '', room.endsAtText || '') :
      text('schoolTimeNow', room.endsAtText || '');
  $('class-now-text').textContent = text(
      !session ? 'schoolTimeExplain' :
      room.learningSites ? 'classExplainLearning' : 'classExplain');
}

// On a shared device: whose learning this is (StudentsHandler, read only).
interface Students {
  students: unknown[];
  active: {kind: 'device'|'student'|'nobody'|'guardian', name?: string,
           color?: number};
}
const STUDENT_COLOURS = ['blue', 'green', 'red', 'purple', 'orange', 'teal',
                         'pink', 'brown'];

async function renderStudent() {
  const state = await sendWithPromise('getStudents') as Students;
  const bar = $('student-bar');
  bar.hidden = state.students.length === 0;
  if (bar.hidden) {
    return;
  }
  const avatar = $('student-avatar');
  const active = state.active;
  if (active.kind === 'student' && active.name) {
    const first = new Intl.Segmenter(document.documentElement.lang || 'en',
                                     {granularity: 'grapheme'})
                      .segment(active.name)[Symbol.iterator]().next();
    avatar.textContent = first.done ? '' : first.value.segment.toLocaleUpperCase();
    avatar.dataset['colour'] = STUDENT_COLOURS[active.color ?? 0] ?? 'blue';
    $('student-text').textContent = text('studentShowing', active.name);
  } else {
    avatar.textContent = '';
    avatar.dataset['colour'] = 'none';
    $('student-text').textContent = active.kind === 'guardian' ?
        text('studentGuardian') : text('studentNobody');
  }
}

// Eye care breaks (EyeCare::GetStatus(), browser/khoj/khoj_eye_care.h).
// Only the student using Khoj sees this; "Check your eyes" is never shown
// on any other page.
interface EyeCare {
  available?: boolean;
  breakMinutes?: number;
  twenty?: boolean;
  locked?: boolean;
  longestMinutes?: number;
  breaks?: number;
  eyeCheck?: boolean;
}

async function renderEyeCare() {
  const eye = await sendWithPromise('getEyeCare') as EyeCare;
  const section = $('eye');
  section.hidden = !eye.available;
  if (!eye.available) {
    return;
  }
  $('eye-check').hidden = !eye.eyeCheck;
  $('eye-longest').textContent = duration(eye.longestMinutes || 0);
  $('eye-breaks').textContent =
      new Intl.NumberFormat(document.documentElement.lang || 'en')
          .format(eye.breaks || 0);
  const select = $<HTMLSelectElement>('eye-break');
  $<HTMLOptionElement>('eye-break-off').disabled = !!eye.locked;
  $('eye-locked').hidden = !eye.locked;
  select.value = String(eye.breakMinutes ?? 45);
  $<HTMLInputElement>('eye-twenty').checked = !!eye.twenty;
}

async function saveEyeCare(event: Event) {
  const result = await sendWithPromise(
                     'setEyeCare',
                     Number($<HTMLSelectElement>('eye-break').value),
                     $<HTMLInputElement>('eye-twenty').checked) as Result;
  await renderEyeCare();
  // Keep the keyboard on the choice that was changed.
  (event.target as HTMLElement).focus();
  if (result.ok) {
    reveal($('eye-saved'));
  }
}

$('eye-break').addEventListener('change', saveEyeCare);
$('eye-twenty').addEventListener('change', saveEyeCare);
$('eye-check-hide').addEventListener('click', async () => {
  await sendWithPromise('hideEyeCheck');
  await renderEyeCare();
  // The card is gone: keep the keyboard in the section.
  $('eye-title').setAttribute('tabindex', '-1');
  $('eye-title').focus();
});

renderStudent();
renderSharing();
renderEyeCare();
renderTimeLimit();
renderClassroom();
render();
