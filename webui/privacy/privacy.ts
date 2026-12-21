// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://privacy: fills in who manages this browser (a guardian PIN, a
// school's policies, both or neither) and which dashboard, if any, receives
// daily totals, and tracker blocking with today's count.

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

interface Dashboard {
  linked: boolean;
  serverName: string;
}

// Tracker blocking (GuardianHandler::TrackersReply()).
interface Trackers {
  enabled: boolean;
  source: 'default'|'guardianOff'|'school'|'schoolOff';
  blockedToday: number;
  listSize: number;
  cookiesBlocked: boolean;
  cookiesLocked: boolean;
}

interface Management {
  guardian: boolean;
  organisation: boolean;
}

async function renderManagement() {
  const m = await sendWithPromise('getManagement') as Management;
  const [status, explain] = m.guardian && m.organisation ?
      ['managedBoth', 'managedBothExplain'] :
      m.guardian ? ['managedGuardian', 'managedGuardianExplain'] :
      m.organisation ? ['managedSchool', 'managedSchoolExplain'] :
                       ['managedNone', 'managedExplain'];
  document.getElementById('managed-status')!.textContent =
      loadTimeData.getString(status);
  document.getElementById('managed-explain')!.textContent =
      loadTimeData.getString(explain);
  // Every policy a school set is listed on khoj://management (desktop only).
  document.getElementById('managed-details')!.hidden =
      !m.organisation || loadTimeData.getString('platform') === 'android';
}

// Who receives daily totals, if a guardian linked a dashboard.
async function renderDashboard() {
  const dashboard = await sendWithPromise('getDashboard') as Dashboard;
  if (dashboard.linked) {
    document.getElementById('dashboard-what')!.textContent =
        loadTimeData.getString('dashboardLinked')
            .replace('$1', dashboard.serverName);
  }
}

function setState(id: string, on: boolean) {
  const el = document.getElementById(id)!;
  el.dataset['state'] = on ? 'on' : 'off';
  el.textContent = loadTimeData.getString(on ? 'stateOn' : 'stateOff');
}

// Whether trackers are blocked, who decided, and today's count on this
// device (never sent).
async function renderTrackers() {
  const t = await sendWithPromise('getTrackers') as Trackers;
  setState('trackers-state', t.enabled);
  const source = document.getElementById('trackers-source')!;
  const sourceKey = t.source === 'guardianOff' ? 'trackersByGuardianOff' :
      t.source === 'school' ? 'trackersBySchool' :
      t.source === 'schoolOff' ? 'trackersBySchoolOff' : '';
  source.hidden = !sourceKey;
  source.textContent = sourceKey ? loadTimeData.getString(sourceKey) : '';
  const lang = document.documentElement.lang || undefined;
  document.getElementById('trackers-count')!.textContent =
      loadTimeData.getString(t.blockedToday === 1 ? 'trackersTodayOne' :
                                                    'trackersTodayMany')
          .replace('$1', t.blockedToday.toLocaleString(lang));
  document.getElementById('trackers-list')!.textContent =
      loadTimeData.getString('trackersListWhat')
          .replace('$1', t.listSize.toLocaleString(lang));
  setState('cookies-state', t.cookiesBlocked);
  document.getElementById('cookies-locked')!.hidden = !t.cookiesLocked;
  // Android's cookie settings are in its own Settings screens.
  document.getElementById('cookies-control')!.hidden =
      loadTimeData.getString('platform') === 'android';
}

renderManagement();
renderDashboard();
renderTrackers();
