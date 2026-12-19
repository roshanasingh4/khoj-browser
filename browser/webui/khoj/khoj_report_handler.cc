// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/khoj/khoj_report_handler.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/system/sys_info.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "content/public/browser/web_ui.h"

namespace khoj {

namespace {

const char* ExtensionModeName(ExtensionMode mode) {
  switch (mode) {
    case ExtensionMode::kAll:
      return "all";
    case ExtensionMode::kApproved:
      return "approved";
    case ExtensionMode::kNone:
      return "none";
  }
  return "all";
}

// The same test as khoj://privacy: secure DNS uses Cloudflare for Families.
bool FamilyDnsOn() {
  const PrefService* local_state = g_browser_process->local_state();
  if (!local_state) {
    return false;
  }
  const std::string mode = local_state->GetString(prefs::kDnsOverHttpsMode);
  const std::string templates =
      local_state->GetString(prefs::kDnsOverHttpsTemplates);
  return (mode == "secure" || mode == "automatic") &&
         templates.find("family.cloudflare-dns.com") != std::string::npos;
}

}  // namespace

ReportHandler::ReportHandler(Profile* profile) : profile_(profile) {}

ReportHandler::~ReportHandler() = default;

void ReportHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "getReportInfo",
      base::BindRepeating(&ReportHandler::HandleGetReportInfo,
                          base::Unretained(this)));
}

void ReportHandler::HandleGetReportInfo(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&LoadGuardianState, GuardianDir()),
      base::BindOnce(&ReportHandler::OnGuardianState,
                     weak_factory_.GetWeakPtr(), callback_id));
}

void ReportHandler::OnGuardianState(const std::string& callback_id,
                                    const GuardianState& state) {
  // Only the setting's name, never the approved extension ids.
  const std::string extension_mode =
      ExtensionModeName(state.has_pin ? state.settings.extension_mode
                                      : ExtensionMode::kAll);
  DashboardClient* client = GetDashboardClient();
  if (!client) {
    OnDashboardState(callback_id, state.has_pin, extension_mode,
                     DashboardState());
    return;
  }
  client->GetState(base::BindOnce(&ReportHandler::OnDashboardState,
                                  weak_factory_.GetWeakPtr(), callback_id,
                                  state.has_pin, extension_mode));
}

void ReportHandler::OnDashboardState(const std::string& callback_id,
                                     bool guardian,
                                     const std::string& extension_mode,
                                     DashboardState state) {
  base::DictValue reply;
  reply.Set("khojVersion", kKhojVersion);
  reply.Set("chromiumVersion", kChromiumVersion);
  reply.Set("os", base::SysInfo::OperatingSystemName());
  reply.Set("osVersion", base::SysInfo::OperatingSystemVersion());
  reply.Set("arch", base::SysInfo::OperatingSystemArchitecture());
  reply.Set("guardian", guardian);
#if BUILDFLAG(IS_ANDROID)
  reply.Set("extensionMode", "unavailable");
#else
  reply.Set("extensionMode", extension_mode);
#endif
  // Whether a dashboard is linked; not its address, name or token.
  reply.Set("dashboard", state.linked);
  reply.Set("familyDns", FamilyDnsOn());
  reply.Set("safeBrowsing",
            safe_browsing::IsSafeBrowsingEnabled(*profile_->GetPrefs()));
  AllowJavascript();
  ResolveJavascriptCallback(base::Value(callback_id), reply);
}

}  // namespace khoj
