// Dev-only stand-in for chrome://resources/js/cr.js: fakes GuardianHandler
// (browser/webui/khoj/khoj_guardian_handler.cc) in sessionStorage.
// Preview a school-managed browser with ?org=1.
const KEY = 'khoj.dev.guardian';
const DEFAULTS = {familyFilter: true, allowIncognito: false, extensionMode: 'all',
                  approvedExtensions: []};
const DASH_KEY = 'khoj.dev.dashboard';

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
  // Dashboard: any https URL works; code "BADC-ODE1" fails, "SLOW" times out.
  getDashboard() {
    const d = JSON.parse(sessionStorage.getItem(DASH_KEY) || 'null');
    return d ? {linked: true, revoked: false, ...d}
             : {linked: false, revoked: false, serverName: '', serverUrl: '',
                deviceName: '', lastReport: '', suggestedDeviceName: 'Student laptop'};
  },
  linkDashboard(url, code, device) {
    if (!unlocked) return {ok: false, error: 'locked'};
    if (!/^https:\/\//.test(url)) return {ok: false, error: 'bad_url'};
    if (/BADC/i.test(code)) return {ok: false, error: 'code_invalid'};
    if (/SLOW/i.test(code)) return {ok: false, error: 'network'};
    sessionStorage.setItem(DASH_KEY, JSON.stringify({
      serverName: 'Sunrise Public School', serverUrl: new URL(url).origin,
      deviceName: device, lastReport: '', suggestedDeviceName: device}));
    return {ok: true};
  },
  unlinkDashboard() {
    if (!unlocked) return {ok: false, error: 'locked'};
    sessionStorage.removeItem(DASH_KEY); return {ok: true};
  },
  ...learningMock(),
  ...welcomeMock(),
  ...updateMock(),
  ...reportMock(),
};

// khoj://learning: sample data; preview the empty state with ?empty=1 and a
// linked dashboard with ?linked=1.
function learningMock() {
  const params = new URLSearchParams(location.search);
  const OKEY = 'khoj.dev.overrides';
  const overrides = () => JSON.parse(sessionStorage.getItem(OKEY) || '{}');
  const hi = params.get('lang') === 'hi';
  const SUBJECTS = [['maths', 'Mathematics', 'गणित'], ['science', 'Science', 'विज्ञान'],
    ['history', 'History', 'इतिहास'], ['geography', 'Geography', 'भूगोल'],
    ['english', 'English', 'अंग्रेज़ी'], ['hindi', 'Hindi', 'हिन्दी'],
    ['general', 'General learning', 'सामान्य अध्ययन']];
  const label = id => { const s = SUBJECTS.find(s => s[0] === id); return s ? s[hi ? 2 : 1] : ''; };
  const SITES = [['khanacademy.org', 'maths', 140], ['wikipedia.org', 'history', 85],
    ['youtube.com', 'science', 120], ['ncert.nic.in', 'science', 60], ['diksha.gov.in', 'general', 25]];
  return {
    getLearning(days) {
      if (params.has('empty')) return {days, totalMinutes: 0, daily: [], subjects: [], topics: [], sites: [], subjectOptions: []};
      const o = overrides();
      const subjects = {};
      for (const [d, s, m] of SITES) {
        const eff = o[d] || s;
        if (eff !== 'not_learning') subjects[eff] = (subjects[eff] || 0) + m * days / 7;
      }
      const total = Object.values(subjects).reduce((a, b) => a + b, 0);
      const daily = [];
      for (let i = days - 1; i >= 0; i--) {
        const d = new Date(); d.setDate(d.getDate() - i);
        const pad = n => String(n).padStart(2, '0');
        const weekend = d.getDay() === 0;
        daily.push({date: `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())}`,
                    minutes: weekend ? 0 : Math.round(total / days * (0.6 + ((i * 37) % 9) / 10))});
      }
      return {
        days, totalMinutes: Math.round(total), daily,
        subjects: Object.entries(subjects).sort((a, b) => b[1] - a[1])
            .map(([id, m]) => ({id, label: label(id), minutes: Math.round(m)})),
        topics: [['maths.fractions', hi ? 'भिन्न' : 'Fractions', 'maths', 70],
                 ['science.photosynthesis', hi ? 'प्रकाश संश्लेषण' : 'Photosynthesis', 'science', 55],
                 ['history.french_revolution', hi ? 'फ़्रांसीसी क्रांति' : 'The French Revolution', 'history', 40],
                 ['maths.linear_equations', hi ? 'एक चर वाले रैखिक समीकरण' : 'Linear equations in one variable', 'maths', 35]]
            .map(([id, l, s, m]) => ({id, label: l, subjectLabel: label(s), minutes: Math.round(m * days / 7)})),
        sites: SITES.map(([domain, s, m]) => ({domain, minutes: Math.round(m * days / 7), autoSubject: s,
                                                autoSubjectLabel: label(s), override: o[domain] || ''})),
        subjectOptions: SUBJECTS.map(([id]) => ({id, label: label(id)})),
      };
    },
    setSiteSubject(domain, value) {
      const o = overrides();
      if (value) o[domain] = value; else delete o[domain];
      sessionStorage.setItem(OKEY, JSON.stringify(o));
      return {ok: true};
    },
    clearHistory() { return {ok: true}; },
    getSharing() {
      return params.has('linked') ? {linked: true, serverName: 'Sunrise Public School'}
                                  : {linked: false, serverName: ''};
    },
  };
}

// khoj://welcome: the chosen language is kept for this tab, and the page's
// ?lang= follows it, as the browser rebuilds the page in that language.
function welcomeMock() {
  const LKEY = 'khoj.dev.language';
  return {
    getPageLanguage() {
      const chosen = sessionStorage.getItem(LKEY);
      return {language: chosen || new URLSearchParams(location.search).get('lang') || 'en',
              chosen: !!chosen};
    },
    setPageLanguage(language) {
      if (language !== 'en' && language !== 'hi') return {ok: false};
      sessionStorage.setItem(LKEY, language);
      const url = new URL(location.href);
      url.searchParams.set('lang', language);
      history.replaceState(null, '', url);
      return {ok: true};
    },
  };
}

// khoj://update: ?state=available|upToDate|notConfigured|checkFailed|downloaded
//   |installing|restartRequired|installFailed
// Automatic install: &auto=school|guardian|schoolOff, and for an update that
// must be installed by hand &eligibility=sameChromium|notPerUser.
// (add &platform=android for the Android version of the page)
function updateMock() {
  const params = new URLSearchParams(location.search);
  let status = params.get('state') || 'available';
  let progress = status === 'installing' ? 40 : 0;
  const withVersion = ['available', 'downloading', 'downloaded', 'downloadFailed',
                       'installing', 'restartRequired', 'installFailed'];
  const failed = status === 'installFailed';
  const base = () => ({status, currentVersion: '0.1.0', lastChecked: '18 Dec 2026, 4:05 pm',
    progress, fileName: status === 'downloaded' ? 'khoj-0.2.0-windows-x64-setup.exe' : '',
    ...(withVersion.includes(status) ? {
      version: '0.2.0', released: '2026-12-20', critical: false, canDownload: true, sizeMb: 142,
      notesUrl: 'https://github.com/roshanasingh4/khoj-browser/releases/tag/v0.2.0'} : {}),
    autoInstall: {
      supported: params.get('platform') !== 'android',
      setting: params.get('auto') || (status === 'installing' || status === 'restartRequired' || failed ? 'school' : 'off'),
      eligibility: params.get('eligibility') || 'eligible',
      restartVersion: status === 'restartRequired' ? '0.2.0' : '',
      nextRetry: failed ? '19 Dec 2026, 6:05 pm' : '',
      log: failed ? [{time: '19 Dec 2026, 4:05 pm', code: 'download'},
                     {time: '19 Dec 2026, 5:05 pm', code: 'mismatch'}] : [],
    }});
  return {
    getStatus() {
      if (status === 'downloading' || status === 'installing') {
        progress = Math.min(100, progress + 9);
        if (progress >= 100) status = status === 'installing' ? 'restartRequired' : 'downloaded';
      }
      if (status === 'checking') status = 'available';
      return base();
    },
    checkNow() { status = 'checking'; return base(); },
    download() { status = 'downloading'; progress = 0; return base(); },
    showInFolder() { return base(); },
    restart() { return base(); },
  };
}

// khoj://report: browser facts for the report. ?guardian=1 previews a
// guardian PIN with approved extensions and a linked dashboard.
function reportMock() {
  const params = new URLSearchParams(location.search);
  const android = params.get('platform') === 'android';
  const guardian = params.has('guardian');
  return {
    getReportInfo() {
      return {khojVersion: '0.1.0', chromiumVersion: '159.0.8154.113',
              os: android ? 'Android' : 'Windows NT', osVersion: android ? '14' : '10.0.22631',
              arch: android ? 'arm64' : 'x86_64', guardian,
              extensionMode: android ? 'unavailable' : (guardian ? 'approved' : 'all'),
              dashboard: guardian, familyDns: true, safeBrowsing: true};
    },
  };
}

export async function sendWithPromise(message, ...args) {
  await new Promise(r => setTimeout(r, 120));  // Feel like a real round trip.
  return handlers[message](...args);
}
