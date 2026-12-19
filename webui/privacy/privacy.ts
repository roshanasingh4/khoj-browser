// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://privacy: fills in who manages this browser (a guardian PIN, a
// school's policies, both or neither) and which dashboard, if any, receives
// daily totals.

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

interface Dashboard {
  linked: boolean;
  serverName: string;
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

renderManagement();
renderDashboard();
