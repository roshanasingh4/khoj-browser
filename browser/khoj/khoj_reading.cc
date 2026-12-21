// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_reading.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/no_destructor.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_students.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace khoj {

namespace {

constexpr int kFormatVersion = 1;
constexpr size_t kMaxFileBytes = 64 * 1024;
// The device and up to kMaxStudents students; a little room for entries of
// students whose removal did not reach the file.
constexpr size_t kMaxEntries = 16;
constexpr base::FilePath::CharType kFileName[] =
    FILE_PATH_LITERAL("reading.json");
constexpr char kDeviceKey[] = "device";
constexpr char kPageScriptPath[] = "reading_page_script.js";

// Chromium's zoom steps grow by 20% per level (blink's page_zoom.h).
constexpr double kZoomLevelBase = 1.2;

struct NamedValue {
  const char* name;
  int value;
};

constexpr NamedValue kSpacingNames[] = {
    {"normal", static_cast<int>(TextSpacing::kNormal)},
    {"more", static_cast<int>(TextSpacing::kMore)},
    {"most", static_cast<int>(TextSpacing::kMost)},
};
constexpr NamedValue kSizeNames[] = {
    {"default", static_cast<int>(TextSize::kDefault)},
    {"larger", static_cast<int>(TextSize::kLarger)},
    {"largest", static_cast<int>(TextSize::kLargest)},
};
constexpr NamedValue kTintNames[] = {
    {"none", static_cast<int>(ColorTint::kNone)},
    {"cream", static_cast<int>(ColorTint::kCream)},
    {"blue", static_cast<int>(ColorTint::kBlue)},
    {"green", static_cast<int>(ColorTint::kGreen)},
    {"yellow", static_cast<int>(ColorTint::kYellow)},
};

template <size_t N>
const char* NameOf(const NamedValue (&names)[N], int value) {
  for (const NamedValue& entry : names) {
    if (entry.value == value) {
      return entry.name;
    }
  }
  return names[0].name;
}

template <size_t N>
int ValueOf(const NamedValue (&names)[N], const std::string* name) {
  if (name) {
    for (const NamedValue& entry : names) {
      if (*name == entry.name) {
        return entry.value;
      }
    }
  }
  return names[0].value;
}

// File functions: run on the file sequence only.

base::FilePath ReadingFile() {
  const base::FilePath dir = GuardianDir();
  return dir.empty() ? base::FilePath() : dir.Append(kFileName);
}

bool IsKey(std::string_view key) {
  return key == kDeviceKey ||
         (key.size() == 16 && std::ranges::all_of(key, [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
          }));
}

std::map<std::string, ReadingSettings> ReadEntries() {
  std::map<std::string, ReadingSettings> entries;
  std::string json;
  const base::FilePath file = ReadingFile();
  if (file.empty() ||
      !base::ReadFileToStringWithMaxSize(file, &json, kMaxFileBytes)) {
    return entries;
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict || dict->FindInt("version") != kFormatVersion) {
    return entries;
  }
  const base::DictValue* learners = dict->FindDict("learners");
  if (!learners) {
    return entries;
  }
  for (const auto [key, value] : *learners) {
    const base::DictValue* entry = value.GetIfDict();
    if (!entry || !IsKey(key) || entries.size() >= kMaxEntries) {
      continue;
    }
    const ReadingSettings settings = ReadingSettingsFromDict(*entry);
    if (!settings.IsDefault()) {
      entries[key] = settings;
    }
  }
  return entries;
}

void WriteEntries(base::DictValue learners) {
  const base::FilePath file = ReadingFile();
  if (file.empty()) {
    return;
  }
  // Nobody changed anything: no file.
  if (learners.empty()) {
    base::DeleteFile(file);
    return;
  }
  base::DictValue dict;
  dict.Set("version", kFormatVersion);
  dict.Set("learners", std::move(learners));
  std::optional<std::string> json = base::WriteJson(dict);
  if (json && base::CreateDirectory(file.DirName())) {
    base::ImportantFileWriter::WriteFileAtomically(file, *json);
  }
}

// The page script (webui/reading/reading_page_script.js), from the
// generated resources.
const std::u16string& PageScript() {
  static const base::NoDestructor<std::u16string> script([] {
    for (const Resource& resource : kReadingResources) {
      if (resource.path == kPageScriptPath) {
        return base::UTF8ToUTF16(resource.content);
      }
    }
    return std::u16string();
  }());
  return *script;
}

// Web pages only: Khoj's own pages, Chromium's pages, extensions and error
// pages are left alone.
bool IsWebPage(const GURL& url) {
  return url.SchemeIsHTTPOrHTTPS() || url.SchemeIsFile();
}

// The default zoom a browser context had before Khoj changed it.
struct ZoomBefore : public base::SupportsUserData::Data {
  double level = 0;
};
const void* const kZoomBeforeKey = &kZoomBeforeKey;

}  // namespace

bool ReadingSettings::IsDefault() const {
  return *this == ReadingSettings();
}

bool ReadingSettings::NeedsPageScript() const {
  return spacing != TextSpacing::kNormal || tint != ColorTint::kNone ||
         high_contrast || ruler || focus_ring;
}

base::DictValue ReadingSettingsToDict(const ReadingSettings& settings) {
  base::DictValue dict;
  dict.Set("spacing",
           NameOf(kSpacingNames, static_cast<int>(settings.spacing)));
  dict.Set("size", NameOf(kSizeNames, static_cast<int>(settings.size)));
  dict.Set("tint", NameOf(kTintNames, static_cast<int>(settings.tint)));
  dict.Set("contrast", settings.high_contrast);
  dict.Set("ruler", settings.ruler);
  dict.Set("focus", settings.focus_ring);
  return dict;
}

ReadingSettings ReadingSettingsFromDict(const base::DictValue& dict) {
  ReadingSettings settings;
  settings.spacing = static_cast<TextSpacing>(
      ValueOf(kSpacingNames, dict.FindString("spacing")));
  settings.size =
      static_cast<TextSize>(ValueOf(kSizeNames, dict.FindString("size")));
  settings.tint =
      static_cast<ColorTint>(ValueOf(kTintNames, dict.FindString("tint")));
  settings.high_contrast = dict.FindBool("contrast").value_or(false);
  settings.ruler = dict.FindBool("ruler").value_or(false);
  settings.focus_ring = dict.FindBool("focus").value_or(false);
  return settings;
}

double ReadingZoomFactor(TextSize size) {
  switch (size) {
    case TextSize::kDefault:
      return 1.0;
    case TextSize::kLarger:
      return 1.25;
    case TextSize::kLargest:
      return 1.5;
  }
  return 1.0;
}

std::string ReadingPageClasses(const ReadingSettings& settings) {
  std::string classes;
  auto add = [&classes](const char* name) {
    if (!classes.empty()) {
      classes += ' ';
    }
    classes += name;
  };
  if (settings.spacing == TextSpacing::kMore) {
    add("khoj-spacing-more");
  } else if (settings.spacing == TextSpacing::kMost) {
    add("khoj-spacing-most");
  }
  if (settings.focus_ring) {
    add("khoj-focus-ring");
  }
  return classes;
}

std::string ReadingKey(std::string_view student_id, bool legacy) {
  return student_id.empty() || legacy ? std::string(kDeviceKey)
                                      : std::string(student_id);
}

void ApplyReadingZoom(content::BrowserContext* context, TextSize size) {
  if (!context) {
    return;
  }
  content::HostZoomMap* map =
      content::HostZoomMap::GetDefaultForBrowserContext(context);
  if (!map) {
    return;
  }
  auto* before = static_cast<ZoomBefore*>(context->GetUserData(kZoomBeforeKey));
  if (size == TextSize::kDefault) {
    if (before) {
      map->SetDefaultZoomLevel(before->level);
      context->RemoveUserData(kZoomBeforeKey);
    }
    return;
  }
  if (!before) {
    auto data = std::make_unique<ZoomBefore>();
    data->level = map->GetDefaultZoomLevel();
    before = data.get();
    context->SetUserData(kZoomBeforeKey, std::move(data));
  }
  const double level =
      std::log(ReadingZoomFactor(size)) / std::log(kZoomLevelBase);
  // Never smaller than the zoom the user had chosen for every site.
  map->SetDefaultZoomLevel(std::max(level, before->level));
}

Reading::Reading()
    : file_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {}

Reading::~Reading() = default;

void Reading::Start() {
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ReadEntries),
      base::BindOnce(&Reading::OnLoaded, weak_factory_.GetWeakPtr()));
}

void Reading::OnLoaded(std::map<std::string, ReadingSettings> entries) {
  entries_ = std::move(entries);
  loaded_ = true;
  std::vector<base::OnceClosure> waiting;
  waiting.swap(waiting_);
  for (base::OnceClosure& callback : waiting) {
    std::move(callback).Run();
  }
  // The active learner is known once the students are read.
  GetStudents()->WhenLoaded(
      base::BindOnce(&Reading::Apply, weak_factory_.GetWeakPtr()));
}

void Reading::WhenLoaded(base::OnceClosure callback) {
  if (loaded_) {
    std::move(callback).Run();
    return;
  }
  waiting_.push_back(std::move(callback));
}

ReadingSettings Reading::Get(const std::string& key) const {
  auto it = entries_.find(key);
  return it == entries_.end() ? ReadingSettings() : it->second;
}

void Reading::Set(const std::string& key, const ReadingSettings& settings) {
  if (!loaded_ || !IsKey(key)) {
    return;
  }
  if (settings.IsDefault()) {
    entries_.erase(key);
  } else if (entries_.size() < kMaxEntries || entries_.contains(key)) {
    entries_[key] = settings;
  }
  Save();
  Apply();
}

void Reading::Forget(const std::string& key) {
  if (entries_.erase(key)) {
    Save();
  }
  Apply();
}

void Reading::OnStudentsChanged() {
  Apply();
}

void Reading::AddTab(ReadingTabHelper* tab) {
  tabs_.insert(tab);
}

void Reading::RemoveTab(ReadingTabHelper* tab) {
  tabs_.erase(tab);
}

void Reading::Save() {
  base::DictValue learners;
  for (const auto& [key, settings] : entries_) {
    learners.Set(key, ReadingSettingsToDict(settings));
  }
  file_runner_->PostTask(FROM_HERE,
                         base::BindOnce(&WriteEntries, std::move(learners)));
}

void Reading::Apply() {
  ReadingSettings settings;
  Students* students = GetStudents();
  if (loaded_ && students->loaded()) {
    switch (students->active()) {
      case ActiveLearner::kDevice:
        settings = Get(kDeviceKey);
        break;
      case ActiveLearner::kStudent:
        if (const Student* student = students->active_student()) {
          settings = Get(ReadingKey(student->id, student->legacy));
        }
        break;
      case ActiveLearner::kNobody:
      case ActiveLearner::kGuardian:
        break;
    }
  }
  if (settings == current_) {
    return;
  }
  current_ = settings;
  // Copied: applying can create or destroy nothing, but stay safe.
  const std::vector<raw_ptr<ReadingTabHelper>> tabs(tabs_.begin(),
                                                    tabs_.end());
  for (ReadingTabHelper* tab : tabs) {
    if (tabs_.contains(tab)) {
      tab->Apply(current_);
    }
  }
}

Reading* GetReading() {
  // As Students: created on first use, never destroyed.
  static base::NoDestructor<Reading> reading;
  static bool started = false;
  if (!started) {
    started = true;
    reading->Start();
  }
  return reading.get();
}

// static
void ReadingTabHelper::MaybeAttach(content::WebContents* web_contents) {
  if (web_contents) {
    CreateForWebContents(web_contents);
  }
}

ReadingTabHelper::ReadingTabHelper(content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      content::WebContentsUserData<ReadingTabHelper>(*web_contents) {
  Reading* reading = GetReading();
  reading->AddTab(this);
  // A new browser context (such as an Incognito window) gets the text size
  // too.
  ApplyReadingZoom(web_contents->GetBrowserContext(), reading->current().size);
}

ReadingTabHelper::~ReadingTabHelper() {
  GetReading()->RemoveTab(this);
}

void ReadingTabHelper::Apply(const ReadingSettings& settings) {
  if (!web_contents()) {
    return;
  }
  ApplyReadingZoom(web_contents()->GetBrowserContext(), settings.size);
  if (settings.NeedsPageScript() || script_used_) {
    ApplyToPage(settings);
  }
}

void ReadingTabHelper::ApplyToPage(const ReadingSettings& settings) {
  // Once used, later changes (back to normal too) reach every frame.
  script_used_ = script_used_ || settings.NeedsPageScript();
  web_contents()->GetPrimaryMainFrame()->ForEachRenderFrameHost(
      [this, &settings](content::RenderFrameHost* frame) {
        ApplyToFrame(frame, settings);
      });
}

void ReadingTabHelper::ApplyToFrame(content::RenderFrameHost* frame,
                                    const ReadingSettings& settings) {
  // Only documents on screen, already loaded far enough to have run their
  // DOMContentLoaded (others get the script when they do).
  if (!frame || !frame->IsActive() || !frame->IsRenderFrameLive() ||
      frame->IsErrorDocument() || !IsWebPage(frame->GetLastCommittedURL())) {
    return;
  }
  const std::u16string& script = PageScript();
  if (script.empty()) {
    return;
  }
  base::DictValue config;
  config.Set("spacing",
             NameOf(kSpacingNames, static_cast<int>(settings.spacing)));
  config.Set("tint", NameOf(kTintNames, static_cast<int>(settings.tint)));
  config.Set("contrast", settings.high_contrast);
  config.Set("ruler", settings.ruler);
  config.Set("focus", settings.focus_ring);
  // The tint and the ruler cover the whole tab from the top frame.
  config.Set("top", frame->GetParentOrOuterDocument() == nullptr);
  std::optional<std::string> json = base::WriteJson(config);
  if (!json) {
    return;
  }
  // The JSON holds only the fixed names and booleans above.
  frame->ExecuteJavaScriptInIsolatedWorld(
      u"(" + script + u"\n)(" + base::UTF8ToUTF16(*json) + u");",
      content::RenderFrameHost::JavaScriptResultCallback(),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void ReadingTabHelper::DOMContentLoaded(
    content::RenderFrameHost* render_frame_host) {
  const ReadingSettings& settings = GetReading()->current();
  if (!settings.NeedsPageScript()) {
    return;
  }
  script_used_ = true;
  ApplyToFrame(render_frame_host, settings);
}

void ReadingTabHelper::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  // A page shown again from the back-forward cache, or a prerendered page
  // that was activated, loaded while it was not on screen: it has the
  // settings of then, or none.
  if (!navigation_handle->HasCommitted() ||
      !navigation_handle->IsInPrimaryMainFrame() ||
      (!navigation_handle->IsServedFromBackForwardCache() &&
       !navigation_handle->IsPrerenderedPageActivation())) {
    return;
  }
  const ReadingSettings& settings = GetReading()->current();
  if (settings.NeedsPageScript() || script_used_) {
    ApplyToPage(settings);
  }
}

void ReadingTabHelper::WebContentsDestroyed() {
  GetReading()->RemoveTab(this);
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(ReadingTabHelper);

}  // namespace khoj
