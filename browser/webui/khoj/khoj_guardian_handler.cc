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
#include "chrome/browser/khoj/khoj_services.h"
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

// Wrong PINs: after 5 in a row, wait 30 seconds, doubling up to an hour.
// Kept for the browser session, across pages.
struct Attempts {
  int failures = 0;
  base::TimeTicks retry_at;
};

Attempts& GetAttempts() {
  // Trivially destructible, so a plain function-local static is fine.
  static Attempts attempts;
  return attempts;
}

int RetryAfterSeconds() {
  const base::TimeDelta left = GetAttempts().retry_at - base::TimeTicks::Now();
  return left.is_positive() ? static_cast<int>(left.InSecondsF()) + 1 : 0;
}

void RecordAttempt(bool ok) {
  Attempts& attempts = GetAttempts();
  if (ok) {
    attempts = Attempts();
    return;
  }
  ++attempts.failures;
  if (attempts.failures >= 5) {
    const int doublings = std::min(attempts.failures - 5, 7);
    attempts.retry_at = base::TimeTicks::Now() +
                        std::min(base::Seconds(30) * (1 << doublings),
                                 base::Hours(1));
  }
}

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
  reply.Set("retryAfterSeconds", RetryAfterSeconds());
  reply.Set("organisation", HasOrganisationPolicies(state.has_pin));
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
  }
  base::DictValue reply;
  reply.Set("ok", ok);
  Reply(callback_id, std::move(reply));
}

void GuardianHandler::HandleUnlock(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  const std::string pin = args[1].GetString();
  if (RetryAfterSeconds() > 0) {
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
            RecordAttempt(ok);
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
  reply.Set("retryAfterSeconds", RetryAfterSeconds());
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
      base::BindOnce(&GuardianHandler::OnWritten, weak_factory_.GetWeakPtr(),
                     callback_id));
}

void GuardianHandler::OnWritten(const std::string& callback_id, bool ok) {
  if (ok) {
    RefreshPolicies();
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

}  // namespace khoj
