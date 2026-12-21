// Dev-only stand-in for chrome://resources/js/cr.js: fakes GuardianHandler
// (browser/webui/khoj/khoj_guardian_handler.cc) in sessionStorage.
// Preview a school-managed browser with ?org=1.
const KEY = 'khoj.dev.guardian';
const DEFAULTS = {familyFilter: true, allowIncognito: false, extensionMode: 'all',
                  approvedExtensions: [],
                  timeLimit: {enabled: false, weekdayMinutes: 60, weekendMinutes: 60},
                  eyeCare: {breakMinutes: 45, locked: false}};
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
            retryAfterSeconds: 0, organisation, timeLimit: timeLimitStatus()};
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
    return d ? {linked: true, revoked: false, classroom: classroomParam() !== 'off', ...d}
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
  getTimeLimit() { return timeLimitStatus(); },
  getClassroom() { return classroomStatus(); },
  ...learningMock(),
  ...welcomeMock(),
  ...updateMock(),
  ...reportMock(),
  ...blockedMock(),
  ...sitesMock(),
  ...examMock(),
  ...studentsMock(),
  ...eyeCareMock(),
  ...readingMock(),
  ...trackersMock(),
  ...dataMock(),
};

// Eye care (LearningHandler messages on khoj://learning). ?eyecheck=1 shows
// "Check your eyes"; ?eyelock=1 previews a guardian who keeps reminders on.
function eyeCareMock() {
  const params = new URLSearchParams(location.search);
  const EYE_KEY = 'khoj.dev.eyecare';
  const load = () => JSON.parse(sessionStorage.getItem(EYE_KEY) || 'null') ||
      {breakMinutes: 45, twenty: false, hidden: false};
  const store = s => sessionStorage.setItem(EYE_KEY, JSON.stringify(s));
  const locked = params.has('eyelock');
  return {
    getEyeCare() {
      const s = load();
      return {available: true, breakMinutes: s.breakMinutes, twenty: s.twenty,
              locked, defaultMinutes: 45, longestMinutes: 52, breaks: 3,
              currentMinutes: 12,
              eyeCheck: params.has('eyecheck') && !s.hidden};
    },
    setEyeCare(minutes, twenty) {
      if (minutes === 0 && locked) return {ok: false};
      store({...load(), breakMinutes: minutes, twenty});
      return {ok: true};
    },
    hideEyeCheck() { store({...load(), hidden: true}); return {ok: true}; },
  };
}

// Tracker and ad blocking (GuardianHandler::TrackersReply()), on
// khoj://privacy and khoj://guardian:
//   ?trackers=off|school|schoolOff (default: on, or the guardian's choice),
//   ?blocked=<requests blocked today> (default 1284), ?cookies=off.
function trackersMock() {
  const TKEY = 'khoj.dev.trackers';
  const params = new URLSearchParams(location.search);
  const stored = () => JSON.parse(sessionStorage.getItem(TKEY) || 'null') ||
      {enabled: true, allowedSites: ['pay.example-school.in']};
  const status = () => {
    const t = stored();
    const forced = params.get('trackers');
    const school = forced === 'school' || forced === 'schoolOff';
    const enabled = school ? forced === 'school' :
        forced === 'off' ? false : (!load().pin || t.enabled);
    const source = school ? forced : enabled ? 'default' : 'guardianOff';
    const reply = {enabled, source, guardianPin: !!load().pin,
                   blockedToday: Number(params.get('blocked') ?? 1284), listSize: 3945,
                   cookiesBlocked: params.get('cookies') !== 'off',
                   cookiesLocked: !!load().pin && enabled};
    if (unlocked && location.pathname.startsWith('/guardian')) {
      reply.allowedSites = t.allowedSites;
      reply.maxSites = 100;
    }
    return reply;
  };
  return {
    getTrackers() { return status(); },
    changeTrackers(action, host) {
      if (!unlocked) return {...status(), error: 'locked'};
      const t = stored();
      const p = params.get('trackers');
      if ((action === 'on' || action === 'off') && (p === 'school' || p === 'schoolOff')) {
        return {...status(), error: 'school'};
      }
      if (action === 'on' || action === 'off') t.enabled = action === 'on';
      if (action === 'allow') {
        const site = String(host).trim().toLowerCase().replace(/^https?:\/\//, '').split('/')[0];
        if (!/^[a-z0-9-]+(\.[a-z0-9-]+)+$/.test(site)) return {...status(), error: 'invalid'};
        if (!t.allowedSites.includes(site)) t.allowedSites = [...t.allowedSites, site].sort();
      }
      if (action === 'remove') t.allowedSites = t.allowedSites.filter(s => s !== host);
      sessionStorage.setItem(TKEY, JSON.stringify(t));
      return status();
    },
  };
}

// Daily time limit for sites that are not learning sites (TimeLimit::GetStatus()),
// on khoj://learning, the new tab page, khoj://guardian and khoj://blocked:
//   ?limit=guardian|school|schoolOff|none (default: the guardian page's setting,
//     or guardian on khoj://blocked?reason=timelimit)
//   ?used=<minutes used today> (default 25), ?up=1 (time used up), ?weekend=1,
//   ?extra=<minutes the guardian added>, ?maxed=1 (no more time can be added),
//   ?nobody=1 (a shared device where no student picked their name yet).
// Time added on the block page (PIN 1234) is kept for the tab.
const TL_KEY = 'khoj.dev.timelimit';
function timeLimitStatus() {
  const params = new URLSearchParams(location.search);
  const blockedUp = params.get('reason') === 'timelimit';
  const g = load();
  const gl = g.settings.timeLimit || DEFAULTS.timeLimit;
  const source = params.get('limit') ||
      (blockedUp ? 'guardian' : (g.pin && gl.enabled ? 'guardian' : 'none'));
  const weekend = params.has('weekend');
  let weekday = gl.weekdayMinutes, weekendMinutes = gl.weekendMinutes;
  if (source === 'school') { weekday = 90; weekendMinutes = 120; }
  const limited = source === 'guardian' || source === 'school';
  const base = limited ? (weekend ? weekendMinutes : weekday) : 0;
  const stored = JSON.parse(sessionStorage.getItem(TL_KEY) || 'null');
  const extra = stored ? stored.extra : Number(params.get('extra') || 0);
  const used = Math.min(stored ? stored.used :
      (params.has('up') || blockedUp ? base + extra : Number(params.get('used') ?? 25)), base + extra);
  const limit = base > 0 ? base + extra : 0;
  return {source, active: limit > 0, weekend, limitMinutes: limit, extraMinutes: extra,
          usedMinutes: used, remainingMinutes: Math.max(0, limit - used),
          timeUp: limit > 0 && used >= limit, weekdayMinutes: weekday,
          weekendMinutes: weekendMinutes,
          canAddTime: source === 'guardian' && limit > 0 && extra < 240 && !params.has('maxed') &&
              !params.has('nobody'),
          nobody: params.has('nobody')};
}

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

// Class sessions and school time (ClassroomClient::GetStatus()), on
// khoj://learning, the new tab page and khoj://blocked?reason=class:
// ?class=session|learning|school|none|off (session: a lesson with only its
// own sites; learning: a lesson that also allows learning sites; school:
// school time; none: linked, nothing now; off: no school dashboard).
// Defaults to session on khoj://blocked?reason=class, otherwise off.
function classroomParam() {
  const params = new URLSearchParams(location.search);
  return params.get('class') || (params.get('reason') === 'class' ? 'session' : 'off');
}
function classroomStatus() {
  const c = classroomParam();
  const hi = new URLSearchParams(location.search).get('lang') === 'hi';
  const school = hi ? 'सनराइज़ पब्लिक स्कूल' : 'Sunrise Public School';
  if (c === 'off') return {linked: false, active: false, schoolName: ''};
  if (c === 'none') return {linked: true, active: false, schoolName: school};
  const session = c !== 'school';
  const ends = new Date(Date.now() + (session ? 35 : 150) * 60000);
  return {linked: true, active: true, kind: session ? 'session' : 'schoolTime',
          title: session ? (hi ? 'भिन्न: जोड़ और घटाव' : 'Fractions: adding and subtracting') : '',
          endsAt: ends.getTime(),
          endsAtText: ends.toLocaleTimeString(hi ? 'hi-IN' : 'en-IN', {hour: 'numeric', minute: '2-digit'}),
          learningSites: c !== 'session', schoolName: school};
}

// khoj://blocked (BlockedHandler): ?reason=adult|filter|guardian|allowed|timelimit
// |class|classOver|unknown (default guardian; for timelimit see timeLimitStatus above), ?dash=linked|old|none (default linked),
// ?request=pending|unsent|approved|denied|expired, ?nopin=1, ?noback=1.
// The guardian PIN is 1234; a note containing "offline" fails to send.
function blockedMock() {
  const params = new URLSearchParams(location.search);
  const RKEY = 'khoj.dev.blocked';
  const hi = params.get('lang') === 'hi';
  let reason = params.get('reason') || 'guardian';
  const dash = params.get('dash') || 'linked';
  const requestParam = params.get('request');
  const load = () => {
    const stored = JSON.parse(sessionStorage.getItem(RKEY) || 'null');
    if (stored) return stored;
    if (!requestParam) return null;
    return {status: requestParam === 'unsent' ? 'pending' : requestParam,
            scope: requestParam === 'approved' ? 'today' : '',
            note: requestParam === 'denied' ? '' : 'I need it for my science project.',
            time: hi ? '10:15 am' : '10:15 am', toDashboard: true,
            sent: requestParam !== 'unsent'};
  };
  if (requestParam === 'approved') reason = 'allowed';
  let failures = 0;
  const state = () => {
    const request = reason === 'timelimit' ? null : load();
    const timeLimit = timeLimitStatus();
    const classroom = classroomStatus();
    const shown = reason === 'timelimit' && !timeLimit.timeUp ? 'timeAvailable' :
        reason === 'class' && !classroom.active ? 'classOver' : reason;
    return {host: reason === 'timelimit' ? 'games.example.com' : 'videos.example-site.com',
            reason: shown, canAsk: reason === 'guardian', timeLimit, classroom,
            hasPin: !params.has('nopin'), canGoBack: !params.has('noback'),
            retryAfterSeconds: 0,
            dashboard: {linked: dash !== 'none', acceptsRequests: dash === 'linked',
                        serverName: dash === 'none' ? '' : 'Sunrise Public School'},
            ...(request ? {request} : {})};
  };
  return {
    getBlockState() { return state(); },
    checkAgain() { return state(); },
    approveWithPin(pin, scope) {
      if (reason !== 'guardian') return {ok: false, error: 'not_blocked'};
      if (pin !== '1234') {
        failures++;
        return {ok: false, error: 'wrong_pin', retryAfterSeconds: failures >= 5 ? 30 : 0};
      }
      reason = 'allowed';
      sessionStorage.removeItem(RKEY);
      return {ok: true, scope};
    },
    addTime(pin, minutes) {
      const limit = timeLimitStatus();
      if (reason !== 'timelimit' || !limit.timeUp || !limit.canAddTime) return {ok: false, error: 'not_allowed'};
      if (pin !== '1234') {
        failures++;
        return {ok: false, error: 'wrong_pin', retryAfterSeconds: failures >= 5 ? 30 : 0};
      }
      sessionStorage.setItem(TL_KEY, JSON.stringify({extra: limit.extraMinutes + minutes,
                                                     used: limit.usedMinutes}));
      return {ok: true};
    },
    sendRequest(note) {
      if (dash === 'none') return {ok: false, error: 'not_linked'};
      if (dash === 'old') return {ok: false, error: 'unsupported'};
      if (/offline/i.test(note)) return {ok: false, error: 'network'};
      sessionStorage.setItem(RKEY, JSON.stringify({status: 'pending', scope: '', note,
          time: new Date().toLocaleTimeString(hi ? 'hi-IN' : 'en-IN', {hour: 'numeric', minute: '2-digit'}),
          toDashboard: true, sent: true}));
      return {ok: true};
    },
    openSite() {
      if (reason === 'timelimit' || reason === 'class') { location.reload(); return {ok: true}; }
      location.search = params.toString().replace(/reason=\w+/, '') + '&reason=allowed'; return {ok: true}; },
    goBack() { return {ok: true}; },
    newTab() { location.href = '/newtab/' + location.search; return {ok: true}; },
  };
}

// khoj://guardian websites panel (GuardianHandler getSites/changeSite).
function sitesMock() {
  const SKEY = 'khoj.dev.sites';
  const load = () => JSON.parse(sessionStorage.getItem(SKEY) || 'null') || {
    blocked: ['example-games.com', 'videos.example-site.com'],
    allowed: [{host: 'chat.example-site.com', scope: 'today'}],
    requests: [
      {host: 'videos.example-site.com', note: 'I need it for my science project.', time: '10:15 am',
       status: 'pending', scope: '', toDashboard: true, blocked: true, student: 'Aarav'},
      {host: 'example-games.com', note: '', time: '17 Dec, 6:40 pm', status: 'denied', scope: '',
       toDashboard: false, blocked: true}],
  };
  const save = s => sessionStorage.setItem(SKEY, JSON.stringify(s));
  const reply = s => ({ok: true, ...s, maxSites: 500});
  return {
    getSites() { return unlocked ? reply(load()) : {ok: false, error: 'locked'}; },
    changeSite(action, host) {
      if (!unlocked) return {ok: false, error: 'locked'};
      const s = load();
      host = String(host).trim().toLowerCase().replace(/^https?:\/\//, '').split('/')[0];
      if (!/^[a-z0-9-]+(\.[a-z0-9-]+)+$/.test(host)) return {ok: false, error: 'invalid'};
      const decide = (status, scope) => s.requests.forEach(r => {
        if (r.host === host && r.status === 'pending') { r.status = status; r.scope = scope; }
      });
      const unallow = () => { s.allowed = s.allowed.filter(a => a.host !== host); };
      switch (action) {
        case 'block': if (!s.blocked.includes(host)) s.blocked.push(host); unallow(); break;
        case 'unblock': s.blocked = s.blocked.filter(b => b !== host); break;
        case 'allowToday': case 'allowAlways': {
          const scope = action === 'allowToday' ? 'today' : 'always';
          unallow(); s.allowed.push({host, scope}); decide('approved', scope); break;
        }
        case 'deny': decide('denied', ''); break;
        case 'removeApproval': unallow(); break;
      }
      s.requests.forEach(r => { r.blocked = s.blocked.includes(r.host) && !s.allowed.some(a => a.host === r.host); });
      save(s);
      return reply(s);
    },
  };
}

// khoj://exam (ExamHandler): ?exam=running (an exam with 42 minutes left;
// quit code 4321), ?exam=ending (4 minutes left), ?exam=done (the finish
// screen), ?pin=1 (a guardian PIN is set: 1234), ?left=<count>. A started
// file's own quit code is checked with WebCrypto, as Khoj does.
function examMock() {
  const EKEY = 'khoj.dev.exam';
  const params = new URLSearchParams(location.search);
  const hasPin = params.has('pin');
  const left = Number(params.get('left') || 2);
  const seeded = () => {
    const kind = params.get('exam');
    const now = Date.now();
    const sample = {title: 'Class 10 Science: practice test 3',
                    startUrl: 'https://tests.example-school.in/science/3',
                    sites: ['*.example-cdn.com', 'forms.example-school.in'],
                    configKey: '5d1f0c0e9a7b3c2d4e6f8091a2b3c4d5e6f708192a3b4c5d6e7f8091a2b3c4d5',
                    allowPrinting: false, clearSiteData: true, code: '4321'};
    if (kind === 'running' || kind === 'ending') {
      const minutes = kind === 'ending' ? 4 : 42;
      return {active: {...sample, startedAt: now - 18 * 60000,
                       endsAt: now + minutes * 60000, leftCount: left}};
    }
    if (kind === 'done') {
      return {result: {title: sample.title, reason: 'time', startedAt: now - 60 * 60000,
                       endedAt: now - 60000, leftCount: left}};
    }
    return {};
  };
  const load = () => JSON.parse(sessionStorage.getItem(EKEY) || 'null') || seeded();
  const save = s => sessionStorage.setItem(EKEY, JSON.stringify(s));
  const hex = buf => [...new Uint8Array(buf)].map(b => b.toString(16).padStart(2, '0')).join('');
  const unb64 = t => Uint8Array.from(atob(t), c => c.charCodeAt(0));
  const host = /^(\*\.)?[a-z0-9-]+(\.[a-z0-9-]+)+$/;
  async function parse(fileText) {
    if (fileText.length > 65536) return {error: 'too_large'};
    let f;
    try { f = JSON.parse(fileText); } catch { return {error: 'not_json'}; }
    if (!f || typeof f !== 'object' || Array.isArray(f)) return {error: 'not_json'};
    if (f.khojExam !== 1) return {error: 'version'};
    const keys = ['khojExam', 'title', 'startUrl', 'allowedSites', 'durationMinutes', 'endTime',
                  'quitCode', 'allowPrinting', 'clearSiteData'];
    if (Object.keys(f).some(k => !keys.includes(k))) return {error: 'unknown_key'};
    if (typeof f.title !== 'string' || !f.title.trim() || f.title.length > 120) return {error: 'title'};
    if (typeof f.startUrl !== 'string' || !/^https:\/\/[a-z0-9.-]+\.[a-z]/.test(f.startUrl)) return {error: 'start_url'};
    const sites = f.allowedSites || [];
    if (!Array.isArray(sites) || sites.some(x => typeof x !== 'string' || !host.test(x))) return {error: 'sites'};
    const d = f.durationMinutes;
    if (d !== undefined && (!Number.isInteger(d) || d < 5 || d > 300)) return {error: 'duration'};
    let end = null;
    if (f.endTime !== undefined) {
      if (!/^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$/.test(f.endTime)) return {error: 'end_time'};
      end = Date.parse(f.endTime);
      if (end <= Date.now()) return {error: 'ended'};
    }
    if (d === undefined && end === null) return {error: 'duration'};
    const q = f.quitCode;
    if (!q || q.algorithm !== 'PBKDF2-SHA256' || !q.salt || !q.hash) return {error: 'quit_code'};
    const now = Date.now();
    let endsAt = now + 300 * 60000;
    if (d) endsAt = Math.min(endsAt, now + d * 60000);
    if (end !== null) endsAt = Math.min(endsAt, end);
    const configKey = hex(await crypto.subtle.digest('SHA-256', new TextEncoder().encode(fileText)));
    return {exam: {title: f.title.replace(/\s+/g, ' ').trim(), startUrl: f.startUrl, sites,
                   durationMinutes: d || 0, endTime: end ?? undefined, endsAt,
                   allowPrinting: !!f.allowPrinting, clearSiteData: f.clearSiteData !== false,
                   configKey}, quitCode: q};
  }
  let failures = 0;
  return {
    getExamState() {
      const s = load();
      const reply = {active: !!s.active, hasPin, pinRetryAfterSeconds: 0};
      if (s.active) {
        const a = s.active;
        Object.assign(reply, {title: a.title, startUrl: a.startUrl, sites: a.sites,
                              startedAt: a.startedAt, endsAt: a.endsAt,
                              remainingSeconds: Math.max(0, Math.round((a.endsAt - Date.now()) / 1000)),
                              leftCount: a.leftCount, configKey: a.configKey,
                              allowPrinting: a.allowPrinting, clearSiteData: a.clearSiteData,
                              retryAfterSeconds: 0});
        if (a.endsAt <= Date.now()) {
          save({result: {title: a.title, reason: 'time', startedAt: a.startedAt,
                         endedAt: a.endsAt, leftCount: a.leftCount}});
          return this.getExamState();
        }
      }
      if (s.result) reply.result = s.result;
      return reply;
    },
    async checkExamFile(fileText) {
      const r = await parse(fileText);
      return r.error ? {ok: false, error: r.error} : {ok: true, exam: r.exam};
    },
    async startExam(fileText) {
      if (load().active) return {ok: false, error: 'running'};
      const r = await parse(fileText);
      if (r.error) return {ok: false, error: r.error};
      save({active: {...r.exam, quitCode: r.quitCode, startedAt: Date.now(), leftCount: 0}});
      return {ok: true};
    },
    async finishWithCode(code) {
      const s = load();
      if (!s.active) return {ok: false, error: 'not_running'};
      let ok = code === s.active.code;
      if (s.active.quitCode) {
        const q = s.active.quitCode;
        const key = await crypto.subtle.importKey('raw', new TextEncoder().encode(code), 'PBKDF2', false, ['deriveBits']);
        const bits = await crypto.subtle.deriveBits({name: 'PBKDF2', hash: 'SHA-256', salt: unb64(q.salt),
                                                     iterations: q.iterations}, key, 256);
        ok = hex(bits) === hex(unb64(q.hash));
      }
      if (!ok) {
        failures++;
        return {ok: false, error: 'wrong_code', retryAfterSeconds: failures >= 5 ? 30 : 0};
      }
      failures = 0;
      const a = s.active;
      save({result: {title: a.title, reason: 'quitCode', startedAt: a.startedAt,
                     endedAt: Date.now(), leftCount: a.leftCount}});
      return {ok: true};
    },
    finishWithPin(pin) {
      const s = load();
      if (!s.active) return {ok: false, error: 'not_running'};
      if (!hasPin) return {ok: false, error: 'no_pin'};
      if (pin !== '1234') return {ok: false, error: 'wrong_pin', retryAfterSeconds: 0};
      const a = s.active;
      save({result: {title: a.title, reason: 'guardian', startedAt: a.startedAt,
                     endedAt: Date.now(), leftCount: a.leftCount}});
      return {ok: true};
    },
    clearExamResult() { save({}); return {ok: true}; },
  };
}

// khoj://students and the student chips on other pages (StudentsHandler):
//   three sample students on khoj://students (none on other pages); ?students=N
//   for N of them (0 to 3);
//   ?active=nobody|guardian|<index> for who is using Khoj (default: nobody
//   with two or more students); ?pin=1 sets the guardian PIN 1234;
//   ?unlocked=1 opens ?manage unlocked. Student PIN for Aarav: 1111.
function studentsMock() {
  const params = new URLSearchParams(location.search);
  const SKEY = 'khoj.dev.students';
  if (params.has('pin') && !load().pin) {
    const g = load(); g.pin = '1234'; save(g);
  }
  if (params.has('unlocked') && load().pin) unlocked = true;
  const hi = params.get('lang') === 'hi';
  const SAMPLE = [
    {id: 'a1b2c3d4e5f60718', name: hi ? 'आरव' : 'Aarav', grade: 8, color: 0, pin: '1111',
     ownLimit: true, weekdayMinutes: 60, weekendMinutes: 120, dashboardLinked: true},
    {id: 'b1b2c3d4e5f60718', name: hi ? 'दिया' : 'Diya', grade: 5, color: 6, pin: '',
     ownLimit: false, weekdayMinutes: 60, weekendMinutes: 60, dashboardLinked: false},
    {id: 'c1b2c3d4e5f60718', name: hi ? 'कबीर' : 'Kabir', grade: 11, color: 1, pin: '',
     ownLimit: false, weekdayMinutes: 90, weekendMinutes: 90, dashboardLinked: false},
  ];
  const loadS = () => {
    const stored = JSON.parse(sessionStorage.getItem(SKEY) || 'null');
    if (stored) return stored;
    // Other pages show no students unless asked for, as on most devices.
    const count = params.has('students') ? Number(params.get('students')) :
        location.pathname.startsWith('/students/') ? 3 : 0;
    const students = SAMPLE.slice(0, count);
    const a = params.get('active');
    let active = {kind: students.length === 0 ? 'device' : students.length > 1 ? 'nobody' : 'student',
                  id: students.length === 1 ? students[0].id : ''};
    if (a === 'guardian' || a === 'nobody') active = {kind: a, id: ''};
    else if (a !== null && students[Number(a)]) active = {kind: 'student', id: students[Number(a)].id};
    return {students, active, settings: {closeTabs: true, clearData: false}, dash: {}};
  };
  const saveS = s => sessionStorage.setItem(SKEY, JSON.stringify(s));
  const pub = st => ({id: st.id, name: st.name, grade: st.grade, color: st.color});
  return {
    getStudents() {
      const s = loadS();
      const open = unlocked && !!load().pin;
      const active = {kind: s.active.kind};
      const who = s.students.find(st => st.id === s.active.id);
      if (s.active.kind === 'student' && who) Object.assign(active, pub(who));
      return {
        students: s.students.map(st => ({...pub(st), hasPin: !!st.pin,
          ...(open ? {ownLimit: st.ownLimit, weekdayMinutes: st.weekdayMinutes,
                      weekendMinutes: st.weekendMinutes, dashboardLinked: !!s.dash[st.id]} : {})})),
        active, hasGuardianPin: !!load().pin, unlocked: open, maxStudents: 6,
        retryAfterSeconds: 0, guardianRetryAfterSeconds: 0, settings: s.settings,
      };
    },
    choose(id, pin) {
      const s = loadS();
      const st = s.students.find(x => x.id === id);
      if (!st) return {ok: false, error: 'invalid'};
      if (st.pin && st.pin !== pin) return {ok: false, error: 'wrong_pin', retryAfterSeconds: 0};
      s.active = {kind: 'student', id}; saveS(s);
      return {ok: true, retryAfterSeconds: 0};
    },
    chooseGuardian(pin) {
      if (!load().pin || pin !== load().pin) return {ok: false, error: 'wrong_pin', retryAfterSeconds: 0};
      unlocked = true;
      const s = loadS(); s.active = {kind: 'guardian', id: ''}; saveS(s);
      return {ok: true, retryAfterSeconds: 0};
    },
    saveStudent(student) {
      if (!unlocked) return {ok: false, error: 'locked'};
      const s = loadS();
      const name = String(student.name || '').trim();
      if (!name || name.length > 20) return {ok: false, error: 'name'};
      if (s.students.some(x => x.id !== student.id && x.name.toLowerCase() === name.toLowerCase())) {
        return {ok: false, error: 'duplicate'};
      }
      if (student.pin && !/^[0-9]{4,6}$/.test(student.pin)) return {ok: false, error: 'pin'};
      let st = s.students.find(x => x.id === student.id);
      if (!st) {
        if (s.students.length >= 6) return {ok: false, error: 'full'};
        st = {id: Math.random().toString(16).slice(2, 10).padEnd(16, '0'), pin: ''};
        s.students.push(st);
        if (s.students.length === 1) s.active = {kind: 'student', id: st.id};
      }
      Object.assign(st, {name, grade: student.grade, color: student.color, ownLimit: student.ownLimit,
                         weekdayMinutes: student.weekdayMinutes, weekendMinutes: student.weekendMinutes});
      if (student.removePin) st.pin = '';
      else if (student.pin) st.pin = student.pin;
      saveS(s);
      return {ok: true, id: st.id};
    },
    removeStudent(id) {
      if (!unlocked) return {ok: false, error: 'locked'};
      const s = loadS();
      s.students = s.students.filter(x => x.id !== id);
      delete s.dash[id];
      if (s.active.id === id || s.students.length === 0) {
        s.active = {kind: s.students.length === 0 ? 'device' : 'nobody', id: ''};
      }
      saveS(s);
      return {ok: true};
    },
    saveSwitchSettings(settings) {
      if (!unlocked) return {ok: false, error: 'locked'};
      const s = loadS(); s.settings = {...s.settings, ...settings}; saveS(s);
      return {ok: true};
    },
    getStudentDashboard(id) {
      if (!unlocked) return {ok: false, error: 'locked'};
      const s = loadS();
      const sample = s.students.find(x => x.id === id && x.dashboardLinked);
      const d = s.dash[id] || (sample ? {serverName: 'Sunrise Public School',
          serverUrl: 'https://khoj.sunrise.example', deviceName: `${sample.name} on Khoj`,
          lastReport: '20 Dec, 6:00 pm'} : null);
      return d ? {ok: true, linked: true, revoked: false, ...d}
               : {ok: true, linked: false, revoked: false, serverName: '', serverUrl: '',
                  deviceName: '', lastReport: ''};
    },
    linkStudentDashboard(id, url, code, device) {
      if (!unlocked) return {ok: false, error: 'locked'};
      if (!/^https:\/\//.test(url)) return {ok: false, error: 'bad_url'};
      if (/BADC/i.test(code)) return {ok: false, error: 'code_invalid'};
      const s = loadS();
      s.dash[id] = {serverName: 'Sunrise Public School', serverUrl: new URL(url).origin,
                    deviceName: device, lastReport: ''};
      const st = s.students.find(x => x.id === id); if (st) st.dashboardLinked = true;
      saveS(s);
      return {ok: true};
    },
    unlinkStudentDashboard(id) {
      if (!unlocked) return {ok: false, error: 'locked'};
      const s = loadS();
      delete s.dash[id];
      const st = s.students.find(x => x.id === id); if (st) st.dashboardLinked = false;
      saveS(s);
      return {ok: true};
    },
    openNewTab() { location.href = '/newtab/' + location.search.replace(/[?&]manage\b/, ''); return {ok: true}; },
  };
}

// khoj://reading (ReadingHandler): who is using Khoj comes from the students
// mock (?students=N&active=...). Preset settings with ?spacing=more|most,
// ?size=larger|largest, ?tint=cream|blue|green|yellow, ?contrast=1,
// ?ruler=1, ?focus=1. Kept per student in sessionStorage.
function readingMock() {
  const params = new URLSearchParams(location.search);
  const RKEY = 'khoj.dev.reading';
  const DEFAULT = {spacing: 'normal', size: 'default', tint: 'none', contrast: false,
                   ruler: false, focus: false};
  const preset = {
    ...DEFAULT,
    ...Object.fromEntries(['spacing', 'size', 'tint'].filter(k => params.has(k))
        .map(k => [k, params.get(k)])),
    ...Object.fromEntries(['contrast', 'ruler', 'focus'].filter(k => params.has(k))
        .map(k => [k, params.get(k) === '1'])),
  };
  const loadR = () => JSON.parse(sessionStorage.getItem(RKEY) || 'null') || {};
  const target = studentId => {
    const state = handlers.getStudents();
    const kind = state.active.kind;
    if (kind === 'device') return {kind, key: 'device'};
    if (kind === 'student') return {kind, key: state.active.id, state};
    if (kind === 'nobody') return {kind, key: ''};
    const student = state.students.find(s => s.id === studentId) || state.students[0];
    return {kind, key: student ? student.id : '', studentId: student ? student.id : '', state};
  };
  return {
    getReading(studentId) {
      const t = target(studentId);
      const stored = loadR();
      const reply = {learner: t.kind, canChange: !!t.key,
                     settings: t.key ? (stored[t.key] || preset) : DEFAULT};
      if (t.kind === 'student') Object.assign(reply, {name: t.state.active.name, color: t.state.active.color});
      if (t.kind === 'guardian') {
        reply.students = t.state.students.map(s => ({id: s.id, name: s.name, color: s.color}));
        reply.studentId = t.studentId;
      }
      return reply;
    },
    setReading(settings, studentId) {
      const t = target(studentId);
      if (!t.key) return {ok: false};
      const stored = loadR(); stored[t.key] = settings;
      sessionStorage.setItem(RKEY, JSON.stringify(stored));
      return {ok: true};
    },
  };
}

// khoj://data (DataHandler): sample usage. Options: ?empty=1, ?mode=off|
// mobile|always, ?budget=daily|monthly with ?dataUsed=<MB used>, ?wifi=1,
// ?fewer=1 (Fewer images), ?examRunning=1, ?unmetered=1 (a system that does
// not report metered networks, as macOS and Linux).
function dataMock() {
  const params = new URLSearchParams(location.search);
  const KEY = 'khoj.dev.data';
  const android = params.get('platform') === 'android';
  const MB = 1e6;
  const load = () => JSON.parse(sessionStorage.getItem(KEY) || 'null') || {
    settings: {mode: params.get('mode') || (android ? 'mobile' : 'off'),
               fewerImages: params.has('fewer'),
               budget: params.get('budget') || 'none',
               budgetMB: params.get('budget') === 'monthly' ? 25000 : 1500,
               renewDay: 5, countAll: false,
               imageSites: params.has('fewer') ? ['ncert.nic.in'] : []},
    cleared: params.has('empty'),
  };
  const store = s => sessionStorage.setItem(KEY, JSON.stringify(s));
  const onMobile = !params.has('wifi');
  const SITES = [['youtube.com', 640, 210], ['khanacademy.org', 180, 95],
    ['wikipedia.org', 42, 30], ['ncert.nic.in', 35, 60], ['diksha.gov.in', 28, 12],
    ['google.com', 14, 9]];
  const pad = n => String(n).padStart(2, '0');
  const iso = d => `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())}`;
  function usage() {
    const s = load();
    const active = s.settings.mode === 'always' || (s.settings.mode === 'mobile' && onMobile);
    const days = [];
    for (let i = 29; i >= 0; i--) {
      const d = new Date(); d.setDate(d.getDate() - i);
      const f = s.cleared ? 0 : (0.4 + ((i * 37) % 11) / 10);
      days.push({date: iso(d), mobile: Math.round(f * 38 * MB * (i % 7 === 3 ? 0.2 : 1)),
                 other: Math.round(f * 55 * MB * (i % 7 === 0 ? 0 : 1))});
    }
    const today = days[days.length - 1];
    const budget = s.settings.budget;
    const bytes = budget === 'none' ? 0 : s.settings.budgetMB * MB;
    let used = today.mobile;
    if (params.has('dataUsed') && !s.cleared) used = Number(params.get('dataUsed')) * MB;
    const todayBytes = {mobile: budget === 'daily' ? used : today.mobile, other: today.other};
    const now = new Date();
    const start = new Date(now.getFullYear(), now.getMonth() - (now.getDate() < s.settings.renewDay ? 1 : 0), s.settings.renewDay);
    const end = new Date(start.getFullYear(), start.getMonth() + 1, s.settings.renewDay - 1);
    if (budget === 'monthly' && !params.has('dataUsed')) used = days.reduce((a, d) => a + d.mobile, 0);
    const percent = bytes ? Math.min(999, Math.floor(used * 100 / bytes)) : 0;
    const prefix = budget === 'daily' ? 'day' : 'cycle';
    const notice = !bytes ? '' : percent >= 100 ? `${prefix}100` : percent >= 80 ? `${prefix}80` : '';
    return {
      loaded: true, active, onMobile,
      connection: onMobile ? 'mobile' : 'wifi',
      meteredKnown: android || !params.has('unmetered'),
      examRunning: params.has('examRunning'),
      settings: s.settings,
      today: todayBytes,
      budget: {period: budget, bytes, used, percent, cycleStart: iso(start), cycleEnd: iso(end)},
      notice, days,
      sites: s.cleared ? [] : SITES.map(([site, m, o]) => ({site, mobile: m * MB, other: o * MB,
          images: s.settings.imageSites.includes(site)})),
      noPage: s.cleared ? {mobile: 0, other: 0} : {mobile: 61 * MB, other: 140 * MB},
      privateWindows: s.cleared ? {mobile: 0, other: 0} : {mobile: 4 * MB, other: 0},
    };
  }
  return {
    getDataUsage: usage,
    getDataSaverStatus() {
      const u = usage();
      return {active: u.active, reason: !u.active ? 'off' : u.settings.mode === 'always' ? 'always' : 'mobile',
              notice: u.notice, percent: u.budget.percent};
    },
    setDataSettings(settings) {
      const s = load();
      s.settings = {...settings, imageSites: s.settings.imageSites};
      store(s);
      return {ok: true};
    },
    setSiteImages(site, show) {
      const clean = String(site).trim().toLowerCase().replace(/^https?:\/\//, '')
          .replace(/[/:].*$/, '').replace(/^www\./, '');
      if (!/^[a-z0-9-]+(\.[a-z0-9-]+)+$/.test(clean)) return {ok: false};
      const s = load();
      const list = s.settings.imageSites.filter(x => x !== clean);
      if (show) list.push(clean);
      s.settings.imageSites = list.sort();
      store(s);
      return {ok: true};
    },
    clearDataUsage() { const s = load(); s.cleared = true; store(s); return {ok: true}; },
  };
}

export async function sendWithPromise(message, ...args) {
  await new Promise(r => setTimeout(r, 120));  // Feel like a real round trip.
  return handlers[message](...args);
}
