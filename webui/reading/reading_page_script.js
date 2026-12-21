// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Reading settings on web pages (docs/adr/0028-reading-and-accessibility.md).
//
// Not a page script: ReadingTabHelper (browser/khoj/khoj_reading.cc) runs
// this function in an isolated world of each web page's frames, as
// `(<this function>)(<config>)`, when the document has loaded and again
// whenever the settings change. Page scripts cannot see or call it.
//
// It only adds things, and removes them again when the settings go back to
// normal:
//  - one constructed style sheet in document.adoptedStyleSheets (CSSOM, so
//    a page's Content Security Policy does not block it, and no <style>
//    element is added), with the text spacing, the focus ring and the
//    contrast filter in a cascade layer;
//  - in the top frame only, one <khoj-reading-layer> element on the root
//    element, with a closed shadow root, for the colour tint and the
//    reading ruler. It never takes clicks (pointer-events: none) and is
//    hidden from screen readers.
// It never reads or changes form fields, never sends anything and never
// stops a page's own events, except Alt+Shift+R outside text fields, which
// shows or hides the ruler on this page.
//
// config: {spacing: 'normal' | 'more' | 'most',
//          tint: 'none' | 'cream' | 'blue' | 'green' | 'yellow',
//          contrast: bool, ruler: bool, focus: bool, top: bool}
(config) => {
  'use strict';
  const KEY = Symbol.for('khoj.reading');
  const state = globalThis[KEY] || (globalThis[KEY] = {
    sheet: null,
    layer: null,
    shadowSheet: null,
    listeners: null,
    rulerHidden: false,
    rulerY: -1,
    frame: 0,
  });

  // Languages written in Devanagari. Letter spacing pulls apart the
  // letters of a word and breaks the line along their tops (the
  // shirorekha), so Devanagari text gets no letter spacing and, for its
  // vowel signs above and below the line, more line height instead.
  const DEVANAGARI_LANGS = ['hi', 'mr', 'ne', 'sa', 'mai', 'bho', 'kok', 'doi',
                            'brx', 'sat', 'mag', 'awa', 'raj', 'new'];

  // Normal, More and Most. "Most" is at least WCAG 1.4.12 (line height 1.5,
  // letter spacing 0.12em, word spacing 0.16em, paragraph spacing 2em).
  const SPACING = {
    more: {
      latin: {line: '1.5', letter: '0.05em', word: '0.1em', paragraph: '1.5em'},
      devanagari: {line: '1.8', letter: '0', word: '0.15em', paragraph: '1.5em'},
    },
    most: {
      latin: {line: '1.8', letter: '0.12em', word: '0.16em', paragraph: '2em'},
      devanagari: {line: '2', letter: '0', word: '0.25em', paragraph: '2em'},
    },
  };

  // Soft tints, blended with "multiply": white turns the tint colour, black
  // text stays black, so contrast stays high.
  const CONTRAST = 1.35;
  const TINTS = {
    cream: '#fdf0d5',
    blue: '#dcebfa',
    green: '#dff2e1',
    yellow: '#fff8c5',
  };

  function isDevanagariLang(lang) {
    lang = (lang || '').toLowerCase();
    return DEVANAGARI_LANGS.some(l => lang === l || lang.startsWith(l + '-'));
  }

  // Whether the page as a whole is in Devanagari: its lang attribute, or,
  // without one, more Devanagari than Latin letters in the first part of
  // its text. textContent needs no layout.
  function pageIsDevanagari() {
    const lang = document.documentElement.getAttribute('lang');
    if (lang) {
      return isDevanagariLang(lang);
    }
    const text = (document.body ? document.body.textContent || '' : '').slice(0, 6000);
    const devanagari = (text.match(/[\u0900-\u097f\ua8e0-\ua8ff]/g) || []).length;
    const latin = (text.match(/[A-Za-z]/g) || []).length;
    return devanagari > latin;
  }

  function spacingRules(values) {
    return `
      body, body * {
        line-height: ${values.line} !important;
        letter-spacing: ${values.letter} !important;
        word-spacing: ${values.word} !important;
      }
      body p { margin-block-end: ${values.paragraph} !important; }`;
  }

  function langRules(selector, values) {
    return `
      ${selector} {
        line-height: ${values.line} !important;
        letter-spacing: ${values.letter} !important;
        word-spacing: ${values.word} !important;
      }`;
  }

  function buildCss() {
    let css = '';
    const spacing = SPACING[config.spacing];
    if (spacing) {
      const devanagariPage = pageIsDevanagari();
      const devanagariSelector = DEVANAGARI_LANGS.map(l => `:lang(${l})`).join(', ');
      css += spacingRules(devanagariPage ? spacing.devanagari : spacing.latin);
      // Parts of the page marked with another language.
      css += devanagariPage ? langRules(':lang(en)', spacing.latin)
                            : langRules(devanagariSelector, spacing.devanagari);
      // Code keeps its columns; icon fonts that draw icons from ligatures
      // (such as Material Icons) stop working with letter spacing.
      css += `
        pre, pre *, code, kbd, samp, textarea[wrap="off"],
        .material-icons, .material-icons-outlined, .material-icons-round,
        .material-icons-sharp, [class*="material-symbols"], .fa, [class^="fa-"],
        [class*=" fa-"], .glyphicon, [class*="icon"], [aria-hidden="true"] {
          letter-spacing: normal !important;
          word-spacing: normal !important;
        }
        input[type="password"] {
          letter-spacing: normal !important;
          word-spacing: normal !important;
        }`;
    }
    if (config.focus) {
      // A two-colour ring that shows on light and dark pages alike.
      css += `
        :focus-visible {
          outline: 3px solid #ffd400 !important;
          outline-offset: 2px !important;
          box-shadow: 0 0 0 2px #000000 !important;
        }
        @media (forced-colors: active) {
          :focus-visible { outline-color: Highlight !important; box-shadow: none !important; }
        }`;
    }
    if (config.contrast) {
      // On the root element a filter does not change how fixed elements
      // are placed (CSS Filter Effects, "except the root element").
      css += `
        html { filter: contrast(${CONTRAST}) !important; }`;
    }
    if (!css) {
      return '';
    }
    // In a cascade layer: important declarations in a layer win over the
    // page's own important declarations outside layers.
    return `@layer khoj-reading {${css}\n}`;
  }

  function ensureSheet(css) {
    if (!css) {
      if (state.sheet) {
        removeSheet();
      }
      return;
    }
    if (!state.sheet) {
      state.sheet = new CSSStyleSheet();
    }
    state.sheet.replaceSync(css);
    attachSheet();
  }

  function attachSheet() {
    if (state.sheet && !document.adoptedStyleSheets.includes(state.sheet)) {
      document.adoptedStyleSheets = [...document.adoptedStyleSheets, state.sheet];
    }
  }

  function removeSheet() {
    document.adoptedStyleSheets =
        document.adoptedStyleSheets.filter(sheet => sheet !== state.sheet);
    state.sheet = null;
  }

  // The contrast filter on the root element also covers the layer and would
  // turn a light tint white: start from a darker colour that the filter
  // brings back to the chosen one.
  function tintColour(hex) {
    if (!config.contrast) {
      return hex;
    }
    const channels = [1, 3, 5].map(i => parseInt(hex.slice(i, i + 2), 16) / 255);
    const [r, g, b] = channels.map(c => Math.round(((c - 0.5) / CONTRAST + 0.5) * 255));
    return `rgb(${r}, ${g}, ${b})`;
  }

  // The tint and ruler layer (top frame only).
  const LAYER_CSS = `
    :host { all: initial !important; }
    .tint {
      position: fixed; inset: 0;
      mix-blend-mode: multiply;
      pointer-events: none;
    }
    .ruler { position: fixed; inset: 0; pointer-events: none; }
    .ruler[hidden], .tint[hidden] { display: none; }
    .shade {
      position: fixed; left: 0; right: 0;
      background: rgba(0, 0, 0, 0.38);
      pointer-events: none;
    }
    .above { top: 0; height: 100vh; transform-origin: top; border-bottom: 2px solid #3d6fd1; }
    .below { top: 0; height: 100vh; border-top: 2px solid #3d6fd1; }
    @media (prefers-reduced-motion: no-preference) {
      .shade { transition: transform 60ms linear; }
    }
    @media (forced-colors: active) {
      .shade { background: rgba(0, 0, 0, 0.6); border-color: Highlight; }
    }`;

  function ensureLayer() {
    const wantTint = config.top && !!TINTS[config.tint];
    const wantRuler = config.top && config.ruler;
    if (!wantTint && !wantRuler) {
      removeLayer();
      return;
    }
    if (!state.layer) {
      const host = document.createElement('khoj-reading-layer');
      host.setAttribute('aria-hidden', 'true');
      for (const [name, value] of [['position', 'fixed'], ['inset', '0'],
                                   ['z-index', '2147483647'], ['pointer-events', 'none'],
                                   ['display', 'block'], ['margin', '0'],
                                   ['padding', '0'], ['border', '0']]) {
        host.style.setProperty(name, value, 'important');
      }
      const root = host.attachShadow({mode: 'closed'});
      state.shadowSheet = new CSSStyleSheet();
      state.shadowSheet.replaceSync(LAYER_CSS);
      root.adoptedStyleSheets = [state.shadowSheet];
      const tint = document.createElement('div');
      tint.className = 'tint';
      const ruler = document.createElement('div');
      ruler.className = 'ruler';
      const above = document.createElement('div');
      above.className = 'shade above';
      const below = document.createElement('div');
      below.className = 'shade below';
      ruler.append(above, below);
      root.append(tint, ruler);
      state.layer = {host, tint, ruler, above, below};
    }
    if (!state.layer.host.isConnected) {
      document.documentElement.append(state.layer.host);
    }
    const {tint, ruler} = state.layer;
    tint.hidden = !wantTint;
    if (wantTint) {
      tint.style.background = tintColour(TINTS[config.tint]);
    }
    if (wantRuler) {
      addRulerListeners();
    } else {
      removeRulerListeners();
    }
    ruler.hidden = !wantRuler || state.rulerHidden || state.rulerY < 0;
    placeRuler();
  }

  function removeLayer() {
    removeRulerListeners();
    if (state.layer) {
      state.layer.host.remove();
      state.layer = null;
    }
  }

  // The band is about three lines of text high.
  function bandHeight() {
    const size = parseFloat(getComputedStyle(document.documentElement).fontSize) || 16;
    return Math.max(48, size * 3.2);
  }

  function placeRuler() {
    if (!state.layer || state.rulerY < 0) {
      return;
    }
    const half = bandHeight() / 2;
    const height = window.innerHeight;
    const top = Math.max(0, state.rulerY - half);
    const bottom = Math.min(height, state.rulerY + half);
    // The shade above ends at the band; the one below starts there.
    state.layer.above.style.transform = `translateY(${top - height}px)`;
    state.layer.below.style.transform = `translateY(${bottom}px)`;
  }

  function moveRuler(y) {
    state.rulerY = y;
    if (!state.layer || state.frame) {
      return;
    }
    state.frame = requestAnimationFrame(() => {
      state.frame = 0;
      if (state.layer) {
        state.layer.ruler.hidden = state.rulerHidden;
        placeRuler();
      }
    });
  }

  function isEditable(target) {
    return target instanceof Element &&
        (target.closest('input, textarea, select, [contenteditable]:not([contenteditable="false"])') !== null);
  }

  function addRulerListeners() {
    if (state.listeners) {
      return;
    }
    const controller = new AbortController();
    const options = {capture: true, passive: true, signal: controller.signal};
    window.addEventListener('pointermove', event => moveRuler(event.clientY), options);
    window.addEventListener('pointerdown', event => moveRuler(event.clientY), options);
    // Keyboard users: the band follows the focused element.
    window.addEventListener('focusin', event => {
      if (event.target instanceof Element) {
        const rect = event.target.getBoundingClientRect();
        if (rect.height > 0 && rect.height < window.innerHeight) {
          moveRuler(rect.top + rect.height / 2);
        }
      }
    }, options);
    window.addEventListener('resize', () => placeRuler(), options);
    window.addEventListener('keydown', event => {
      if (event.altKey && event.shiftKey && !event.ctrlKey && !event.metaKey &&
          event.code === 'KeyR' && !isEditable(event.target)) {
        event.preventDefault();
        state.rulerHidden = !state.rulerHidden;
        if (state.layer) {
          state.layer.ruler.hidden = state.rulerHidden || state.rulerY < 0;
        }
      }
    }, {capture: true, signal: controller.signal});
    state.listeners = controller;
  }

  function removeRulerListeners() {
    if (state.listeners) {
      state.listeners.abort();
      state.listeners = null;
    }
    if (state.frame) {
      cancelAnimationFrame(state.frame);
      state.frame = 0;
    }
  }

  function apply() {
    try {
      ensureSheet(buildCss());
    } catch (e) {
      // A page without a document element yet, or an old sheet from a
      // replaced document: nothing to do.
    }
    try {
      ensureLayer();
    } catch (e) {
      removeLayer();
    }
  }

  apply();

  // Pages that replace document.adoptedStyleSheets or the root element's
  // children while they load: put Khoj's back once loading is done.
  if (!state.reattach) {
    state.reattach = true;
    const reattach = () => {
      try {
        attachSheet();
        if (state.layer && !state.layer.host.isConnected) {
          document.documentElement.append(state.layer.host);
        }
      } catch (e) {
        // Nothing to put back.
      }
    };
    window.addEventListener('load', reattach, {once: true});
    window.addEventListener('pageshow', reattach);
  }
}
