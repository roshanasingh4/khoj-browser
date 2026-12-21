// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_exam.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <utility>

#include "base/base64.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/json/values_util.h"
#include "base/location.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_site_rules.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browsing_data_filter_builder.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "crypto/hash.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "third_party/boringssl/src/include/openssl/digest.h"
#include "third_party/boringssl/src/include/openssl/evp.h"
#include "third_party/boringssl/src/include/openssl/mem.h"
#include "ui/base/page_transition_types.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "content/public/browser/visibility.h"
#else
#include "base/functional/callback_helpers.h"
#include "chrome/browser/khoj/khoj_strings.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "chrome/browser/notifications/notification_display_service.h"
#include "chrome/browser/notifications/notification_display_service_factory.h"
#include "chrome/browser/notifications/notification_handler.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notification_delegate.h"
#include "ui/message_center/public/cpp/notifier_id.h"
#endif

namespace khoj {

namespace {

constexpr int kStateVersion = 1;
constexpr size_t kMaxStateBytes = 2 * kMaxExamFileBytes + 4096;
constexpr size_t kMaxStartUrl = 2048;
constexpr base::TimeDelta kTick = base::Seconds(1);
// Seconds an exam that ended while Khoj was closed waits for a window, so
// its tabs can be closed and its site data cleared.
constexpr int kWaitForWindowsTicks = 30;
// Seconds between attempts to put the window in front back in fullscreen.
constexpr int kFullscreenCooldownTicks = 3;

constexpr base::FilePath::CharType kStateFile[] =
    FILE_PATH_LITERAL("exam.json");
constexpr base::FilePath::CharType kPolicyDir[] = FILE_PATH_LITERAL("managed");
// Sorts after guardian.json: Chromium's folder loader lets the last file in
// name order win where two files set the same policy.
constexpr base::FilePath::CharType kPolicyFile[] =
    FILE_PATH_LITERAL("zz-exam.json");

constexpr char kQuitCodeAlgorithm[] = "PBKDF2-SHA256";
constexpr size_t kQuitHashBytes = 32;
constexpr size_t kMinSaltBytes = 16;
constexpr size_t kMaxSaltBytes = 64;

#if !BUILDFLAG(IS_ANDROID)
constexpr char kHeadsUpId[] = "khoj.exam.heads_up";
#endif

// "YYYY-MM-DDTHH:MM:SSZ".
std::optional<base::Time> ParseUtcTime(std::string_view text) {
  if (text.size() != 20 || text[4] != '-' || text[7] != '-' ||
      text[10] != 'T' || text[13] != ':' || text[16] != ':' ||
      text[19] != 'Z') {
    return std::nullopt;
  }
  auto number = [&](size_t pos, size_t len) -> std::optional<int> {
    int value = 0;
    for (size_t i = pos; i < pos + len; ++i) {
      if (!base::IsAsciiDigit(text[i])) {
        return std::nullopt;
      }
      value = value * 10 + (text[i] - '0');
    }
    return value;
  };
  std::optional<int> year = number(0, 4), month = number(5, 2),
                     day = number(8, 2), hour = number(11, 2),
                     minute = number(14, 2), second = number(17, 2);
  if (!year || !month || !day || !hour || !minute || !second) {
    return std::nullopt;
  }
  base::Time::Exploded exploded = {};
  exploded.year = *year;
  exploded.month = *month;
  exploded.day_of_month = *day;
  exploded.hour = *hour;
  exploded.minute = *minute;
  exploded.second = *second;
  base::Time time;
  if (!base::Time::FromUTCExploded(exploded, &time)) {
    return std::nullopt;
  }
  return time;
}

// A site entry exactly as Khoj writes it: a normalized host, or "*." and a
// normalized host.
bool IsValidSite(std::string_view site) {
  std::string_view host = site;
  if (host.starts_with("*.")) {
    host.remove_prefix(2);
  }
  return !host.empty() && NormalizeSiteHost(host) == host;
}

std::optional<ExamQuitCode> ParseQuitCode(const base::DictValue& dict) {
  for (const auto [key, value] : dict) {
    if (key != "algorithm" && key != "iterations" && key != "salt" &&
        key != "hash") {
      return std::nullopt;
    }
  }
  const std::string* algorithm = dict.FindString("algorithm");
  const std::optional<int> iterations = dict.FindInt("iterations");
  const std::string* salt = dict.FindString("salt");
  const std::string* hash = dict.FindString("hash");
  if (!algorithm || *algorithm != kQuitCodeAlgorithm || !iterations ||
      *iterations < kMinQuitCodeIterations ||
      *iterations > kMaxQuitCodeIterations || !salt || !hash) {
    return std::nullopt;
  }
  std::optional<std::vector<uint8_t>> salt_bytes = base::Base64Decode(*salt);
  std::optional<std::vector<uint8_t>> hash_bytes = base::Base64Decode(*hash);
  if (!salt_bytes || salt_bytes->size() < kMinSaltBytes ||
      salt_bytes->size() > kMaxSaltBytes || !hash_bytes ||
      hash_bytes->size() != kQuitHashBytes) {
    return std::nullopt;
  }
  ExamQuitCode code;
  code.iterations = *iterations;
  code.salt = std::move(*salt_bytes);
  code.hash = std::move(*hash_bytes);
  return code;
}

// The host of `url` as exam rules compare it: no trailing dot.
std::string_view RuleHost(const GURL& url) {
  std::string_view host = url.host();
  if (host.ends_with('.')) {
    host.remove_suffix(1);
  }
  return host;
}

// URLAllowlist entries: ".host" matches that host only, "host" the host
// and its subdomains.
std::string AllowlistEntry(std::string_view site) {
  if (site.starts_with("*.")) {
    return std::string(site.substr(2));
  }
  return "." + std::string(site);
}

const char* ReasonName(ExamEndReason reason) {
  switch (reason) {
    case ExamEndReason::kTimeUp:
      return "time";
    case ExamEndReason::kQuitCode:
      return "quitCode";
    case ExamEndReason::kGuardian:
      return "guardian";
  }
  return "time";
}

base::ListValue SitesList(const ExamConfig& config) {
  base::ListValue sites;
  for (const std::string& site : config.sites) {
    sites.Append(site);
  }
  return sites;
}

// Every tab of every window, in every profile.
std::vector<content::WebContents*> AllTabs() {
  std::vector<content::WebContents*> tabs;
#if BUILDFLAG(IS_ANDROID)
  TabModelList::ForEachAll([&tabs](TabModel* model) {
    for (int i = 0; i < model->GetTabCount(); ++i) {
      // Null for tabs that are not loaded yet; they are checked by the
      // safety throttle when they load.
      if (content::WebContents* contents = model->GetWebContentsAt(i)) {
        tabs.push_back(contents);
      }
    }
    return true;
  });
#else
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&tabs](BrowserWindowInterface* browser) {
        for (tabs::TabInterface* tab : browser->GetAllTabInterfaces()) {
          if (content::WebContents* contents = tab->GetContents()) {
            tabs.push_back(contents);
          }
        }
        return true;
      });
#endif
  return tabs;
}

bool HasBrowserWindows() {
#if BUILDFLAG(IS_ANDROID)
  return !TabModelList::models().empty();
#else
  return !GlobalBrowserCollection::GetInstance()->IsEmpty();
#endif
}

// True while a Khoj window is the window in front (computers) or Khoj
// shows a tab on screen (Android).
bool IsKhojInFront() {
#if BUILDFLAG(IS_ANDROID)
  bool found = false;
  TabModelList::ForEachAll([&found](TabModel* model) {
    if (!model->IsActiveModel()) {
      return true;
    }
    content::WebContents* contents = model->GetActiveWebContents();
    if (contents &&
        contents->GetVisibility() == content::Visibility::VISIBLE) {
      found = true;
      return false;
    }
    return true;
  });
  return found;
#else
  return GlobalBrowserCollection::GetInstance()->GetActiveBrowser() != nullptr;
#endif
}

void LoadInTab(content::WebContents* contents, const GURL& url) {
  content::NavigationController::LoadURLParams params(url);
  params.transition_type = ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
  contents->GetController().LoadURLWithParams(params);
}

GURL ExamPageUrl() {
  return GURL(std::string(content::kChromeUIScheme) + "://" + kExamHost +
              "/");
}

// File functions: run on the file sequence only.

struct FileState {
  std::string file;
  base::Time started;
  base::Time ends_at;
  int left_count = 0;
};

base::FilePath StatePath() {
  const base::FilePath dir = GuardianDir();
  return dir.empty() ? base::FilePath() : dir.Append(kStateFile);
}

base::FilePath PolicyPath() {
  const base::FilePath dir = GuardianDir();
  return dir.empty() ? base::FilePath()
                     : dir.Append(kPolicyDir).Append(kPolicyFile);
}

bool WriteJsonFile(const base::FilePath& path, const base::DictValue& dict) {
  std::optional<std::string> json = base::WriteJson(dict);
  return !path.empty() && json && base::CreateDirectory(path.DirName()) &&
         base::ImportantFileWriter::WriteFileAtomically(path, *json);
}

std::optional<FileState> ReadState() {
  const base::FilePath path = StatePath();
  std::string json;
  if (path.empty() ||
      !base::ReadFileToStringWithMaxSize(path, &json, kMaxStateBytes)) {
    return std::nullopt;
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict || dict->FindInt("version") != kStateVersion) {
    return std::nullopt;
  }
  const std::string* file = dict->FindString("file");
  std::optional<base::Time> started =
      base::ValueToTime(dict->Find("startedAt"));
  std::optional<base::Time> ends_at = base::ValueToTime(dict->Find("endsAt"));
  if (!file || !started || !ends_at) {
    return std::nullopt;
  }
  FileState state;
  state.file = *file;
  state.started = *started;
  state.ends_at = *ends_at;
  state.left_count =
      std::clamp(dict->FindInt("leftCount").value_or(0), 0, 100000);
  return state;
}

void WriteState(FileState state) {
  base::DictValue dict;
  dict.Set("version", kStateVersion);
  dict.Set("file", std::move(state.file));
  dict.Set("startedAt", base::TimeToValue(state.started));
  dict.Set("endsAt", base::TimeToValue(state.ends_at));
  dict.Set("leftCount", state.left_count);
  WriteJsonFile(StatePath(), dict);
}

void WritePolicies(base::DictValue policies) {
  WriteJsonFile(PolicyPath(), policies);
}

void DeleteExamFiles() {
  // The policies first: exam.json without them only shows the exam page;
  // policies without exam.json would lock the browser with no way out.
  const base::FilePath policy = PolicyPath();
  if (!policy.empty()) {
    base::DeleteFile(policy);
  }
  const base::FilePath state = StatePath();
  if (!state.empty()) {
    base::DeleteFile(state);
  }
}

}  // namespace

const char* ExamFileErrorName(ExamFileError error) {
  switch (error) {
    case ExamFileError::kTooLarge:
      return "too_large";
    case ExamFileError::kNotJson:
      return "not_json";
    case ExamFileError::kVersion:
      return "version";
    case ExamFileError::kUnknownKey:
      return "unknown_key";
    case ExamFileError::kTitle:
      return "title";
    case ExamFileError::kStartUrl:
      return "start_url";
    case ExamFileError::kSites:
      return "sites";
    case ExamFileError::kDuration:
      return "duration";
    case ExamFileError::kEndTime:
      return "end_time";
    case ExamFileError::kEnded:
      return "ended";
    case ExamFileError::kQuitCode:
      return "quit_code";
    case ExamFileError::kOptions:
      return "options";
    case ExamFileError::kRunning:
      return "running";
  }
  return "not_json";
}

ExamQuitCode::ExamQuitCode() = default;
ExamQuitCode::ExamQuitCode(const ExamQuitCode&) = default;
ExamQuitCode& ExamQuitCode::operator=(const ExamQuitCode&) = default;
ExamQuitCode::~ExamQuitCode() = default;

ExamConfig::ExamConfig() = default;
ExamConfig::ExamConfig(const ExamConfig&) = default;
ExamConfig& ExamConfig::operator=(const ExamConfig&) = default;
ExamConfig::~ExamConfig() = default;

std::string ExamConfigKey(std::string_view text) {
  return base::HexEncodeLower(crypto::hash::Sha256(text));
}

std::string ExamRequestKey(const GURL& url, std::string_view config_key) {
  return base::HexEncodeLower(crypto::hash::Sha256(
      url.GetWithoutRef().spec() + std::string(config_key)));
}

base::expected<ExamConfig, ExamFileError> ParseExamFile(std::string_view text,
                                                        base::Time now) {
  if (text.size() > kMaxExamFileBytes) {
    return base::unexpected(ExamFileError::kTooLarge);
  }
  if (!base::IsStringUTF8(text)) {
    return base::unexpected(ExamFileError::kNotJson);
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  if (!dict) {
    return base::unexpected(ExamFileError::kNotJson);
  }
  if (dict->FindInt("khojExam") != kExamFileVersion) {
    return base::unexpected(ExamFileError::kVersion);
  }
  // Strict: a misspelt option must not be ignored silently.
  for (const auto [key, value] : *dict) {
    if (key != "khojExam" && key != "title" && key != "startUrl" &&
        key != "allowedSites" && key != "durationMinutes" &&
        key != "endTime" && key != "quitCode" && key != "allowPrinting" &&
        key != "clearSiteData") {
      return base::unexpected(ExamFileError::kUnknownKey);
    }
  }

  ExamConfig config;
  const std::string* title = dict->FindString("title");
  if (!title) {
    return base::unexpected(ExamFileError::kTitle);
  }
  const std::u16string title16 =
      base::CollapseWhitespace(base::UTF8ToUTF16(*title), true);
  if (title16.empty() || title16.size() > kMaxExamTitle) {
    return base::unexpected(ExamFileError::kTitle);
  }
  config.title = base::UTF16ToUTF8(title16);

  const std::string* start = dict->FindString("startUrl");
  if (!start || start->size() > kMaxStartUrl) {
    return base::unexpected(ExamFileError::kStartUrl);
  }
  config.start_url = GURL(*start);
  if (!config.start_url.is_valid() ||
      !config.start_url.SchemeIs(url::kHttpsScheme) ||
      config.start_url.has_username() || config.start_url.has_password() ||
      NormalizeSiteHost(config.start_url.host()) !=
          RuleHost(config.start_url)) {
    return base::unexpected(ExamFileError::kStartUrl);
  }

  if (const base::Value* sites = dict->Find("allowedSites")) {
    if (!sites->is_list() || sites->GetList().size() > kMaxExamSites) {
      return base::unexpected(ExamFileError::kSites);
    }
    for (const base::Value& site : sites->GetList()) {
      if (!site.is_string() || !IsValidSite(site.GetString())) {
        return base::unexpected(ExamFileError::kSites);
      }
      config.sites.push_back(site.GetString());
    }
    std::ranges::sort(config.sites);
    auto duplicates = std::ranges::unique(config.sites);
    config.sites.erase(duplicates.begin(), duplicates.end());
  }

  const base::Value* duration = dict->Find("durationMinutes");
  if (duration) {
    if (!duration->is_int() || duration->GetInt() < kMinExamMinutes ||
        duration->GetInt() > kMaxExamMinutes) {
      return base::unexpected(ExamFileError::kDuration);
    }
    config.duration_minutes = duration->GetInt();
  }
  if (const base::Value* end = dict->Find("endTime")) {
    config.end_time =
        end->is_string() ? ParseUtcTime(end->GetString()) : std::nullopt;
    if (!config.end_time) {
      return base::unexpected(ExamFileError::kEndTime);
    }
    if (!now.is_null() && *config.end_time <= now) {
      return base::unexpected(ExamFileError::kEnded);
    }
  }
  if (!duration && !config.end_time) {
    return base::unexpected(ExamFileError::kDuration);
  }

  const base::DictValue* quit = dict->FindDict("quitCode");
  std::optional<ExamQuitCode> quit_code =
      quit ? ParseQuitCode(*quit) : std::nullopt;
  if (!quit_code) {
    return base::unexpected(ExamFileError::kQuitCode);
  }
  config.quit_code = std::move(*quit_code);

  for (const char* key : {"allowPrinting", "clearSiteData"}) {
    const base::Value* option = dict->Find(key);
    if (option && !option->is_bool()) {
      return base::unexpected(ExamFileError::kOptions);
    }
  }
  config.allow_printing = dict->FindBool("allowPrinting").value_or(false);
  config.clear_site_data = dict->FindBool("clearSiteData").value_or(true);
  config.config_key = ExamConfigKey(text);
  return config;
}

bool ExamAllowsHost(const ExamConfig& config, std::string_view host) {
  if (host.ends_with('.')) {
    host.remove_suffix(1);
  }
  if (host.empty()) {
    return false;
  }
  if (host == RuleHost(config.start_url)) {
    return true;
  }
  for (const std::string& site : config.sites) {
    std::string_view rule = site;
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

base::Time ExamEndTime(const ExamConfig& config, base::Time start) {
  base::Time end = start + base::Minutes(kMaxExamMinutes);
  if (config.duration_minutes > 0) {
    end = std::min(end, start + base::Minutes(config.duration_minutes));
  }
  if (config.end_time) {
    end = std::min(end, *config.end_time);
  }
  return end;
}

base::DictValue ExamPolicies(const ExamConfig& config) {
  base::DictValue policies;
  policies.Set("DeveloperToolsAvailability", 2);  // Not allowed.
  policies.Set("IncognitoModeAvailability", 1);   // Disabled.
  policies.Set("BrowserGuestModeEnabled", false);
  policies.Set("BrowserAddPersonEnabled", false);
  policies.Set("PasswordManagerEnabled", false);
  policies.Set("DownloadRestrictions", 3);  // Block all downloads.
  if (!config.allow_printing) {
    policies.Set("PrintingEnabled", false);
  }
  base::ListValue blocklist;
  blocklist.Append("*");
  policies.Set("URLBlocklist", std::move(blocklist));
  base::ListValue allowlist;
  allowlist.Append(AllowlistEntry(RuleHost(config.start_url)));
  for (const std::string& site : config.sites) {
    allowlist.Append(AllowlistEntry(site));
  }
  allowlist.Append(std::string(content::kChromeUIScheme) + "://" + kExamHost);
  allowlist.Append(url::kAboutBlankURL);
  policies.Set("URLAllowlist", std::move(allowlist));
#if !BUILDFLAG(IS_ANDROID)
  // Disables installed extensions without removing them; they come back
  // when this file is removed. Overrides the guardian's approved list.
  base::ListValue all;
  all.Append("*");
  policies.Set("ExtensionInstallBlocklist", std::move(all));
  policies.Set("ExtensionInstallAllowlist", base::ListValue());
#endif
  return policies;
}

bool VerifyExamQuitCode(const ExamQuitCode& quit_code, std::string_view code) {
  if (code.empty() || code.size() > 256 || quit_code.iterations < 1 ||
      quit_code.hash.size() != kQuitHashBytes) {
    return false;
  }
  std::array<uint8_t, kQuitHashBytes> actual;
  if (!PKCS5_PBKDF2_HMAC(code.data(), code.size(), quit_code.salt.data(),
                         quit_code.salt.size(),
                         static_cast<unsigned>(quit_code.iterations),
                         EVP_sha256(), actual.size(), actual.data())) {
    return false;
  }
  return CRYPTO_memcmp(actual.data(), quit_code.hash.data(),
                       kQuitHashBytes) == 0;
}

struct ExamMode::Saved {
  ExamConfig config;
  FileState state;
};

ExamMode::ExamMode()
    : file_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {}

ExamMode::~ExamMode() = default;

void ExamMode::Start() {
  file_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce([]() -> std::optional<Saved> {
        std::optional<FileState> state = ReadState();
        if (!state) {
          return std::nullopt;
        }
        // Checked again: the file may have been changed by hand.
        base::expected<ExamConfig, ExamFileError> config =
            ParseExamFile(state->file, base::Time());
        if (!config.has_value()) {
          // An unreadable exam cannot be enforced or ended properly: remove
          // it, with its policies.
          DeleteExamFiles();
          return std::nullopt;
        }
        return Saved{std::move(config.value()), std::move(*state)};
      }),
      base::BindOnce(&ExamMode::OnLoaded, weak_factory_.GetWeakPtr()));
}

void ExamMode::OnLoaded(std::optional<Saved> saved) {
  loaded_ = true;
  if (saved) {
    config_ = std::move(saved->config);
    file_text_ = std::move(saved->state.file);
    started_ = saved->state.started;
    // Never later than the file allows, even if exam.json was edited.
    ends_at_ = std::min(saved->state.ends_at, ExamEndTime(*config_, started_));
    left_count_ = saved->state.left_count;
    // Counted again only once Khoj has been in front.
    in_front_ = false;
    // The policies again, in case they were removed.
    file_runner_->PostTask(FROM_HERE,
                           base::BindOnce(&WritePolicies,
                                          ExamPolicies(*config_)));
    StartTimer();
  }
  std::vector<base::OnceClosure> waiting;
  waiting.swap(waiting_);
  for (base::OnceClosure& callback : waiting) {
    std::move(callback).Run();
  }
}

void ExamMode::Shutdown() {
  tick_timer_.Stop();
}

void ExamMode::WhenLoaded(base::OnceClosure callback) {
  if (loaded_) {
    std::move(callback).Run();
    return;
  }
  waiting_.push_back(std::move(callback));
}

void ExamMode::StartTimer() {
  tick_timer_.Start(FROM_HERE, kTick,
                    base::BindRepeating(&ExamMode::Tick,
                                        base::Unretained(this)));
}

bool ExamMode::AllowsNavigation(const GURL& url) const {
  if (!config_) {
    return true;
  }
  if (url.IsAboutBlank() || url.IsAboutSrcdoc()) {
    return true;
  }
  if (url.SchemeIs(content::kChromeUIScheme)) {
    return url.host() == kExamHost;
  }
  if (url.SchemeIsHTTPOrHTTPS()) {
    return ExamAllowsHost(*config_, url.host());
  }
  if (url.SchemeIsBlob()) {
    const url::Origin origin = url::Origin::Create(url);
    return (origin.scheme() == url::kHttpsScheme ||
            origin.scheme() == url::kHttpScheme) &&
           ExamAllowsHost(*config_, origin.host());
  }
  return false;
}

std::optional<std::string> ExamMode::RequestKeyFor(const GURL& url) const {
  if (!config_ || !url.SchemeIs(url::kHttpsScheme) ||
      !ExamAllowsHost(*config_, url.host())) {
    return std::nullopt;
  }
  return ExamRequestKey(url, config_->config_key);
}

base::expected<void, ExamFileError> ExamMode::Begin(
    std::string file_text,
    content::WebContents* initiator) {
  if (!loaded_ || config_) {
    return base::unexpected(ExamFileError::kRunning);
  }
  const base::Time now = base::Time::Now();
  base::expected<ExamConfig, ExamFileError> config =
      ParseExamFile(file_text, now);
  if (!config.has_value()) {
    return base::unexpected(config.error());
  }
  config_ = std::move(config.value());
  file_text_ = std::move(file_text);
  started_ = now;
  ends_at_ = ExamEndTime(*config_, now);
  left_count_ = 0;
  in_front_ = true;
  heads_up_shown_ = false;
  fullscreen_cooldown_ = 0;
  result_.reset();
  quit_failures_ = 0;
  quit_retry_at_ = base::TimeTicks();
  // exam.json first: policies without it would have no way to end.
  Save();
  file_runner_->PostTask(
      FROM_HERE, base::BindOnce(&WritePolicies, ExamPolicies(*config_)));
  StartTimer();
  // Not from inside the page's message: the page gets its reply first.
  if (initiator) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ExamMode::OpenExamTabs,
                                  weak_factory_.GetWeakPtr(),
                                  initiator->GetWeakPtr()));
  }
  return base::ok();
}

void ExamMode::OpenExamTabs(base::WeakPtr<content::WebContents> keep) {
  if (!config_ || !keep) {
    return;
  }
#if BUILDFLAG(IS_ANDROID)
  // Close every other tab, loaded or not, then open the test in this one.
  TabModelList::ForEachAll([&keep](TabModel* model) {
    for (int i = model->GetTabCount() - 1; i >= 0; --i) {
      if (model->GetWebContentsAt(i) != keep.get()) {
        model->CloseTabAt(i);
      }
    }
    return true;
  });
  LoadInTab(keep.get(), config_->start_url);
#else
  // Close every other tab in every window; khoj://exam stays, to show the
  // time left and to finish, and the test opens in a new tab next to it.
  // The window goes fullscreen on the next tick.
  BrowserWindowInterface* exam_window = nullptr;
  std::vector<base::WeakPtr<content::WebContents>> others;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        for (tabs::TabInterface* tab : browser->GetAllTabInterfaces()) {
          content::WebContents* contents = tab->GetContents();
          if (contents == keep.get()) {
            exam_window = browser;
          } else if (contents) {
            others.push_back(contents->GetWeakPtr());
          }
        }
        return true;
      });
  for (base::WeakPtr<content::WebContents>& contents : others) {
    if (contents) {
      contents->ClosePage();
    }
  }
  if (exam_window) {
    exam_window->OpenGURL(config_->start_url,
                          ui::mojom::WindowOpenDisposition::NEW_FOREGROUND_TAB);
  } else {
    LoadInTab(keep.get(), config_->start_url);
  }
#endif
}

void ExamMode::Tick() {
  if (!config_) {
    tick_timer_.Stop();
    return;
  }
  const base::Time now = base::Time::Now();
  if (now >= ends_at_) {
    // An exam that ended while Khoj was closed waits a little for the
    // restored windows, so its tabs close and its site data is cleared.
    if (!HasBrowserWindows() && ++wait_for_windows_ < kWaitForWindowsTicks) {
      return;
    }
    End(ExamEndReason::kTimeUp);
    return;
  }
  const bool front = IsKhojInFront();
  if (in_front_ && !front) {
    ++left_count_;
    Save();
  }
  in_front_ = front;
  if (!heads_up_shown_ && ends_at_ - now <= base::Minutes(kExamHeadsUpMinutes) &&
      ends_at_ - started_ > base::Minutes(kExamHeadsUpMinutes)) {
    heads_up_shown_ = true;
    ShowHeadsUp();
  }
#if !BUILDFLAG(IS_ANDROID)
  // Keep the window in front in fullscreen. Not while a page shows a video
  // in fullscreen, and not again straight away while the window changes.
  if (fullscreen_cooldown_ > 0) {
    --fullscreen_cooldown_;
    return;
  }
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->GetActiveBrowser();
  if (!browser || browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return;
  }
  ExclusiveAccessManager* manager = ExclusiveAccessManager::From(browser);
  if (!manager) {
    return;
  }
  FullscreenController* fullscreen = manager->fullscreen_controller();
  if (!fullscreen->IsFullscreenForBrowser() && !fullscreen->IsTabFullscreen()) {
    fullscreen->ToggleBrowserFullscreenMode(/*user_initiated=*/false);
    fullscreen_cooldown_ = kFullscreenCooldownTicks;
  }
#endif
}

void ExamMode::ShowHeadsUp() {
#if BUILDFLAG(IS_ANDROID)
  // As the daily time limit (ADR 0022): no pop-up on Android; khoj://exam
  // shows the time left.
  return;
#else
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
  Profile* profile = browser ? browser->GetProfile() : nullptr;
  NotificationDisplayService* service =
      profile ? NotificationDisplayServiceFactory::GetForProfile(profile)
              : nullptr;
  if (!service) {
    return;
  }
  const std::map<std::string, std::string> strings =
      LocalizedStrings(kBrowserStrings);
  message_center::RichNotificationData data;
  data.silent = true;
  message_center::Notification notification(
      message_center::NOTIFICATION_TYPE_SIMPLE, kHeadsUpId,
      base::UTF8ToUTF16(strings.at("examHeadsUpTitle")),
      base::UTF8ToUTF16(strings.at("examHeadsUpText")), ui::ImageModel(),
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

void ExamMode::Save() {
  if (!config_) {
    return;
  }
  FileState state;
  state.file = file_text_;
  state.started = started_;
  state.ends_at = ends_at_;
  state.left_count = left_count_;
  file_runner_->PostTask(FROM_HERE,
                         base::BindOnce(&WriteState, std::move(state)));
}

void ExamMode::CloseExamTabsAndClearData() {
  // Tabs on the exam's sites close; one khoj://exam tab shows the result.
  std::set<content::BrowserContext*> contexts;
  content::WebContents* exam_page = nullptr;
  std::vector<base::WeakPtr<content::WebContents>> exam_tabs;
  for (content::WebContents* contents : AllTabs()) {
    contexts.insert(contents->GetBrowserContext());
    const GURL url = contents->GetLastCommittedURL().is_empty()
                         ? contents->GetVisibleURL()
                         : contents->GetLastCommittedURL();
    if (!exam_page && url.SchemeIs(content::kChromeUIScheme) &&
        url.host() == kExamHost) {
      exam_page = contents;
    } else if (url.SchemeIsHTTPOrHTTPS() &&
               ExamAllowsHost(*config_, url.host())) {
      exam_tabs.push_back(contents->GetWeakPtr());
    }
  }
  if (!exam_page && !exam_tabs.empty() && exam_tabs.front()) {
    // No khoj://exam tab: the first exam tab shows the result instead.
    LoadInTab(exam_tabs.front().get(), ExamPageUrl());
    exam_tabs.erase(exam_tabs.begin());
  }
  for (base::WeakPtr<content::WebContents>& contents : exam_tabs) {
    if (contents) {
      contents->ClosePage();
    }
  }

  if (!config_->clear_site_data) {
    return;
  }
  // Cookies, site storage and cache of the exam's sites, by registrable
  // domain (cookies are kept per domain), in every profile with a window.
  std::set<std::string> domains;
  auto add = [&domains](std::string_view host) {
    std::string domain = net::registry_controlled_domains::GetDomainAndRegistry(
        host, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
    domains.insert(domain.empty() ? std::string(host) : domain);
  };
  add(RuleHost(config_->start_url));
  for (const std::string& site : config_->sites) {
    std::string_view host = site;
    if (host.starts_with("*.")) {
      host.remove_prefix(2);
    }
    add(host);
  }
  for (content::BrowserContext* context : contexts) {
    std::unique_ptr<content::BrowsingDataFilterBuilder> filter =
        content::BrowsingDataFilterBuilder::Create(
            content::BrowsingDataFilterBuilder::Mode::kDelete);
    for (const std::string& domain : domains) {
      filter->AddRegisterableDomain(domain);
    }
    context->GetBrowsingDataRemover()->RemoveWithFilter(
        base::Time(), base::Time::Max(),
        content::BrowsingDataRemover::DATA_TYPE_COOKIES |
            content::BrowsingDataRemover::DATA_TYPE_DOM_STORAGE |
            content::BrowsingDataRemover::DATA_TYPE_CACHE,
        content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB,
        std::move(filter));
  }
}

void ExamMode::End(ExamEndReason reason) {
  if (!config_) {
    return;
  }
  tick_timer_.Stop();
  ExamResult result;
  result.title = config_->title;
  result.reason = reason;
  result.started = started_;
  // Time up: when the time ran out, even if Khoj was closed then.
  result.ended = reason == ExamEndReason::kTimeUp
                     ? std::min(base::Time::Now(), ends_at_)
                     : base::Time::Now();
  result.left_count = left_count_;
  result_ = std::move(result);

  CloseExamTabsAndClearData();
#if !BUILDFLAG(IS_ANDROID)
  GlobalBrowserCollection::GetInstance()->ForEach(
      [](BrowserWindowInterface* browser) {
        ExclusiveAccessManager* manager = ExclusiveAccessManager::From(browser);
        if (manager &&
            manager->fullscreen_controller()->IsFullscreenForBrowser()) {
          manager->fullscreen_controller()->ToggleBrowserFullscreenMode(
              /*user_initiated=*/false);
        }
        return true;
      });
#endif
  config_.reset();
  file_text_.clear();
  wait_for_windows_ = 0;
  file_runner_->PostTask(FROM_HERE, base::BindOnce(&DeleteExamFiles));
}

int ExamMode::QuitCodeRetryAfterSeconds() const {
  const base::TimeDelta left = quit_retry_at_ - base::TimeTicks::Now();
  return left.is_positive() ? static_cast<int>(left.InSecondsF()) + 1 : 0;
}

void ExamMode::RecordQuitCodeAttempt(bool ok) {
  if (ok) {
    quit_failures_ = 0;
    quit_retry_at_ = base::TimeTicks();
    return;
  }
  ++quit_failures_;
  if (quit_failures_ >= 5) {
    const int doublings = std::min(quit_failures_ - 5, 5);
    quit_retry_at_ = base::TimeTicks::Now() +
                     std::min(base::Seconds(30) * (1 << doublings),
                              base::Minutes(10));
  }
}

base::DictValue ExamMode::GetStatus() const {
  base::DictValue status;
  status.Set("active", config_.has_value());
  if (config_) {
    const base::TimeDelta left =
        std::max(base::TimeDelta(), ends_at_ - base::Time::Now());
    status.Set("title", config_->title);
    status.Set("startUrl", config_->start_url.spec());
    status.Set("sites", SitesList(*config_));
    status.Set("startedAt", started_.InMillisecondsFSinceUnixEpoch());
    status.Set("endsAt", ends_at_.InMillisecondsFSinceUnixEpoch());
    status.Set("remainingSeconds", static_cast<int>(left.InSeconds()));
    status.Set("leftCount", left_count_);
    status.Set("configKey", config_->config_key);
    status.Set("allowPrinting", config_->allow_printing);
    status.Set("clearSiteData", config_->clear_site_data);
    status.Set("retryAfterSeconds", QuitCodeRetryAfterSeconds());
  }
  if (result_) {
    base::DictValue result;
    result.Set("title", result_->title);
    result.Set("reason", ReasonName(result_->reason));
    result.Set("startedAt", result_->started.InMillisecondsFSinceUnixEpoch());
    result.Set("endedAt", result_->ended.InMillisecondsFSinceUnixEpoch());
    result.Set("leftCount", result_->left_count);
    status.Set("result", std::move(result));
  }
  return status;
}

void ExamMode::ClearResult() {
  result_.reset();
}

}  // namespace khoj
