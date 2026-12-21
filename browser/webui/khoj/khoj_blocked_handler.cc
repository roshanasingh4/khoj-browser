// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/khoj/khoj_blocked_handler.h"

#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/i18n/time_formatting.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/khoj/khoj_classroom.h"
#include "chrome/browser/khoj/khoj_dashboard.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "chrome/browser/khoj/khoj_safety_throttle.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_site_rules.h"
#include "chrome/browser/khoj/khoj_time_limit.h"
#include "chrome/common/webui_url_constants.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "net/base/url_util.h"
#include "ui/base/page_transition_types.h"

namespace khoj {

namespace {

constexpr base::TaskTraits kFileTaskTraits = {
    base::MayBlock(), base::TaskPriority::USER_BLOCKING,
    base::TaskShutdownBehavior::BLOCK_SHUTDOWN};

const char* StatusName(SiteRequest::Status status) {
  switch (status) {
    case SiteRequest::Status::kPending:
      return "pending";
    case SiteRequest::Status::kApproved:
      return "approved";
    case SiteRequest::Status::kDenied:
      return "denied";
    case SiteRequest::Status::kExpired:
      return "expired";
  }
  return "pending";
}

// "10:15" today, or a date and time for an older request.
std::string FormatWhen(base::Time time) {
  if (LocalDateString(time) == LocalDateString(base::Time::Now())) {
    return base::UTF16ToUTF8(base::TimeFormatTimeOfDay(time));
  }
  return base::UTF16ToUTF8(base::TimeFormatShortDateAndTime(time));
}

}  // namespace

BlockedHandler::BlockedHandler(const GURL& page_url) {
  std::string host;
  if (net::GetValueForKeyInQuery(page_url, "host", &host)) {
    host_ = NormalizeSiteHost(host);
  }
  net::GetValueForKeyInQuery(page_url, "reason", &asked_reason_);
}

BlockedHandler::~BlockedHandler() = default;

void BlockedHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "getBlockState", base::BindRepeating(&BlockedHandler::HandleGetState,
                                           base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "approveWithPin", base::BindRepeating(&BlockedHandler::HandleApprove,
                                            base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "addTime", base::BindRepeating(&BlockedHandler::HandleAddTime,
                                     base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "sendRequest", base::BindRepeating(&BlockedHandler::HandleSendRequest,
                                         base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "checkAgain", base::BindRepeating(&BlockedHandler::HandleCheckAgain,
                                        base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "openSite", base::BindRepeating(&BlockedHandler::HandleOpenSite,
                                      base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "goBack", base::BindRepeating(&BlockedHandler::HandleGoBack,
                                    base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "newTab", base::BindRepeating(&BlockedHandler::HandleNewTab,
                                    base::Unretained(this)));
}

std::string BlockedHandler::CurrentReason() const {
  if (host_.empty()) {
    return "unknown";
  }
  // Khoj's adult list first: approvals never lift it.
  if (IsOnBlocklist(host_)) {
    return "adult";
  }
  // The family filter answers in DNS; it cannot be checked again here, and
  // approvals do not change it.
  if (asked_reason_ == BlockReasonName(BlockReason::kFamilyFilter)) {
    return "filter";
  }
  if (GetSiteRules()->IsBlockedByGuardian(host_)) {
    return "guardian";
  }
  // A class session or school time (khoj_classroom.h). Nobody can lift it
  // here; once it ends, the student can open the site again.
  if (asked_reason_ == BlockReasonName(BlockReason::kClass)) {
    ClassroomClient* classroom = GetClassroom();
    std::optional<ClassRestriction> restriction =
        classroom ? classroom->Current() : std::nullopt;
    return restriction &&
                   !ClassAllowsSite(*restriction, GURL("https://" + host_ + "/"))
               ? "class"
               : "classOver";
  }
  // Today's time for other sites. Once time is added, or a new day starts,
  // the student can open the site again.
  if (asked_reason_ == BlockReasonName(BlockReason::kTimeLimit)) {
    TimeLimit* limit = GetTimeLimit();
    return limit && limit->IsTimeUp() ? "timelimit" : "timeAvailable";
  }
  return asked_reason_ == BlockReasonName(BlockReason::kGuardian) ? "allowed"
                                                                  : "unknown";
}

void BlockedHandler::Reply(const std::string& callback_id,
                           base::DictValue reply) {
  AllowJavascript();
  ResolveJavascriptCallback(base::Value(callback_id), reply);
}

void BlockedHandler::HandleGetState(const base::ListValue& args) {
  ReplyState(args[0].GetString());
}

void BlockedHandler::ReplyState(const std::string& callback_id) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kFileTaskTraits,
      base::BindOnce([] { return LoadGuardianState(GuardianDir()).has_pin; }),
      base::BindOnce(&BlockedHandler::OnPinState, weak_factory_.GetWeakPtr(),
                     callback_id));
}

void BlockedHandler::OnPinState(const std::string& callback_id, bool has_pin) {
  // On a shared device, the asking student's own dashboard link if they
  // have one (khoj_students.h).
  DashboardClient* client = GetRequestDashboardClient();
  if (!client) {
    OnDashboardState(callback_id, has_pin, DashboardState());
    return;
  }
  client->GetState(base::BindOnce(&BlockedHandler::OnDashboardState,
                                  weak_factory_.GetWeakPtr(), callback_id,
                                  has_pin));
}

void BlockedHandler::OnDashboardState(const std::string& callback_id,
                                      bool has_pin,
                                      DashboardState dashboard) {
  const std::string reason = CurrentReason();
  base::DictValue reply;
  reply.Set("host", host_);
  reply.Set("reason", reason);
  reply.Set("canAsk", reason == "guardian");
  reply.Set("hasPin", has_pin);
  reply.Set("canGoBack",
            web_ui()->GetWebContents()->GetController().CanGoBack());
  reply.Set("retryAfterSeconds", PinRetryAfterSeconds());
  base::DictValue dash;
  dash.Set("linked", dashboard.linked);
  dash.Set("acceptsRequests", dashboard.linked && dashboard.site_requests);
  dash.Set("serverName", dashboard.server_name);
  reply.Set("dashboard", std::move(dash));
  // The daily time limit, for "timelimit" blocks: how long the limit is,
  // whether the guardian can add time here (not for a school's limit).
  TimeLimit* limit = GetTimeLimit();
  reply.Set("timeLimit", limit ? limit->GetStatus() : base::DictValue());
  // The class or school time, for "class" blocks: the lesson, until when.
  ClassroomClient* classroom = GetClassroom();
  reply.Set("classroom",
            classroom ? classroom->GetStatus() : base::DictValue());
  if (std::optional<SiteRequest> request =
          host_.empty() ? std::nullopt : GetSiteRules()->RequestFor(host_)) {
    base::DictValue entry;
    entry.Set("status", StatusName(request->status));
    entry.Set("scope", !request->scope ? ""
                       : *request->scope == ApprovalScope::kToday ? "today"
                                                                  : "always");
    entry.Set("note", request->note);
    entry.Set("time", FormatWhen(request->created));
    entry.Set("toDashboard", request->to_dashboard);
    entry.Set("sent", !request->server_id.empty());
    reply.Set("request", std::move(entry));
  }
  Reply(callback_id, std::move(reply));
}

void BlockedHandler::HandleApprove(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  const std::string pin = args.size() > 1 && args[1].is_string()
                              ? args[1].GetString()
                              : std::string();
  const std::string scope = args.size() > 2 && args[2].is_string()
                                ? args[2].GetString()
                                : std::string();
  base::DictValue reply;
  if (CurrentReason() != "guardian" || (scope != "today" && scope != "always")) {
    reply.Set("ok", false);
    reply.Set("error", "not_blocked");
    Reply(callback_id, std::move(reply));
    return;
  }
  if (PinRetryAfterSeconds() > 0) {
    OnVerified(callback_id, scope, false);
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kFileTaskTraits,
      base::BindOnce(
          [](std::string pin) { return VerifyGuardianPin(GuardianDir(), pin); },
          pin),
      base::BindOnce(
          [](base::WeakPtr<BlockedHandler> handler, std::string callback_id,
             std::string scope, bool ok) {
            // Counted even if the page closed meanwhile.
            RecordPinAttempt(ok);
            if (handler) {
              handler->OnVerified(callback_id, scope, ok);
            }
          },
          weak_factory_.GetWeakPtr(), callback_id, scope));
}

void BlockedHandler::OnVerified(const std::string& callback_id,
                                std::string scope,
                                bool ok) {
  base::DictValue reply;
  if (ok && !GetSiteRules()->Approve(host_, scope == "today"
                                                ? ApprovalScope::kToday
                                                : ApprovalScope::kAlways)) {
    reply.Set("ok", false);
    reply.Set("error", "full");
    Reply(callback_id, std::move(reply));
    return;
  }
  reply.Set("ok", ok);
  if (!ok) {
    reply.Set("error", "wrong_pin");
  }
  reply.Set("retryAfterSeconds", PinRetryAfterSeconds());
  Reply(callback_id, std::move(reply));
}

void BlockedHandler::HandleAddTime(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  const std::string pin = args.size() > 1 && args[1].is_string()
                              ? args[1].GetString()
                              : std::string();
  const int minutes =
      args.size() > 2 && args[2].is_int() ? args[2].GetInt() : 0;
  TimeLimit* limit = GetTimeLimit();
  if (CurrentReason() != "timelimit" || !limit || !limit->CanAddTime() ||
      (minutes != 15 && minutes != 30 && minutes != 60)) {
    base::DictValue reply;
    reply.Set("ok", false);
    reply.Set("error", "not_allowed");
    Reply(callback_id, std::move(reply));
    return;
  }
  // The same limit on wrong PINs as on khoj://guardian and for approvals.
  if (PinRetryAfterSeconds() > 0) {
    OnTimeVerified(callback_id, minutes, false);
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kFileTaskTraits,
      base::BindOnce(
          [](std::string pin) { return VerifyGuardianPin(GuardianDir(), pin); },
          pin),
      base::BindOnce(
          [](base::WeakPtr<BlockedHandler> handler, std::string callback_id,
             int minutes, bool ok) {
            RecordPinAttempt(ok);
            if (handler) {
              handler->OnTimeVerified(callback_id, minutes, ok);
            }
          },
          weak_factory_.GetWeakPtr(), callback_id, minutes));
}

void BlockedHandler::OnTimeVerified(const std::string& callback_id,
                                    int minutes,
                                    bool ok) {
  base::DictValue reply;
  TimeLimit* limit = GetTimeLimit();
  if (ok && (!limit || !limit->AddTime(minutes))) {
    reply.Set("ok", false);
    reply.Set("error", "not_allowed");
    Reply(callback_id, std::move(reply));
    return;
  }
  reply.Set("ok", ok);
  if (!ok) {
    reply.Set("error", "wrong_pin");
  }
  reply.Set("retryAfterSeconds", PinRetryAfterSeconds());
  Reply(callback_id, std::move(reply));
}

void BlockedHandler::HandleSendRequest(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  const std::string note = args.size() > 1 && args[1].is_string()
                               ? args[1].GetString()
                               : std::string();
  DashboardClient* client = GetRequestDashboardClient();
  if (CurrentReason() != "guardian" || !client) {
    base::DictValue reply;
    reply.Set("ok", false);
    reply.Set("error", client ? "not_blocked" : "not_linked");
    Reply(callback_id, std::move(reply));
    return;
  }
  // Only the host name and the note are sent; never the full address.
  client->SendSiteRequest(
      host_, note,
      base::BindOnce(
          [](base::WeakPtr<BlockedHandler> handler, std::string callback_id,
             const std::string& error) {
            if (!handler) {
              return;
            }
            base::DictValue reply;
            reply.Set("ok", error.empty());
            if (!error.empty()) {
              reply.Set("error", error);
            }
            handler->Reply(callback_id, std::move(reply));
          },
          weak_factory_.GetWeakPtr(), callback_id));
}

void BlockedHandler::HandleCheckAgain(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  // The link the request for this site went to.
  std::optional<SiteRequest> request =
      host_.empty() ? std::nullopt : GetSiteRules()->RequestFor(host_);
  DashboardClient* client =
      request && !request->dashboard_link.empty()
          ? GetStudentDashboardClient(request->dashboard_link)
          : GetDashboardClient();
  if (!client) {
    ReplyState(callback_id);
    return;
  }
  client->CheckSiteRequests(base::BindOnce(&BlockedHandler::ReplyState,
                                           weak_factory_.GetWeakPtr(),
                                           callback_id));
}

void BlockedHandler::Navigate(const GURL& url) {
  content::NavigationController::LoadURLParams params(url);
  params.transition_type = ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
  web_ui()->GetWebContents()->GetController().LoadURLWithParams(params);
}

void BlockedHandler::HandleOpenSite(const base::ListValue& args) {
  base::DictValue reply;
  reply.Set("ok", !host_.empty());
  const std::string callback_id = args[0].GetString();
  if (host_.empty()) {
    Reply(callback_id, std::move(reply));
    return;
  }
  // The address the student was opening, if this tab remembers it and it
  // is on this site; otherwise the site's home page.
  GURL url = GURL("https://" + host_ + "/");
  if (BlockedSiteInfo* info =
          BlockedSiteInfo::FromWebContents(web_ui()->GetWebContents())) {
    if (info->url().is_valid() && info->url().SchemeIsHTTPOrHTTPS() &&
        NormalizeSiteHost(info->url().host()) == host_) {
      url = info->url();
    }
  }
  Reply(callback_id, std::move(reply));
  Navigate(url);
}

void BlockedHandler::HandleGoBack(const base::ListValue& args) {
  content::NavigationController& controller =
      web_ui()->GetWebContents()->GetController();
  base::DictValue reply;
  reply.Set("ok", controller.CanGoBack());
  Reply(args[0].GetString(), std::move(reply));
  if (controller.CanGoBack()) {
    controller.GoBack();
  }
}

void BlockedHandler::HandleNewTab(const base::ListValue& args) {
  base::DictValue reply;
  reply.Set("ok", true);
  Reply(args[0].GetString(), std::move(reply));
  // The new tab page of this platform: Khoj's on computers, Android's own
  // native page on Android (shown when the tab commits its address).
#if BUILDFLAG(IS_ANDROID)
  Navigate(GURL(chrome::kChromeUINativeNewTabURL));
#else
  Navigate(GURL(chrome::kChromeUINewTabURL));
#endif
}

}  // namespace khoj
