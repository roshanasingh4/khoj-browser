// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://welcome: opened once, on the first start of a new profile.
// Step 1 chooses the language of Khoj's pages (stored on this device);
// step 2 asks whether a guardian is setting up the browser.

import {sendWithPromise} from 'chrome://resources/js/cr.js';

interface PageLanguage {
  language: string;
  chosen: boolean;
}

function $<T extends HTMLElement>(id: string): T {
  const el = document.getElementById(id);
  if (!el) {
    throw new Error(`Missing element #${id}`);
  }
  return el as T;
}

type Step = 'language' | 'guardian';

function currentStep(): Step {
  return new URLSearchParams(location.search).get('step') === 'guardian' ?
      'guardian' :
      'language';
}

function showStep(step: Step) {
  $('step-language').hidden = step !== 'language';
  $('step-guardian').hidden = step !== 'guardian';
  $('step-dot-language').classList.toggle('done', step === 'guardian');
  for (const name of ['language', 'guardian']) {
    const dot = $(`step-dot-${name}`);
    if (name === step) {
      dot.setAttribute('aria-current', 'step');
    } else {
      dot.removeAttribute('aria-current');
    }
  }
}

// The page is built in the stored language, so after a choice it loads
// again on step 2, in the new language.
async function choose(language: string) {
  const buttons = document.querySelectorAll<HTMLButtonElement>('.choice');
  buttons.forEach(button => button.disabled = true);
  const reply = await sendWithPromise('setPageLanguage', language) as
      {ok: boolean};
  if (!reply.ok) {
    buttons.forEach(button => button.disabled = false);
    $('language-error').hidden = false;
    return;
  }
  const next = new URL(location.href);
  next.searchParams.set('step', 'guardian');
  location.replace(next.href);
}

async function setUpLanguage() {
  const state = await sendWithPromise('getPageLanguage') as PageLanguage;
  document.querySelectorAll<HTMLButtonElement>('.choice').forEach(button => {
    const language = button.dataset['language']!;
    button.setAttribute(
        'aria-pressed', String(state.chosen && state.language === language));
    button.addEventListener('click', () => choose(language));
  });
}

const step = currentStep();
showStep(step);
setUpLanguage();
// Moves focus to the step's heading, so screen readers announce it.
$(step === 'guardian' ? 'guardian-title' : 'language-title').focus();
