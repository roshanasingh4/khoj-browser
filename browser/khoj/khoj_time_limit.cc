// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_time_limit.h"

#include <algorithm>
#include <limits>
#include <map>
#include <optional>
#include <utility>

#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/khoj/khoj_blocked_page.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_site_rules.h"
#include "chrome/browser/khoj/khoj_students.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/win/registry.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/khoj/khoj_strings.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "chrome/browser/notifications/notification_display_service.h"
#include "chrome/browser/notifications/notification_display_service_factory.h"
#include "chrome/browser/notifications/notification_handler.h"
#include "chrome/browser/profiles/profile.h"
#include "ui/base/models/image_model.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notification_delegate.h"
#include "ui/message_center/public/cpp/notifier_id.h"
#endif

namespace khoj {

namespace {

constexpr int kFormatVersion = 1;
constexpr size_t kMaxFileBytes = 4 * 1024;
constexpr base::TimeDelta kSaveInterval = base::Minutes(1);

constexpr base::FilePath::CharType kFileName[] =
    FILE_PATH_LITERAL("time-limit.json");

#if BUILDFLAG(IS_WIN)
// The school's policy, as AutoInstallUpdates (khoj_update.cc).
constexpr wchar_t kPolicyKey[] = L"SOFTWARE\\Policies\\Khoj";
constexpr wchar_t kDailyValue[] = L"DailyTimeLimitMinutes";
constexpr wchar_t kWeekendValue[] = L"WeekendTimeLimitMinutes";
#endif

#if !BUILDFLAG(IS_ANDROID)
constexpr char kHeadsUpId[] = "khoj.time_limit.heads_up";
#endif

int ClampMinutes(int minutes) {
  return std::clamp(minutes, kMinTimeLimitMinutes, kMaxTimeLimitMinutes);
}

// File and registry functions: run on the file sequence only.

TimeLimitConfig ReadConfig() {
  TimeLimitConfig config;
#if BUILDFLAG(IS_WIN)
  base::win::RegKey policy(HKEY_LOCAL_MACHINE, kPolicyKey, KEY_QUERY_VALUE);
  DWORD daily = 0;
  if (policy.Valid() &&
      policy.ReadValueDW(kDailyValue, &daily) == ERROR_SUCCESS) {
    if (daily == 0) {
      config.source = TimeLimitSource::kOffBySchool;
      return config;
    }
    config.source = TimeLimitSource::kSchool;
    config.weekday_minutes = ClampMinutes(static_cast<int>(
        std::min<DWORD>(daily, static_cast<DWORD>(kMaxTimeLimitMinutes))));
    DWORD weekend = 0;
    if (policy.ReadValueDW(kWeekendValue, &weekend) == ERROR_SUCCESS) {
      // 0 means no limit on Saturday and Sunday.
      config.weekend_minutes =
          weekend == 0
              ? 0
              : ClampMinutes(static_cast<int>(std::min<DWORD>(
                    weekend, static_cast<DWORD>(kMaxTimeLimitMinutes))));
    } else {
      config.weekend_minutes = config.weekday_minutes;
    }
    return config;
  }
#endif
  const GuardianState guardian = LoadGuardianState(GuardianDir());
  config.guardian_pin = guardian.has_pin;
  // Like the guardian's other settings, the limit applies only while a PIN
  // is set.
  if (guardian.has_pin && guardian.settings.time_limit) {
    config.source = TimeLimitSource::kGuardian;
    config.weekday_minutes =
        ClampMinutes(guardian.settings.time_limit_weekday_minutes);
    config.weekend_minutes =
        ClampMinutes(guardian.settings.time_limit_weekend_minutes);
  }
  return config;
}

TimeLimitDay ReadDay(base::FilePath file) {
  TimeLimitDay day;
  std::string json;
  if (file.empty() ||
      !base::ReadFileToStringWithMaxSize(file, &json, kMaxFileBytes)) {
    return day;
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict || dict->FindInt("version") != kFormatVersion) {
    return day;
  }
  if (const std::string* date = dict->FindString("date")) {
    day.date = *date;
  }
  day.used_seconds =
      std::clamp(dict->FindInt("usedSeconds").value_or(0), 0, 86400);
  day.extra_minutes = std::clamp(dict->FindInt("extraMinutes").value_or(0), 0,
                                 kMaxExtraMinutesPerDay);
  day.heads_up_shown = dict->FindBool("headsUpShown").value_or(false);
  return day;
}

void WriteDay(base::FilePath file, TimeLimitDay day) {
  if (file.empty()) {
    return;
  }
  // Nothing to keep for today (no limit, or a new day): no file, so no
  // earlier day's total stays behind either.
  if (day.used_seconds == 0 && day.extra_minutes == 0 &&
      !day.heads_up_shown) {
    base::DeleteFile(file);
    return;
  }
  base::DictValue dict;
  dict.Set("version", kFormatVersion);
  dict.Set("date", day.date);
  dict.Set("usedSeconds", day.used_seconds);
  dict.Set("extraMinutes", day.extra_minutes);
  dict.Set("headsUpShown", day.heads_up_shown);
  std::optional<std::string> json = base::WriteJson(dict);
  if (json && base::CreateDirectory(file.DirName())) {
    base::ImportantFileWriter::WriteFileAtomically(file, *json);
  }
}

bool IsWeekend(base::Time time) {
  base::Time::Exploded exploded;
  time.LocalExplode(&exploded);
  return exploded.day_of_week == 0 || exploded.day_of_week == 6;
}

const char* SourceName(TimeLimitSource source) {
  switch (source) {
    case TimeLimitSource::kNone:
      return "none";
    case TimeLimitSource::kGuardian:
      return "guardian";
    case TimeLimitSource::kSchool:
      return "school";
    case TimeLimitSource::kOffBySchool:
      return "schoolOff";
  }
  return "none";
}

}  // namespace

base::FilePath TimeLimitDayFile(std::string_view student_id) {
  const base::FilePath dir = GuardianDir();
  if (dir.empty()) {
    return base::FilePath();
  }
  if (student_id.empty()) {
    return dir.Append(kFileName);
  }
  return dir.AppendASCII(std::string("time-limit-") + std::string(student_id) +
                         ".json");
}

TimeLimit::TimeLimit()
    : file_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {}

TimeLimit::~TimeLimit() = default;

void TimeLimit::Start() {
  Reload();
  OnStudentsChanged();
  save_timer_.Start(FROM_HERE, kSaveInterval,
                    base::BindRepeating(&TimeLimit::Flush,
                                        base::Unretained(this)));
}

void TimeLimit::Reload() {
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ReadConfig),
      base::BindOnce(&TimeLimit::OnConfigRead, weak_factory_.GetWeakPtr()));
}

void TimeLimit::OnConfigRead(TimeLimitConfig config) {
  config_ = config;
  config_loaded_ = true;
}

std::vector<TimeLimit::Learner> TimeLimit::ActiveLearners() const {
  std::vector<Learner> learners;
  Students* students = GetStudents();
  // Until the list is read (a moment at start), the device's day counts,
  // as with no students.
  ActiveLearner active =
      students->loaded() ? students->active() : ActiveLearner::kDevice;
  switch (active) {
    case ActiveLearner::kDevice:
      learners.push_back({StudentTimeLimitFile(nullptr), nullptr});
      break;
    case ActiveLearner::kStudent:
      if (const Student* student = students->active_student()) {
        learners.push_back({StudentTimeLimitFile(student), student});
      }
      break;
    case ActiveLearner::kNobody:
      // Every student's time counts, and the strictest limit applies.
      for (const Student& student : students->list()) {
        learners.push_back({StudentTimeLimitFile(&student), &student});
      }
      break;
    case ActiveLearner::kGuardian:
      break;
  }
  std::erase_if(learners,
                [](const Learner& learner) { return learner.file.empty(); });
  return learners;
}

void TimeLimit::OnStudentsChanged() {
  // Days that belong to nobody any more (the students changed) are saved
  // and dropped; the first student keeps the device's file, so their day
  // carries on.
  Flush();
  Students* students = GetStudents();
  std::vector<base::FilePath> keep;
  if (!students->loaded() || students->list().empty()) {
    keep.push_back(StudentTimeLimitFile(nullptr));
  } else {
    for (const Student& student : students->list()) {
      keep.push_back(StudentTimeLimitFile(&student));
    }
  }
  std::erase_if(buckets_, [&keep](const auto& entry) {
    return !std::ranges::contains(keep, entry.first);
  });
  for (const Learner& learner : ActiveLearners()) {
    BucketFor(learner);
  }
}

void TimeLimit::ForgetStudent(const std::string& student_id,
                              const base::FilePath& file) {
  if (file.empty()) {
    return;
  }
  buckets_.erase(file);
  // After any write queued before.
  file_runner_->PostTask(
      FROM_HERE, base::BindOnce(base::IgnoreResult(&base::DeleteFile), file));
}

TimeLimit::Bucket& TimeLimit::BucketFor(const Learner& learner) {
  auto [it, inserted] = buckets_.try_emplace(learner.file);
  if (inserted) {
    file_runner_->PostTaskAndReplyWithResult(
        FROM_HERE, base::BindOnce(&ReadDay, learner.file),
        base::BindOnce(&TimeLimit::OnDayRead, weak_factory_.GetWeakPtr(),
                       learner.file));
  }
  RollOver(it->second);
  return it->second;
}

void TimeLimit::OnDayRead(base::FilePath file, TimeLimitDay day) {
  auto it = buckets_.find(file);
  if (it == buckets_.end()) {
    return;  // Forgotten meanwhile.
  }
  Bucket& bucket = it->second;
  bucket.loaded = true;
  RollOver(bucket);
  if (day.date != bucket.day.date) {
    return;  // An earlier day: start afresh.
  }
  // Time counted before the file was read is added to the saved total.
  bucket.day.used_seconds =
      std::min(bucket.day.used_seconds + day.used_seconds, 86400);
  bucket.day.extra_minutes =
      std::max(bucket.day.extra_minutes, day.extra_minutes);
  bucket.day.heads_up_shown =
      bucket.day.heads_up_shown || day.heads_up_shown;
  bucket.dirty = true;
}

void TimeLimit::Flush() {
  for (auto& [file, bucket] : buckets_) {
    if (!bucket.dirty || !bucket.loaded) {
      continue;
    }
    bucket.dirty = false;
    file_runner_->PostTask(FROM_HERE,
                           base::BindOnce(&WriteDay, file, bucket.day));
  }
}

void TimeLimit::RollOver(Bucket& bucket) {
  const std::string date = LocalDateString(base::Time::Now());
  if (bucket.day.date == date) {
    return;
  }
  bucket.day = TimeLimitDay();
  bucket.day.date = date;
  bucket.dirty = true;
}

TimeLimitSource TimeLimit::SourceFor(const Learner& learner) const {
  if (!config_loaded_) {
    return TimeLimitSource::kNone;
  }
  // The school's policy wins over every guardian setting.
  if (config_.source == TimeLimitSource::kSchool ||
      config_.source == TimeLimitSource::kOffBySchool) {
    return config_.source;
  }
  if (learner.student && learner.student->own_limit && config_.guardian_pin) {
    return TimeLimitSource::kGuardian;
  }
  return config_.source;
}

int TimeLimit::BaseMinutes(const Learner& learner) const {
  const bool weekend = IsWeekend(base::Time::Now());
  switch (SourceFor(learner)) {
    case TimeLimitSource::kSchool:
      return weekend ? config_.weekend_minutes : config_.weekday_minutes;
    case TimeLimitSource::kGuardian:
      if (learner.student && learner.student->own_limit) {
        return ClampMinutes(weekend ? learner.student->weekend_minutes
                                    : learner.student->weekday_minutes);
      }
      return weekend ? config_.weekend_minutes : config_.weekday_minutes;
    case TimeLimitSource::kNone:
    case TimeLimitSource::kOffBySchool:
      return 0;
  }
  return 0;
}

int TimeLimit::TodayLimitMinutes(const Learner& learner,
                                 const Bucket& bucket) const {
  const int base_minutes = BaseMinutes(learner);
  return base_minutes > 0 ? base_minutes + bucket.day.extra_minutes : 0;
}

int TimeLimit::RemainingSeconds(const Learner& learner,
                                const Bucket& bucket) const {
  return std::max(0, TodayLimitMinutes(learner, bucket) * 60 -
                         bucket.day.used_seconds);
}

std::optional<TimeLimit::Learner> TimeLimit::ShownLearner() {
  std::optional<Learner> shown;
  int least = std::numeric_limits<int>::max();
  for (const Learner& learner : ActiveLearners()) {
    const Bucket& bucket = BucketFor(learner);
    if (!shown) {
      shown = learner;
    }
    if (TodayLimitMinutes(learner, bucket) > 0 &&
        RemainingSeconds(learner, bucket) < least) {
      least = RemainingSeconds(learner, bucket);
      shown = learner;
    }
  }
  return shown;
}

bool TimeLimit::IsTimeUp() {
  for (const Learner& learner : ActiveLearners()) {
    const Bucket& bucket = BucketFor(learner);
    if (TodayLimitMinutes(learner, bucket) > 0 &&
        RemainingSeconds(learner, bucket) == 0) {
      return true;
    }
  }
  return false;
}

void TimeLimit::OnTick(content::WebContents* contents,
                       bool learning,
                       base::TimeDelta tick) {
  if (!contents || learning) {
    return;
  }
  const GURL url = contents->GetLastCommittedURL();
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return;  // Khoj's own pages, the new tab page and the like.
  }
  bool time_up = false;
  Bucket* nearest = nullptr;
  int least = std::numeric_limits<int>::max();
  for (const Learner& learner : ActiveLearners()) {
    Bucket& bucket = BucketFor(learner);
    if (TodayLimitMinutes(learner, bucket) == 0) {
      continue;
    }
    if (RemainingSeconds(learner, bucket) > 0) {
      bucket.day.used_seconds += static_cast<int>(tick.InSeconds());
      bucket.dirty = true;
    }
    const int remaining = RemainingSeconds(learner, bucket);
    time_up = time_up || remaining == 0;
    if (remaining < least) {
      least = remaining;
      nearest = &bucket;
    }
  }
  if (time_up) {
    // Time's up: the page on screen makes way for the block page. The
    // address stays in memory in this tab only, for "Open the site" after
    // the guardian adds time.
    OpenBlockedPage(contents, url, BlockReason::kTimeLimit);
    return;
  }
  if (nearest && !nearest->day.heads_up_shown &&
      least <= kTimeLimitHeadsUpMinutes * 60) {
    nearest->day.heads_up_shown = true;
    nearest->dirty = true;
    ShowHeadsUp(contents);
  }
}

void TimeLimit::ShowHeadsUp(content::WebContents* contents) {
#if BUILDFLAG(IS_ANDROID)
  // Android shows Chromium's transient notifications nowhere, and its
  // Messages UI would need a patch; the student sees the time left on
  // khoj://learning (ADR 0022).
  return;
#else
  Profile* profile =
      Profile::FromBrowserContext(contents->GetBrowserContext());
  NotificationDisplayService* service =
      profile ? NotificationDisplayServiceFactory::GetForProfile(profile)
              : nullptr;
  if (!service) {
    return;
  }
  // A transient notification is shown by Chromium itself, as a small pop-up
  // in the corner of the screen that closes on its own. It needs no
  // permission and is not shown by the operating system.
  const std::map<std::string, std::string> strings =
      LocalizedStrings(kBrowserStrings);
  message_center::RichNotificationData data;
  data.silent = true;
  message_center::Notification notification(
      message_center::NOTIFICATION_TYPE_SIMPLE, kHeadsUpId,
      base::UTF8ToUTF16(strings.at("timeLimitHeadsUpTitle")),
      base::UTF8ToUTF16(strings.at("timeLimitHeadsUpText")), ui::ImageModel(),
      base::UTF8ToUTF16(strings.at("toolbarButton")), GURL(),
      message_center::NotifierId(message_center::NotifierType::SYSTEM_COMPONENT,
                                 kHeadsUpId),
      data,
      base::MakeRefCounted<message_center::HandleNotificationClickDelegate>(
          base::RepeatingClosure(base::DoNothing())));
  service->Display(NotificationHandler::Type::TRANSIENT, notification,
                   /*metadata=*/nullptr);
#endif
}

bool TimeLimit::CanAddTime() {
  const std::vector<Learner> learners = ActiveLearners();
  // While nobody has picked their name, the time belongs to no one student.
  if (learners.size() != 1 ||
      (GetStudents()->loaded() &&
       GetStudents()->active() == ActiveLearner::kNobody)) {
    return false;
  }
  const Learner& learner = learners.front();
  const Bucket& bucket = BucketFor(learner);
  return SourceFor(learner) == TimeLimitSource::kGuardian &&
         TodayLimitMinutes(learner, bucket) > 0 &&
         bucket.day.extra_minutes < kMaxExtraMinutesPerDay;
}

bool TimeLimit::AddTime(int minutes) {
  if ((minutes != 15 && minutes != 30 && minutes != 60) || !CanAddTime()) {
    return false;
  }
  const Learner learner = ActiveLearners().front();
  Bucket& bucket = BucketFor(learner);
  // Extra time counts from the time already used, so time that ran over
  // (up to one tick) is not lost.
  const int limit_seconds = TodayLimitMinutes(learner, bucket) * 60;
  if (bucket.day.used_seconds > limit_seconds) {
    bucket.day.used_seconds = limit_seconds;
  }
  bucket.day.extra_minutes =
      std::min(bucket.day.extra_minutes + minutes, kMaxExtraMinutesPerDay);
  // Another heads-up near the end of the extra time.
  bucket.day.heads_up_shown =
      RemainingSeconds(learner, bucket) <= kTimeLimitHeadsUpMinutes * 60;
  bucket.dirty = true;
  Flush();
  return true;
}

base::DictValue TimeLimit::GetStatus() {
  const bool nobody = GetStudents()->loaded() &&
                      GetStudents()->active() == ActiveLearner::kNobody;
  base::DictValue status;
  status.Set("weekend", IsWeekend(base::Time::Now()));
  status.Set("nobody", nobody);
  const std::optional<Learner> learner = ShownLearner();
  if (!learner) {
    // The guardian is using Khoj: nothing counts.
    status.Set("paused", true);
    status.Set("source", SourceName(config_loaded_ ? config_.source
                                                   : TimeLimitSource::kNone));
    status.Set("active", false);
    status.Set("limitMinutes", 0);
    status.Set("extraMinutes", 0);
    status.Set("usedMinutes", 0);
    status.Set("remainingMinutes", 0);
    status.Set("timeUp", false);
    status.Set("weekdayMinutes", config_.weekday_minutes);
    status.Set("weekendMinutes", config_.weekend_minutes);
    status.Set("canAddTime", false);
    return status;
  }
  const Bucket& bucket = BucketFor(*learner);
  const int limit = TodayLimitMinutes(*learner, bucket);
  const int remaining = RemainingSeconds(*learner, bucket);
  const bool own = SourceFor(*learner) == TimeLimitSource::kGuardian &&
                   learner->student && learner->student->own_limit;
  status.Set("paused", false);
  status.Set("source", SourceName(SourceFor(*learner)));
  status.Set("active", limit > 0);
  status.Set("limitMinutes", limit);
  status.Set("extraMinutes", bucket.day.extra_minutes);
  status.Set("usedMinutes", std::min(bucket.day.used_seconds / 60, 1440));
  // Rounded up, so "1 minute left" shows until the time is up.
  status.Set("remainingMinutes", limit > 0 ? (remaining + 59) / 60 : 0);
  status.Set("timeUp", limit > 0 && remaining == 0);
  status.Set("weekdayMinutes", own ? learner->student->weekday_minutes
                                   : config_.weekday_minutes);
  status.Set("weekendMinutes", own ? learner->student->weekend_minutes
                                   : config_.weekend_minutes);
  status.Set("ownLimit", own);
  status.Set("canAddTime", CanAddTime());
  return status;
}

}  // namespace khoj
