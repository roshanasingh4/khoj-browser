// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// khoj://privacy: fills in who manages this browser (a guardian PIN, a
// school's policies, both or neither).

import {sendWithPromise} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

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
}

renderManagement();
