// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_classroom.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/i18n/time_formatting.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/location.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/khoj/khoj_blocked_page.h"
#include "chrome/browser/khoj/khoj_classifier.h"
#include "chrome/browser/khoj/khoj_dashboard.h"
#include "chrome/browser/khoj/khoj_exam.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_site_rules.h"
#include "chrome/browser/khoj/khoj_students.h"
#include "content/public/browser/web_contents.h"

namespace khoj {

namespace {

constexpr base::FilePath::CharType kFileName[] =
    FILE_PATH_LITERAL("classroom.json");
constexpr int kFormatVersion = 1;
constexpr size_t kMaxFileBytes = 256 * 1024;
constexpr char kPath[] = "api/v1/classroom";

// The protocol's limits (docs/dashboard-protocol.md), with some room.
constexpr size_t kMaxTitleBytes = 320;  // 80 characters of any script.
constexpr size_t kMaxNameBytes = 400;
constexpr size_t kMaxIdBytes = 64;
constexpr size_t kMaxSites = 100;
constexpr size_t kMaxPeriods = 35;
constexpr int kMaxSessionMinutes = 240;
constexpr int kMaxOffsetMinutes = 14 * 60;
constexpr int kMinutesPerDay = 24 * 60;
constexpr int kMinutesPerWeek = 7 * kMinutesPerDay;

// The local check of what applies. Also catches the page on screen as
// often as the learning tick does.
constexpr base::TimeDelta kTick = base::Seconds(15);
// Asking the dashboard: every minute while a class or school time applies
// (or starts within kSoon), so "end early" and a new session arrive
// quickly; every 10 minutes otherwise, so a session started outside school
// time arrives within that. On errors, waits double, up to kMaxDelay.
constexpr base::TimeDelta kActiveDelay = base::Minutes(1);
constexpr base::TimeDelta kIdleDelay = base::Minutes(10);
constexpr base::TimeDelta kSoon = base::Minutes(15);
constexpr base::TimeDelta kMaxDelay = base::Minutes(30);
// The dashboard has no class sessions (an older server).
constexpr base::TimeDelta kUnsupportedDelay = base::Hours(6);
// classroom.json is written again when the clock offset moves this much.
constexpr base::TimeDelta kOffsetSlack = base::Seconds(30);

// The link whose classes apply: the own link of the student using Khoj, if
// it is to a dashboard with class sessions, otherwise the device's link.
DashboardClient* ClassroomLink() {
  auto has_classroom = [](DashboardClient* client) {
    const DashboardState* state = client ? client->state() : nullptr;
    return state && state->linked && state->classroom &&
           !state->device_id.empty();
  };
  if (const Student* student = GetStudents()->active_student()) {
    DashboardClient* own = GetStudentDashboardClient(student->id);
    if (has_classroom(own)) {
      return own;
    }
  }
  DashboardClient* device = GetDashboardClient();
  return has_classroom(device) ? device : nullptr;
}

std::string LinkKey(const DashboardClient& client) {
  return client.student_id() + ":" + client.state()->device_id;
}

base::FilePath StatePath() {
  const base::FilePath dir = GuardianDir();
  return dir.empty() ? base::FilePath() : dir.Append(kFileName);
}

std::optional<std::vector<std::string>> ReadSites(const base::DictValue& dict,
                                                  std::string_view key) {
  const base::ListValue* list = dict.FindList(key);
  if (!list) {
    return std::vector<std::string>();
  }
  if (list->size() > kMaxSites) {
    return std::nullopt;
  }
  std::vector<std::string> sites;
  for (const base::Value& value : *list) {
    if (!value.is_string() || !IsValidSitePattern(value.GetString())) {
      return std::nullopt;
    }
    sites.push_back(value.GetString());
  }
  return sites;
}

base::ListValue SitesToList(const std::vector<std::string>& sites) {
  base::ListValue list;
  for (const std::string& site : sites) {
    list.Append(site);
  }
  return list;
}

// "HH:MM", 00:00 to 24:00.
std::optional<int> ParseClock(std::string_view text) {
  if (text.size() != 5 || text[2] != ':' || !base::IsAsciiDigit(text[0]) ||
      !base::IsAsciiDigit(text[1]) || !base::IsAsciiDigit(text[3]) ||
      !base::IsAsciiDigit(text[4])) {
    return std::nullopt;
  }
  const int hour = (text[0] - '0') * 10 + (text[1] - '0');
  const int minute = (text[3] - '0') * 10 + (text[4] - '0');
  if (minute > 59 || hour > 24 || (hour == 24 && minute != 0)) {
    return std::nullopt;
  }
  return hour * 60 + minute;
}

std::string FormatClock(int minutes) {
  char text[6];
  text[0] = static_cast<char>('0' + minutes / 600);
  text[1] = static_cast<char>('0' + (minutes / 60) % 10);
  text[2] = ':';
  text[3] = static_cast<char>('0' + (minutes % 60) / 10);
  text[4] = static_cast<char>('0' + minutes % 10);
  text[5] = '\0';
  return text;
}

std::string FormatUtc(base::Time time) {
  base::Time::Exploded e;
  time.UTCExplode(&e);
  std::string text = base::NumberToString(e.year);
  auto two = [&text](int value) {
    text += static_cast<char>('0' + value / 10);
    text += static_cast<char>('0' + value % 10);
  };
  text += '-';
  two(e.month);
  text += '-';
  two(e.day_of_month);
  text += 'T';
  two(e.hour);
  text += ':';
  two(e.minute);
  text += ':';
  two(e.second);
  text += 'Z';
  return text;
}

std::optional<ClassSessionInfo> ReadSession(const base::DictValue& dict) {
  ClassSessionInfo session;
  const std::string* id = dict.FindString("id");
  const std::string* title = dict.FindString("title");
  const std::string* starts = dict.FindString("starts_at");
  const std::string* ends = dict.FindString("ends_at");
  if (!id || id->size() > kMaxIdBytes || !title || title->empty() ||
      title->size() > kMaxTitleBytes || !base::IsStringUTF8(*title) || !starts ||
      !ends) {
    return std::nullopt;
  }
  std::optional<base::Time> starts_at = ParseUtcTime(*starts);
  std::optional<base::Time> ends_at = ParseUtcTime(*ends);
  std::optional<std::vector<std::string>> sites = ReadSites(dict, "sites");
  if (!starts_at || !ends_at || *ends_at <= *starts_at || !sites) {
    return std::nullopt;
  }
  session.id = *id;
  session.title = *title;
  session.sites = std::move(*sites);
  session.learning_sites = dict.FindBool("learning_sites").value_or(false);
  session.starts_at = *starts_at;
  // A session never lasts longer than the dashboard allows, whatever the
  // answer says.
  session.ends_at =
      std::min(*ends_at, *starts_at + base::Minutes(kMaxSessionMinutes));
  return session;
}

std::optional<SchoolTimeInfo> ReadSchoolTime(const base::DictValue& dict) {
  SchoolTimeInfo school;
  const std::string* zone = dict.FindString("zone");
  std::optional<int> offset = dict.FindInt("utc_offset_minutes");
  const base::ListValue* periods = dict.FindList("periods");
  std::optional<std::vector<std::string>> sites = ReadSites(dict, "sites");
  if (!zone || zone->size() > 64 || !offset ||
      std::abs(*offset) > kMaxOffsetMinutes || !periods || periods->empty() ||
      periods->size() > kMaxPeriods || !sites) {
    return std::nullopt;
  }
  for (const base::Value& value : *periods) {
    const base::DictValue* period = value.GetIfDict();
    if (!period) {
      return std::nullopt;
    }
    std::optional<int> day = period->FindInt("day");
    const std::string* start = period->FindString("start");
    const std::string* end = period->FindString("end");
    std::optional<int> start_minute =
        start ? ParseClock(*start) : std::nullopt;
    std::optional<int> end_minute = end ? ParseClock(*end) : std::nullopt;
    if (!day || *day < 1 || *day > 7 || !start_minute || !end_minute ||
        *start_minute >= kMinutesPerDay || *end_minute <= *start_minute) {
      return std::nullopt;
    }
    school.periods.push_back({*day, *start_minute, *end_minute});
  }
  school.zone = *zone;
  school.utc_offset_minutes = *offset;
  school.sites = std::move(*sites);
  return school;
}

// The answer without the server's time, as the protocol writes it.
bool ReadAnswerBody(const base::DictValue& dict, ClassroomAnswer& answer) {
  if (const std::string* name = dict.FindString("school_name")) {
    if (name->size() > kMaxNameBytes || !base::IsStringUTF8(*name)) {
      return false;
    }
    answer.school_name = *name;
  }
  if (const base::DictValue* session = dict.FindDict("session")) {
    answer.session = ReadSession(*session);
    if (!answer.session) {
      return false;
    }
  }
  if (const base::DictValue* school = dict.FindDict("school_time")) {
    answer.school_time = ReadSchoolTime(*school);
    if (!answer.school_time) {
      return false;
    }
  }
  return true;
}

base::DictValue AnswerBodyToDict(const ClassroomAnswer& answer) {
  base::DictValue dict;
  dict.Set("school_name", answer.school_name);
  if (answer.session) {
    const ClassSessionInfo& s = *answer.session;
    dict.Set("session", base::DictValue()
                            .Set("id", s.id)
                            .Set("title", s.title)
                            .Set("sites", SitesToList(s.sites))
                            .Set("learning_sites", s.learning_sites)
                            .Set("starts_at", FormatUtc(s.starts_at))
                            .Set("ends_at", FormatUtc(s.ends_at)));
  }
  if (answer.school_time) {
    const SchoolTimeInfo& st = *answer.school_time;
    base::ListValue periods;
    for (const SchoolPeriod& p : st.periods) {
      periods.Append(base::DictValue()
                         .Set("day", p.day)
                         .Set("start", FormatClock(p.start_minute))
                         .Set("end", FormatClock(p.end_minute)));
    }
    dict.Set("school_time",
             base::DictValue()
                 .Set("zone", st.zone)
                 .Set("utc_offset_minutes", st.utc_offset_minutes)
                 .Set("sites", SitesToList(st.sites))
                 .Set("periods", std::move(periods)));
  }
  return dict;
}

std::map<std::string, ClassroomAnswer> ReadState() {
  std::map<std::string, ClassroomAnswer> answers;
  const base::FilePath path = StatePath();
  std::string json;
  if (path.empty() ||
      !base::ReadFileToStringWithMaxSize(path, &json, kMaxFileBytes)) {
    return answers;
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  const base::DictValue* links = dict ? dict->FindDict("links") : nullptr;
  if (!links || dict->FindInt("version") != kFormatVersion) {
    return answers;
  }
  for (const auto [key, value] : *links) {
    const base::DictValue* entry = value.GetIfDict();
    if (!entry || answers.size() > kMaxStudents) {
      continue;
    }
    ClassroomAnswer answer;
    std::optional<int> offset = entry->FindInt("clock_offset_seconds");
    if (!offset || !ReadAnswerBody(*entry, answer)) {
      continue;
    }
    answer.clock_offset = base::Seconds(*offset);
    answers.emplace(key, std::move(answer));
  }
  return answers;
}

void WriteState(base::DictValue links) {
  const base::FilePath path = StatePath();
  if (path.empty()) {
    return;
  }
  if (links.empty()) {
    base::DeleteFile(path);
    return;
  }
  base::DictValue dict;
  dict.Set("version", kFormatVersion);
  dict.Set("links", std::move(links));
  std::optional<std::string> json = base::WriteJson(dict);
  if (json && base::CreateDirectory(path.DirName())) {
    base::ImportantFileWriter::WriteFileAtomically(path, *json);
  }
}

// True if `key` names a link that may still be in use.
bool KeyStillValid(const std::string& key) {
  const size_t colon = key.find(':');
  if (colon == std::string::npos) {
    return false;
  }
  const std::string student_id = key.substr(0, colon);
  DashboardClient* client = student_id.empty()
                                ? GetDashboardClient()
                                : GetStudentDashboardClient(student_id);
  if (!client) {
    // A student removed from the list, once it is read.
    return !student_id.empty() && !GetStudents()->loaded();
  }
  const DashboardState* state = client->state();
  if (!state) {
    return true;  // Not read yet.
  }
  return state->linked && LinkKey(*client) == key;
}

}  // namespace

ClassSessionInfo::ClassSessionInfo() = default;
ClassSessionInfo::ClassSessionInfo(const ClassSessionInfo&) = default;
ClassSessionInfo& ClassSessionInfo::operator=(const ClassSessionInfo&) =
    default;
ClassSessionInfo::~ClassSessionInfo() = default;

SchoolTimeInfo::SchoolTimeInfo() = default;
SchoolTimeInfo::SchoolTimeInfo(const SchoolTimeInfo&) = default;
SchoolTimeInfo& SchoolTimeInfo::operator=(const SchoolTimeInfo&) = default;
SchoolTimeInfo::~SchoolTimeInfo() = default;

ClassroomAnswer::ClassroomAnswer() = default;
ClassroomAnswer::ClassroomAnswer(const ClassroomAnswer&) = default;
ClassroomAnswer& ClassroomAnswer::operator=(const ClassroomAnswer&) = default;
ClassroomAnswer::~ClassroomAnswer() = default;

ClassRestriction::ClassRestriction() = default;
ClassRestriction::ClassRestriction(const ClassRestriction&) = default;
ClassRestriction& ClassRestriction::operator=(const ClassRestriction&) =
    default;
ClassRestriction::~ClassRestriction() = default;

std::optional<ClassroomAnswer> ParseClassroomAnswer(const base::DictValue& reply,
                                                    base::Time now) {
  const std::string* server_time = reply.FindString("server_time");
  std::optional<base::Time> server_now =
      server_time ? ParseUtcTime(*server_time) : std::nullopt;
  if (!server_now) {
    return std::nullopt;
  }
  ClassroomAnswer answer;
  if (!ReadAnswerBody(reply, answer)) {
    return std::nullopt;
  }
  // Whole seconds, as classroom.json keeps it.
  answer.clock_offset = base::Seconds((*server_now - now).InSeconds());
  return answer;
}

std::optional<ClassRestriction> RestrictionAt(const ClassroomAnswer& answer,
                                              base::Time now) {
  const base::Time server_now = now + answer.clock_offset;
  ClassRestriction restriction;
  restriction.school_name = answer.school_name;
  if (const std::optional<ClassSessionInfo>& session = answer.session;
      session && session->starts_at - base::Minutes(1) <= server_now &&
      server_now < session->ends_at) {
    restriction.kind = ClassRestriction::Kind::kSession;
    restriction.title = session->title;
    restriction.sites = session->sites;
    restriction.learning_sites = session->learning_sites;
    restriction.ends_at = session->ends_at - answer.clock_offset;
    return restriction;
  }
  if (!answer.school_time) {
    return std::nullopt;
  }
  const SchoolTimeInfo& school = *answer.school_time;
  // The school's wall clock: its offset from UTC, read as UTC.
  base::Time::Exploded wall;
  (server_now + base::Minutes(school.utc_offset_minutes)).UTCExplode(&wall);
  // Minutes since Monday 00:00; day_of_week is 0 for Sunday.
  const int now_minute = ((wall.day_of_week + 6) % 7) * kMinutesPerDay +
                         wall.hour * 60 + wall.minute;
  auto week_range = [](const SchoolPeriod& p) {
    const int day = (p.day - 1) * kMinutesPerDay;
    return std::make_pair(day + p.start_minute, day + p.end_minute);
  };
  std::optional<int> end;
  for (const SchoolPeriod& period : school.periods) {
    auto [start, stop] = week_range(period);
    if (start <= now_minute && now_minute < stop) {
      end = std::max(end.value_or(stop), stop);
    }
  }
  if (!end) {
    return std::nullopt;
  }
  // Ranges that follow on at once (10:00 to 12:00 and 12:00 to 14:00, or
  // Monday until midnight and Tuesday from midnight) are one school time.
  for (size_t i = 0; i < school.periods.size(); ++i) {
    bool extended = false;
    for (const SchoolPeriod& period : school.periods) {
      auto [start, stop] = week_range(period);
      if (start == *end % kMinutesPerWeek && start < stop &&
          *end - now_minute + (stop - start) <= kMinutesPerWeek) {
        *end += stop - start;
        extended = true;
        break;
      }
    }
    if (!extended) {
      break;
    }
  }
  const base::Time minute_start = now - base::Seconds(wall.second) -
                                  base::Milliseconds(wall.millisecond);
  restriction.kind = ClassRestriction::Kind::kSchoolTime;
  restriction.sites = school.sites;
  restriction.learning_sites = true;
  restriction.ends_at = minute_start + base::Minutes(*end - now_minute);
  return restriction;
}

bool ClassAllowsSite(const ClassRestriction& restriction, const GURL& url) {
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  const std::string host = NormalizeSiteHost(url.host());
  return !host.empty() && MatchesSitePatterns(host, restriction.sites);
}

ClassroomClient::ClassroomClient()
    : file_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {}

ClassroomClient::~ClassroomClient() = default;

void ClassroomClient::Start() {
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ReadState),
      base::BindOnce(&ClassroomClient::OnLoaded, weak_factory_.GetWeakPtr()));
}

void ClassroomClient::OnLoaded(std::map<std::string, ClassroomAnswer> answers) {
  answers_ = std::move(answers);
  loaded_ = true;
  timer_.Start(FROM_HERE, kTick, this, &ClassroomClient::Tick);
  Tick();
}

std::optional<ClassRestriction> ClassroomClient::Current() const {
  if (!loaded_) {
    return std::nullopt;
  }
  DashboardClient* link = ClassroomLink();
  if (!link) {
    return std::nullopt;
  }
  auto it = answers_.find(LinkKey(*link));
  if (it == answers_.end()) {
    return std::nullopt;
  }
  return RestrictionAt(it->second, base::Time::Now());
}

bool ClassroomClient::AllowsNavigation(const GURL& url) const {
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return true;
  }
  std::optional<ClassRestriction> restriction = Current();
  if (!restriction || ClassAllowsSite(*restriction, url)) {
    return true;
  }
  return restriction->learning_sites && IsLearningOrMixedSite(url);
}

bool ClassroomClient::OnTick(content::WebContents* contents, bool learning) {
  const GURL url = contents->GetLastCommittedURL();
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return false;  // Khoj's own pages, the new tab page and the like.
  }
  std::optional<ClassRestriction> restriction = Current();
  if (!restriction || ClassAllowsSite(*restriction, url) ||
      (restriction->learning_sites && learning)) {
    return false;
  }
  // A class started, or this page on a mixed site is not about a topic.
  OpenBlockedPage(contents, url, BlockReason::kClass);
  return true;
}

base::DictValue ClassroomClient::GetStatus() const {
  base::DictValue status;
  DashboardClient* link = loaded_ ? ClassroomLink() : nullptr;
  status.Set("linked", link != nullptr);
  std::optional<ClassRestriction> restriction = Current();
  status.Set("active", restriction.has_value());
  std::string school_name = link ? link->state()->server_name : std::string();
  if (restriction) {
    status.Set("kind", restriction->kind == ClassRestriction::Kind::kSession
                           ? "session"
                           : "schoolTime");
    status.Set("title", restriction->title);
    status.Set("endsAt", restriction->ends_at.InMillisecondsFSinceUnixEpoch());
    status.Set("endsAtText", base::UTF16ToUTF8(
                                 base::TimeFormatTimeOfDay(restriction->ends_at)));
    status.Set("learningSites", restriction->learning_sites);
    if (!restriction->school_name.empty()) {
      school_name = restriction->school_name;
    }
  }
  status.Set("schoolName", school_name);
  return status;
}

void ClassroomClient::Refresh() {
  next_fetch_ = base::TimeTicks();
  Tick();
}

void ClassroomClient::Tick() {
  if (!loaded_) {
    return;
  }
  DashboardClient* link = ClassroomLink();
  const std::string key = link ? LinkKey(*link) : std::string();
  if (key != current_key_) {
    // Another student, or the link changed: ask at once.
    current_key_ = key;
    failures_ = 0;
    next_fetch_ = base::TimeTicks();
    // An unlinked or relinked dashboard's answer is deleted.
    if (std::any_of(answers_.begin(), answers_.end(), [](const auto& entry) {
          return !KeyStillValid(entry.first);
        })) {
      Save();
    }
  }
  if (key.empty() || fetching_ || base::TimeTicks::Now() < next_fetch_) {
    return;
  }
  Fetch(key);
}

void ClassroomClient::Fetch(const std::string& key) {
  DashboardClient* link = ClassroomLink();
  if (!link || LinkKey(*link) != key) {
    return;
  }
  fetching_ = true;
  // Only the device token (in the request header) identifies the device.
  link->PostToLink(kPath, "{}",
                   base::BindOnce(&ClassroomClient::OnFetched,
                                  weak_factory_.GetWeakPtr(), key));
}

void ClassroomClient::OnFetched(std::string key,
                                int status,
                                std::optional<std::string> body) {
  fetching_ = false;
  if (status == 200 && body) {
    std::optional<base::DictValue> reply =
        base::JSONReader::ReadDict(*body, base::JSON_PARSE_RFC);
    std::optional<ClassroomAnswer> answer =
        reply ? ParseClassroomAnswer(*reply, base::Time::Now()) : std::nullopt;
    if (answer) {
      auto it = answers_.find(key);
      const bool changed =
          it == answers_.end() ||
          AnswerBodyToDict(it->second) != AnswerBodyToDict(*answer) ||
          (it->second.clock_offset - answer->clock_offset).magnitude() >
              kOffsetSlack;
      answers_[key] = std::move(*answer);
      failures_ = 0;
      if (changed) {
        Save();
      }
      ScheduleNext(NormalDelay());
      return;
    }
  }
  if (status == 401 || status == 403 || status == 404) {
    // The dashboard removed this device, or has no class sessions (any
    // more): its classes no longer apply.
    if (answers_.erase(key)) {
      Save();
    }
    ScheduleNext(status == 404 ? kUnsupportedDelay : kIdleDelay);
    return;
  }
  if (status == 429) {
    ScheduleNext(kMaxDelay);
    return;
  }
  // No network or a server error: the saved answer goes on applying.
  failures_ = std::min(failures_ + 1, 8);
  ScheduleNext(std::min(NormalDelay() * (1 << failures_), kMaxDelay));
}

void ClassroomClient::ScheduleNext(base::TimeDelta delay) {
  next_fetch_ = base::TimeTicks::Now() + delay;
}

base::TimeDelta ClassroomClient::NormalDelay() const {
  auto it = answers_.find(current_key_);
  if (it == answers_.end()) {
    return kIdleDelay;
  }
  const base::Time now = base::Time::Now();
  if (RestrictionAt(it->second, now) || RestrictionAt(it->second, now + kSoon)) {
    return kActiveDelay;
  }
  return kIdleDelay;
}

void ClassroomClient::Save() {
  base::DictValue links;
  for (auto it = answers_.begin(); it != answers_.end();) {
    if (!KeyStillValid(it->first)) {
      it = answers_.erase(it);
      continue;
    }
    base::DictValue entry = AnswerBodyToDict(it->second);
    entry.Set("clock_offset_seconds",
              static_cast<int>(std::clamp<int64_t>(
                  it->second.clock_offset.InSeconds(), -365 * 86400,
                  365 * 86400)));
    links.Set(it->first, std::move(entry));
    ++it;
  }
  file_runner_->PostTask(FROM_HERE,
                         base::BindOnce(&WriteState, std::move(links)));
}

}  // namespace khoj
