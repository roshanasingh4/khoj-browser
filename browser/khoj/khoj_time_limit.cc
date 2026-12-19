// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_time_limit.h"

#include <algorithm>
#include <map>
#include <optional>
#include <utility>

#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/khoj/khoj_blocked_page.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "chrome/browser/khoj/khoj_site_rules.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/win/registry.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "base/functional/callback_helpers.h"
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

base::FilePath DayFile() {
  const base::FilePath dir = GuardianDir();
  return dir.empty() ? base::FilePath() : dir.Append(kFileName);
}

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

TimeLimitDay ReadDay() {
  TimeLimitDay day;
  const base::FilePath file = DayFile();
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

void WriteDay(TimeLimitDay day) {
  const base::FilePath file = DayFile();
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

TimeLimit::TimeLimit()
    : file_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {}

TimeLimit::~TimeLimit() = default;

void TimeLimit::Start() {
  Reload();
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ReadDay),
      base::BindOnce(&TimeLimit::OnDayRead, weak_factory_.GetWeakPtr()));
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

void TimeLimit::OnDayRead(TimeLimitDay day) {
  day_loaded_ = true;
  RollOver();
  if (day.date != today_.date) {
    return;  // An earlier day: start afresh.
  }
  // Time counted before the file was read is added to the saved total.
  today_.used_seconds = std::min(today_.used_seconds + day.used_seconds, 86400);
  today_.extra_minutes = std::max(today_.extra_minutes, day.extra_minutes);
  today_.heads_up_shown = today_.heads_up_shown || day.heads_up_shown;
  dirty_ = true;
}

void TimeLimit::Flush() {
  if (!dirty_ || !day_loaded_) {
    return;
  }
  dirty_ = false;
  file_runner_->PostTask(FROM_HERE, base::BindOnce(&WriteDay, today_));
}

void TimeLimit::RollOver() {
  const std::string date = LocalDateString(base::Time::Now());
  if (today_.date == date) {
    return;
  }
  today_ = TimeLimitDay();
  today_.date = date;
  dirty_ = true;
}

int TimeLimit::TodayLimitMinutes() const {
  if (!config_loaded_ || (config_.source != TimeLimitSource::kGuardian &&
                          config_.source != TimeLimitSource::kSchool)) {
    return 0;
  }
  const int base_minutes = IsWeekend(base::Time::Now())
                               ? config_.weekend_minutes
                               : config_.weekday_minutes;
  return base_minutes > 0 ? base_minutes + today_.extra_minutes : 0;
}

int TimeLimit::RemainingSeconds() const {
  return std::max(0, TodayLimitMinutes() * 60 - today_.used_seconds);
}

bool TimeLimit::IsTimeUp() {
  RollOver();
  return TodayLimitMinutes() > 0 && RemainingSeconds() == 0;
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
  RollOver();
  if (TodayLimitMinutes() == 0) {
    return;
  }
  if (RemainingSeconds() > 0) {
    today_.used_seconds += static_cast<int>(tick.InSeconds());
    dirty_ = true;
  }
  if (RemainingSeconds() == 0) {
    // Time's up: the page on screen makes way for the block page. The
    // address stays in memory in this tab only, for "Open the site" after
    // the guardian adds time.
    OpenBlockedPage(contents, url, BlockReason::kTimeLimit);
    return;
  }
  if (!today_.heads_up_shown &&
      RemainingSeconds() <= kTimeLimitHeadsUpMinutes * 60) {
    today_.heads_up_shown = true;
    dirty_ = true;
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
  RollOver();
  return config_loaded_ && config_.source == TimeLimitSource::kGuardian &&
         TodayLimitMinutes() > 0 &&
         today_.extra_minutes < kMaxExtraMinutesPerDay;
}

bool TimeLimit::AddTime(int minutes) {
  if ((minutes != 15 && minutes != 30 && minutes != 60) || !CanAddTime()) {
    return false;
  }
  // Extra time counts from the time already used, so time that ran over
  // (up to one tick) is not lost.
  const int limit_seconds = TodayLimitMinutes() * 60;
  if (today_.used_seconds > limit_seconds) {
    today_.used_seconds = limit_seconds;
  }
  today_.extra_minutes =
      std::min(today_.extra_minutes + minutes, kMaxExtraMinutesPerDay);
  // Another heads-up near the end of the extra time.
  today_.heads_up_shown =
      RemainingSeconds() <= kTimeLimitHeadsUpMinutes * 60;
  dirty_ = true;
  Flush();
  return true;
}

base::DictValue TimeLimit::GetStatus() {
  RollOver();
  const int limit = TodayLimitMinutes();
  const int remaining = RemainingSeconds();
  base::DictValue status;
  status.Set("source", SourceName(config_loaded_ ? config_.source
                                                 : TimeLimitSource::kNone));
  status.Set("active", limit > 0);
  status.Set("weekend", IsWeekend(base::Time::Now()));
  status.Set("limitMinutes", limit);
  status.Set("extraMinutes", today_.extra_minutes);
  status.Set("usedMinutes", std::min(today_.used_seconds / 60, 1440));
  // Rounded up, so "1 minute left" shows until the time is up.
  status.Set("remainingMinutes", limit > 0 ? (remaining + 59) / 60 : 0);
  status.Set("timeUp", limit > 0 && remaining == 0);
  status.Set("weekdayMinutes", config_.weekday_minutes);
  status.Set("weekendMinutes", config_.weekend_minutes);
  status.Set("canAddTime", CanAddTime());
  return status;
}

}  // namespace khoj
