// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/khoj/khoj_guardian_handler.h"

#include <algorithm>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/i18n/time_formatting.h"
#include "base/strings/utf_string_conversions.h"
#include "base/system/sys_info.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/khoj/khoj_dashboard.h"
#include "chrome/browser/khoj/khoj_eye_care.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_site_rules.h"
#include "chrome/browser/khoj/khoj_students.h"
#include "chrome/browser/khoj/khoj_time_limit.h"
#include "chrome/browser/khoj/khoj_trackers.h"
#include "chrome/browser/profiles/profile.h"
#include "components/prefs/pref_service.h"
#include "net/base/network_interfaces.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_service.h"
#include "components/policy/core/common/policy_types.h"
#include "content/public/browser/web_ui.h"

namespace khoj {

namespace {

constexpr base::TaskTraits kFileTaskTraits = {
    base::MayBlock(), base::TaskPriority::USER_BLOCKING,
    base::TaskShutdownBehavior::BLOCK_SHUTDOWN};

// Re-reads every policy source so a guardian change applies right away.
void RefreshPolicies() {
  if (policy::PolicyService* service = g_browser_process->policy_service()) {
    service->RefreshPolicies(base::DoNothing(),
                             policy::PolicyFetchReason::kUserRequest);
  }
}

// True if policies other than the guardian's are set (by a school or
// organisation, through the operating system or the cloud).
bool HasOrganisationPolicies(bool guardian_active) {
  policy::PolicyService* service = g_browser_process->policy_service();
  if (!service) {
    return false;
  }
  const std::vector<std::string> guardian_names = GuardianPolicyNames();
  const policy::PolicyMap& policies = service->GetPolicies(
      policy::PolicyNamespace(policy::POLICY_DOMAIN_CHROME, std::string()));
  for (const auto& [name, entry] : policies) {
    if (entry.source == policy::POLICY_SOURCE_ENTERPRISE_DEFAULT) {
      continue;
    }
    if (guardian_active && std::ranges::contains(guardian_names, name)) {
      continue;
    }
    return true;
  }
  return false;
}

// The daily time limit is a guardian setting, read by the time limit
// service; it applies only while a PIN is set. So is the default for eye
// care breaks (khoj_eye_care.h).
void ReloadTimeLimit() {
  if (TimeLimit* limit = GetTimeLimit()) {
    limit->Reload();
  }
  if (EyeCare* eye_care = GetEyeCare()) {
    eye_care->Reload();
  }
}

// Tracker blocking (khoj_trackers.h) reads the PIN state and writes its
// cookie lock again.
void ReloadTrackers() {
  GetTrackerBlocker()->Reload();
}

// Chromium's third-party cookie setting (prefs::kCookieControlsMode; 1 is
// CookieControlsMode::kBlockThirdParty), whose default Khoj changes in
// khoj_prefs.cc.
constexpr char kCookieControlsModePref[] = "profile.cookie_controls_mode";

}  // namespace

GuardianHandler::GuardianHandler(Page page) : page_(page) {}
GuardianHandler::~GuardianHandler() = default;

void GuardianHandler::RegisterMessages() {
  // Read only, for every page: who manages this browser.
  web_ui()->RegisterMessageCallback(
      "getManagement",
      base::BindRepeating(&GuardianHandler::HandleGetManagement,
                          base::Unretained(this)));
  if (page_ == Page::kNewTab) {
    return;
  }
  // Read only: the linked dashboard. Its address and the device name are
  // left out until the page is unlocked.
  web_ui()->RegisterMessageCallback(
      "getDashboard",
      base::BindRepeating(&GuardianHandler::HandleGetDashboard,
                          base::Unretained(this)));
  // Read only: tracker blocking and today's count. The guardian's allowed
  // sites are left out until khoj://guardian is unlocked.
  web_ui()->RegisterMessageCallback(
      "getTrackers", base::BindRepeating(&GuardianHandler::HandleGetTrackers,
                                         base::Unretained(this)));
  if (page_ == Page::kPrivacy) {
    return;
  }
  // khoj://guardian only: the PIN and everything it protects.
  web_ui()->RegisterMessageCallback(
      "getState", base::BindRepeating(&GuardianHandler::HandleGetState,
                                      base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setPin", base::BindRepeating(&GuardianHandler::HandleSetPin,
                                    base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "unlock", base::BindRepeating(&GuardianHandler::HandleUnlock,
                                    base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "saveSettings", base::BindRepeating(&GuardianHandler::HandleSaveSettings,
                                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "removePin", base::BindRepeating(&GuardianHandler::HandleRemovePin,
                                       base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "lock", base::BindRepeating(&GuardianHandler::HandleLock,
                                  base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "linkDashboard",
      base::BindRepeating(&GuardianHandler::HandleLinkDashboard,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getSites", base::BindRepeating(&GuardianHandler::HandleGetSites,
                                      base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "changeSite", base::BindRepeating(&GuardianHandler::HandleChangeSite,
                                        base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "changeTrackers",
      base::BindRepeating(&GuardianHandler::HandleChangeTrackers,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "unlinkDashboard",
      base::BindRepeating(&GuardianHandler::HandleUnlinkDashboard,
                          base::Unretained(this)));
}

void GuardianHandler::Reply(const std::string& callback_id,
                            base::DictValue reply) {
  AllowJavascript();
  ResolveJavascriptCallback(base::Value(callback_id), reply);
}

void GuardianHandler::HandleGetState(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kFileTaskTraits,
      base::BindOnce(&LoadGuardianState, GuardianDir()),
      base::BindOnce(&GuardianHandler::ReplyState, weak_factory_.GetWeakPtr(),
                     callback_id));
}

void GuardianHandler::ReplyState(const std::string& callback_id,
                                 const GuardianState& state) {
  if (!state.has_pin) {
    unlocked_ = false;
  }
  base::DictValue reply;
  reply.Set("hasPin", state.has_pin);
  reply.Set("unlocked", unlocked_);
  reply.Set("settings", SettingsToDict(state.settings));
  reply.Set("retryAfterSeconds", PinRetryAfterSeconds());
  reply.Set("organisation", HasOrganisationPolicies(state.has_pin));
  // Today's time on other sites and where the limit comes from (a school's
  // policy wins over the guardian's setting).
  TimeLimit* limit = GetTimeLimit();
  reply.Set("timeLimit", limit ? limit->GetStatus() : base::DictValue());
  Reply(callback_id, std::move(reply));
}

void GuardianHandler::HandleSetPin(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  const std::string pin = args[1].GetString();
  const GuardianSettings settings = SettingsFromDict(args[2].GetDict());
  // Setting the first PIN needs no PIN; replacing one needs an unlocked page.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kFileTaskTraits,
      base::BindOnce(
          [](bool unlocked, std::string pin, GuardianSettings settings) {
            const base::FilePath dir = GuardianDir();
            if (!unlocked && LoadGuardianState(dir).has_pin) {
              return false;
            }
            return SetGuardianPin(dir, pin, settings);
          },
          unlocked_, pin, settings),
      base::BindOnce(&GuardianHandler::OnPinSet, weak_factory_.GetWeakPtr(),
                     callback_id));
}

void GuardianHandler::OnPinSet(const std::string& callback_id, bool ok) {
  if (ok) {
    unlocked_ = true;
    RefreshPolicies();
    ReloadTimeLimit();
    ReloadTrackers();
  }
  base::DictValue reply;
  reply.Set("ok", ok);
  Reply(callback_id, std::move(reply));
}

void GuardianHandler::HandleUnlock(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  const std::string pin = args[1].GetString();
  if (PinRetryAfterSeconds() > 0) {
    OnVerified(callback_id, false);
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kFileTaskTraits,
      base::BindOnce(
          [](std::string pin) { return VerifyGuardianPin(GuardianDir(), pin); },
          pin),
      base::BindOnce(
          [](base::WeakPtr<GuardianHandler> handler, std::string callback_id,
             bool ok) {
            RecordPinAttempt(ok);
            if (handler) {
              handler->OnVerified(callback_id, ok);
            }
          },
          weak_factory_.GetWeakPtr(), callback_id));
}

void GuardianHandler::OnVerified(const std::string& callback_id, bool ok) {
  unlocked_ = ok;
  base::DictValue reply;
  reply.Set("ok", ok);
  reply.Set("retryAfterSeconds", PinRetryAfterSeconds());
  Reply(callback_id, std::move(reply));
}

void GuardianHandler::HandleSaveSettings(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  if (!unlocked_) {
    OnWritten(callback_id, false);
    return;
  }
  const GuardianSettings settings = SettingsFromDict(args[1].GetDict());
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kFileTaskTraits,
      base::BindOnce(
          [](GuardianSettings settings) {
            return SaveGuardianSettings(GuardianDir(), settings);
          },
          settings),
      base::BindOnce(&GuardianHandler::OnWritten, weak_factory_.GetWeakPtr(),
                     callback_id));
}

void GuardianHandler::HandleRemovePin(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  if (!unlocked_) {
    OnWritten(callback_id, false);
    return;
  }
  unlocked_ = false;
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kFileTaskTraits,
      base::BindOnce([] { return RemoveGuardian(GuardianDir()); }),
      base::BindOnce(
          [](base::WeakPtr<GuardianHandler> handler, std::string callback_id,
             bool ok) {
            if (ok) {
              // The guardian's website lists and approvals go with the PIN,
              // and so do the tracker settings.
              GetSiteRules()->Clear();
              GetTrackerBlocker()->ClearGuardianSettings();
            }
            if (handler) {
              handler->OnWritten(callback_id, ok);
            }
          },
          weak_factory_.GetWeakPtr(), callback_id));
}

void GuardianHandler::OnWritten(const std::string& callback_id, bool ok) {
  if (ok) {
    RefreshPolicies();
    ReloadTimeLimit();
    ReloadTrackers();
  }
  base::DictValue reply;
  reply.Set("ok", ok);
  Reply(callback_id, std::move(reply));
}

void GuardianHandler::HandleLock(const base::ListValue& args) {
  unlocked_ = false;
  base::DictValue reply;
  reply.Set("ok", true);
  Reply(args[0].GetString(), std::move(reply));
}

void GuardianHandler::HandleGetManagement(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kFileTaskTraits,
      base::BindOnce(&LoadGuardianState, GuardianDir()),
      base::BindOnce(&GuardianHandler::OnManagement,
                     weak_factory_.GetWeakPtr(), callback_id));
}

void GuardianHandler::OnManagement(const std::string& callback_id,
                                   const GuardianState& state) {
  base::DictValue reply;
  reply.Set("guardian", state.has_pin);
  reply.Set("organisation", HasOrganisationPolicies(state.has_pin));
  Reply(callback_id, std::move(reply));
}

void GuardianHandler::HandleGetDashboard(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  DashboardClient* client = GetDashboardClient();
  if (!client) {
    OnDashboardState(callback_id, DashboardState());
    return;
  }
  client->GetState(base::BindOnce(&GuardianHandler::OnDashboardState,
                                  weak_factory_.GetWeakPtr(), callback_id));
}

void GuardianHandler::OnDashboardState(const std::string& callback_id,
                                       DashboardState state) {
  base::DictValue reply;
  reply.Set("linked", state.linked);
  reply.Set("revoked", state.revoked);
  reply.Set("serverName", state.server_name);
  // The school sets class sessions and school time on the dashboard
  // (khoj_classroom.h); shown read only.
  reply.Set("classroom", state.linked && state.classroom);
  reply.Set("serverUrl", state.server_url);
  reply.Set("deviceName", state.device_name);
  reply.Set("lastReport",
            state.last_report.is_null()
                ? std::string()
                : base::UTF16ToUTF8(
                      base::TimeFormatFriendlyDateAndTime(state.last_report)));
  // The device's own name, as a starting point for the guardian: the
  // computer's name, or the phone or tablet model on Android.
#if BUILDFLAG(IS_ANDROID)
  reply.Set("suggestedDeviceName",
            base::SysInfo::HardwareModelName().substr(0, 64));
#else
  reply.Set("suggestedDeviceName", net::GetHostName().substr(0, 64));
#endif
  // Only the guardian may see the dashboard link details.
  if (!unlocked_) {
    reply.Set("serverUrl", std::string());
    reply.Set("deviceName", std::string());
  }
  Reply(callback_id, std::move(reply));
}

void GuardianHandler::HandleLinkDashboard(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  DashboardClient* client = GetDashboardClient();
  if (!unlocked_ || !client || args.size() < 4 || !args[1].is_string() ||
      !args[2].is_string() || !args[3].is_string()) {
    OnLinked(callback_id, "locked");
    return;
  }
  client->Link(args[1].GetString(), args[2].GetString(), args[3].GetString(),
               base::BindOnce(&GuardianHandler::OnLinked,
                              weak_factory_.GetWeakPtr(), callback_id));
}

void GuardianHandler::OnLinked(const std::string& callback_id,
                               const std::string& error) {
  base::DictValue reply;
  reply.Set("ok", error.empty());
  if (!error.empty()) {
    reply.Set("error", error);
  }
  Reply(callback_id, std::move(reply));
}

void GuardianHandler::HandleUnlinkDashboard(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  DashboardClient* client = GetDashboardClient();
  if (!unlocked_ || !client) {
    OnLinked(callback_id, "locked");
    return;
  }
  client->Unlink(base::BindOnce(
      [](base::WeakPtr<GuardianHandler> handler, std::string callback_id,
         bool ok) {
        if (handler) {
          handler->OnLinked(callback_id, ok ? std::string() : "server");
        }
      },
      weak_factory_.GetWeakPtr(), callback_id));
}

base::DictValue GuardianHandler::SitesReply() {
  base::DictValue reply;
  reply.Set("ok", unlocked_);
  if (!unlocked_) {
    return reply;
  }
  const SiteLists lists = GetSiteRules()->lists();
  base::ListValue blocked;
  for (const std::string& host : lists.blocked) {
    blocked.Append(host);
  }
  base::ListValue allowed;
  for (const std::string& host : lists.allowed) {
    base::DictValue entry;
    entry.Set("host", host);
    entry.Set("scope", "always");
    allowed.Append(std::move(entry));
  }
  for (const std::string& host : lists.today) {
    base::DictValue entry;
    entry.Set("host", host);
    entry.Set("scope", "today");
    allowed.Append(std::move(entry));
  }
  base::ListValue requests;
  for (const SiteRequest& request : lists.requests) {
    base::DictValue entry;
    entry.Set("host", request.host);
    entry.Set("note", request.note);
    entry.Set("time", base::UTF16ToUTF8(
                          base::TimeFormatFriendlyDateAndTime(request.created)));
    const char* status = "pending";
    switch (request.status) {
      case SiteRequest::Status::kPending:
        break;
      case SiteRequest::Status::kApproved:
        status = "approved";
        break;
      case SiteRequest::Status::kDenied:
        status = "denied";
        break;
      case SiteRequest::Status::kExpired:
        status = "expired";
        break;
    }
    entry.Set("status", status);
    entry.Set("scope", !request.scope ? ""
                       : *request.scope == ApprovalScope::kToday ? "today"
                                                                 : "always");
    entry.Set("toDashboard", request.to_dashboard);
    // On a shared device: the student who asked (khoj_students.h).
    const Student* student = request.student_id.empty()
                                 ? nullptr
                                 : GetStudents()->Find(request.student_id);
    entry.Set("student", student ? student->name : std::string());
    // Still blocked by the guardian's list, so a decision here matters.
    entry.Set("blocked", GetSiteRules()->IsBlockedByGuardian(request.host));
    requests.Append(std::move(entry));
  }
  reply.Set("blocked", std::move(blocked));
  reply.Set("allowed", std::move(allowed));
  reply.Set("requests", std::move(requests));
  reply.Set("maxSites", static_cast<int>(kMaxSiteRules));
  return reply;
}

void GuardianHandler::HandleGetSites(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  GetSiteRules()->WhenLoaded(base::BindOnce(
      [](base::WeakPtr<GuardianHandler> handler, std::string callback_id) {
        if (handler) {
          handler->Reply(callback_id, handler->SitesReply());
        }
      },
      weak_factory_.GetWeakPtr(), callback_id));
}

// [callbackId, action, host]. Actions: "block", "unblock", "allowToday",
// "allowAlways", "deny", "removeApproval". Replies with the lists, plus
// "error": "locked", "invalid" or "full".
void GuardianHandler::HandleChangeSite(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  if (!unlocked_ || !GetSiteRules()->loaded() || args.size() < 3 ||
      !args[1].is_string() || !args[2].is_string()) {
    base::DictValue reply = SitesReply();
    reply.Set("error", "locked");
    Reply(callback_id, std::move(reply));
    return;
  }
  const std::string action = args[1].GetString();
  const std::string host = NormalizeSiteHost(args[2].GetString());
  SiteRules* rules = GetSiteRules();
  std::string error;
  if (host.empty()) {
    error = "invalid";
  } else if (action == "block") {
    if (!rules->AddBlocked(host)) {
      error = "full";
    }
  } else if (action == "unblock") {
    rules->RemoveBlocked(host);
  } else if (action == "allowToday" || action == "allowAlways") {
    if (!rules->Approve(host, action == "allowToday" ? ApprovalScope::kToday
                                                    : ApprovalScope::kAlways)) {
      error = "full";
    }
  } else if (action == "deny") {
    rules->Deny(host);
  } else if (action == "removeApproval") {
    rules->RemoveApproval(host);
  } else {
    error = "invalid";
  }
  base::DictValue reply = SitesReply();
  if (!error.empty()) {
    reply.Set("error", error);
  }
  Reply(callback_id, std::move(reply));
}

base::DictValue GuardianHandler::TrackersReply() {
  const bool guardian = page_ == Page::kGuardian && unlocked_;
  base::DictValue reply = GetTrackerBlocker()->GetStatus(guardian);
  // Third-party cookies in this profile: blocked by Khoj's default, or by
  // the guardian's or a school's policy ("cookiesLocked").
  Profile* profile = Profile::FromWebUI(web_ui());
  const PrefService* prefs = profile->GetPrefs();
  reply.Set("cookiesBlocked",
            profile->IsOffTheRecord() ||
                prefs->GetInteger(kCookieControlsModePref) == 1);
  reply.Set("cookiesLocked",
            prefs->IsManagedPreference(kCookieControlsModePref));
  return reply;
}

void GuardianHandler::HandleGetTrackers(const base::ListValue& args) {
  Reply(args[0].GetString(), TrackersReply());
}

// [callbackId, action, host]. Actions: "on", "off", "allow", "remove".
// Replies with the status, plus "error": "locked", "school", "invalid" or
// "full".
void GuardianHandler::HandleChangeTrackers(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  TrackerBlocker* blocker = GetTrackerBlocker();
  std::string error;
  if (!unlocked_ || !blocker->config().guardian_pin || args.size() < 2 ||
      !args[1].is_string()) {
    error = "locked";
  } else {
    const std::string action = args[1].GetString();
    const std::string host =
        args.size() > 2 && args[2].is_string() ? args[2].GetString() : "";
    if (action == "on" || action == "off") {
      if (!blocker->SetGuardianEnabled(action == "on")) {
        error = "school";
      }
    } else if (action == "allow") {
      if (NormalizeSiteHost(host).empty()) {
        error = "invalid";
      } else if (!blocker->AllowSite(host)) {
        error = "full";
      }
    } else if (action == "remove") {
      blocker->RemoveAllowedSite(host);
    } else {
      error = "invalid";
    }
  }
  base::DictValue reply = TrackersReply();
  if (!error.empty()) {
    reply.Set("error", error);
  }
  Reply(callback_id, std::move(reply));
}

}  // namespace khoj
