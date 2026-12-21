// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_services.h"

#include <map>
#include <memory>
#include <string>

#include "base/functional/callback_helpers.h"
#include "base/no_destructor.h"
#include "build/build_config.h"
#include "chrome/browser/khoj/khoj_classroom.h"
#include "chrome/browser/khoj/khoj_dashboard.h"
#include "chrome/browser/khoj/khoj_data_saver.h"
#include "chrome/browser/khoj/khoj_exam.h"
#include "chrome/browser/khoj/khoj_eye_care.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "chrome/browser/khoj/khoj_prefs.h"
#include "chrome/browser/khoj/khoj_safety_prefs.h"
#include "chrome/browser/khoj/khoj_site_rules.h"
#include "chrome/browser/khoj/khoj_students.h"
#include "chrome/browser/khoj/khoj_time_limit.h"
#include "chrome/browser/khoj/khoj_trackers.h"
#include "chrome/browser/khoj/khoj_update.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/khoj/khoj_tab_memory.h"
#endif

namespace khoj {

namespace {

struct Services {
  std::unique_ptr<LearningTracker> learning;
  std::unique_ptr<TimeLimit> time_limit;
  std::unique_ptr<DashboardClient> dashboard;
  // Students' own links, by student id. Kept until shutdown, also after a
  // student is removed, so a last unlink request can finish.
  std::map<std::string, std::unique_ptr<DashboardClient>> student_dashboards;
  std::unique_ptr<UpdateChecker> update;
  std::unique_ptr<SafetyPrefsGuard> safety_prefs;
  std::unique_ptr<ClassroomClient> classroom;
  std::unique_ptr<EyeCare> eye_care;
#if !BUILDFLAG(IS_ANDROID)
  std::unique_ptr<TabMemoryGuard> tab_memory;
#endif
  std::unique_ptr<DataSaver> data_saver;
};

// Owned here between StartServices() and StopServices(). A plain pointer
// keeps the global trivially destructible.
Services* g_services = nullptr;

}  // namespace

void StartServices() {
  if (g_services) {
    return;
  }
  // The language chosen on khoj://welcome, for pages and learning labels.
  LoadPageLanguage();
  g_services = new Services();
  // First, so pages that open now already save data on mobile data.
  g_services->data_saver = std::make_unique<DataSaver>();
  g_services->data_saver->Start();
  g_services->safety_prefs = std::make_unique<SafetyPrefsGuard>();
  g_services->learning = std::make_unique<LearningTracker>();
  g_services->time_limit = std::make_unique<TimeLimit>();
  g_services->dashboard =
      std::make_unique<DashboardClient>(g_services->learning.get());
  g_services->update = std::make_unique<UpdateChecker>();
  g_services->time_limit->Start();
  g_services->eye_care = std::make_unique<EyeCare>();
  g_services->eye_care->Start();
  g_services->learning->Start();
  GetSiteRules();
  GetExamMode();
  // Tracker blocking (docs/adr/0030); usually started already by the first
  // page.
  GetTrackerBlocker();
  g_services->dashboard->Start();
  // Reads the students; their dashboard links start once it has.
  GetStudents();
  SyncStudentDashboards();
  // Classes from the link in use; reads classroom.json.
  g_services->classroom = std::make_unique<ClassroomClient>();
  g_services->classroom->Start();
  g_services->update->Start();
#if !BUILDFLAG(IS_ANDROID)
  // Learning tabs are discarded last (khoj_tab_memory.h).
  g_services->tab_memory = std::make_unique<TabMemoryGuard>();
  g_services->tab_memory->Start();
#endif
}

void StopServices() {
  if (!g_services) {
    return;
  }
  // Save unsaved learning time; the write finishes before shutdown.
  g_services->learning->Flush();
  g_services->time_limit->Flush();
  g_services->eye_care->Flush();
  GetTrackerBlocker()->Flush();
  g_services->data_saver->Flush();
  GetExamMode()->Shutdown();
#if !BUILDFLAG(IS_ANDROID)
  g_services->tab_memory.reset();
#endif
  g_services->classroom.reset();
  g_services->update.reset();
  g_services->safety_prefs.reset();
  g_services->student_dashboards.clear();
  g_services->dashboard.reset();
  g_services->learning.reset();
  g_services->time_limit.reset();
  g_services->eye_care.reset();
  g_services->data_saver.reset();
  delete g_services;
  g_services = nullptr;
}

LearningTracker* GetLearningTracker() {
  return g_services ? g_services->learning.get() : nullptr;
}

TimeLimit* GetTimeLimit() {
  return g_services ? g_services->time_limit.get() : nullptr;
}

DashboardClient* GetDashboardClient() {
  return g_services ? g_services->dashboard.get() : nullptr;
}

SiteRules* GetSiteRules() {
  // Created on first use, which can come before StartServices(): tabs that
  // are restored at start-up are checked against the guardian's list too.
  // Never destroyed; its last file write finishes before shutdown.
  static base::NoDestructor<SiteRules> rules;
  static bool started = false;
  if (!started) {
    started = true;
    rules->Start();
  }
  return rules.get();
}

ExamMode* GetExamMode() {
  // As GetSiteRules(): restored tabs are checked against a running exam
  // before StartServices(). Never destroyed; its timer stops at shutdown.
  static base::NoDestructor<ExamMode> exam;
  static bool started = false;
  if (!started) {
    started = true;
    exam->Start();
  }
  return exam.get();
}

Students* GetStudents() {
  // As SiteRules: created on first use, never destroyed.
  static base::NoDestructor<Students> students;
  static bool started = false;
  if (!started) {
    started = true;
    students->Start();
  }
  return students.get();
}

DashboardClient* GetStudentDashboardClient(const std::string& student_id) {
  if (!g_services || student_id.empty()) {
    return nullptr;
  }
  auto it = g_services->student_dashboards.find(student_id);
  return it == g_services->student_dashboards.end() ? nullptr
                                                    : it->second.get();
}

DashboardClient* GetRequestDashboardClient() {
  if (!g_services) {
    return nullptr;
  }
  if (const Student* student = GetStudents()->active_student()) {
    DashboardClient* own = GetStudentDashboardClient(student->id);
    if (own && own->linked()) {
      return own;
    }
  }
  return g_services->dashboard.get();
}

void SyncStudentDashboards() {
  if (!g_services || !GetStudents()->loaded()) {
    return;
  }
  for (const Student& student : GetStudents()->list()) {
    std::unique_ptr<DashboardClient>& client =
        g_services->student_dashboards[student.id];
    if (!client) {
      client = std::make_unique<DashboardClient>(g_services->learning.get(),
                                                 student.id);
      client->Start();
    }
  }
}

void ForgetStudentDashboard(const std::string& student_id) {
  if (DashboardClient* client = GetStudentDashboardClient(student_id)) {
    // Tells the dashboard (best effort) and deletes the saved link.
    client->Unlink(base::DoNothing());
    return;
  }
  DeleteDashboardState(student_id);
}

UpdateChecker* GetUpdateChecker() {
  return g_services ? g_services->update.get() : nullptr;
}

ClassroomClient* GetClassroom() {
  return g_services ? g_services->classroom.get() : nullptr;
}

EyeCare* GetEyeCare() {
  return g_services ? g_services->eye_care.get() : nullptr;
}

DataSaver* GetDataSaver() {
  return g_services ? g_services->data_saver.get() : nullptr;
}

}  // namespace khoj
