// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_eye_care.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/hash/hash.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/khoj/khoj_classroom.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_strings.h"
#include "chrome/browser/khoj/khoj_students.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/web_contents.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/messages/android/message_dispatcher_bridge.h"
#include "components/messages/android/message_enums.h"
#include "components/messages/android/message_wrapper.h"
#else
#include "base/functional/callback_helpers.h"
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
constexpr size_t kMaxFileBytes = 64 * 1024;
constexpr base::TimeDelta kSaveInterval = base::Minutes(1);
constexpr base::FilePath::CharType kFileName[] =
    FILE_PATH_LITERAL("eye-care.json");
// The device's entry, used with no students and by the first student.
constexpr char kDeviceKey[] = "device";

#if !BUILDFLAG(IS_ANDROID)
constexpr char kBreakId[] = "khoj.eye_care.break";
constexpr char kTwentyId[] = "khoj.eye_care.twenty";
#endif

base::FilePath DataFile() {
  const base::FilePath dir = GuardianDir();
  return dir.empty() ? base::FilePath() : dir.Append(kFileName);
}

// File functions: run on the file sequence only.

std::map<std::string, EyeCareLearner> ReadLearners() {
  std::map<std::string, EyeCareLearner> learners;
  const base::FilePath file = DataFile();
  std::string json;
  if (file.empty() ||
      !base::ReadFileToStringWithMaxSize(file, &json, kMaxFileBytes)) {
    return learners;
  }
  std::optional<base::DictValue> data =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!data || data->FindInt("version") != kFormatVersion) {
    return learners;
  }
  if (const base::DictValue* all = data->FindDict("learners")) {
    for (const auto [key, value] : *all) {
      if (value.is_dict()) {
        learners[key] = EyeCareLearnerFromDict(value.GetDict());
      }
    }
  }
  return learners;
}

void WriteLearners(base::DictValue learners) {
  const base::FilePath file = DataFile();
  if (file.empty()) {
    return;
  }
  if (learners.empty()) {
    base::DeleteFile(file);
    return;
  }
  base::DictValue data;
  data.Set("version", kFormatVersion);
  data.Set("learners", std::move(learners));
  std::optional<std::string> json = base::WriteJson(data);
  if (json && base::CreateDirectory(file.DirName())) {
    base::ImportantFileWriter::WriteFileAtomically(file, *json);
  }
}

EyeCareDefaults ReadDefaults() {
  EyeCareDefaults defaults;
  const GuardianState guardian = LoadGuardianState(GuardianDir());
  // Like every guardian setting, the default applies only while a PIN is
  // set.
  if (guardian.has_pin) {
    defaults.break_minutes = guardian.settings.eye_break_minutes;
    defaults.locked = guardian.settings.eye_break_locked &&
                      defaults.break_minutes > 0;
  }
  return defaults;
}

std::string Today() {
  return LocalDateString(base::Time::Now());
}

int ToMinutes(int seconds) {
  return seconds / 60;
}

}  // namespace

struct EyeCare::Loaded {
  EyeCareDefaults defaults;
  std::map<std::string, EyeCareLearner> learners;
};

bool IsValidEyeBreakMinutes(int minutes) {
  return minutes == 0 || minutes == 30 || minutes == 45 || minutes == 60;
}

double EyeZoomFactorForLevel(double zoom_level) {
  return std::pow(1.2, zoom_level);
}

EyeCareLearner::EyeCareLearner() = default;
EyeCareLearner::EyeCareLearner(const EyeCareLearner&) = default;
EyeCareLearner& EyeCareLearner::operator=(const EyeCareLearner&) = default;
EyeCareLearner::~EyeCareLearner() = default;

base::DictValue EyeCareLearnerToDict(const EyeCareLearner& learner) {
  base::DictValue dict;
  if (learner.break_minutes >= 0) {
    dict.Set("breakMinutes", learner.break_minutes);
  }
  dict.Set("twenty", learner.twenty);
  dict.Set("date", learner.date);
  dict.Set("longestSeconds", learner.longest_seconds);
  dict.Set("breaks", learner.breaks);
  if (!learner.zoom_date.empty()) {
    dict.Set("zoomDate", learner.zoom_date);
    base::ListValue sites;
    for (uint32_t hash : learner.zoom_sites) {
      // JSON numbers: kept as a non-negative double.
      sites.Append(static_cast<double>(hash));
    }
    dict.Set("zoomSites", std::move(sites));
  }
  base::ListValue days;
  for (const std::string& day : learner.zoom_days) {
    days.Append(day);
  }
  dict.Set("zoomDays", std::move(days));
  if (!learner.check_hidden_until.empty()) {
    dict.Set("checkHiddenUntil", learner.check_hidden_until);
  }
  return dict;
}

EyeCareLearner EyeCareLearnerFromDict(const base::DictValue& dict) {
  EyeCareLearner learner;
  const int minutes = dict.FindInt("breakMinutes").value_or(-1);
  learner.break_minutes = IsValidEyeBreakMinutes(minutes) ? minutes : -1;
  learner.twenty = dict.FindBool("twenty").value_or(false);
  auto string = [&](const char* key) {
    const std::string* value = dict.FindString(key);
    // Dates only: YYYY-MM-DD.
    return value && value->size() == 10 ? *value : std::string();
  };
  learner.date = string("date");
  learner.longest_seconds =
      std::clamp(dict.FindInt("longestSeconds").value_or(0), 0, 86400);
  learner.breaks = std::clamp(dict.FindInt("breaks").value_or(0), 0, 1000);
  learner.zoom_date = string("zoomDate");
  if (const base::ListValue* sites = dict.FindList("zoomSites")) {
    for (const base::Value& site : *sites) {
      const std::optional<double> hash = site.GetIfDouble();
      if (hash && *hash >= 0 && *hash <= 4294967295.0 &&
          static_cast<int>(learner.zoom_sites.size()) < kEyeZoomSitesPerDay) {
        learner.zoom_sites.push_back(static_cast<uint32_t>(*hash));
      }
    }
  }
  if (const base::ListValue* days = dict.FindList("zoomDays")) {
    for (const base::Value& day : *days) {
      if (day.is_string() && day.GetString().size() == 10 &&
          static_cast<int>(learner.zoom_days.size()) < kEyeZoomWindowDays) {
        learner.zoom_days.push_back(day.GetString());
      }
    }
  }
  learner.check_hidden_until = string("checkHiddenUntil");
  return learner;
}

bool EyeCheckDue(const EyeCareLearner& learner, const std::string& today) {
  if (!learner.check_hidden_until.empty() &&
      today < learner.check_hidden_until) {
    return false;
  }
  return static_cast<int>(learner.zoom_days.size()) >= kEyeZoomDaysNeeded;
}

int EffectiveEyeBreakMinutes(const EyeCareLearner& learner,
                             const EyeCareDefaults& defaults) {
  int minutes = learner.break_minutes >= 0 ? learner.break_minutes
                                            : defaults.break_minutes;
  if (!IsValidEyeBreakMinutes(minutes)) {
    minutes = kDefaultEyeBreakMinutes;
  }
  if (minutes == 0 && defaults.locked) {
    minutes = defaults.break_minutes;
  }
  return minutes;
}

EyeCare::EyeCare()
    : file_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {}

EyeCare::~EyeCare() {
#if BUILDFLAG(IS_ANDROID)
  if (message_ && message_->is_in_queue()) {
    messages::MessageDispatcherBridge::Get()->DismissMessage(
        message_.get(), messages::DismissReason::DISMISSED_BY_FEATURE);
  }
#endif
}

void EyeCare::Start() {
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce([] {
        auto loaded = std::make_unique<Loaded>();
        loaded->defaults = ReadDefaults();
        loaded->learners = ReadLearners();
        return loaded;
      }),
      base::BindOnce(&EyeCare::OnLoaded, weak_factory_.GetWeakPtr()));
  save_timer_.Start(
      FROM_HERE, kSaveInterval,
      base::BindRepeating(&EyeCare::Flush, base::Unretained(this)));
}

void EyeCare::OnLoaded(std::unique_ptr<Loaded> loaded) {
  defaults_ = loaded->defaults;
  // Choices made before the file was read (unlikely) win.
  for (auto& [key, learner] : loaded->learners) {
    learners_.emplace(key, std::move(learner));
  }
  loaded_ = true;
}

void EyeCare::Reload() {
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ReadDefaults),
      base::BindOnce(&EyeCare::OnDefaultsRead, weak_factory_.GetWeakPtr()));
}

void EyeCare::OnDefaultsRead(EyeCareDefaults defaults) {
  defaults_ = defaults;
  // The next reminder follows the new length.
  next_break_at_ = 0;
}

void EyeCare::Save() {
  if (!loaded_) {
    return;
  }
  base::DictValue all;
  for (const auto& [key, learner] : learners_) {
    all.Set(key, EyeCareLearnerToDict(learner));
  }
  dirty_ = false;
  file_runner_->PostTask(FROM_HERE,
                         base::BindOnce(&WriteLearners, std::move(all)));
}

void EyeCare::Flush() {
  if (dirty_) {
    Save();
  }
}

std::optional<std::string> EyeCare::ActiveKey() const {
  Students* students = GetStudents();
  if (!students->loaded()) {
    return std::nullopt;
  }
  switch (students->active()) {
    case ActiveLearner::kDevice:
      return std::string(kDeviceKey);
    case ActiveLearner::kStudent: {
      const Student* student = students->active_student();
      if (!student) {
        return std::nullopt;
      }
      // The first student keeps the device's data, as with learning time.
      return student->legacy ? std::string(kDeviceKey) : student->id;
    }
    case ActiveLearner::kNobody:
    case ActiveLearner::kGuardian:
      return std::nullopt;
  }
  return std::nullopt;
}

EyeCareLearner& EyeCare::Entry(const std::string& key) {
  EyeCareLearner& learner = learners_[key];
  RollOver(learner);
  return learner;
}

void EyeCare::RollOver(EyeCareLearner& learner) {
  const std::string today = Today();
  if (learner.date != today) {
    learner.date = today;
    learner.longest_seconds = 0;
    learner.breaks = 0;
    dirty_ = true;
  }
  if (!learner.zoom_date.empty() && learner.zoom_date != today) {
    learner.zoom_date.clear();
    learner.zoom_sites.clear();
    dirty_ = true;
  }
  // Zoomed days older than the window are forgotten. Dates sort as strings.
  const std::string oldest =
      LocalDateString(base::Time::Now() - base::Days(kEyeZoomWindowDays - 1));
  const size_t before = learner.zoom_days.size();
  std::erase_if(learner.zoom_days,
                [&](const std::string& day) { return day < oldest; });
  if (learner.zoom_days.size() != before) {
    dirty_ = true;
  }
}

void EyeCare::ResetStretch() {
  stretch_key_.clear();
  stretch_seconds_ = 0;
  last_tick_ = base::TimeTicks();
  next_break_at_ = 0;
  next_twenty_at_ = 0;
  snoozed_ = false;
}

void EyeCare::OnTick(content::WebContents* contents, base::TimeDelta tick) {
  // Nothing interrupts a lesson or school time (khoj_classroom.h).
  ClassroomClient* classroom = GetClassroom();
  const bool in_class = classroom && classroom->Current().has_value();
  Count(contents, tick, in_class);
}

void EyeCare::OnQuietTick(base::TimeDelta tick) {
  Count(nullptr, tick, /*quiet=*/true);
}

void EyeCare::Count(content::WebContents* contents,
                    base::TimeDelta tick,
                    bool quiet) {
  if (!loaded_) {
    return;
  }
  const std::optional<std::string> key = ActiveKey();
  if (!key) {
    ResetStretch();
    return;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  if (*key != stretch_key_) {
    ResetStretch();
    stretch_key_ = *key;
  } else if (!last_tick_.is_null() &&
             now - last_tick_ >= base::Minutes(kEyeRestMinutes)) {
    // 5 minutes without a tick: a break. Only a real stretch before it
    // counts, so a short look at the screen is not a break of its own.
    if (stretch_seconds_ >= kEyeMinStretchMinutes * 60) {
      ++Entry(stretch_key_).breaks;
      dirty_ = true;
    }
    ResetStretch();
    stretch_key_ = *key;
  }
  last_tick_ = now;
  stretch_seconds_ += static_cast<int>(tick.InSeconds());

  EyeCareLearner& learner = Entry(*key);
  if (stretch_seconds_ > learner.longest_seconds) {
    learner.longest_seconds = stretch_seconds_;
    dirty_ = true;
  }
  if (contents) {
    NoteZoom(contents, learner);
  }
  if (quiet || !contents) {
    return;
  }

  bool shown = false;
  const int break_minutes = EffectiveEyeBreakMinutes(learner, defaults_);
  if (break_minutes > 0) {
    if (next_break_at_ == 0) {
      next_break_at_ = std::max(break_minutes * 60, stretch_seconds_ + 60);
    }
    if (stretch_seconds_ >= next_break_at_) {
      Show(contents, Kind::kBreak, /*offer_snooze=*/!snoozed_);
      // Still no break: again after another full stretch.
      next_break_at_ = stretch_seconds_ + break_minutes * 60;
      shown = true;
    }
  }
  if (learner.twenty) {
    if (next_twenty_at_ == 0) {
      next_twenty_at_ = kEyeTwentyMinutes * 60;
    }
    if (stretch_seconds_ >= next_twenty_at_) {
      if (!shown) {
        Show(contents, Kind::kTwenty, /*offer_snooze=*/false);
      }
      next_twenty_at_ = stretch_seconds_ + kEyeTwentyMinutes * 60;
    }
  }
}

void EyeCare::NoteZoom(content::WebContents* contents,
                       EyeCareLearner& learner) {
  const GURL url = contents->GetLastCommittedURL();
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return;
  }
  const double factor =
      EyeZoomFactorForLevel(content::HostZoomMap::GetZoomLevel(contents));
  if (factor <= kEyeZoomFactor + 0.001) {
    return;
  }
  const std::string today = Today();
  if (std::ranges::contains(learner.zoom_days, today)) {
    return;  // Today already counts.
  }
  std::string site = net::registry_controlled_domains::GetDomainAndRegistry(
      url, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  if (site.empty()) {
    site = url.host();
  }
  // Only a hash of the site is kept, for today only, to count different
  // sites.
  const uint32_t hash = base::PersistentHash(site);
  learner.zoom_date = today;
  if (!std::ranges::contains(learner.zoom_sites, hash)) {
    learner.zoom_sites.push_back(hash);
    dirty_ = true;
  }
  if (static_cast<int>(learner.zoom_sites.size()) >= kEyeZoomSitesPerDay) {
    learner.zoom_days.push_back(today);
    learner.zoom_sites.clear();
    dirty_ = true;
  }
}

void EyeCare::ForgetStudent(const std::string& student_id) {
  if (learners_.erase(student_id) > 0) {
    Save();
  }
  if (stretch_key_ == student_id) {
    ResetStretch();
  }
}

base::DictValue EyeCare::GetStatus() {
  base::DictValue status;
  const std::optional<std::string> key = ActiveKey();
  status.Set("available", loaded_ && key.has_value());
  status.Set("locked", defaults_.locked);
  status.Set("defaultMinutes", defaults_.break_minutes);
  if (!loaded_ || !key) {
    return status;
  }
  EyeCareLearner& learner = Entry(*key);
  status.Set("breakMinutes", EffectiveEyeBreakMinutes(learner, defaults_));
  status.Set("twenty", learner.twenty);
  status.Set("longestMinutes", ToMinutes(learner.longest_seconds));
  status.Set("breaks", learner.breaks);
  status.Set("currentMinutes",
             *key == stretch_key_ ? ToMinutes(stretch_seconds_) : 0);
  status.Set("eyeCheck", EyeCheckDue(learner, Today()));
  return status;
}

bool EyeCare::SetChoices(int break_minutes, bool twenty) {
  const std::optional<std::string> key = ActiveKey();
  if (!loaded_ || !key || !IsValidEyeBreakMinutes(break_minutes) ||
      (break_minutes == 0 && defaults_.locked)) {
    return false;
  }
  EyeCareLearner& learner = Entry(*key);
  learner.break_minutes = break_minutes;
  learner.twenty = twenty;
  if (*key == stretch_key_) {
    next_break_at_ = 0;
    next_twenty_at_ = 0;
  }
  Save();
  return true;
}

void EyeCare::HideEyeCheck() {
  const std::optional<std::string> key = ActiveKey();
  if (!loaded_ || !key) {
    return;
  }
  EyeCareLearner& learner = Entry(*key);
  learner.check_hidden_until =
      LocalDateString(base::Time::Now() + base::Days(kEyeCheckHideDays));
  // It comes back only if the signal is seen again after that.
  learner.zoom_days.clear();
  learner.zoom_sites.clear();
  learner.zoom_date.clear();
  Save();
}

void EyeCare::Snooze() {
  snoozed_ = true;
  next_break_at_ = stretch_seconds_ + kEyeBreakSnoozeMinutes * 60;
}

void EyeCare::Show(content::WebContents* contents,
                   Kind kind,
                   bool offer_snooze) {
  const std::map<std::string, std::string> strings =
      LocalizedStrings(kBrowserStrings);
  const bool is_break = kind == Kind::kBreak;
  const std::u16string title = base::UTF8ToUTF16(
      strings.at(is_break ? "eyeBreakTitle" : "eyeTwentyTitle"));
  const std::u16string text = base::UTF8ToUTF16(
      strings.at(is_break ? "eyeBreakText" : "eyeTwentyText"));
#if BUILDFLAG(IS_ANDROID)
  // One of Chromium's messages at the top of the tab: it closes on its own
  // or with a swipe and never blocks the page.
  messages::MessageDispatcherBridge* bridge =
      messages::MessageDispatcherBridge::Get();
  if (!bridge->IsMessagesEnabledForEmbedder()) {
    return;
  }
  if (message_) {
    // Runs OnMessageDismissed, which deletes it.
    bridge->DismissMessage(message_.get(),
                           messages::DismissReason::DISMISSED_BY_FEATURE);
  }
  message_ = std::make_unique<messages::MessageWrapper>(
      messages::MessageIdentifier::KHOJ_EYE_CARE,
      base::BindOnce(&EyeCare::OnMessageAction, weak_factory_.GetWeakPtr(),
                     offer_snooze),
      base::BindOnce(&EyeCare::OnMessageDismissed,
                     weak_factory_.GetWeakPtr()));
  message_->SetTitle(title);
  message_->SetDescription(text);
  message_->SetPrimaryButtonText(base::UTF8ToUTF16(
      strings.at(offer_snooze ? "eyeBreakSnooze" : "eyeBreakOk")));
  if (!bridge->EnqueueMessage(message_.get(), contents,
                              messages::MessageScopeType::WEB_CONTENTS,
                              messages::MessagePriority::kNormal)) {
    message_.reset();
  }
#else
  Profile* profile =
      Profile::FromBrowserContext(contents->GetBrowserContext());
  NotificationDisplayService* service =
      profile ? NotificationDisplayServiceFactory::GetForProfile(profile)
              : nullptr;
  if (!service) {
    return;
  }
  // As the time limit's heads-up (khoj_time_limit.cc): a transient
  // notification, shown by Chromium itself as a small pop-up that closes on
  // its own. It needs no permission and is not shown by the operating
  // system.
  const char* id = is_break ? kBreakId : kTwentyId;
  message_center::RichNotificationData data;
  data.silent = true;
  if (offer_snooze) {
    data.buttons.emplace_back(
        base::UTF8ToUTF16(strings.at("eyeBreakSnooze")));
  }
  message_center::Notification notification(
      message_center::NOTIFICATION_TYPE_SIMPLE, id, title, text,
      ui::ImageModel(), base::UTF8ToUTF16(strings.at("toolbarButton")),
      GURL(),
      message_center::NotifierId(message_center::NotifierType::SYSTEM_COMPONENT,
                                 id),
      data,
      base::MakeRefCounted<message_center::HandleNotificationClickDelegate>(
          base::BindRepeating(
              [](base::WeakPtr<EyeCare> eye_care,
                 std::optional<int> button_index) {
                // The only button is "Remind me in 10 minutes".
                if (eye_care && button_index.has_value()) {
                  eye_care->Snooze();
                }
              },
              weak_factory_.GetWeakPtr())));
  service->Display(NotificationHandler::Type::TRANSIENT, notification,
                   /*metadata=*/nullptr);
#endif
}

#if BUILDFLAG(IS_ANDROID)
void EyeCare::OnMessageAction(bool snooze) {
  if (snooze) {
    Snooze();
  }
}

void EyeCare::OnMessageDismissed(messages::DismissReason reason) {
  message_.reset();
}
#endif

}  // namespace khoj
