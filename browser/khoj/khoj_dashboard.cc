// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_dashboard.h"

#include <algorithm>
#include <utility>

#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/json/values_util.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_site_rules.h"
#include "chrome/browser/khoj/khoj_students.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "net/base/url_util.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"

namespace khoj {

namespace {

constexpr base::FilePath::CharType kFileName[] =
    FILE_PATH_LITERAL("dashboard.json");
constexpr int kFormatVersion = 1;
constexpr size_t kMaxBodyBytes = 64 * 1024;
constexpr int kMaxReportDays = 31;
constexpr base::TimeDelta kFirstReportDelay = base::Minutes(2);
constexpr base::TimeDelta kRetryDelay = base::Minutes(30);
constexpr base::TimeDelta kRequestTimeout = base::Seconds(30);
constexpr char kCodeAlphabet[] = "ABCDEFGHJKMNPQRSTVWXYZ23456789";
constexpr char kFeatureSiteRequests[] = "site_requests";
constexpr char kFeatureClassroom[] = "classroom";
// How often the browser asks for decisions while a request waits.
constexpr base::TimeDelta kRequestCheckDelay = base::Minutes(3);
// At most this many request ids per status check (the protocol's limit).
constexpr size_t kMaxStatusIds = 50;

constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("khoj_dashboard", R"(
      semantics {
        sender: "Khoj dashboard link"
        description:
          "Sends daily totals (minutes of learning per subject and the "
          "number of blocked pages) to a dashboard run by the student's "
          "school or family, after a guardian linked the browser with a "
          "pairing code. Never sends addresses, titles, searches or history. "
          "When the student asks for a blocked site from the block page, "
          "sends that site's host name and the student's note, then asks "
          "for the guardian's decision. If the dashboard has class "
          "sessions, asks for the class's current session and school time "
          "(sending only the device token)."
        trigger:
          "Linking in khoj://guardian, every few hours while linked, "
          "when the student taps Send on khoj://blocked, and for class "
          "sessions every minute in school time or every 10 minutes "
          "otherwise."
        data:
          "A device token; per day: minutes per subject and the number of "
          "blocked pages; for a website request: the host name of the "
          "blocked site and an optional note of at most 140 characters."
        destination: OTHER
        destination_other: "The dashboard server the guardian entered."
      }
      policy {
        cookies_allowed: NO
        setting:
          "A guardian can unlink the dashboard in khoj://guardian."
        policy_exception_justification: "Not controlled by policy yet."
      })");

#if BUILDFLAG(IS_WIN)
constexpr char kPlatform[] = "windows";
#elif BUILDFLAG(IS_MAC)
constexpr char kPlatform[] = "macos";
#elif BUILDFLAG(IS_ANDROID)
constexpr char kPlatform[] = "android";
#else
constexpr char kPlatform[] = "linux";
#endif

DashboardState ReadState(base::FilePath file) {
  DashboardState state;
  std::string json;
  if (file.empty() ||
      !base::ReadFileToStringWithMaxSize(file, &json, kMaxBodyBytes)) {
    return state;
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict || dict->FindInt("version") != kFormatVersion) {
    return state;
  }
  auto get = [&](std::string_view key) {
    const std::string* value = dict->FindString(key);
    return value ? *value : std::string();
  };
  state.revoked = dict->FindBool("revoked").value_or(false);
  state.server_url = get("server_url");
  state.server_name = get("server_name");
  state.device_id = get("device_id");
  state.device_token = get("device_token");
  state.device_name = get("device_name");
  state.last_reported_date = get("last_reported_date");
  state.report_interval_hours =
      std::clamp(dict->FindInt("report_interval_hours").value_or(6), 1, 24);
  state.site_requests = dict->FindBool("site_requests").value_or(false);
  state.classroom = dict->FindBool("classroom").value_or(false);
  if (const base::Value* time = dict->Find("last_report")) {
    state.last_report = base::ValueToTime(*time).value_or(base::Time());
  }
  state.linked = !state.device_token.empty() &&
                 ParseDashboardUrl(state.server_url).is_valid();
  return state;
}

bool WriteState(base::FilePath file, DashboardState state) {
  if (file.empty()) {
    return false;
  }
  if (!state.linked && !state.revoked) {
    return base::DeleteFile(file);
  }
  base::DictValue dict;
  dict.Set("version", kFormatVersion);
  dict.Set("revoked", state.revoked);
  dict.Set("server_url", state.server_url);
  dict.Set("server_name", state.server_name);
  dict.Set("device_id", state.device_id);
  dict.Set("device_token", state.device_token);
  dict.Set("device_name", state.device_name);
  dict.Set("report_interval_hours", state.report_interval_hours);
  dict.Set("last_reported_date", state.last_reported_date);
  dict.Set("site_requests", state.site_requests);
  dict.Set("classroom", state.classroom);
  if (!state.last_report.is_null()) {
    dict.Set("last_report", base::TimeToValue(state.last_report));
  }
  std::optional<std::string> json = base::WriteJson(dict);
  return json && base::CreateDirectory(file.DirName()) &&
         base::ImportantFileWriter::WriteFileAtomically(file, *json);
}

// "abcd efgh" or "ABCD-EFGH" -> "ABCD-EFGH"; empty if not a valid code.
std::string NormalizeCode(const std::string& input) {
  std::string code;
  for (char c : input) {
    if (c == '-' || c == ' ') {
      continue;
    }
    c = base::ToUpperASCII(c);
    if (!std::string_view(kCodeAlphabet).contains(c)) {
      return std::string();
    }
    code.push_back(c);
  }
  if (code.size() != 8) {
    return std::string();
  }
  return code.substr(0, 4) + "-" + code.substr(4);
}

bool IsBase64UrlToken(const std::string& token) {
  return token.size() >= 32 && token.size() <= 128 &&
         std::ranges::all_of(token, [](char c) {
           return base::IsAsciiAlpha(c) || base::IsAsciiDigit(c) || c == '-' ||
                  c == '_';
         });
}

}  // namespace

base::FilePath DashboardStateFile(std::string_view student_id) {
  const base::FilePath dir = GuardianDir();
  if (dir.empty()) {
    return base::FilePath();
  }
  if (student_id.empty()) {
    return dir.Append(kFileName);
  }
  return dir.AppendASCII(std::string("dashboard-") + std::string(student_id) +
                         ".json");
}

void DeleteDashboardState(const std::string& student_id) {
  if (student_id.empty()) {
    return;
  }
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
      base::BindOnce(base::IgnoreResult(&base::DeleteFile),
                     DashboardStateFile(student_id)));
}

DashboardState::DashboardState() = default;
DashboardState::DashboardState(const DashboardState&) = default;
DashboardState& DashboardState::operator=(const DashboardState&) = default;
DashboardState::~DashboardState() = default;

GURL ParseDashboardUrl(const std::string& input) {
  GURL url(base::TrimWhitespaceASCII(input, base::TRIM_ALL));
  if (!url.is_valid() || url.has_query() || url.has_ref() ||
      url.has_username() || url.has_password()) {
    return GURL();
  }
  const bool loopback = net::IsLocalhost(url);
  if (!url.SchemeIs("https") && !(url.SchemeIs("http") && loopback)) {
    return GURL();
  }
  std::string spec = url.spec();
  if (!spec.ends_with('/')) {
    spec += '/';
  }
  return GURL(spec);
}

DashboardClient::DashboardClient(LearningTracker* tracker,
                                 const std::string& student_id)
    : tracker_(tracker),
      student_id_(student_id),
      file_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {}

DashboardClient::~DashboardClient() = default;

void DashboardClient::Start() {
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ReadState, DashboardStateFile(student_id_)),
      base::BindOnce(&DashboardClient::OnLoaded, weak_factory_.GetWeakPtr()));
}

void DashboardClient::OnLoaded(DashboardState state) {
  state_ = std::move(state);
  for (base::OnceClosure& closure : waiting_for_load_) {
    std::move(closure).Run();
  }
  waiting_for_load_.clear();
  if (state_->linked) {
    ScheduleReport(kFirstReportDelay);
    ScheduleRequestCheck();
  }
}

void DashboardClient::GetState(
    base::OnceCallback<void(DashboardState)> callback) {
  if (!state_) {
    waiting_for_load_.push_back(base::BindOnce(
        &DashboardClient::GetState, weak_factory_.GetWeakPtr(),
        std::move(callback)));
    return;
  }
  std::move(callback).Run(*state_);
}

void DashboardClient::Save() {
  file_runner_->PostTask(FROM_HERE,
                         base::BindOnce(base::IgnoreResult(&WriteState),
                                        DashboardStateFile(student_id_),
                                        *state_));
}

void DashboardClient::Link(const std::string& server_url,
                           const std::string& pairing_code,
                           const std::string& device_name,
                           LinkCallback callback) {
  const GURL server = ParseDashboardUrl(server_url);
  if (!server.is_valid()) {
    std::move(callback).Run("bad_url");
    return;
  }
  const std::string code = NormalizeCode(pairing_code);
  if (code.empty()) {
    std::move(callback).Run("code_invalid");
    return;
  }
  std::string name(base::TrimWhitespaceASCII(device_name, base::TRIM_ALL));
  const size_t name_length = base::UTF8ToUTF16(name).size();
  if (name_length == 0 || name_length > 64) {
    std::move(callback).Run("server");
    return;
  }
  base::DictValue body;
  body.Set("pairing_code", code);
  body.Set("device_name", name);
  body.Set("platform", kPlatform);
  body.Set("khoj_version", kKhojVersion);
  Post(server.Resolve("api/v1/enroll"), *base::WriteJson(body),
       std::string(),
       base::BindOnce(&DashboardClient::OnEnrolled, weak_factory_.GetWeakPtr(),
                      server, name, std::move(callback)));
}

void DashboardClient::OnEnrolled(GURL server,
                                 std::string device_name,
                                 LinkCallback callback,
                                 int status,
                                 std::optional<std::string> body) {
  if (status == 0) {
    std::move(callback).Run("network");
    return;
  }
  if (status == 404 || status == 410) {
    std::move(callback).Run("code_invalid");
    return;
  }
  if (status == 429) {
    std::move(callback).Run("rate_limited");
    return;
  }
  std::optional<base::DictValue> reply =
      body ? base::JSONReader::ReadDict(*body, base::JSON_PARSE_RFC)
           : std::nullopt;
  const std::string* token = reply ? reply->FindString("device_token") : nullptr;
  const std::string* device_id = reply ? reply->FindString("device_id") : nullptr;
  if (status != 201 || !token || !IsBase64UrlToken(*token) || !device_id) {
    std::move(callback).Run("server");
    return;
  }
  DashboardState state;
  state.linked = true;
  state.server_url = server.spec();
  const std::string* server_name = reply->FindString("server_name");
  state.server_name = server_name && !server_name->empty()
                          ? server_name->substr(0, 100)
                          : server.host();
  state.device_id = device_id->substr(0, 64);
  state.device_token = *token;
  state.device_name = std::move(device_name);
  state.report_interval_hours =
      std::clamp(reply->FindInt("report_interval_hours").value_or(6), 1, 24);
  state_ = std::move(state);
  ReadFeatures(*reply);
  Save();
  std::move(callback).Run(std::string());
  ScheduleReport(base::Seconds(5));
}

void DashboardClient::Unlink(base::OnceCallback<void(bool)> callback) {
  if (!state_) {
    std::move(callback).Run(false);
    return;
  }
  if (state_->linked) {
    // Best effort: the server deletes this device's data. The link is
    // forgotten here whatever the answer.
    Post(GURL(state_->server_url).Resolve("api/v1/unenroll"), "{}",
         state_->device_token, base::DoNothing());
  }
  report_timer_.Stop();
  requests_timer_.Stop();
  state_ = DashboardState();
  Save();
  // Requests sent to that dashboard can no longer be answered.
  GetSiteRules()->ExpireDashboardRequests(student_id_);
  std::move(callback).Run(true);
}

void DashboardClient::ScheduleReport(base::TimeDelta delay) {
  report_timer_.Start(FROM_HERE, delay,
                      base::BindOnce(&DashboardClient::ReportNow,
                                     weak_factory_.GetWeakPtr()));
}

void DashboardClient::ReportNow() {
  if (!state_ || !state_->linked || reporting_) {
    return;
  }
  // Today and every day since the last report (that day again, as it may
  // have grown since), at most kMaxReportDays.
  std::vector<std::string> dates;
  const base::Time now = base::Time::Now();
  for (int i = 0; i < kMaxReportDays; ++i) {
    const std::string date = LocalDateString(now - base::Days(i));
    dates.insert(dates.begin(), date);
    if (state_->last_reported_date.empty() ||
        date <= state_->last_reported_date) {
      break;
    }
  }
  reporting_ = true;
  // The device's link reports every student together; a student's own
  // link only theirs (khoj_students.h).
  tracker_->GetDayTotals(
      GetStudents()->ReportLearningFiles(student_id_), std::move(dates),
      base::BindOnce(&DashboardClient::SendReport, weak_factory_.GetWeakPtr()));
}

void DashboardClient::SendReport(std::vector<DayTotals> days) {
  if (!state_ || !state_->linked || days.empty()) {
    reporting_ = false;
    return;
  }
  base::ListValue day_list;
  for (const DayTotals& day : days) {
    base::DictValue minutes;
    for (const auto& [subject, value] : day.minutes) {
      minutes.Set(subject, value);
    }
    base::DictValue entry;
    entry.Set("date", day.date);
    entry.Set("learning_minutes", std::move(minutes));
    entry.Set("blocked_count", std::min(day.blocked, 100000));
    day_list.Append(std::move(entry));
  }
  base::DictValue body;
  body.Set("schema", 1);
  body.Set("days", std::move(day_list));
  Post(GURL(state_->server_url).Resolve("api/v1/report"),
       *base::WriteJson(body), state_->device_token,
       base::BindOnce(&DashboardClient::OnReported, weak_factory_.GetWeakPtr(),
                      days.back().date));
}

void DashboardClient::OnReported(std::string last_date,
                                 int status,
                                 std::optional<std::string> body) {
  reporting_ = false;
  if (!state_ || !state_->linked) {
    return;
  }
  if (status == 401) {
    // The dashboard removed this device.
    state_ = DashboardState();
    state_->revoked = true;
    Save();
    GetSiteRules()->ExpireDashboardRequests(student_id_);
    return;
  }
  if (status != 200) {
    ScheduleReport(status == 429 ? base::Hours(state_->report_interval_hours)
                                 : kRetryDelay);
    return;
  }
  state_->last_report = base::Time::Now();
  state_->last_reported_date = last_date;
  // The server repeats its report interval so a changed setting reaches
  // devices that are already linked.
  if (body) {
    std::optional<base::DictValue> reply =
        base::JSONReader::ReadDict(*body, base::JSON_PARSE_RFC);
    if (std::optional<int> hours =
            reply ? reply->FindInt("report_interval_hours") : std::nullopt) {
      state_->report_interval_hours = std::clamp(*hours, 1, 24);
    }
    if (reply) {
      // An upgraded server starts offering website requests here.
      ReadFeatures(*reply);
    }
  }
  Save();
  ScheduleReport(base::Hours(state_->report_interval_hours));
  CheckSiteRequests(base::DoNothing());
}

void DashboardClient::ReadFeatures(const base::DictValue& reply) {
  const base::ListValue* features = reply.FindList("features");
  state_->site_requests = false;
  state_->classroom = false;
  if (!features) {
    return;
  }
  for (const base::Value& feature : *features) {
    if (feature.is_string() && feature.GetString() == kFeatureSiteRequests) {
      state_->site_requests = true;
    }
    if (feature.is_string() && feature.GetString() == kFeatureClassroom) {
      state_->classroom = true;
    }
  }
}

void DashboardClient::SendSiteRequest(const std::string& host,
                                      const std::string& note,
                                      SiteRequestCallback callback) {
  if (!state_ || !state_->linked) {
    std::move(callback).Run("not_linked");
    return;
  }
  if (!state_->site_requests) {
    std::move(callback).Run("unsupported");
    return;
  }
  // Recorded first, so a request that cannot be sent now is sent at the
  // next check-in.
  // The student who asked is noted on the device only; the dashboard sees
  // the same request as before (no student name is sent).
  const Student* student = GetStudents()->active_student();
  GetSiteRules()->AddRequest(host, note, /*to_dashboard=*/true,
                             student ? student->id : std::string(),
                             student_id_);
  PostSiteRequest(host, std::move(callback));
}

void DashboardClient::PostSiteRequest(const std::string& host,
                                      SiteRequestCallback callback) {
  std::optional<SiteRequest> request = GetSiteRules()->RequestFor(host);
  base::DictValue body;
  body.Set("host", host);
  body.Set("note", request ? request->note : std::string());
  Post(GURL(state_->server_url).Resolve("api/v1/site-requests"),
       *base::WriteJson(body), state_->device_token,
       base::BindOnce(&DashboardClient::OnSiteRequestSent,
                      weak_factory_.GetWeakPtr(), host, std::move(callback)));
}

void DashboardClient::OnSiteRequestSent(std::string host,
                                        SiteRequestCallback callback,
                                        int status,
                                        std::optional<std::string> body) {
  std::optional<base::DictValue> reply =
      body ? base::JSONReader::ReadDict(*body, base::JSON_PARSE_RFC)
           : std::nullopt;
  const std::string* id = reply ? reply->FindString("request_id") : nullptr;
  if (status == 201 && id && id->size() == 36) {
    GetSiteRules()->SetServerId(host, *id);
    ScheduleRequestCheck();
    std::move(callback).Run(std::string());
    return;
  }
  if (status == 401 && state_ && state_->linked) {
    state_ = DashboardState();
    state_->revoked = true;
    Save();
    GetSiteRules()->ExpireDashboardRequests(student_id_);
    std::move(callback).Run("not_linked");
    return;
  }
  if (status == 404 && state_) {
    // An older server without website requests.
    state_->site_requests = false;
    Save();
    GetSiteRules()->ExpireDashboardRequests(student_id_);
    std::move(callback).Run("unsupported");
    return;
  }
  // Kept as pending; sent again at the next check.
  ScheduleRequestCheck();
  std::move(callback).Run(status == 0     ? "network"
                          : status == 429 ? "rate_limited"
                                          : "server");
}

void DashboardClient::CheckSiteRequests(base::OnceClosure done) {
  check_waiters_.push_back(std::move(done));
  if (checking_) {
    return;
  }
  if (!state_ || !state_->linked || !state_->site_requests) {
    FinishCheck();
    return;
  }
  std::vector<SiteRequest> pending =
      GetSiteRules()->PendingDashboardRequests(student_id_);
  base::ListValue ids;
  for (const SiteRequest& request : pending) {
    if (request.server_id.empty()) {
      // Not accepted by the dashboard yet: send it again.
      PostSiteRequest(request.host, base::DoNothing());
    } else if (ids.size() < kMaxStatusIds) {
      ids.Append(request.server_id);
    }
  }
  if (ids.empty()) {
    FinishCheck();
    return;
  }
  checking_ = true;
  base::DictValue body;
  body.Set("request_ids", std::move(ids));
  Post(GURL(state_->server_url).Resolve("api/v1/site-requests/status"),
       *base::WriteJson(body), state_->device_token,
       base::BindOnce(&DashboardClient::OnStatuses,
                      weak_factory_.GetWeakPtr()));
}

void DashboardClient::OnStatuses(int status, std::optional<std::string> body) {
  checking_ = false;
  std::optional<base::DictValue> reply =
      status == 200 && body
          ? base::JSONReader::ReadDict(*body, base::JSON_PARSE_RFC)
          : std::nullopt;
  const base::ListValue* requests =
      reply ? reply->FindList("requests") : nullptr;
  if (requests) {
    for (const base::Value& value : *requests) {
      const base::DictValue* entry = value.GetIfDict();
      const std::string* id = entry ? entry->FindString("request_id") : nullptr;
      const std::string* decision = entry ? entry->FindString("status") : nullptr;
      if (!id || !decision) {
        continue;
      }
      const std::string* scope = entry->FindString("scope");
      GetSiteRules()->ApplyDashboardDecision(*id, *decision,
                                             scope ? *scope : std::string());
    }
  }
  FinishCheck();
}

void DashboardClient::FinishCheck() {
  std::vector<base::OnceClosure> waiters;
  waiters.swap(check_waiters_);
  for (base::OnceClosure& waiter : waiters) {
    std::move(waiter).Run();
  }
  ScheduleRequestCheck();
}

void DashboardClient::ScheduleRequestCheck() {
  if (!state_ || !state_->linked || !state_->site_requests ||
      GetSiteRules()->PendingDashboardRequests(student_id_).empty()) {
    requests_timer_.Stop();
    return;
  }
  if (requests_timer_.IsRunning()) {
    return;
  }
  requests_timer_.Start(
      FROM_HERE, kRequestCheckDelay,
      base::BindOnce(&DashboardClient::CheckSiteRequests,
                     weak_factory_.GetWeakPtr(), base::DoNothing()));
}

void DashboardClient::PostToLink(std::string_view path,
                                 const std::string& body,
                                 ResponseCallback callback) {
  if (!state_ || !state_->linked) {
    std::move(callback).Run(0, std::nullopt);
    return;
  }
  Post(GURL(state_->server_url).Resolve(path), body, state_->device_token,
       std::move(callback));
}

void DashboardClient::Post(const GURL& url,
                           const std::string& body,
                           const std::string& token,
                           ResponseCallback callback) {
  auto request = std::make_unique<network::ResourceRequest>();
  request->url = url;
  request->method = net::HttpRequestHeaders::kPostMethod;
  request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  request->headers.SetHeader(net::HttpRequestHeaders::kAccept,
                             "application/json");
  if (!token.empty()) {
    request->headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                               "Bearer " + token);
  }
  std::unique_ptr<network::SimpleURLLoader> loader =
      network::SimpleURLLoader::Create(std::move(request), kTrafficAnnotation);
  loader->AttachStringForUpload(body, "application/json");
  loader->SetAllowHttpErrorResults(true);
  loader->SetTimeoutDuration(kRequestTimeout);
  network::SimpleURLLoader* raw = loader.get();
  loaders_.push_back(std::move(loader));
  raw->DownloadToString(
      g_browser_process->shared_url_loader_factory().get(),
      base::BindOnce(&DashboardClient::OnResponse, weak_factory_.GetWeakPtr(),
                     raw, std::move(callback)),
      kMaxBodyBytes);
}

void DashboardClient::OnResponse(network::SimpleURLLoader* loader,
                                 ResponseCallback callback,
                                 std::optional<std::string> body) {
  int status = 0;
  if (loader->ResponseInfo() && loader->ResponseInfo()->headers) {
    status = loader->ResponseInfo()->headers->response_code();
  }
  std::erase_if(loaders_, [loader](const auto& owned) {
    return owned.get() == loader;
  });
  std::move(callback).Run(status, std::move(body));
}

}  // namespace khoj
