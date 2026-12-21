// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_students.h"

#include <algorithm>
#include <utility>

#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/i18n/case_conversion.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/rand_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_constants.h"
#include "chrome/browser/khoj/khoj_dashboard.h"
#include "chrome/browser/khoj/khoj_data_saver.h"
#include "chrome/browser/khoj/khoj_eye_care.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "chrome/browser/khoj/khoj_reading.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_time_limit.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#else
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#endif

namespace khoj {

namespace {

constexpr int kFormatVersion = 1;
constexpr size_t kMaxFileBytes = 64 * 1024;
constexpr base::FilePath::CharType kFileName[] =
    FILE_PATH_LITERAL("students.json");

// The picker opens as a tab once a window (or Android's tab model) is
// ready: tried every 2 seconds, for up to 2 minutes after the start.
constexpr base::TimeDelta kPickerRetry = base::Seconds(2);
constexpr int kPickerTries = 60;

constexpr base::TaskTraits kPinTaskTraits = {
    base::TaskPriority::USER_BLOCKING,
    base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN};

// What "Clear history and site data when switching" removes. Passwords,
// bookmarks and settings stay.
constexpr uint64_t kSwitchDataTypes =
    chrome_browsing_data_remover::DATA_TYPE_HISTORY |
    chrome_browsing_data_remover::DATA_TYPE_SITE_DATA |
    chrome_browsing_data_remover::DATA_TYPE_FORM_DATA |
    content::BrowsingDataRemover::DATA_TYPE_CACHE |
    content::BrowsingDataRemover::DATA_TYPE_DOWNLOADS;
constexpr uint64_t kSwitchOriginTypes =
    content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB |
    content::BrowsingDataRemover::ORIGIN_TYPE_PROTECTED_WEB;

// File functions: run on the file sequence only.

base::FilePath ListFile() {
  const base::FilePath dir = GuardianDir();
  return dir.empty() ? base::FilePath() : dir.Append(kFileName);
}

StudentList ReadList() {
  std::string json;
  const base::FilePath file = ListFile();
  if (file.empty() ||
      !base::ReadFileToStringWithMaxSize(file, &json, kMaxFileBytes)) {
    return StudentList();
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict || dict->FindInt("version") != kFormatVersion) {
    return StudentList();
  }
  return StudentListFromDict(*dict);
}

void WriteList(base::DictValue dict, bool empty) {
  const base::FilePath file = ListFile();
  if (file.empty()) {
    return;
  }
  // No students: no file, so Khoj behaves exactly as before.
  if (empty) {
    base::DeleteFile(file);
    return;
  }
  dict.Set("version", kFormatVersion);
  std::optional<std::string> json = base::WriteJson(dict);
  if (json && base::CreateDirectory(file.DirName())) {
    base::ImportantFileWriter::WriteFileAtomically(file, *json);
  }
}

bool IsStudentId(std::string_view id) {
  return id.size() == 16 && std::ranges::all_of(id, [](char c) {
           return base::IsAsciiDigit(c) || (c >= 'a' && c <= 'f');
         });
}

std::string NewStudentId() {
  uint8_t bytes[8];
  base::RandBytes(bytes);
  return base::HexEncodeLower(bytes);
}

int ClampLimit(int minutes) {
  return std::clamp(minutes, kMinTimeLimitMinutes, kMaxTimeLimitMinutes);
}

std::vector<base::FilePath> LoadedProfileDirs() {
  std::vector<base::FilePath> dirs;
  ProfileManager* manager = g_browser_process->profile_manager();
  if (!manager) {
    return dirs;
  }
  for (Profile* profile : manager->GetLoadedProfiles()) {
    if (profile->IsRegularProfile()) {
      dirs.push_back(profile->GetPath());
    }
  }
  return dirs;
}

bool IsPickerUrl(const GURL& url) {
  return url.SchemeIs("chrome") && url.host() == kStudentsHost;
}

#if BUILDFLAG(IS_ANDROID)

// Opens the picker in the visible, non-incognito tab model once Android
// has restored its tabs, or brings it to the front if it is open already.
bool OpenPickerTab() {
  bool opened = false;
  TabModelList::ForEachAll([&opened](TabModel* model) {
    if (!model->IsActiveModel() || model->IsOffTheRecord() ||
        model->IsSessionRestoreInProgress()) {
      return true;
    }
    for (int i = 0; i < model->GetTabCount(); ++i) {
      content::WebContents* contents = model->GetWebContentsAt(i);
      if (contents && IsPickerUrl(contents->GetVisibleURL())) {
        model->SetActiveIndex(i);
        opened = true;
        return false;
      }
    }
    model->OpenTab(GURL(kStudentsURL), model->GetTabCount(),
                   TabModel::TabLaunchType::FROM_CHROME_UI);
    opened = true;
    return false;
  });
  return opened;
}

// Every tab in every tab model, but `keep`.
void CloseOtherTabs(content::WebContents* keep) {
  std::vector<std::pair<TabModel*, tabs::TabHandle>> tabs_to_close;
  TabModelList::ForEachAll([&](TabModel* model) {
    for (tabs::TabInterface* tab : model->GetAllTabs()) {
      if (tab && tab->GetContents() != keep) {
        tabs_to_close.emplace_back(model, tab->GetHandle());
      }
    }
    return true;
  });
  for (auto& [model, handle] : tabs_to_close) {
    if (TabModelList::Contains(model) && handle.Get()) {
      model->CloseTab(handle);
    }
  }
}

#else  // BUILDFLAG(IS_ANDROID)

// Opens the picker in the most recently used normal window, or switches to
// it if that window has it open already.
bool OpenPickerTab() {
  BrowserWindowInterface* target = nullptr;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&target](BrowserWindowInterface* browser) {
        Profile* profile = browser->GetProfile();
        if (browser->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
            profile && !profile->IsOffTheRecord()) {
          target = browser;
          return false;
        }
        return true;
      },
      BrowserCollection::Order::kActivation);
  if (!target) {
    return false;
  }
  target->OpenGURL(GURL(kStudentsURL),
                   ui::mojom::WindowOpenDisposition::kSingletonTab);
  return true;
}

// Every tab in every window, Incognito included, but `keep`. A window
// whose tabs all close, closes.
void CloseOtherTabs(content::WebContents* keep) {
  std::vector<std::pair<TabListInterface*, tabs::TabHandle>> tabs_to_close;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        TabListInterface* list = TabListInterface::From(browser);
        if (!list) {
          return true;
        }
        for (tabs::TabInterface* tab : list->GetAllTabs()) {
          if (tab && tab->GetContents() != keep) {
            tabs_to_close.emplace_back(list, tab->GetHandle());
          }
        }
        return true;
      });
  // Windows close only after the last tab is gone, from a later task, so
  // the lists stay valid here. Each tab is checked again before it closes.
  for (auto& [list, handle] : tabs_to_close) {
    if (handle.Get()) {
      list->CloseTab(handle);
    }
  }
}

#endif  // BUILDFLAG(IS_ANDROID)

// History, cookies and site data, cache, form entries and the downloads
// list of the picker's profile (Chromium's own BrowsingDataRemover, as in
// "Delete browsing data").
void ClearBrowsingData(content::WebContents* picker_tab) {
  if (!picker_tab) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(picker_tab->GetBrowserContext());
  if (!profile) {
    return;
  }
  profile = profile->GetOriginalProfile();
  profile->GetBrowsingDataRemover()->Remove(
      base::Time(), base::Time::Max(), kSwitchDataTypes, kSwitchOriginTypes);
  // The data meter is the device's, but which sites used data is history
  // too: the totals stay, the sites go (khoj_data_saver.h).
  if (DataSaver* data_saver = GetDataSaver()) {
    data_saver->ForgetSites();
  }
}

}  // namespace

Student::Student() = default;
Student::Student(const Student& other)
    : id(other.id),
      name(other.name),
      grade(other.grade),
      color(other.color),
      pin(other.pin.Clone()),
      legacy(other.legacy),
      own_limit(other.own_limit),
      weekday_minutes(other.weekday_minutes),
      weekend_minutes(other.weekend_minutes) {}
Student& Student::operator=(const Student& other) {
  if (this != &other) {
    *this = Student(other);
  }
  return *this;
}
Student::Student(Student&&) = default;
Student& Student::operator=(Student&&) = default;
Student::~Student() = default;

StudentList::StudentList() = default;
StudentList::StudentList(const StudentList&) = default;
StudentList& StudentList::operator=(const StudentList&) = default;
StudentList::~StudentList() = default;

bool IsValidStudentPin(std::string_view pin) {
  return pin.size() >= 4 && pin.size() <= 6 &&
         std::ranges::all_of(pin, [](char c) { return base::IsAsciiDigit(c); });
}

std::string NormalizeStudentName(std::string_view name) {
  if (!base::IsStringUTF8(name)) {
    return std::string();
  }
  const std::u16string trimmed = base::CollapseWhitespace(
      base::UTF8ToUTF16(name), /*trim_sequences_with_line_breaks=*/true);
  if (trimmed.empty() || trimmed.size() > kMaxStudentNameLength ||
      std::ranges::any_of(trimmed, [](char16_t c) {
        return c < 0x20 || (c >= 0x7f && c < 0xa0);
      })) {
    return std::string();
  }
  return base::UTF16ToUTF8(trimmed);
}

base::DictValue StudentListToDict(const StudentList& list) {
  base::ListValue students;
  for (const Student& student : list.students) {
    base::DictValue entry;
    entry.Set("id", student.id);
    entry.Set("name", student.name);
    entry.Set("grade", student.grade);
    entry.Set("color", student.color);
    entry.Set("legacy", student.legacy);
    if (student.has_pin()) {
      entry.Set("pin", student.pin.Clone());
    }
    base::DictValue limit;
    limit.Set("enabled", student.own_limit);
    limit.Set("weekdayMinutes", student.weekday_minutes);
    limit.Set("weekendMinutes", student.weekend_minutes);
    entry.Set("timeLimit", std::move(limit));
    students.Append(std::move(entry));
  }
  base::DictValue dict;
  dict.Set("students", std::move(students));
  dict.Set("closeTabs", list.settings.close_tabs);
  dict.Set("clearData", list.settings.clear_data);
  return dict;
}

StudentList StudentListFromDict(const base::DictValue& dict) {
  StudentList list;
  list.settings.close_tabs =
      dict.FindBool("closeTabs").value_or(list.settings.close_tabs);
  list.settings.clear_data =
      dict.FindBool("clearData").value_or(list.settings.clear_data);
  const base::ListValue* students = dict.FindList("students");
  if (!students) {
    return list;
  }
  bool has_legacy = false;
  for (const base::Value& value : *students) {
    const base::DictValue* entry = value.GetIfDict();
    if (!entry || list.students.size() >= kMaxStudents) {
      continue;
    }
    const std::string* id = entry->FindString("id");
    const std::string* name = entry->FindString("name");
    if (!id || !IsStudentId(*id) || !name ||
        std::ranges::any_of(list.students, [&](const Student& other) {
          return other.id == *id;
        })) {
      continue;
    }
    Student student;
    student.id = *id;
    student.name = NormalizeStudentName(*name);
    if (student.name.empty()) {
      continue;
    }
    student.grade =
        std::clamp(entry->FindInt("grade").value_or(0), 0, kMaxStudentGrade);
    student.color = std::clamp(entry->FindInt("color").value_or(0), 0,
                               kStudentColorCount - 1);
    // At most one student owns the data kept before students were added.
    student.legacy = !has_legacy && entry->FindBool("legacy").value_or(false);
    has_legacy = has_legacy || student.legacy;
    if (const base::DictValue* pin = entry->FindDict("pin")) {
      if (pin->FindString("hash") && pin->FindString("salt")) {
        student.pin = pin->Clone();
      }
    }
    if (const base::DictValue* limit = entry->FindDict("timeLimit")) {
      student.own_limit = limit->FindBool("enabled").value_or(false);
      student.weekday_minutes =
          ClampLimit(limit->FindInt("weekdayMinutes").value_or(60));
      student.weekend_minutes = ClampLimit(
          limit->FindInt("weekendMinutes").value_or(student.weekday_minutes));
    }
    list.students.push_back(std::move(student));
  }
  return list;
}

base::FilePath StudentLearningFile(const base::FilePath& profile_dir,
                                   const Student* student) {
  return LearningDataFile(profile_dir, !student || student->legacy
                                           ? std::string_view()
                                           : std::string_view(student->id));
}

base::FilePath StudentTimeLimitFile(const Student* student) {
  return TimeLimitDayFile(!student || student->legacy
                              ? std::string_view()
                              : std::string_view(student->id));
}

base::FilePath StudentDashboardFile(const Student& student) {
  // Even the legacy student's link is their own: the device's link stays
  // the device's.
  return DashboardStateFile(student.id);
}

Students::Students()
    : file_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {}

Students::~Students() = default;

void Students::Start() {
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ReadList),
      base::BindOnce(&Students::OnLoaded, weak_factory_.GetWeakPtr()));
}

void Students::OnLoaded(StudentList list) {
  list_ = std::move(list);
  loaded_ = true;
  if (list_.students.empty()) {
    active_ = ActiveLearner::kDevice;
  } else if (list_.students.size() == 1) {
    active_ = ActiveLearner::kStudent;
    active_id_ = list_.students.front().id;
  } else {
    active_ = ActiveLearner::kNobody;
  }
  std::vector<base::OnceClosure> waiting;
  waiting.swap(waiting_);
  for (base::OnceClosure& callback : waiting) {
    std::move(callback).Run();
  }
  NotifyChanged();
  TryOpenPicker();
}

void Students::WhenLoaded(base::OnceClosure callback) {
  if (loaded_) {
    std::move(callback).Run();
    return;
  }
  waiting_.push_back(std::move(callback));
}

const Student* Students::Find(std::string_view id) const {
  for (const Student& student : list_.students) {
    if (student.id == id) {
      return &student;
    }
  }
  return nullptr;
}

const Student* Students::active_student() const {
  return active_ == ActiveLearner::kStudent ? Find(active_id_) : nullptr;
}

std::optional<base::FilePath> Students::ActiveLearningFile(
    const base::FilePath& profile_dir) const {
  if (!loaded_) {
    return std::nullopt;
  }
  switch (active_) {
    case ActiveLearner::kDevice:
      return StudentLearningFile(profile_dir, nullptr);
    case ActiveLearner::kStudent:
      if (const Student* student = active_student()) {
        return StudentLearningFile(profile_dir, student);
      }
      return std::nullopt;
    case ActiveLearner::kNobody:
    case ActiveLearner::kGuardian:
      return std::nullopt;
  }
  return std::nullopt;
}

std::vector<base::FilePath> Students::ReportLearningFiles(
    const std::string& student_id) const {
  std::vector<base::FilePath> files;
  const Student* own = student_id.empty() ? nullptr : Find(student_id);
  if (!student_id.empty() && !own) {
    return files;
  }
  for (const base::FilePath& dir : LoadedProfileDirs()) {
    if (own) {
      files.push_back(StudentLearningFile(dir, own));
    } else if (list_.students.empty()) {
      files.push_back(StudentLearningFile(dir, nullptr));
    } else {
      for (const Student& student : list_.students) {
        files.push_back(StudentLearningFile(dir, &student));
      }
    }
  }
  return files;
}

void Students::Choose(const std::string& id,
                      content::WebContents* picker_tab) {
  if (!Find(id)) {
    return;
  }
  const bool someone_else =
      !(active_ == ActiveLearner::kStudent && active_id_ == id);
  active_ = ActiveLearner::kStudent;
  active_id_ = id;
  if (someone_else) {
    // The time and learning of the student who used Khoj until now.
    if (LearningTracker* tracker = GetLearningTracker()) {
      tracker->Flush();
    }
    if (TimeLimit* limit = GetTimeLimit()) {
      limit->Flush();
    }
    if (list_.settings.close_tabs) {
      CloseOtherTabs(picker_tab);
    }
    if (list_.settings.clear_data) {
      ClearBrowsingData(picker_tab);
    }
  }
  NotifyChanged();
}

void Students::ChooseGuardian(content::WebContents* picker_tab) {
  if (list_.students.empty()) {
    return;
  }
  active_ = ActiveLearner::kGuardian;
  active_id_.clear();
  NotifyChanged();
}

void Students::VerifyPin(const std::string& id,
                         const std::string& pin,
                         base::OnceCallback<void(bool)> callback) {
  const Student* student = Find(id);
  if (!student || !student->has_pin() || !IsValidStudentPin(pin) ||
      PinRetryAfterSeconds() > 0) {
    if (student && student->has_pin() && PinRetryAfterSeconds() == 0) {
      RecordPinAttempt(false);
    }
    std::move(callback).Run(false);
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kPinTaskTraits,
      base::BindOnce(
          [](base::DictValue stored, std::string pin) {
            return VerifyStoredPin(stored, pin);
          },
          student->pin.Clone(), pin),
      base::BindOnce(
          [](base::WeakPtr<Students> students,
             base::OnceCallback<void(bool)> callback, bool ok) {
            if (students) {
              students->RecordPinAttempt(ok);
            }
            std::move(callback).Run(ok);
          },
          weak_factory_.GetWeakPtr(), std::move(callback)));
}

int Students::PinRetryAfterSeconds() const {
  const base::TimeDelta left = pin_retry_at_ - base::TimeTicks::Now();
  return left.is_positive() ? static_cast<int>(left.InSecondsF()) + 1 : 0;
}

void Students::RecordPinAttempt(bool ok) {
  if (ok) {
    pin_failures_ = 0;
    pin_retry_at_ = base::TimeTicks();
    return;
  }
  // As for the guardian PIN: after 5 wrong PINs in a row, wait 30 seconds,
  // doubling up to an hour.
  ++pin_failures_;
  if (pin_failures_ >= 5) {
    const int doublings = std::min(pin_failures_ - 5, 7);
    pin_retry_at_ = base::TimeTicks::Now() +
                    std::min(base::Seconds(30) * (1 << doublings),
                             base::Hours(1));
  }
}

void Students::SaveStudent(Student student,
                           std::optional<std::string> pin,
                           SaveStudentCallback callback) {
  if (!loaded_ || (pin && !pin->empty() && !IsValidStudentPin(*pin))) {
    std::move(callback).Run(pin ? "pin" : "invalid", std::string());
    return;
  }
  if (!student.id.empty()) {
    const Student* existing = Find(student.id);
    if (!existing) {
      std::move(callback).Run("invalid", std::string());
      return;
    }
    if (!pin) {
      student.pin = existing->pin.Clone();
    }
  }
  if (pin && pin->empty()) {
    student.pin = base::DictValue();
  }
  if (!pin || pin->empty()) {
    Store(std::move(student), std::move(callback));
    return;
  }
  // PBKDF2 is slow on purpose: hash away from the UI thread.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kPinTaskTraits,
      base::BindOnce([](std::string pin) { return HashPinForStorage(pin); },
                     *pin),
      base::BindOnce(&Students::OnPinHashed, weak_factory_.GetWeakPtr(),
                     std::move(student), std::move(callback)));
}

void Students::OnPinHashed(Student student,
                           SaveStudentCallback callback,
                           base::DictValue hash) {
  if (hash.empty()) {
    std::move(callback).Run("write", std::string());
    return;
  }
  student.pin = std::move(hash);
  Store(std::move(student), std::move(callback));
}

void Students::Store(Student student, SaveStudentCallback callback) {
  student.name = NormalizeStudentName(student.name);
  if (student.name.empty()) {
    std::move(callback).Run("name", std::string());
    return;
  }
  student.grade = std::clamp(student.grade, 0, kMaxStudentGrade);
  student.color = std::clamp(student.color, 0, kStudentColorCount - 1);
  student.weekday_minutes = ClampLimit(student.weekday_minutes);
  student.weekend_minutes = ClampLimit(student.weekend_minutes);
  std::string id;
  const std::u16string folded =
      base::i18n::ToLower(base::UTF8ToUTF16(student.name));
  for (const Student& other : list_.students) {
    if (other.id != student.id &&
        base::i18n::ToLower(base::UTF8ToUTF16(other.name)) == folded) {
      std::move(callback).Run("duplicate", std::string());
      return;
    }
  }
  if (student.id.empty()) {
    if (list_.students.size() >= kMaxStudents) {
      std::move(callback).Run("full", std::string());
      return;
    }
    student.id = NewStudentId();
    id = student.id;
    // The first student takes over the learning time and today's time
    // limit kept so far (see the header): nothing is moved.
    student.legacy = list_.students.empty();
    list_.students.push_back(std::move(student));
  } else {
    id = student.id;
    auto it = std::ranges::find(list_.students, student.id, &Student::id);
    if (it == list_.students.end()) {
      std::move(callback).Run("invalid", std::string());
      return;
    }
    student.legacy = it->legacy;
    *it = std::move(student);
  }
  Save();
  UpdateActive();
  NotifyChanged();
  std::move(callback).Run(std::string(), id);
}

bool Students::RemoveStudent(const std::string& id) {
  auto it = std::ranges::find(list_.students, id, &Student::id);
  if (it == list_.students.end()) {
    return false;
  }
  const Student removed = *it;
  list_.students.erase(it);

  // Each service deletes its own files on its own sequence, after any
  // write it has queued.
  std::vector<base::FilePath> learning_files;
  for (const base::FilePath& dir : LoadedProfileDirs()) {
    learning_files.push_back(StudentLearningFile(dir, &removed));
  }
  if (LearningTracker* tracker = GetLearningTracker()) {
    tracker->DeleteFiles(std::move(learning_files));
  }
  if (TimeLimit* limit = GetTimeLimit()) {
    limit->ForgetStudent(removed.id, StudentTimeLimitFile(&removed));
  }
  ForgetStudentDashboard(removed.id);
  if (EyeCare* eye_care = GetEyeCare()) {
    eye_care->ForgetStudent(removed.id);
  }
  // Reading settings can reveal a disability: they go with the student.
  GetReading()->Forget(ReadingKey(removed.id, removed.legacy));

  Save();
  UpdateActive();
  NotifyChanged();
  return true;
}

void Students::SaveSwitchSettings(const StudentSwitchSettings& settings) {
  list_.settings = settings;
  Save();
}

void Students::Save() {
  file_runner_->PostTask(
      FROM_HERE, base::BindOnce(&WriteList, StudentListToDict(list_),
                                list_.students.empty()));
}

void Students::UpdateActive() {
  if (list_.students.empty()) {
    active_ = ActiveLearner::kDevice;
    active_id_.clear();
    return;
  }
  if (active_ == ActiveLearner::kStudent && !Find(active_id_)) {
    active_ = ActiveLearner::kNobody;
    active_id_.clear();
  }
  // The first student was added: they were the one using Khoj.
  if (active_ == ActiveLearner::kDevice) {
    active_ = ActiveLearner::kStudent;
    active_id_ = list_.students.front().id;
  }
  // Only one student is left: there is nobody else to pick.
  if (active_ == ActiveLearner::kNobody && list_.students.size() == 1) {
    active_ = ActiveLearner::kStudent;
    active_id_ = list_.students.front().id;
  }
}

void Students::NotifyChanged() {
  if (TimeLimit* limit = GetTimeLimit()) {
    limit->OnStudentsChanged();
  }
  SyncStudentDashboards();
  // The new learner's reading settings (khoj_reading.h).
  GetReading()->OnStudentsChanged();
}

void Students::TryOpenPicker() {
  if (picker_opened_ || active_ != ActiveLearner::kNobody) {
    picker_timer_.Stop();
    return;
  }
  if (OpenPickerTab()) {
    picker_opened_ = true;
    picker_timer_.Stop();
    return;
  }
  if (++picker_tries_ >= kPickerTries) {
    picker_timer_.Stop();
    return;
  }
  if (!picker_timer_.IsRunning()) {
    picker_timer_.Start(FROM_HERE, kPickerRetry,
                        base::BindRepeating(&Students::TryOpenPicker,
                                            base::Unretained(this)));
  }
}

}  // namespace khoj
