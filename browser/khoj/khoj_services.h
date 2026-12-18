// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_SERVICES_H_
#define CHROME_BROWSER_KHOJ_KHOJ_SERVICES_H_

// Khoj's background services, one each per browser process: learning time
// (khoj_learning.h), the dashboard link (khoj_dashboard.h) and the update
// check (khoj_update.h). Started by ChromeBrowserMainParts::PostBrowserStart
// and stopped in PostMainMessageLoopRun (patches/khoj/0005). UI thread only.
namespace khoj {

class DashboardClient;
class LearningTracker;
class UpdateChecker;

void StartServices();
void StopServices();

// Null before StartServices() and after StopServices().
LearningTracker* GetLearningTracker();
DashboardClient* GetDashboardClient();
UpdateChecker* GetUpdateChecker();

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_SERVICES_H_
