// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_SERVICES_H_
#define CHROME_BROWSER_KHOJ_KHOJ_SERVICES_H_

// Khoj's background services, one each per browser process: learning time
// (khoj_learning.h), the daily time limit (khoj_time_limit.h), the
// guardian's website rules (khoj_site_rules.h), the dashboard link
// (khoj_dashboard.h), the update check (khoj_update.h) and exam mode
// (khoj_exam.h).
// Started by ChromeBrowserMainParts::PostBrowserStart and stopped in
// PostMainMessageLoopRun (patches/khoj/0005). UI thread only.
namespace khoj {

class DashboardClient;
class ExamMode;
class LearningTracker;
class SiteRules;
class TimeLimit;
class UpdateChecker;

void StartServices();
void StopServices();

// Null before StartServices() and after StopServices().
LearningTracker* GetLearningTracker();
TimeLimit* GetTimeLimit();
DashboardClient* GetDashboardClient();
UpdateChecker* GetUpdateChecker();

// Never null: created and loading on first use, even before
// StartServices().
SiteRules* GetSiteRules();
ExamMode* GetExamMode();

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_SERVICES_H_
