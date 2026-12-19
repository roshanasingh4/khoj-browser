// Khoj Browser landing page. Plain JavaScript, no network requests.
(function () {
  'use strict';
  var root = document.documentElement;
  var HI = window.KHOJ_HI || {};
  var saved = new Map(); // element -> original English HTML
  var savedAttr = new Map();
  var lang = root.lang === 'hi' ? 'hi' : 'en';
  var titleEn = document.title;

  // ---------- Language ----------
  function applyLang(next) {
    lang = next;
    root.lang = next;
    root.classList.remove('hi-pending');
    document.querySelectorAll('[data-i18n]').forEach(function (el) {
      var key = el.getAttribute('data-i18n');
      if (!saved.has(el)) saved.set(el, el.innerHTML);
      if (next === 'hi' && HI[key] != null) el.innerHTML = HI[key];
      else el.innerHTML = saved.get(el);
    });
    document.querySelectorAll('[data-i18n-attr]').forEach(function (el) {
      var parts = el.getAttribute('data-i18n-attr').split(':');
      var attr = parts[0], key = parts[1];
      if (!savedAttr.has(el)) savedAttr.set(el, el.getAttribute(attr));
      el.setAttribute(attr, next === 'hi' && HI[key] ? HI[key] : savedAttr.get(el));
    });
    var btn = document.getElementById('lang-toggle');
    if (btn) btn.setAttribute('aria-label', next === 'hi' ? 'EN हिन्दी: Read in English (अंग्रेज़ी में पढ़ें)' : 'EN हिन्दी: हिन्दी में पढ़ें (Read in Hindi)');
    if (HI._title) document.title = next === 'hi' ? HI._title : titleEn;
    fillDynamic();
    try { localStorage.setItem('khoj-lang', next); } catch (e) { /* private mode */ }
  }

  // ---------- Things that depend on today's date ----------
  function fillDynamic() {
    var now = new Date();
    var h = now.getHours();
    var greet = lang === 'hi'
      ? (h < 12 ? 'सुप्रभात' : h < 17 ? 'नमस्ते' : 'शुभ संध्या')
      : (h < 12 ? 'Good morning' : h < 17 ? 'Good afternoon' : 'Good evening');
    var hm = String(h).padStart(2, '0') + ':' + String(now.getMinutes()).padStart(2, '0');
    document.querySelectorAll('[data-clock]').forEach(function (el) { el.textContent = hm; });
    document.querySelectorAll('[data-greet]').forEach(function (el) { el.textContent = greet; });
    var loc = lang === 'hi' ? 'hi-IN' : 'en-IN';
    var day;
    try { day = now.toLocaleDateString(loc, { weekday: 'long', day: 'numeric', month: 'long' }); } catch (e) { day = ''; }
    document.querySelectorAll('[data-weekday]').forEach(function (el) { if (day) el.textContent = day; });
    var dd = String(now.getDate()).padStart(2, '0') + '.' + String(now.getMonth() + 1).padStart(2, '0') + '.' + now.getFullYear();
    document.querySelectorAll('.today-date').forEach(function (el) { el.textContent = dd; });
  }

  // ---------- Platform hint on the download cards ----------
  function markPlatform() {
    var ua = navigator.userAgent || '';
    var p = /Android/i.test(ua) ? 'android' : /Windows/i.test(ua) ? 'windows' : /Mac OS X|Macintosh/i.test(ua) ? 'macos' : /Linux/i.test(ua) ? 'linux' : '';
    if (!p) return;
    var card = document.querySelector('.lcard[data-platform="' + p + '"]');
    if (!card) return;
    card.classList.add('is-yours');
    var tag = card.querySelector('.yours');
    if (tag) tag.hidden = false;
  }

  // ---------- Scroll: reveals and top bar ----------
  function setupScroll() {
    var reduce = window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    var targets = document.querySelectorAll('.reveal, .marked, .why-art');
    if (reduce || !('IntersectionObserver' in window)) {
      targets.forEach(function (el) { el.classList.add('in'); });
    } else {
      var io = new IntersectionObserver(function (entries) {
        entries.forEach(function (e) {
          if (e.isIntersecting) { e.target.classList.add('in'); io.unobserve(e.target); }
        });
      }, { rootMargin: '0px 0px -12% 0px', threshold: 0.12 });
      targets.forEach(function (el) { io.observe(el); });
    }
    var bar = document.querySelector('.topbar');
    var ticking = false;
    function onScroll() {
      ticking = false;
      if (bar) bar.classList.toggle('scrolled', window.scrollY > 8);
    }
    window.addEventListener('scroll', function () {
      if (!ticking) { ticking = true; requestAnimationFrame(onScroll); }
    }, { passive: true });
    onScroll();
  }

  document.getElementById('lang-toggle').addEventListener('click', function () {
    applyLang(lang === 'hi' ? 'en' : 'hi');
  });
  var kite = document.getElementById('kite');
  if (kite) {
    kite.addEventListener('click', function () {
      kite.classList.remove('fly');
      void kite.offsetWidth; // restart the animation
      kite.classList.add('fly');
    });
    kite.addEventListener('animationend', function (e) {
      if (e.animationName === 'fly') kite.classList.remove('fly');
    });
  }
  if (lang === 'hi') applyLang('hi'); else fillDynamic();
  markPlatform();
  setupScroll();
})();
