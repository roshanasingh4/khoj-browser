// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_SERVICES_H_
#define CHROME_BROWSER_KHOJ_KHOJ_SERVICES_H_

#include <string>

// Khoj's background services, one each per browser process: learning time
// (khoj_learning.h), the daily time limit (khoj_time_limit.h), the
// guardian's website rules (khoj_site_rules.h), the students sharing the
// device (khoj_students.h), the dashboard links (khoj_dashboard.h), the
// update check (khoj_update.h), exam mode (khoj_exam.h), class sessions
// (khoj_classroom.h), eye care breaks (khoj_eye_care.h) and the data meter
// and data saver (khoj_data_saver.h).
// Started by ChromeBrowserMainParts::PostBrowserStart and stopped in
// PostMainMessageLoopRun (patches/khoj/0005). UI thread only.
namespace khoj {

class ClassroomClient;
class DashboardClient;
class DataSaver;
class ExamMode;
class EyeCare;
class LearningTracker;
class SiteRules;
class Students;
class TimeLimit;
class UpdateChecker;

void StartServices();
void StopServices();

// Null before StartServices() and after StopServices().
LearningTracker* GetLearningTracker();
TimeLimit* GetTimeLimit();
DashboardClient* GetDashboardClient();
UpdateChecker* GetUpdateChecker();
ClassroomClient* GetClassroom();
EyeCare* GetEyeCare();
DataSaver* GetDataSaver();

// Never null: created and loading on first use, even before
// StartServices().
SiteRules* GetSiteRules();
ExamMode* GetExamMode();
Students* GetStudents();

// Dashboard links of students (docs/adr/0024): each student can have their
// own link, besides the device's (GetDashboardClient()). Null for an empty
// id, an unknown student, or outside StartServices()/StopServices().
DashboardClient* GetStudentDashboardClient(const std::string& student_id);
// The link a website request from the block page goes to: the active
// student's own link if they have one, otherwise the device's. Null
// outside StartServices()/StopServices().
DashboardClient* GetRequestDashboardClient();
// Creates and starts a dashboard client for each student that has none.
// Called by Students when the list changes.
void SyncStudentDashboards();
// Unlinks a removed student's dashboard and deletes the link.
void ForgetStudentDashboard(const std::string& student_id);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_SERVICES_H_
