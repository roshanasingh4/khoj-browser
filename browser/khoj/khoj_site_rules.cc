// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_site_rules.h"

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
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "url/gurl.h"

namespace khoj {

namespace {

constexpr base::FilePath::CharType kFileName[] =
    FILE_PATH_LITERAL("sites.json");
constexpr int kFormatVersion = 1;
constexpr size_t kMaxFileBytes = 512 * 1024;

constexpr char kAdult[] = "adult";
constexpr char kFilter[] = "filter";
constexpr char kGuardianName[] = "guardian";
constexpr char kTimeLimitName[] = "timelimit";
constexpr char kClassName[] = "class";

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

std::optional<SiteRequest::Status> StatusFromName(std::string_view name) {
  if (name == "pending") {
    return SiteRequest::Status::kPending;
  }
  if (name == "approved") {
    return SiteRequest::Status::kApproved;
  }
  if (name == "denied") {
    return SiteRequest::Status::kDenied;
  }
  if (name == "expired") {
    return SiteRequest::Status::kExpired;
  }
  return std::nullopt;
}

std::optional<ApprovalScope> ScopeFromName(std::string_view name) {
  if (name == "today") {
    return ApprovalScope::kToday;
  }
  if (name == "always") {
    return ApprovalScope::kAlways;
  }
  return std::nullopt;
}

const char* ScopeName(ApprovalScope scope) {
  return scope == ApprovalScope::kToday ? "today" : "always";
}

base::ListValue HostList(const std::vector<std::string>& hosts) {
  base::ListValue list;
  for (const std::string& host : hosts) {
    list.Append(host);
  }
  return list;
}

// Reads a list of hosts: normalized, sorted, unique, at most kMaxSiteRules.
std::vector<std::string> ReadHosts(const base::DictValue& dict,
                                   std::string_view key) {
  std::vector<std::string> hosts;
  if (const base::ListValue* list = dict.FindList(key)) {
    for (const base::Value& value : *list) {
      if (!value.is_string()) {
        continue;
      }
      std::string host = NormalizeSiteHost(value.GetString());
      if (!host.empty() && hosts.size() < kMaxSiteRules) {
        hosts.push_back(std::move(host));
      }
    }
  }
  std::ranges::sort(hosts);
  auto duplicates = std::ranges::unique(hosts);
  hosts.erase(duplicates.begin(), duplicates.end());
  return hosts;
}

bool InsertSorted(std::vector<std::string>& hosts, const std::string& host) {
  auto it = std::ranges::lower_bound(hosts, host);
  if (it != hosts.end() && *it == host) {
    return true;
  }
  if (hosts.size() >= kMaxSiteRules) {
    return false;
  }
  hosts.insert(it, host);
  return true;
}

void EraseHost(std::vector<std::string>& hosts, std::string_view host) {
  std::erase(hosts, host);
}

// The length of the longest rule in `rules` that matches `host`, or 0.
size_t LongestMatch(const std::vector<std::string>& rules,
                    std::string_view host) {
  size_t longest = 0;
  for (const std::string& rule : rules) {
    if (rule.size() > longest && HostMatches(host, rule)) {
      longest = rule.size();
    }
  }
  return longest;
}

base::FilePath StateFile() {
  const base::FilePath dir = GuardianDir();
  return dir.empty() ? base::FilePath() : dir.Append(kFileName);
}

SiteLists ReadLists() {
  std::string json;
  const base::FilePath file = StateFile();
  if (file.empty() ||
      !base::ReadFileToStringWithMaxSize(file, &json, kMaxFileBytes)) {
    return SiteLists();
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict || dict->FindInt("version") != kFormatVersion) {
    return SiteLists();
  }
  return SiteListsFromDict(*dict);
}

bool WriteLists(SiteLists lists) {
  const base::FilePath file = StateFile();
  if (file.empty()) {
    return false;
  }
  if (lists.blocked.empty() && lists.allowed.empty() && lists.today.empty() &&
      lists.requests.empty()) {
    return base::DeleteFile(file);
  }
  base::DictValue dict = SiteListsToDict(lists);
  dict.Set("version", kFormatVersion);
  std::optional<std::string> json = base::WriteJson(dict);
  return json && base::CreateDirectory(file.DirName()) &&
         base::ImportantFileWriter::WriteFileAtomically(file, *json);
}

std::string Today() {
  return LocalDateString(base::Time::Now());
}

}  // namespace

std::string_view BlockReasonName(BlockReason reason) {
  switch (reason) {
    case BlockReason::kAdultList:
      return kAdult;
    case BlockReason::kFamilyFilter:
      return kFilter;
    case BlockReason::kGuardian:
      return kGuardianName;
    case BlockReason::kTimeLimit:
      return kTimeLimitName;
    case BlockReason::kClass:
      return kClassName;
  }
  return kAdult;
}

std::optional<BlockReason> BlockReasonFromName(std::string_view name) {
  if (name == kAdult) {
    return BlockReason::kAdultList;
  }
  if (name == kFilter) {
    return BlockReason::kFamilyFilter;
  }
  if (name == kGuardianName) {
    return BlockReason::kGuardian;
  }
  if (name == kTimeLimitName) {
    return BlockReason::kTimeLimit;
  }
  if (name == kClassName) {
    return BlockReason::kClass;
  }
  return std::nullopt;
}

std::string NormalizeSiteHost(std::string_view input) {
  std::string text(base::TrimWhitespaceASCII(input, base::TRIM_ALL));
  if (text.empty() || text.size() > 2048) {
    return std::string();
  }
  GURL url(text.find("://") == std::string::npos ? "https://" + text : text);
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() || url.HostIsIPAddress()) {
    return std::string();
  }
  std::string host(url.host());
  if (host.ends_with('.')) {
    host.pop_back();
  }
  if (host.size() < 3 || host.size() > 253 ||
      host.find('.') == std::string::npos || host.starts_with('.') ||
      host.find("..") != std::string::npos) {
    return std::string();
  }
  for (char c : host) {
    if (!base::IsAsciiLower(c) && !base::IsAsciiDigit(c) && c != '-' &&
        c != '.') {
      return std::string();
    }
  }
  return host;
}

bool HostMatches(std::string_view host, std::string_view rule) {
  if (rule.empty() || host.size() < rule.size()) {
    return false;
  }
  if (host.size() == rule.size()) {
    return host == rule;
  }
  return host.ends_with(rule) && host[host.size() - rule.size() - 1] == '.';
}

bool IsValidSitePattern(std::string_view pattern) {
  std::string_view host = pattern;
  if (host.starts_with("*.")) {
    host.remove_prefix(2);
  }
  return !host.empty() && NormalizeSiteHost(host) == host;
}

bool MatchesSitePatterns(std::string_view host,
                         const std::vector<std::string>& patterns) {
  if (host.ends_with('.')) {
    host.remove_suffix(1);
  }
  if (host.empty()) {
    return false;
  }
  for (const std::string& pattern : patterns) {
    std::string_view rule = pattern;
    if (rule.starts_with("*.")) {
      if (HostMatches(host, rule.substr(2))) {
        return true;
      }
    } else if (host == rule) {
      return true;
    }
  }
  return false;
}

SiteRequest::SiteRequest() = default;
SiteRequest::SiteRequest(const SiteRequest&) = default;
SiteRequest& SiteRequest::operator=(const SiteRequest&) = default;
SiteRequest::~SiteRequest() = default;

SiteLists::SiteLists() = default;
SiteLists::SiteLists(const SiteLists&) = default;
SiteLists& SiteLists::operator=(const SiteLists&) = default;
SiteLists::~SiteLists() = default;

base::DictValue SiteListsToDict(const SiteLists& lists) {
  base::DictValue dict;
  dict.Set("blocked", HostList(lists.blocked));
  dict.Set("allowed", HostList(lists.allowed));
  dict.Set("todayDate", lists.today_date);
  dict.Set("today", HostList(lists.today));
  base::ListValue requests;
  for (const SiteRequest& request : lists.requests) {
    base::DictValue entry;
    entry.Set("host", request.host);
    entry.Set("note", request.note);
    entry.Set("created", base::TimeToValue(request.created));
    entry.Set("status", StatusName(request.status));
    if (request.scope) {
      entry.Set("scope", ScopeName(*request.scope));
    }
    if (!request.decided.is_null()) {
      entry.Set("decided", base::TimeToValue(request.decided));
    }
    entry.Set("toDashboard", request.to_dashboard);
    entry.Set("serverId", request.server_id);
    if (!request.student_id.empty()) {
      entry.Set("student", request.student_id);
    }
    if (!request.dashboard_link.empty()) {
      entry.Set("dashboardLink", request.dashboard_link);
    }
    requests.Append(std::move(entry));
  }
  dict.Set("requests", std::move(requests));
  return dict;
}

SiteLists SiteListsFromDict(const base::DictValue& dict) {
  SiteLists lists;
  lists.blocked = ReadHosts(dict, "blocked");
  lists.allowed = ReadHosts(dict, "allowed");
  lists.today = ReadHosts(dict, "today");
  if (const std::string* date = dict.FindString("todayDate")) {
    lists.today_date = date->substr(0, 10);
  }
  const base::ListValue* requests = dict.FindList("requests");
  if (!requests) {
    return lists;
  }
  for (const base::Value& value : *requests) {
    const base::DictValue* entry = value.GetIfDict();
    if (!entry || lists.requests.size() >= kMaxSiteRequests) {
      continue;
    }
    SiteRequest request;
    const std::string* host = entry->FindString("host");
    const std::string* status = entry->FindString("status");
    const base::Value* created = entry->Find("created");
    request.host = host ? NormalizeSiteHost(*host) : std::string();
    std::optional<SiteRequest::Status> parsed =
        status ? StatusFromName(*status) : std::nullopt;
    std::optional<base::Time> time =
        created ? base::ValueToTime(*created) : std::nullopt;
    if (request.host.empty() || !parsed || !time ||
        std::ranges::any_of(lists.requests, [&](const SiteRequest& other) {
          return other.host == request.host;
        })) {
      continue;
    }
    request.status = *parsed;
    request.created = *time;
    if (const std::string* note = entry->FindString("note")) {
      request.note = *note;
    }
    if (const std::string* scope = entry->FindString("scope")) {
      request.scope = ScopeFromName(*scope);
    }
    if (const base::Value* decided = entry->Find("decided")) {
      request.decided = base::ValueToTime(*decided).value_or(base::Time());
    }
    request.to_dashboard = entry->FindBool("toDashboard").value_or(false);
    if (const std::string* id = entry->FindString("serverId")) {
      request.server_id = id->substr(0, 64);
    }
    if (const std::string* student = entry->FindString("student")) {
      request.student_id = student->substr(0, 16);
    }
    if (const std::string* link = entry->FindString("dashboardLink")) {
      request.dashboard_link = link->substr(0, 16);
    }
    lists.requests.push_back(std::move(request));
  }
  return lists;
}

bool IsBlockedByLists(const SiteLists& lists,
                      std::string_view host,
                      std::string_view today) {
  const size_t blocked = LongestMatch(lists.blocked, host);
  if (blocked == 0) {
    return false;
  }
  size_t allowed = LongestMatch(lists.allowed, host);
  if (lists.today_date == today) {
    allowed = std::max(allowed, LongestMatch(lists.today, host));
  }
  // The most specific rule wins; an approval beats a block of the same site.
  return allowed < blocked;
}

SiteRules::SiteRules()
    : file_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {}

SiteRules::~SiteRules() = default;

void SiteRules::Start() {
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ReadLists),
      base::BindOnce(&SiteRules::OnLoaded, weak_factory_.GetWeakPtr()));
}

void SiteRules::OnLoaded(SiteLists lists) {
  lists_ = std::move(lists);
  loaded_ = true;
  Prune();
  std::vector<base::OnceClosure> waiting;
  waiting.swap(waiting_);
  for (base::OnceClosure& callback : waiting) {
    std::move(callback).Run();
  }
}

void SiteRules::WhenLoaded(base::OnceClosure callback) {
  if (loaded_) {
    std::move(callback).Run();
    return;
  }
  waiting_.push_back(std::move(callback));
}

bool SiteRules::IsBlockedByGuardian(std::string_view host) const {
  return loaded_ && IsBlockedByLists(lists_, host, Today());
}

SiteLists SiteRules::lists() const {
  SiteLists lists = lists_;
  if (lists.today_date != Today()) {
    lists.today.clear();
  }
  const base::Time oldest = base::Time::Now() - kSiteRequestLifetime;
  std::erase_if(lists.requests, [&](const SiteRequest& request) {
    return request.created < oldest;
  });
  return lists;
}

std::optional<SiteRequest> SiteRules::RequestFor(std::string_view host) const {
  for (const SiteRequest& request : lists().requests) {
    if (request.host == host) {
      return request;
    }
  }
  return std::nullopt;
}

void SiteRules::Prune() {
  const std::string today = Today();
  if (lists_.today_date != today) {
    lists_.today.clear();
    lists_.today_date = today;
  }
  const base::Time oldest = base::Time::Now() - kSiteRequestLifetime;
  std::erase_if(lists_.requests, [&](const SiteRequest& request) {
    return request.created < oldest;
  });
  if (lists_.requests.size() > kMaxSiteRequests) {
    lists_.requests.resize(kMaxSiteRequests);
  }
}

void SiteRules::Save() {
  Prune();
  file_runner_->PostTask(
      FROM_HERE, base::BindOnce(base::IgnoreResult(&WriteLists), lists_));
}

SiteRequest* SiteRules::FindRequest(std::string_view host) {
  for (SiteRequest& request : lists_.requests) {
    if (request.host == host) {
      return &request;
    }
  }
  return nullptr;
}

bool SiteRules::AddBlocked(const std::string& host) {
  if (!InsertSorted(lists_.blocked, host)) {
    return false;
  }
  // Blocking a site again withdraws an earlier approval of exactly it.
  EraseHost(lists_.allowed, host);
  EraseHost(lists_.today, host);
  Save();
  return true;
}

void SiteRules::RemoveBlocked(const std::string& host) {
  EraseHost(lists_.blocked, host);
  Save();
}

bool SiteRules::Approve(const std::string& host, ApprovalScope scope) {
  Prune();
  const bool ok = scope == ApprovalScope::kAlways
                      ? InsertSorted(lists_.allowed, host)
                      : InsertSorted(lists_.today, host);
  if (!ok) {
    return false;
  }
  if (SiteRequest* request = FindRequest(host)) {
    request->status = SiteRequest::Status::kApproved;
    request->scope = scope;
    request->decided = base::Time::Now();
  }
  Save();
  return true;
}

void SiteRules::Deny(const std::string& host) {
  if (SiteRequest* request = FindRequest(host)) {
    request->status = SiteRequest::Status::kDenied;
    request->scope.reset();
    request->decided = base::Time::Now();
    Save();
  }
}

void SiteRules::RemoveApproval(const std::string& host) {
  EraseHost(lists_.allowed, host);
  EraseHost(lists_.today, host);
  Save();
}

void SiteRules::Clear() {
  lists_ = SiteLists();
  Save();
}

void SiteRules::AddRequest(const std::string& host,
                           const std::string& note,
                           bool to_dashboard,
                           const std::string& student_id,
                           const std::string& dashboard_link) {
  std::erase_if(lists_.requests, [&](const SiteRequest& request) {
    return request.host == host;
  });
  SiteRequest request;
  request.host = host;
  std::u16string note16 = base::UTF8ToUTF16(
      base::TrimWhitespaceASCII(note, base::TRIM_ALL));
  if (note16.size() > kMaxRequestNote) {
    note16.resize(kMaxRequestNote);
  }
  request.note = base::UTF16ToUTF8(note16);
  request.created = base::Time::Now();
  request.to_dashboard = to_dashboard;
  request.student_id = student_id;
  request.dashboard_link = to_dashboard ? dashboard_link : std::string();
  lists_.requests.insert(lists_.requests.begin(), std::move(request));
  Save();
}

void SiteRules::SetServerId(const std::string& host,
                            const std::string& server_id) {
  if (SiteRequest* request = FindRequest(host)) {
    request->server_id = server_id;
    Save();
  }
}

std::vector<SiteRequest> SiteRules::PendingDashboardRequests(
    const std::string& dashboard_link) const {
  std::vector<SiteRequest> pending;
  for (const SiteRequest& request : lists().requests) {
    if (request.to_dashboard && request.dashboard_link == dashboard_link &&
        request.status == SiteRequest::Status::kPending) {
      pending.push_back(request);
    }
  }
  return pending;
}

void SiteRules::ApplyDashboardDecision(const std::string& server_id,
                                       const std::string& status,
                                       const std::string& scope) {
  SiteRequest* request = nullptr;
  for (SiteRequest& candidate : lists_.requests) {
    if (!server_id.empty() && candidate.server_id == server_id) {
      request = &candidate;
    }
  }
  if (!request || request->status != SiteRequest::Status::kPending) {
    return;
  }
  const std::string host = request->host;
  if (status == "approved") {
    // "today" means the rest of today on this device, when it learns of it.
    Approve(host, ScopeFromName(scope).value_or(ApprovalScope::kToday));
  } else if (status == "denied") {
    Deny(host);
  } else if (status == "expired") {
    request->status = SiteRequest::Status::kExpired;
    Save();
  }
}

void SiteRules::ExpireDashboardRequests(const std::string& dashboard_link) {
  bool changed = false;
  for (SiteRequest& request : lists_.requests) {
    if (request.to_dashboard && request.dashboard_link == dashboard_link &&
        request.status == SiteRequest::Status::kPending) {
      request.status = SiteRequest::Status::kExpired;
      changed = true;
    }
  }
  if (changed) {
    Save();
  }
}

}  // namespace khoj
