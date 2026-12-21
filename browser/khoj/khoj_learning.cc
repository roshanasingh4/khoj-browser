// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_learning.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/files/important_file_writer.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/stringprintf.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/khoj/khoj_classifier.h"
#include "chrome/browser/khoj/khoj_classroom.h"
#include "chrome/browser/khoj/khoj_exam.h"
#include "chrome/browser/khoj/khoj_eye_care.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_students.h"
#include "chrome/browser/khoj/khoj_time_limit.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/idle/idle.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "content/public/browser/visibility.h"
#else
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "components/tabs/public/tab_interface.h"
#endif

namespace khoj {

namespace {

constexpr base::TimeDelta kTick = base::Seconds(15);
constexpr base::TimeDelta kFlushInterval = base::Minutes(5);
#if !BUILDFLAG(IS_ANDROID)
constexpr int kIdleSeconds = 90;
#endif
constexpr int kKeepDays = 90;
constexpr int kFormatVersion = 1;
constexpr size_t kMaxFileBytes = 8 * 1024 * 1024;
constexpr size_t kMaxSites = 30;
constexpr size_t kMaxTopics = 12;

constexpr base::FilePath::CharType kDirName[] =
    FILE_PATH_LITERAL("Khoj Learning");
constexpr base::FilePath::CharType kFileName[] =
    FILE_PATH_LITERAL("learning.json");

constexpr char kSubjectPrefix[] = "s:";
constexpr char kTopicPrefix[] = "t:";


base::DictValue EmptyData() {
  base::DictValue data;
  data.Set("version", kFormatVersion);
  data.Set("days", base::DictValue());
  data.Set("overrides", base::DictValue());
  return data;
}

// File functions: run on the file sequence only.

base::DictValue ReadData(const base::FilePath& file) {
  std::string json;
  if (!base::ReadFileToStringWithMaxSize(file, &json, kMaxFileBytes)) {
    return EmptyData();
  }
  std::optional<base::DictValue> data =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!data || data->FindInt("version") != kFormatVersion ||
      !data->FindDict("days") || !data->FindDict("overrides")) {
    return EmptyData();
  }
  return std::move(*data);
}

bool WriteData(const base::FilePath& file, const base::DictValue& data) {
  std::optional<std::string> json = base::WriteJson(data);
  return json && base::CreateDirectory(file.DirName()) &&
         base::ImportantFileWriter::WriteFileAtomically(file, *json);
}

// Drops days older than kKeepDays. Dates sort as strings.
void Prune(base::DictValue& data) {
  base::DictValue* days = data.FindDict("days");
  const std::string oldest =
      LocalDateString(base::Time::Now() - base::Days(kKeepDays));
  std::vector<std::string> old;
  for (const auto [date, value] : *days) {
    if (date < oldest) {
      old.push_back(date);
    }
  }
  for (const std::string& date : old) {
    days->Remove(date);
  }
}

// The effective subject of a site: the override, or the subject with the
// most seconds. Returns empty when the site does not count.
std::string SiteSubject(const base::DictValue& keys,
                        const std::string* override_value) {
  if (override_value) {
    return *override_value == kNotLearning ? std::string() : *override_value;
  }
  std::string best;
  int best_seconds = 0;
  for (const auto [key, value] : keys) {
    if (key.starts_with(kSubjectPrefix) && value.is_int() &&
        value.GetInt() > best_seconds) {
      best = key.substr(2);
      best_seconds = value.GetInt();
    }
  }
  return best;
}

// Adds one site's seconds for one day into per-subject and per-topic totals,
// applying the student's override for the site.
void AddSite(const base::DictValue& keys,
             const std::string* override_value,
             std::map<std::string, int>& subjects,
             std::map<std::string, int>* topics) {
  if (override_value && *override_value == kNotLearning) {
    return;
  }
  for (const auto [key, value] : keys) {
    if (!value.is_int() || value.GetInt() <= 0) {
      continue;
    }
    if (key.starts_with(kSubjectPrefix)) {
      const std::string subject = override_value ? *override_value
                                                 : key.substr(2);
      subjects[subject] += value.GetInt();
    } else if (topics && key.starts_with(kTopicPrefix)) {
      const std::string topic = key.substr(2);
      // With an override, keep only topics of the chosen subject.
      if (!override_value || topic.starts_with(*override_value + ".")) {
        (*topics)[topic] += value.GetInt();
      }
    }
  }
}

int ToMinutes(int seconds) {
  return (seconds + 30) / 60;
}

template <typename Map>
std::vector<std::pair<std::string, int>> SortedByValue(const Map& map) {
  std::vector<std::pair<std::string, int>> out(map.begin(), map.end());
  std::ranges::stable_sort(out, [](const auto& a, const auto& b) {
    return a.second > b.second;
  });
  return out;
}

base::DictValue BuildSummary(const base::DictValue& data, int days) {
  const base::DictValue& all_days = *data.FindDict("days");
  const base::DictValue& overrides = *data.FindDict("overrides");

  std::map<std::string, int> subjects;
  std::map<std::string, int> topics;
  std::map<std::string, int> site_seconds;
  std::map<std::string, std::map<std::string, int>> site_auto;
  base::ListValue daily;
  int total = 0;

  const base::Time now = base::Time::Now();
  for (int i = days - 1; i >= 0; --i) {
    const std::string date = LocalDateString(now - base::Days(i));
    int day_seconds = 0;
    const base::DictValue* day = all_days.FindDict(date);
    const base::DictValue* sites = day ? day->FindDict("sites") : nullptr;
    if (sites) {
      for (const auto [domain, value] : *sites) {
        const base::DictValue* keys = value.GetIfDict();
        if (!keys) {
          continue;
        }
        const std::string* override_value = overrides.FindString(domain);
        std::map<std::string, int> day_subjects;
        AddSite(*keys, override_value, day_subjects, &topics);
        int seconds = 0;
        for (const auto& [subject, s] : day_subjects) {
          subjects[subject] += s;
          seconds += s;
        }
        day_seconds += seconds;
        // Sites the student marked as not learning are still listed, so the
        // correction can be undone.
        std::map<std::string, int> auto_subjects;
        AddSite(*keys, nullptr, auto_subjects, nullptr);
        for (const auto& [subject, s] : auto_subjects) {
          site_auto[domain][subject] += s;
          site_seconds[domain] += s;
        }
      }
    }
    total += day_seconds;
    base::DictValue entry;
    entry.Set("date", date);
    entry.Set("minutes", ToMinutes(day_seconds));
    daily.Append(std::move(entry));
  }

  base::ListValue subject_list;
  for (const auto& [id, seconds] : SortedByValue(subjects)) {
    if (ToMinutes(seconds) <= 0) {
      continue;
    }
    base::DictValue entry;
    entry.Set("id", id);
    entry.Set("label", SubjectLabel(id));
    entry.Set("minutes", ToMinutes(seconds));
    subject_list.Append(std::move(entry));
  }

  base::ListValue topic_list;
  for (const auto& [id, seconds] : SortedByValue(topics)) {
    if (topic_list.size() >= kMaxTopics || ToMinutes(seconds) <= 0) {
      break;
    }
    const std::string label = TopicLabel(id);
    if (label.empty()) {
      continue;
    }
    base::DictValue entry;
    entry.Set("id", id);
    entry.Set("label", label);
    entry.Set("subjectLabel", SubjectLabel(id.substr(0, id.find('.'))));
    entry.Set("minutes", ToMinutes(seconds));
    topic_list.Append(std::move(entry));
  }

  base::ListValue site_list;
  for (const auto& [domain, seconds] : SortedByValue(site_seconds)) {
    if (site_list.size() >= kMaxSites) {
      break;
    }
    const std::string* override_value = overrides.FindString(domain);
    std::string auto_subject;
    int best = 0;
    for (const auto& [subject, s] : site_auto[domain]) {
      if (s > best) {
        auto_subject = subject;
        best = s;
      }
    }
    base::DictValue entry;
    entry.Set("domain", domain);
    entry.Set("minutes", ToMinutes(seconds));
    entry.Set("autoSubject", auto_subject);
    entry.Set("autoSubjectLabel", SubjectLabel(auto_subject));
    entry.Set("override", override_value ? *override_value : std::string());
    site_list.Append(std::move(entry));
  }

  base::ListValue options;
  for (const std::string& id : SubjectIds()) {
    base::DictValue option;
    option.Set("id", id);
    option.Set("label", SubjectLabel(id));
    options.Append(std::move(option));
  }

  base::DictValue summary;
  summary.Set("days", days);
  summary.Set("totalMinutes", ToMinutes(total));
  summary.Set("daily", std::move(daily));
  summary.Set("subjects", std::move(subject_list));
  summary.Set("topics", std::move(topic_list));
  summary.Set("sites", std::move(site_list));
  summary.Set("subjectOptions", std::move(options));
  return summary;
}

DayTotals TotalsForDate(const base::DictValue& data, const std::string& date) {
  DayTotals totals;
  totals.date = date;
  const base::DictValue* day = data.FindDict("days")->FindDict(date);
  if (!day) {
    return totals;
  }
  totals.blocked = day->FindInt("blocked").value_or(0);
  const base::DictValue& overrides = *data.FindDict("overrides");
  std::map<std::string, int> seconds;
  if (const base::DictValue* sites = day->FindDict("sites")) {
    for (const auto [domain, value] : *sites) {
      if (const base::DictValue* keys = value.GetIfDict()) {
        AddSite(*keys, overrides.FindString(domain), seconds, nullptr);
      }
    }
  }
  for (const auto& [subject, s] : seconds) {
    if (IsSubjectId(subject) && ToMinutes(s) > 0) {
      totals.minutes[subject] = std::min(ToMinutes(s), 1440);
    }
  }
  return totals;
}

}  // namespace

DayTotals::DayTotals() = default;
DayTotals::DayTotals(const DayTotals&) = default;
DayTotals& DayTotals::operator=(const DayTotals&) = default;
DayTotals::~DayTotals() = default;

LearningTracker::Pending::Pending() = default;
LearningTracker::Pending::Pending(const Pending&) = default;
LearningTracker::Pending& LearningTracker::Pending::operator=(
    const Pending&) = default;
LearningTracker::Pending::~Pending() = default;

base::FilePath LearningDataFile(const base::FilePath& profile_dir,
                                std::string_view student_id) {
  const base::FilePath dir = profile_dir.Append(kDirName);
  if (student_id.empty()) {
    return dir.Append(kFileName);
  }
  return dir.AppendASCII(std::string("learning-") + std::string(student_id) +
                         ".json");
}

std::string LocalDateString(base::Time time) {
  base::Time::Exploded exploded;
  time.LocalExplode(&exploded);
  return base::StringPrintf("%04d-%02d-%02d", exploded.year, exploded.month,
                            exploded.day_of_month);
}

LearningTracker::LearningTracker()
    : file_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {}

LearningTracker::~LearningTracker() = default;

void LearningTracker::Start() {
  tick_timer_.Start(FROM_HERE, kTick,
                    base::BindRepeating(&LearningTracker::Tick,
                                        base::Unretained(this)));
  flush_timer_.Start(FROM_HERE, kFlushInterval,
                     base::BindRepeating(&LearningTracker::Flush,
                                         base::Unretained(this)));
}

#if BUILDFLAG(IS_ANDROID)
namespace {

// The tab on screen: the selected tab of the visible, non-incognito tab
// model. Its WebContents is hidden while Khoj is in the background or the
// screen is off.
content::WebContents* VisibleAndroidTab() {
  content::WebContents* found = nullptr;
  TabModelList::ForEachAll([&found](TabModel* model) {
    if (!model->IsActiveModel() || model->IsOffTheRecord()) {
      return true;
    }
    content::WebContents* contents = model->GetActiveWebContents();
    if (contents &&
        contents->GetVisibility() == content::Visibility::VISIBLE) {
      found = contents;
      return false;
    }
    return true;
  });
  return found;
}

}  // namespace
#endif  // BUILDFLAG(IS_ANDROID)

void LearningTracker::Tick() {
  // During an exam neither learning time nor the daily time limit counts
  // (khoj_exam.h).
  if (GetExamMode()->active()) {
    // The stretch of screen time goes on, but no break reminder interrupts
    // the exam (khoj_eye_care.h).
    if (EyeCare* eye_care = GetEyeCare()) {
      eye_care->OnQuietTick(kTick);
    }
    return;
  }
#if BUILDFLAG(IS_ANDROID)
  content::WebContents* contents = VisibleAndroidTab();
  if (!contents) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(contents->GetBrowserContext());
  if (!profile || profile->IsOffTheRecord() || profile->IsGuestSession()) {
    return;
  }
  // On a phone, a visible tab means the student has Khoj open on screen.
  if (ui::CheckIdleStateIsLocked()) {
    return;
  }
#else
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->GetActiveBrowser();
  if (!browser || browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return;
  }
  Profile* profile = browser->GetProfile();
  if (!profile || profile->IsOffTheRecord() || profile->IsGuestSession()) {
    return;
  }
  tabs::TabInterface* tab = browser->GetActiveTabInterface();
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  if (!contents) {
    return;
  }
  const bool present = ui::CalculateIdleTime() < kIdleSeconds;
  if (!(present || contents->IsCurrentlyAudible()) ||
      ui::CheckIdleStateIsLocked()) {
    return;
  }
#endif  // BUILDFLAG(IS_ANDROID)
  std::optional<Classification> result =
      Classify(contents->GetLastCommittedURL(), contents->GetTitle());
  // The active student's file; none while nobody has picked their name or
  // the guardian is using Khoj (khoj_students.h).
  const std::optional<base::FilePath> file =
      GetStudents()->ActiveLearningFile(profile->GetPath());
  if (result && file) {
    Add(*file, result->domain, result->subject, result->topic);
  }
  // Every measured tick, on any page, is screen time for eye care breaks
  // (khoj_eye_care.h).
  if (EyeCare* eye_care = GetEyeCare()) {
    eye_care->OnTick(contents, kTick);
  }
  // A class session or school time may not allow the page on screen; it
  // then makes way for the block page (khoj_classroom.h).
  ClassroomClient* classroom = GetClassroom();
  if (classroom && classroom->OnTick(contents, result.has_value())) {
    return;
  }
  // The same time, on pages that are not learning, counts toward the daily
  // time limit, if one is set (khoj_time_limit.h).
  if (TimeLimit* limit = GetTimeLimit()) {
    limit->OnTick(contents, result.has_value(), kTick);
  }
}

void LearningTracker::Add(const base::FilePath& file,
                          const std::string& domain,
                          const std::string& subject,
                          const std::string& topic) {
  const int seconds = static_cast<int>(kTick.InSeconds());
  std::map<std::string, int>& keys =
      pending_[file].seconds[LocalDateString(base::Time::Now())][domain];
  keys[kSubjectPrefix + subject] += seconds;
  if (!topic.empty()) {
    keys[kTopicPrefix + topic] += seconds;
  }
}

void LearningTracker::RecordBlocked(const base::FilePath& profile_dir) {
  if (const std::optional<base::FilePath> file =
          GetStudents()->ActiveLearningFile(profile_dir)) {
    ++pending_[*file].blocked[LocalDateString(base::Time::Now())];
  }
}

void LearningTracker::Flush() {
  for (auto& [file, pending] : pending_) {
    file_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](base::FilePath file, Pending pending) {
              base::DictValue data = ReadData(file);
              base::DictValue* days = data.FindDict("days");
              for (const auto& [date, sites] : pending.seconds) {
                base::DictValue* day = days->EnsureDict(date);
                base::DictValue* site_dict = day->EnsureDict("sites");
                for (const auto& [domain, keys] : sites) {
                  base::DictValue* key_dict = site_dict->EnsureDict(domain);
                  for (const auto& [key, seconds] : keys) {
                    key_dict->Set(key,
                                  key_dict->FindInt(key).value_or(0) + seconds);
                  }
                }
              }
              for (const auto& [date, count] : pending.blocked) {
                base::DictValue* day = days->EnsureDict(date);
                day->Set("blocked", day->FindInt("blocked").value_or(0) + count);
              }
              Prune(data);
              WriteData(file, data);
            },
            file, std::move(pending)));
  }
  pending_.clear();
}

void LearningTracker::GetSummary(
    const base::FilePath& profile_dir,
    int days,
    base::OnceCallback<void(base::DictValue)> callback) {
  Flush();
  days = std::clamp(days, 1, kKeepDays);
  const std::optional<base::FilePath> file =
      GetStudents()->ActiveLearningFile(profile_dir);
  if (!file) {
    std::move(callback).Run(BuildSummary(EmptyData(), days));
    return;
  }
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(
          [](base::FilePath file, int days) {
            return BuildSummary(ReadData(file), days);
          },
          *file, days),
      std::move(callback));
}

void LearningTracker::SetSiteOverride(const base::FilePath& profile_dir,
                                      const std::string& domain,
                                      const std::string& value,
                                      base::OnceCallback<void(bool)> callback) {
  const std::optional<base::FilePath> file =
      GetStudents()->ActiveLearningFile(profile_dir);
  if (!file || domain.empty() || domain.size() > 253 ||
      !(value.empty() || value == kNotLearning || IsSubjectId(value))) {
    std::move(callback).Run(false);
    return;
  }
  Flush();
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(
          [](base::FilePath file, std::string domain, std::string value) {
            base::DictValue data = ReadData(file);
            base::DictValue* overrides = data.FindDict("overrides");
            if (value.empty()) {
              overrides->Remove(domain);
            } else {
              overrides->Set(domain, value);
            }
            return WriteData(file, data);
          },
          *file, domain, value),
      std::move(callback));
}

void LearningTracker::ClearHistory(const base::FilePath& profile_dir,
                                   base::OnceCallback<void(bool)> callback) {
  const std::optional<base::FilePath> file =
      GetStudents()->ActiveLearningFile(profile_dir);
  if (!file) {
    std::move(callback).Run(false);
    return;
  }
  pending_.erase(*file);
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&base::DeleteFile, *file),
      std::move(callback));
}

void LearningTracker::DeleteFiles(std::vector<base::FilePath> files) {
  for (const base::FilePath& file : files) {
    pending_.erase(file);
    file_runner_->PostTask(
        FROM_HERE, base::BindOnce(base::IgnoreResult(&base::DeleteFile), file));
  }
}

void LearningTracker::GetDayTotals(
    std::vector<base::FilePath> files,
    std::vector<std::string> dates,
    base::OnceCallback<void(std::vector<DayTotals>)> callback) {
  Flush();
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(
          [](std::vector<base::FilePath> files,
             std::vector<std::string> dates) {
            std::vector<DayTotals> out;
            for (const std::string& date : dates) {
              DayTotals sum;
              sum.date = date;
              out.push_back(sum);
            }
            for (const base::FilePath& file : files) {
              const base::DictValue data = ReadData(file);
              for (DayTotals& sum : out) {
                const DayTotals day = TotalsForDate(data, sum.date);
                sum.blocked += day.blocked;
                for (const auto& [subject, minutes] : day.minutes) {
                  sum.minutes[subject] =
                      std::min(sum.minutes[subject] + minutes, 1440);
                }
              }
            }
            return out;
          },
          std::move(files), std::move(dates)),
      std::move(callback));
}

}  // namespace khoj
