// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://blocked: says why a site is blocked and what the student can do
// next. The browser side is BlockedHandler
// (browser/webui/khoj/khoj_blocked_handler.cc).

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

// adult: Khoj's built-in list. filter: the family filter (DNS).
// guardian: the guardian's own list. allowed: a guardian list block that
// has since been lifted. timelimit: today's time for sites that are not
// learning sites is used up (browser/khoj/khoj_time_limit.h).
// timeAvailable: there is time again (added, or a new day). class: a class
// session or school time from the school's dashboard allows only some
// sites now (browser/khoj/khoj_classroom.h). classOver: it has ended.
// unknown: anything else.
type Reason = 'adult'|'filter'|'guardian'|'allowed'|'timelimit'|
    'timeAvailable'|'class'|'classOver'|'unknown';
type Status = 'pending'|'approved'|'denied'|'expired';

interface SiteRequest {
  status: Status;
  scope: ''|'today'|'always';
  note: string;
  time: string;  // Localized.
  toDashboard: boolean;
  sent: boolean;
}

// The daily time limit (TimeLimit::GetStatus()).
interface TimeLimit {
  source?: 'none'|'guardian'|'school'|'schoolOff';
  active?: boolean;
  limitMinutes?: number;
  extraMinutes?: number;
  remainingMinutes?: number;
  timeUp?: boolean;
  canAddTime?: boolean;
  // On a shared device, before any student picked their name.
  nobody?: boolean;
}

// A class session or school time (ClassroomClient::GetStatus()).
interface Classroom {
  active?: boolean;
  kind?: 'session'|'schoolTime';
  title?: string;
  endsAtText?: string;
  learningSites?: boolean;
  schoolName?: string;
}

interface State {
  host: string;
  reason: Reason;
  canAsk: boolean;
  hasPin: boolean;
  canGoBack: boolean;
  retryAfterSeconds: number;
  dashboard: {linked: boolean, acceptsRequests: boolean, serverName: string};
  request?: SiteRequest;
  timeLimit?: TimeLimit;
  classroom?: Classroom;
}

interface Result {
  ok: boolean;
  error?: string;
  retryAfterSeconds?: number;
}

// While a request waits, the page rereads the browser's local copy this
// often. The browser itself asks the dashboard every few minutes.
const POLL_MS = 15000;
const MAX_NOTE = 140;

let state: State|null = null;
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

function show(id: string, visible: boolean) {
  $(id).hidden = !visible;
}

// Fields name their error in aria-describedby and are marked invalid while
// it shows. An error already on screen is hidden for a moment first, so a
// repeated one ("That PIN is not right" twice) is announced again.
function showError(id: string, key: string, ...values: string[]) {
  const el = $(id);
  el.textContent = text(key, ...values);
  document.querySelectorAll(`[aria-describedby~="${id}"]`)
      .forEach(field => field.setAttribute('aria-invalid', 'true'));
  if (el.hidden) {
    el.hidden = false;
    return;
  }
  el.hidden = true;
  window.setTimeout(() => {
    el.hidden = false;
  }, 100);
}

function hideError(id: string) {
  const el = $(id);
  el.hidden = true;
  el.textContent = '';
  document.querySelectorAll(`[aria-describedby~="${id}"]`)
      .forEach(field => field.removeAttribute('aria-invalid'));
}

const REASON_KEYS: Record<Reason, string> = {
  adult: 'reasonAdult',
  filter: 'reasonFilter',
  guardian: 'reasonGuardian',
  allowed: 'reasonAllowed',
  timelimit: 'reasonTimeUp',
  timeAvailable: 'reasonTimeAvailable',
  class: 'reasonSchoolTime',
  classOver: 'reasonClassOver',
  unknown: 'reasonUnknown',
};

// "1 h 30 min", "45 min" (localized units).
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

// Why the "Ask my guardian" button is missing, for blocks it cannot lift.
const NO_ASK_KEYS: Record<Reason, string> = {
  adult: 'noAskAdult',
  filter: 'noAskFilter',
  guardian: '',
  allowed: '',
  timelimit: '',
  timeAvailable: '',
  class: 'noAskClass',
  classOver: '',
  unknown: 'noAskUnknown',
};

function renderStatus(s: State) {
  if (s.reason === 'timelimit') {
    show('status', false);
    return;
  }
  if (s.reason === 'class') {
    show('status', false);
    return;
  }
  if (s.reason === 'timeAvailable' || s.reason === 'classOver') {
    // Time was added, a new day began, or the class ended: straight back
    // to the site.
    const left = s.timeLimit?.remainingMinutes || 0;
    $('status').dataset['status'] = 'approved';
    $('status-title').textContent = s.reason === 'classOver' ?
        text('classOverTitle') :
        left > 0 ? text('timeAvailableTitle', duration(left)) :
                   text('approvedTitle');
    $('status-text').textContent = text('timeAvailableText');
    show('status-note', false);
    show('open-site', true);
    show('check-again', false);
    show('ask-again', false);
    show('status', true);
    return;
  }
  const request = s.request;
  const allowed = s.reason === 'allowed';
  // An on-device approval leaves no request, only the allowed state.
  if (!request && !allowed) {
    show('status', false);
    return;
  }
  let status: Status = request ? request.status : 'approved';
  if (allowed) {
    status = 'approved';
  } else if (status === 'approved') {
    // Approved earlier but blocked again since (a "today" approval ran
    // out, or the guardian removed it): the student can ask again.
    status = 'expired';
  }
  const server = s.dashboard.serverName;
  let title: string;
  let body: string;
  switch (status) {
    case 'pending':
      title = text('pendingTitle');
      body = request!.sent ? text('pendingText', server, request!.time) :
                             text('sendingText', server);
      break;
    case 'approved':
      title = text('approvedTitle');
      body = request?.scope === 'today' ? text('approvedToday') :
          request?.scope === 'always'   ? text('approvedAlways') :
                                          text('approvedText');
      break;
    case 'denied':
      title = text('deniedTitle');
      body = text('deniedText');
      break;
    default:
      title = text('expiredTitle');
      body = text('expiredText');
  }
  $('status').dataset['status'] = status;
  $('status-title').textContent = title;
  $('status-text').textContent = body;
  const note = $('status-note');
  note.hidden = !request || !request.note || status !== 'pending';
  note.textContent = request && request.note ? text('yourNote', request.note) : '';
  show('open-site', status === 'approved');
  show('check-again', status === 'pending' && s.dashboard.linked);
  show('ask-again', (status === 'denied' || status === 'expired') && s.canAsk);
  show('status', true);
}

function render(s: State) {
  state = s;
  $('main').removeAttribute('aria-busy');
  $('host').textContent = s.host;
  show('host-line', !!s.host);
  const allowed = s.reason === 'allowed' || s.reason === 'timeAvailable' ||
      s.reason === 'classOver';
  const timeUp = s.reason === 'timelimit';
  const inClass = s.reason === 'class';
  const room = s.classroom || {};
  const session = inClass && room.kind === 'session';
  const limit = s.timeLimit || {};
  $('heading').textContent = text(
      timeUp ? 'headingTimeUp' :
      session ? 'headingClass' :
      inClass ? 'headingSchoolTime' :
      s.reason === 'classOver' ? 'headingClassOver' :
      s.reason === 'timeAvailable' ? 'headingTimeAvailable' :
      allowed ? 'headingAllowed' : 'heading');
  document.title = text(
      timeUp ? 'titleTimeUp' :
      inClass ? 'titleClass' :
      s.reason === 'classOver' ? 'titleClassOver' :
      s.reason === 'timeAvailable' ? 'titleTimeAvailable' :
      allowed ? 'titleAllowed' : 'title');
  const by = $('class-by');
  by.hidden = !inClass || !room.schoolName;
  by.textContent = by.hidden ? '' : text('classBy', room.schoolName || '');
  if (timeUp) {
    // For a school's limit, the line under the notes says who set it.
    const key = limit.extraMinutes ? 'reasonTimeUpExtra' : 'reasonTimeUp';
    $('reason').textContent = text(key, duration(limit.limitMinutes || 0));
  } else if (session) {
    $('reason').textContent = text(
        room.learningSites ? 'reasonClassSessionLearning' :
                             'reasonClassSession',
        room.title || '', room.endsAtText || '');
  } else if (inClass && room.active) {
    $('reason').textContent =
        text('reasonSchoolTime', room.endsAtText || '');
  } else if (inClass) {
    // Ended between the block and this page; refresh() shows classOver.
    $('reason').textContent = text('reasonUnknown');
  } else {
    $('reason').textContent = text(REASON_KEYS[s.reason] || 'reasonUnknown');
  }
  renderTimeLimit(s);
  const noAsk = NO_ASK_KEYS[s.reason] || '';
  $('why-no-ask').textContent = noAsk ? text(noAsk) : '';
  show('why-no-ask', !!noAsk);
  show('reassure', !allowed && !timeUp);
  show('go-back', s.canGoBack);
  // Without "Go back" the new tab button leads.
  $('new-tab').className = s.canGoBack ? 'secondary' : 'primary';

  renderStatus(s);

  const pending = s.request?.status === 'pending' && s.reason === 'guardian';
  const decided = s.request?.status === 'denied' ||
      s.request?.status === 'expired';
  // The ask button opens the panel. After an answer the status card leads
  // instead ("Ask again"). While a request waits, the panel still offers
  // the PIN, for when the guardian is nearby.
  show('ask', s.canAsk && !decided);
  if (!s.canAsk) {
    closeAsk();
  }

  show('pin-explain', s.hasPin);
  show('no-pin', !s.hasPin);
  show('pin-form', s.hasPin);
  show('send-option', s.dashboard.acceptsRequests && !pending);
  $('send-explain').textContent =
      text('sendExplain', s.dashboard.serverName, s.host);
  const unsupported = $('send-unsupported');
  unsupported.hidden = !(s.dashboard.linked && !s.dashboard.acceptsRequests);
  unsupported.textContent = unsupported.hidden ?
      '' : text('sendUnsupported', s.dashboard.serverName);
  if (s.retryAfterSeconds > 0) {
    showError('pin-error', 'tryAgainIn', String(s.retryAfterSeconds));
  }

  window.clearTimeout(pollTimer);
  // While a request waits, and while a class runs (to offer the site once
  // it ends).
  if (pending || s.reason === 'class') {
    pollTimer = window.setTimeout(refresh, POLL_MS);
  }
}

// Time's up: what still works, and adding time with the guardian's PIN.
function renderTimeLimit(s: State) {
  const timeUp = s.reason === 'timelimit';
  const limit = s.timeLimit || {};
  const canAdd = timeUp && !!limit.canAddTime && s.hasPin;
  show('time-notes', timeUp);
  show('add-time', canAdd);
  const noAdd = $('time-no-add');
  show('time-nobody', timeUp && !!limit.nobody);
  const noAddKey = !timeUp || canAdd || limit.nobody ? '' :
      limit.source === 'school' ? 'noAddSchool' :
      limit.source === 'guardian' ? 'noAddMax' : '';
  noAdd.textContent = noAddKey ? text(noAddKey) : '';
  noAdd.hidden = !noAddKey;
  if (!canAdd) {
    closeTime();
  }
  if (timeUp && s.retryAfterSeconds > 0) {
    showError('time-error', 'tryAgainIn', String(s.retryAfterSeconds));
  }
}

function openTime() {
  $('add-time').setAttribute('aria-expanded', 'true');
  show('time-panel', true);
  $('time-title').focus();
}

function closeTime() {
  $('add-time').setAttribute('aria-expanded', 'false');
  show('time-panel', false);
}

async function addTime(event: Event) {
  event.preventDefault();
  const pin = $<HTMLInputElement>('time-pin');
  const minutes = Number(document.querySelector<HTMLInputElement>(
      'input[name="minutes"]:checked')?.value || 15);
  $('time-error').hidden = true;
  if (!/^[0-9]{4,12}$/.test(pin.value)) {
    showError('time-error', 'wrongPin');
    pin.focus();
    return;
  }
  const result =
      await sendWithPromise('addTime', pin.value, minutes) as Result;
  pin.value = '';
  if (result.ok) {
    // Straight back to the page the student was on.
    await sendWithPromise('openSite');
    return;
  }
  if (result.error === 'wrong_pin') {
    if (result.retryAfterSeconds && result.retryAfterSeconds > 0) {
      showError('time-error', 'tryAgainIn', String(result.retryAfterSeconds));
    } else {
      showError('time-error', 'wrongPin');
    }
    pin.focus();
  } else {
    await refresh();
  }
}

async function refresh() {
  render(await sendWithPromise('getBlockState') as State);
}

function openAsk() {
  $('ask').setAttribute('aria-expanded', 'true');
  show('ask-panel', true);
  $('ask-title').focus();
}

function closeAsk() {
  $('ask').setAttribute('aria-expanded', 'false');
  show('ask-panel', false);
}

async function approve(event: Event) {
  event.preventDefault();
  const pin = $<HTMLInputElement>('pin');
  const scope = document.querySelector<HTMLInputElement>(
      'input[name="scope"]:checked')?.value || 'today';
  hideError('pin-error');
  if (!/^[0-9]{4,12}$/.test(pin.value)) {
    showError('pin-error', 'wrongPin');
    pin.focus();
    return;
  }
  const result =
      await sendWithPromise('approveWithPin', pin.value, scope) as Result;
  pin.value = '';
  if (result.ok) {
    // Straight on to the page the student was opening.
    await sendWithPromise('openSite');
    return;
  }
  if (result.error === 'wrong_pin') {
    if (result.retryAfterSeconds && result.retryAfterSeconds > 0) {
      showError('pin-error', 'tryAgainIn', String(result.retryAfterSeconds));
    } else {
      showError('pin-error', 'wrongPin');
    }
    pin.focus();
  } else if (result.error === 'full') {
    showError('pin-error', 'listFull');
  } else {
    await refresh();
  }
}

async function sendRequest(event: Event) {
  event.preventDefault();
  const note = $<HTMLTextAreaElement>('note');
  const button = $<HTMLButtonElement>('send');
  hideError('send-error');
  button.disabled = true;
  const result = await sendWithPromise(
      'sendRequest', note.value.trim().slice(0, MAX_NOTE)) as Result;
  button.disabled = false;
  // Disabling the button took focus away from it; give it back.
  if (document.activeElement === document.body) {
    button.focus();
  }
  const server = state ? state.dashboard.serverName : '';
  if (!result.ok) {
    switch (result.error) {
      case 'network':
        showError('send-error', 'sendNetwork', server);
        break;
      case 'rate_limited':
        showError('send-error', 'sendRateLimited');
        break;
      case 'unsupported':
        showError('send-error', 'sendUnsupported', server);
        break;
      case 'not_linked':
        showError('send-error', 'sendNotLinked');
        break;
      case 'not_blocked':
        await refresh();
        break;
      default:
        showError('send-error', 'sendFailed');
    }
    return;
  }
  note.value = '';
  closeAsk();
  await refresh();
  $('status-title').focus();
}

async function checkAgain() {
  const result = $('check-result');
  result.textContent = text('checking');
  render(await sendWithPromise('checkAgain') as State);
  result.textContent =
      state?.request?.status === 'pending' ? text('stillWaiting') : '';
}

function init() {
  $('go-back').addEventListener('click', () => sendWithPromise('goBack'));
  $('new-tab').addEventListener('click', () => sendWithPromise('newTab'));
  $('open-site').addEventListener('click', () => sendWithPromise('openSite'));
  $('ask').addEventListener('click', () => {
    if ($('ask').getAttribute('aria-expanded') === 'true') {
      closeAsk();
    } else {
      openAsk();
    }
  });
  $('ask-again').addEventListener('click', openAsk);
  $('add-time').addEventListener('click', () => {
    if ($('add-time').getAttribute('aria-expanded') === 'true') {
      closeTime();
    } else {
      openTime();
    }
  });
  $('time-form').addEventListener('submit', addTime);
  $('check-again').addEventListener('click', checkAgain);
  $('pin-form').addEventListener('submit', approve);
  $('send-form').addEventListener('submit', sendRequest);
  $('status-title').tabIndex = -1;
  document.addEventListener('visibilitychange', () => {
    if (document.visibilityState === 'visible') {
      refresh();
    }
  });
  refresh();
}

init();
