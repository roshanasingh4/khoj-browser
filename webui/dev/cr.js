// Dev-only stand-in for chrome://resources/js/cr.js: fakes GuardianHandler
// (browser/webui/khoj/khoj_guardian_handler.cc) in sessionStorage.
// Preview a school-managed browser with ?org=1.
const KEY = 'khoj.dev.guardian';
const DEFAULTS = {familyFilter: true, allowIncognito: false, allowExtensions: false};

function load() {
  return JSON.parse(sessionStorage.getItem(KEY) || 'null') ||
      {pin: null, settings: {...DEFAULTS}, failures: 0};
}
function save(state) { sessionStorage.setItem(KEY, JSON.stringify(state)); }

let unlocked = false;
const organisation = new URLSearchParams(location.search).has('org');

const handlers = {
  getState() {
    const s = load();
    return {hasPin: !!s.pin, unlocked: unlocked && !!s.pin, settings: s.settings,
            retryAfterSeconds: 0, organisation};
  },
  setPin(pin, settings) {
    const s = load();
    if (s.pin && !unlocked) return {ok: false};
    s.pin = pin; s.settings = settings; save(s); unlocked = true;
    return {ok: true};
  },
  unlock(pin) {
    const s = load();
    unlocked = pin === s.pin;
    s.failures = unlocked ? 0 : s.failures + 1; save(s);
    return {ok: unlocked, retryAfterSeconds: s.failures >= 5 ? 30 : 0};
  },
  saveSettings(settings) {
    if (!unlocked) return {ok: false};
    const s = load(); s.settings = settings; save(s); return {ok: true};
  },
  removePin() {
    if (!unlocked) return {ok: false};
    unlocked = false; save({pin: null, settings: {...DEFAULTS}, failures: 0});
    return {ok: true};
  },
  lock() { unlocked = false; return {ok: true}; },
  getManagement() { return {guardian: !!load().pin, organisation}; },
};

export async function sendWithPromise(message, ...args) {
  await new Promise(r => setTimeout(r, 120));  // Feel like a real round trip.
  return handlers[message](...args);
}
