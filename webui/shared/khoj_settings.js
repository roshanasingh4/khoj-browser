// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// The frame shared by Khoj's settings pages (khoj_settings.css): the menu
// drawer in narrow windows, as cr-drawer in chrome://settings, and the
// student's reading settings (khoj://reading). Plain JavaScript, so
// gen_webui.py serves it as it is from webui/shared/.

import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

// Text spacing and the focus outline chosen at khoj://reading, as classes
// on the root element (khoj_reading.h: ReadingPageClasses()).
if (loadTimeData.valueExists('readingClasses')) {
  for (const name of loadTimeData.getString('readingClasses').split(' ')) {
    if (/^khoj-[a-z-]+$/.test(name)) {
      document.documentElement.classList.add(name);
    }
  }
}

const button = document.getElementById('khoj-menu-button');
const menu = document.getElementById('khoj-menu');
let drawer = null;

function buildDrawer() {
  const dialog = document.createElement('dialog');
  dialog.className = 'cr-drawer';
  dialog.id = 'khoj-drawer';
  const title = document.querySelector('.cr-toolbar-title');
  dialog.setAttribute('aria-label', title ? title.textContent.trim() : '');
  const header = document.createElement('div');
  header.className = 'cr-drawer-header';
  header.setAttribute('aria-hidden', 'true');
  const logo = document.querySelector('.cr-toolbar-logo');
  if (logo) {
    header.append(logo.cloneNode(true));
  }
  header.append(title ? title.textContent.trim() : '');
  const nav = menu.cloneNode(true);
  nav.removeAttribute('id');
  dialog.append(header, nav);
  // A click on the shade beside the drawer closes it.
  dialog.addEventListener('click', event => {
    if (event.target === dialog) {
      dialog.close();
    }
  });
  dialog.addEventListener('close', () => {
    button.setAttribute('aria-expanded', 'false');
    button.focus();
  });
  document.body.append(dialog);
  return dialog;
}

if (button && menu) {
  button.addEventListener('click', () => {
    drawer ??= buildDrawer();
    drawer.showModal();
    button.setAttribute('aria-expanded', 'true');
    drawer.querySelector('[aria-current="page"]')?.focus();
  });
  // Widening the window brings the side menu back; the drawer is not needed.
  matchMedia('(min-width: 901px)').addEventListener('change', event => {
    if (event.matches && drawer?.open) {
      drawer.close();
    }
  });
}

// In the dev preview (webui/dev/server.mjs) the pages are served over
// http, where chrome:// links to other Khoj pages cannot open: point them at
// the preview's copies, keeping the language and platform.
if (location.protocol !== 'chrome:') {
  const pages = ['privacy', 'guardian', 'learning', 'update', 'report', 'welcome',
                 'blocked', 'newtab', 'exam', 'students', 'reading', 'data'];
  const params = new URLSearchParams(location.search);
  const keep = new URLSearchParams();
  for (const name of ['lang', 'platform']) {
    if (params.has(name)) {
      keep.set(name, params.get(name));
    }
  }
  for (const link of document.querySelectorAll('a[href^="chrome://"]')) {
    const page = link.getAttribute('href').slice('chrome://'.length).replace(/\/$/, '');
    if (pages.includes(page)) {
      link.href = `/${page}/${keep.size ? '?' + keep : ''}`;
    }
  }
}
