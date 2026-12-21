// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_services.h"

#include <memory>

#include "base/no_destructor.h"
#include "chrome/browser/khoj/khoj_dashboard.h"
#include "chrome/browser/khoj/khoj_exam.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "chrome/browser/khoj/khoj_prefs.h"
#include "chrome/browser/khoj/khoj_safety_prefs.h"
#include "chrome/browser/khoj/khoj_site_rules.h"
#include "chrome/browser/khoj/khoj_time_limit.h"
#include "chrome/browser/khoj/khoj_update.h"

namespace khoj {

namespace {

struct Services {
  std::unique_ptr<LearningTracker> learning;
  std::unique_ptr<TimeLimit> time_limit;
  std::unique_ptr<DashboardClient> dashboard;
  std::unique_ptr<UpdateChecker> update;
  std::unique_ptr<SafetyPrefsGuard> safety_prefs;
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
  g_services->safety_prefs = std::make_unique<SafetyPrefsGuard>();
  g_services->learning = std::make_unique<LearningTracker>();
  g_services->time_limit = std::make_unique<TimeLimit>();
  g_services->dashboard =
      std::make_unique<DashboardClient>(g_services->learning.get());
  g_services->update = std::make_unique<UpdateChecker>();
  g_services->time_limit->Start();
  g_services->learning->Start();
  GetSiteRules();
  GetExamMode();
  g_services->dashboard->Start();
  g_services->update->Start();
}

void StopServices() {
  if (!g_services) {
    return;
  }
  // Save unsaved learning time; the write finishes before shutdown.
  g_services->learning->Flush();
  g_services->time_limit->Flush();
  GetExamMode()->Shutdown();
  g_services->update.reset();
  g_services->safety_prefs.reset();
  g_services->dashboard.reset();
  g_services->learning.reset();
  g_services->time_limit.reset();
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

UpdateChecker* GetUpdateChecker() {
  return g_services ? g_services->update.get() : nullptr;
}

}  // namespace khoj
