// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://reading: the student's own reading and accessibility settings.
// The browser side is ReadingHandler
// (browser/webui/khoj/khoj_reading_handler.cc) and Reading
// (browser/khoj/khoj_reading.cc), which applies them to web pages.

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

type Spacing = 'normal'|'more'|'most';
type Size = 'default'|'larger'|'largest';
type Tint = 'none'|'cream'|'blue'|'green'|'yellow';

interface Settings {
  spacing: Spacing;
  size: Size;
  tint: Tint;
  contrast: boolean;
  ruler: boolean;
  focus: boolean;
}

interface StudentEntry {
  id: string;
  name: string;
  color: number;
}

interface Reply {
  learner: 'device'|'student'|'nobody'|'guardian';
  name?: string;
  color?: number;
  students?: StudentEntry[];
  studentId?: string;
  canChange: boolean;
  settings: Settings;
}

const DEFAULTS: Settings = {
  spacing: 'normal',
  size: 'default',
  tint: 'none',
  contrast: false,
  ruler: false,
  focus: false,
};
const ZOOM: Record<Size, number> = {default: 1, larger: 1.25, largest: 1.5};
const STUDENT_COLOURS = ['blue', 'green', 'red', 'purple', 'orange', 'teal',
                         'pink', 'brown'];

let settings: Settings = {...DEFAULTS};
// The student the guardian is changing; empty otherwise.
let studentId = '';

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

function radios(name: string): HTMLInputElement[] {
  return Array.from(document.querySelectorAll<HTMLInputElement>(
      `input[type="radio"][name="${name}"]`));
}

function showControls() {
  for (const name of ['spacing', 'size', 'tint'] as const) {
    for (const radio of radios(name)) {
      radio.checked = radio.value === settings[name];
    }
  }
  $<HTMLInputElement>('contrast').checked = settings.contrast;
  $<HTMLInputElement>('ruler').checked = settings.ruler;
  $<HTMLInputElement>('focus').checked = settings.focus;
  $<HTMLButtonElement>('reset').disabled =
      JSON.stringify(settings) === JSON.stringify(DEFAULTS);
  showPreview();
}

// The preview card draws the sample text as the page script would.
function showPreview() {
  const preview = $('preview');
  preview.dataset['spacing'] = settings.spacing;
  preview.dataset['tint'] = settings.tint;
  preview.toggleAttribute('data-contrast', settings.contrast);
  preview.style.setProperty('--preview-zoom', String(ZOOM[settings.size]));
  $('ruler-hint').hidden = !settings.ruler;
  if (!settings.ruler) {
    $('preview-ruler').hidden = true;
  }
  // Khoj's own pages follow spacing and the focus outline (khoj_settings.js).
  const root = document.documentElement.classList;
  root.toggle('khoj-spacing-more', settings.spacing === 'more');
  root.toggle('khoj-spacing-most', settings.spacing === 'most');
  root.toggle('khoj-focus-ring', settings.focus);
}

// The ruler in the preview follows the pointer, as on web pages.
function moveRuler(clientY: number) {
  if (!settings.ruler) {
    return;
  }
  const preview = $('preview');
  const rect = preview.getBoundingClientRect();
  const zoom = ZOOM[settings.size];
  const band = 56;
  const y = (clientY - rect.top) / zoom;
  const ruler = $('preview-ruler');
  ruler.hidden = false;
  ruler.style.setProperty('--band-top', `${Math.max(0, y - band / 2)}px`);
  ruler.style.setProperty('--band-bottom', `${y + band / 2}px`);
}

function showToast(id: string) {
  const toast = $(id);
  toast.hidden = true;
  requestAnimationFrame(() => {
    toast.hidden = false;
  });
}

async function save() {
  showControls();
  const reply = await sendWithPromise('setReading', settings, studentId) as
      {ok: boolean};
  $('error').hidden = reply.ok;
  if (reply.ok) {
    showToast('saved');
  }
}

function avatarLetter(name: string): string {
  const first = new Intl.Segmenter(document.documentElement.lang || 'en',
                                   {granularity: 'grapheme'})
                    .segment(name)[Symbol.iterator]().next();
  return first.done ? '' : first.value.segment.toLocaleUpperCase();
}

async function load() {
  const reply = await sendWithPromise('getReading', studentId) as Reply;
  settings = {...DEFAULTS, ...reply.settings};
  studentId = reply.studentId || '';

  const studentBar = $('student-bar');
  studentBar.hidden = reply.learner !== 'student';
  if (reply.learner === 'student' && reply.name) {
    const avatar = $('student-avatar');
    avatar.textContent = avatarLetter(reply.name);
    avatar.dataset['colour'] = STUDENT_COLOURS[reply.color ?? 0] ?? 'blue';
    $('student-text').textContent = text('studentFor', reply.name);
  }

  const guardianBar = $('guardian-bar');
  guardianBar.hidden = reply.learner !== 'guardian';
  if (reply.learner === 'guardian') {
    const select = $<HTMLSelectElement>('guardian-student');
    select.replaceChildren(...(reply.students || []).map(student => {
      const option = document.createElement('option');
      option.value = student.id;
      option.textContent = student.name;
      option.selected = student.id === studentId;
      return option;
    }));
  }

  $('nobody').hidden = reply.learner !== 'nobody';
  $('settings').hidden = !reply.canChange;
  showControls();
}

for (const name of ['spacing', 'size', 'tint'] as const) {
  for (const radio of radios(name)) {
    radio.addEventListener('change', () => {
      if (radio.checked) {
        (settings as unknown as Record<string, string>)[name] = radio.value;
        save();
      }
    });
  }
}
for (const name of ['contrast', 'ruler', 'focus'] as const) {
  const toggle = $<HTMLInputElement>(name);
  toggle.addEventListener('change', () => {
    settings[name] = toggle.checked;
    save();
  });
}
$('reset').addEventListener('click', () => {
  settings = {...DEFAULTS};
  save();
  // The button is now disabled: keep the keyboard focus on the first choice.
  radios('spacing')[0]?.focus();
});
$('guardian-student').addEventListener('change', event => {
  studentId = (event.target as HTMLSelectElement).value;
  load();
});
const preview = $('preview');
preview.addEventListener('pointermove', event => moveRuler(event.clientY));
preview.addEventListener('pointerdown', event => moveRuler(event.clientY));
preview.addEventListener('pointerleave', () => {
  $('preview-ruler').hidden = true;
});

load();
