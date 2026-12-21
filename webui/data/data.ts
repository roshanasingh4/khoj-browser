// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://data: the data meter, the data budget and data saver. Everything
// here is counted and kept on this device. The browser side is DataHandler
// (browser/webui/khoj/khoj_data_handler.cc) and DataSaver
// (browser/khoj/khoj_data_saver.cc).

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

type Mode = 'off'|'mobile'|'always';
type Period = 'none'|'daily'|'monthly';

interface Bytes {
  mobile: number;
  other: number;
}

interface Settings {
  mode: Mode;
  fewerImages: boolean;
  budget: Period;
  budgetMB: number;
  renewDay: number;
  countAll: boolean;
  imageSites?: string[];
}

interface Usage {
  loaded: boolean;
  active: boolean;
  onMobile: boolean;
  connection: 'mobile'|'metered'|'wifi'|'ethernet'|'offline'|'other';
  meteredKnown: boolean;
  examRunning: boolean;
  settings: Settings;
  today: Bytes;
  budget: {
    period: Period,
    bytes: number,
    used: number,
    percent: number,
    cycleStart: string,
    cycleEnd: string,
  };
  notice: ''|'day80'|'day100'|'cycle80'|'cycle100';
  days: Array<Bytes&{date: string}>;
  sites: Array<Bytes&{site: string, images: boolean}>;
  noPage: Bytes;
  privateWindows: Bytes;
}

interface Result {
  ok: boolean;
}

const MB = 1000 * 1000;
const GB = 1000 * MB;
const NOTICE_KEYS: Record<string, string> = {
  day80: 'noticeDay80',
  day100: 'noticeDay100',
  cycle80: 'noticeCycle80',
  cycle100: 'noticeCycle100',
};
const CONNECTION_KEYS: Record<string, string> = {
  mobile: 'connectionMobile',
  metered: 'connectionMetered',
  wifi: 'connectionWifi',
  ethernet: 'connectionEthernet',
  offline: 'connectionOffline',
  other: 'connectionOther',
};

let usage: Usage|null = null;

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

function language(): string {
  return document.documentElement.lang || 'en';
}

function number(value: number, digits: number): string {
  return new Intl.NumberFormat(language(), {maximumFractionDigits: digits})
      .format(value);
}

// Decimal units, as phone plans and the system's data meter use them:
// "820 KB", "412 MB", "1.2 GB".
function amount(bytes: number): string {
  // The number and its unit stay on one line.
  return unitAmount(bytes).replace(/ /g, '\u00a0');
}

function unitAmount(bytes: number): string {
  if (bytes >= GB) {
    return text('bytesGB', number(bytes / GB, bytes >= 100 * GB ? 0 : 1));
  }
  if (bytes >= MB) {
    return text('bytesMB', number(bytes / MB, bytes >= 10 * MB ? 0 : 1));
  }
  return text('bytesKB', number(Math.ceil(bytes / 1000), 0));
}

function parseDate(date: string): Date {
  const [y, m, d] = date.split('-').map(Number);
  return new Date(y!, m! - 1, d!);
}

function dayLabel(date: string, style: 'long'|'short'): string {
  return new Intl.DateTimeFormat(
             language(),
             style === 'long' ? {weekday: 'long', day: 'numeric', month: 'long'} :
                                {day: 'numeric', month: 'short'})
      .format(parseDate(date));
}

// Shows a message in its live region; if it is already shown, after a
// short gap, so a repeated message is announced again.
function toast(key: string) {
  const el = $('toast');
  el.textContent = text(key);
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

function renderStatus(data: Usage) {
  const mode = data.settings.mode;
  const status = $('status');
  status.dataset['state'] = data.active ? 'on' : mode === 'off' ? 'off' : 'waiting';
  $('status-title').textContent = text(
      data.active ? (mode === 'always' ? 'statusOnAlways' : 'statusOnMobile') :
      mode === 'off' ? 'statusOff' : 'statusWaiting');
  $('status-connection').textContent =
      text(CONNECTION_KEYS[data.connection] ?? 'connectionOther');
  $('exam-note').hidden = !(data.examRunning && data.settings.fewerImages);
}

function renderToday(data: Usage) {
  $('today-mobile').textContent = amount(data.today.mobile);
  $('today-other').textContent = amount(data.today.other);
  const budget = data.budget;
  const hasBudget = budget.period !== 'none' && budget.bytes > 0;
  const left = budget.bytes - budget.used;
  $('today-left').textContent = !hasBudget ? text('budgetNoneValue') :
      left >= 0 ? text('budgetLeftValue', amount(left)) :
                  text('budgetOverValue', amount(-left));
  $('meter').hidden = !hasBudget;
  if (hasBudget) {
    $('meter-text').textContent = budget.period === 'daily' ?
        text('budgetDayLine', amount(budget.used), amount(budget.bytes)) :
        text('budgetCycleLine', amount(budget.used), amount(budget.bytes),
             dayLabel(budget.cycleStart, 'short'),
             dayLabel(budget.cycleEnd, 'short'));
    const percent = Math.min(100, budget.percent);
    const track = $('meter-track');
    track.setAttribute('aria-valuenow', String(percent));
    track.setAttribute('aria-label', text('meterLabel', String(budget.percent)));
    track.dataset['level'] =
        budget.percent >= 100 ? 'full' : budget.percent >= 80 ? 'high' : 'ok';
    $('meter-fill').style.width = `${percent}%`;
  }
  const notice = $('budget-notice');
  const key = NOTICE_KEYS[data.notice];
  notice.hidden = !key;
  if (key) {
    notice.textContent = text(key, String(budget.percent));
  }
}

function renderSaver(data: Usage) {
  for (const input of document.querySelectorAll<HTMLInputElement>(
           'input[name="mode"]')) {
    input.checked = input.value === data.settings.mode;
  }
  $('mode-mobile-sub').textContent =
      text(data.meteredKnown ? 'modeMobileSub' : 'modeMobileSubLimited');
  $<HTMLInputElement>('fewer-images').checked = data.settings.fewerImages;
  $('image-sites').hidden = !data.settings.fewerImages;
  renderImageSites(data.settings.imageSites ?? []);
}

function renderImageSites(sites: string[]) {
  $('image-sites-empty').hidden = sites.length > 0;
  $('image-site-list').hidden = sites.length === 0;
  $('image-site-list').replaceChildren(...sites.map(site => {
    const item = element('li');
    const remove = element('button', 'text', text('imageSiteRemove'));
    remove.type = 'button';
    remove.dataset['site'] = site;
    remove.setAttribute('aria-label', text('imageSiteRemoveLabel', site));
    remove.addEventListener('click', async () => {
      const result = await sendWithPromise('setSiteImages', site, false) as Result;
      if (result.ok) {
        await render();
        $('image-site-input').focus();
        toast('saved');
      }
    });
    item.append(element('span', 'site-name', site), remove);
    return item;
  }));
}

function renderBudget(settings: Settings) {
  for (const input of document.querySelectorAll<HTMLInputElement>(
           'input[name="budget"]')) {
    input.checked = input.value === settings.budget;
  }
  const inGB = settings.budgetMB >= 1000 && settings.budgetMB % 100 === 0;
  $<HTMLInputElement>('budget-amount').value =
      inGB ? String(settings.budgetMB / 1000) : String(settings.budgetMB);
  $<HTMLSelectElement>('budget-unit').value = inGB ? 'gb' : 'mb';
  const renew = $<HTMLSelectElement>('renew-day');
  if (renew.options.length === 0) {
    for (let day = 1; day <= 31; ++day) {
      const option = element('option', undefined, number(day, 0));
      option.value = String(day);
      renew.append(option);
    }
  }
  renew.value = String(settings.renewDay);
  $<HTMLInputElement>('count-all').checked = settings.countAll;
  updateBudgetFields();
}

function chosenPeriod(): Period {
  return (document.querySelector<HTMLInputElement>(
              'input[name="budget"]:checked')?.value ?? 'none') as Period;
}

function updateBudgetFields() {
  const period = chosenPeriod();
  $('budget-fields').hidden = period === 'none';
  $('renew-field').hidden = period !== 'monthly';
  $('renew-hint').hidden = period !== 'monthly';
}

function renderHistory(data: Usage) {
  const total = data.days.reduce((sum, day) => sum + day.mobile + day.other, 0);
  const mobile = data.days.reduce((sum, day) => sum + day.mobile, 0);
  $('history-total').textContent =
      text('historyTotal', amount(total), amount(mobile));
  const chart = $('chart');
  const max = Math.max(1, ...data.days.map(day => day.mobile + day.other));
  const describe = (day: Bytes&{date: string}) => text(
      'chartDay', dayLabel(day.date, 'long'), amount(day.mobile),
      amount(day.other));
  chart.setAttribute(
      'aria-label',
      `${text('historyTitle')}. ${$('history-total').textContent}`);
  chart.replaceChildren(...data.days.map((day, i) => {
    const column = element('div', 'day');
    column.title = describe(day);
    const bar = element('div', 'day-bar');
    bar.style.height = `${(day.mobile + day.other) / max * 100}%`;
    bar.toggleAttribute('data-zero', day.mobile + day.other === 0);
    const sum = day.mobile + day.other;
    if (sum > 0) {
      const mobilePart = element('span', 'part-mobile');
      mobilePart.style.height = `${day.mobile / sum * 100}%`;
      bar.append(mobilePart);
    }
    const label = element('span', 'day-label', dayLabel(day.date, 'short'));
    // Label every 5th day and today.
    // Label every 5th day back from today, or every 10th on narrow screens.
    const back = data.days.length - 1 - i;
    label.toggleAttribute('data-show', back % 5 === 0);
    label.toggleAttribute('data-show-narrow', back % 10 === 0);
    label.setAttribute('aria-hidden', 'true');
    column.append(bar, label);
    return column;
  }));
}

function siteRow(name: string, sub: string|null, bytes: Bytes,
                 images: boolean|null, site: string|null) {
  const row = element('tr');
  const cell = element('td', 'site');
  cell.append(element('span', 'site-name', name));
  if (sub) {
    cell.append(element('span', 'site-sub', sub));
    row.dataset['special'] = '';
  }
  const mobile = element('td', 'num', amount(bytes.mobile));
  const other = element('td', 'num', amount(bytes.other));
  // Shown before the amounts on narrow screens, where the table has no head.
  mobile.dataset['label'] = text('mobileColumn');
  other.dataset['label'] = text('otherColumn');
  row.append(cell, mobile, other);
  const control = element('td', 'images-col');
  if (images !== null && site) {
    const button = element('button', 'show-images', text('showImages'));
    button.type = 'button';
    button.dataset['site'] = site;
    button.setAttribute('aria-pressed', String(images));
    button.setAttribute('aria-label', text('showImagesLabel', site));
    button.addEventListener('click', async () => {
      const show = button.getAttribute('aria-pressed') !== 'true';
      const result = await sendWithPromise('setSiteImages', site, show) as Result;
      if (result.ok) {
        await render();
        document
            .querySelector<HTMLButtonElement>(
                `#sites button[data-site="${CSS.escape(site)}"]`)
            ?.focus();
        toast('saved');
      } else {
        toast('saveFailed');
      }
    });
    control.append(button);
  }
  row.append(control);
  return row;
}

function renderSites(data: Usage) {
  const fewerImages = data.settings.fewerImages;
  const rows: HTMLTableRowElement[] = data.sites.map(
      site => siteRow(site.site, null, site, fewerImages ? site.images : null,
                      site.site));
  if (data.privateWindows.mobile + data.privateWindows.other > 0) {
    rows.push(siteRow(text('sitePrivate'), text('sitePrivateSub'),
                      data.privateWindows, null, null));
  }
  if (data.noPage.mobile + data.noPage.other > 0) {
    rows.push(siteRow(text('siteNoPage'), text('siteNoPageSub'), data.noPage,
                      null, null));
  }
  $('sites-empty').hidden = rows.length > 0;
  $('sites-block').hidden = rows.length === 0;
  $('sites').replaceChildren(...rows);
  $('sites-block').toggleAttribute('data-images', fewerImages);
}

async function render() {
  const data = await sendWithPromise('getDataUsage') as Usage;
  usage = data;
  renderStatus(data);
  renderToday(data);
  renderSaver(data);
  renderHistory(data);
  renderSites(data);
}

function currentSettings(): Settings {
  const settings = {...usage!.settings};
  delete settings.imageSites;
  return settings;
}

async function save(settings: Settings): Promise<boolean> {
  const result = await sendWithPromise('setDataSettings', settings) as Result;
  toast(result.ok ? 'saved' : 'saveFailed');
  await render();
  return result.ok;
}

for (const input of document.querySelectorAll<HTMLInputElement>(
         'input[name="mode"]')) {
  input.addEventListener('change', async () => {
    if (input.checked && usage) {
      await save({...currentSettings(), mode: input.value as Mode});
    }
  });
}

$<HTMLInputElement>('fewer-images').addEventListener('change', async e => {
  if (usage) {
    await save({
      ...currentSettings(),
      fewerImages: (e.target as HTMLInputElement).checked,
    });
  }
});

for (const input of document.querySelectorAll<HTMLInputElement>(
         'input[name="budget"]')) {
  input.addEventListener('change', updateBudgetFields);
}

$('budget-form').addEventListener('submit', async e => {
  e.preventDefault();
  if (!usage) {
    return;
  }
  const period = chosenPeriod();
  const amountInput = $<HTMLInputElement>('budget-amount');
  let budgetMB = usage.settings.budgetMB;
  if (period !== 'none') {
    const value = Number(amountInput.value.replace(',', '.'));
    const unit = $<HTMLSelectElement>('budget-unit').value === 'gb' ? 1000 : 1;
    budgetMB = Math.round(value * unit);
    const valid = Number.isFinite(value) && budgetMB >= 1 &&
        budgetMB <= 10 * 1000 * 1000;
    $('budget-error').hidden = valid;
    amountInput.setAttribute('aria-invalid', String(!valid));
    if (!valid) {
      amountInput.focus();
      return;
    }
  }
  $('budget-error').hidden = true;
  amountInput.removeAttribute('aria-invalid');
  await save({
    ...currentSettings(),
    budget: period,
    budgetMB,
    renewDay: Number($<HTMLSelectElement>('renew-day').value) || 1,
    countAll: $<HTMLInputElement>('count-all').checked,
  });
});

$('image-site-form').addEventListener('submit', async e => {
  e.preventDefault();
  const input = $<HTMLInputElement>('image-site-input');
  const value = input.value.trim();
  const result = value ?
      await sendWithPromise('setSiteImages', value, true) as Result :
      {ok: false};
  $('image-site-error').hidden = result.ok;
  input.setAttribute('aria-invalid', String(!result.ok));
  if (result.ok) {
    input.value = '';
    input.removeAttribute('aria-invalid');
    await render();
    toast('saved');
  } else {
    input.focus();
  }
});

$('clear').addEventListener('click', async () => {
  if (!window.confirm(text('clearConfirm'))) {
    return;
  }
  const result = await sendWithPromise('clearDataUsage') as Result;
  if (result.ok) {
    await render();
    toast('cleared');
  }
});

render().then(() => {
  if (usage) {
    renderBudget(usage.settings);
  }
});
