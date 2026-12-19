// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_update.h"

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/i18n/time_formatting.h"
#include "base/json/json_reader.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/version.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_update_key.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "crypto/hash.h"
#include "crypto/keypair.h"
#include "crypto/sign.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/command_line.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/win/registry.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/install_static/install_util.h"
#endif

namespace khoj {

namespace {

constexpr char kManifestUrl[] =
    "https://github.com/roshanasingh4/khoj-browser/releases/latest/download/"
    "update.json";
constexpr char kSignatureUrl[] =
    "https://github.com/roshanasingh4/khoj-browser/releases/latest/download/"
    "update.json.sig";
constexpr char kDownloadPrefix[] =
    "https://github.com/roshanasingh4/khoj-browser/releases/download/";
constexpr char kNotesPrefix[] =
    "https://github.com/roshanasingh4/khoj-browser/releases/";

constexpr size_t kMaxManifestBytes = 16 * 1024;
constexpr size_t kMaxSignatureBytes = 1024;
constexpr int64_t kMaxInstallerBytes = int64_t{1} << 31;  // 2 GiB.
constexpr base::TimeDelta kFirstCheckDelay = base::Minutes(1);
constexpr base::TimeDelta kCheckInterval = base::Hours(24);

// Automatic install: retry after 1, 2, 4, ... hours, at most a day apart.
constexpr base::TimeDelta kFirstRetryDelay = base::Hours(1);
constexpr base::TimeDelta kMaxRetryDelay = base::Hours(24);
constexpr size_t kMaxLogEntries = 10;

#if BUILDFLAG(IS_WIN) && defined(ARCH_CPU_X86_64)
constexpr char kPlatformKey[] = "windows-x64";
#elif BUILDFLAG(IS_MAC) && defined(ARCH_CPU_ARM64)
constexpr char kPlatformKey[] = "macos-arm64";
#elif BUILDFLAG(IS_MAC)
constexpr char kPlatformKey[] = "macos-x64";
#elif BUILDFLAG(IS_ANDROID) && defined(ARCH_CPU_ARM64)
constexpr char kPlatformKey[] = "android-arm64";
#elif BUILDFLAG(IS_ANDROID) && defined(ARCH_CPU_ARMEL)
constexpr char kPlatformKey[] = "android-arm";
#elif BUILDFLAG(IS_LINUX) && defined(ARCH_CPU_X86_64)
constexpr char kPlatformKey[] = "linux-x64";
#else
constexpr char kPlatformKey[] = "unsupported";
#endif

#if BUILDFLAG(IS_WIN)
// The school policy: HKLM\SOFTWARE\Policies\Khoj, DWORD AutoInstallUpdates
// (1 on, 0 off). Only administrators can write under HKLM.
constexpr wchar_t kPolicyKey[] = L"SOFTWARE\\Policies\\Khoj";
constexpr wchar_t kAutoInstallValue[] = L"AutoInstallUpdates";
// Folder in the user data dir for automatic downloads.
constexpr base::FilePath::CharType kUpdateDirName[] =
    FILE_PATH_LITERAL("Khoj Update");
// Chromium's installer switch (chrome/installer/util/util_constants.h,
// installer::switches::kDoNotLaunchChrome): do not start the browser after
// installing. The installer is per-user and silent by default.
constexpr char kDoNotLaunchChromeSwitch[] = "do-not-launch-chrome";
// The installer normally takes under a minute; give slow computers time.
constexpr base::TimeDelta kInstallerTimeout = base::Minutes(20);
#endif

constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("khoj_update_check", R"(
      semantics {
        sender: "Khoj update check"
        description:
          "Fetches the signed description of the latest Khoj release from "
          "GitHub, and the installer when the user asks for it."
        trigger:
          "A minute after start, once a day, and when the user presses "
          "Check now or Download in khoj://update. When a school or "
          "guardian turned on automatic install, the installer is also "
          "downloaded without a click."
        data: "None. The request carries no cookies or identifiers."
        destination: OTHER
        destination_other: "GitHub Releases (github.com)."
      }
      policy {
        cookies_allowed: NO
        setting:
          "Automatic downloads follow the AutoInstallUpdates setting "
          "(Windows registry policy or khoj://guardian)."
        policy_exception_justification:
          "The daily check is not controlled by policy: security updates "
          "matter."
      })");

std::unique_ptr<network::SimpleURLLoader> MakeLoader(const GURL& url) {
  auto request = std::make_unique<network::ResourceRequest>();
  request->url = url;
  request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  std::unique_ptr<network::SimpleURLLoader> loader =
      network::SimpleURLLoader::Create(std::move(request), kTrafficAnnotation);
  loader->SetRetryOptions(
      2, network::SimpleURLLoader::RETRY_ON_NETWORK_CHANGE |
             network::SimpleURLLoader::RETRY_ON_5XX);
  return loader;
}

bool IsHex64(std::string_view text) {
  return text.size() == 64 && std::ranges::all_of(text, [](char c) {
           return base::IsAsciiDigit(c) || (c >= 'a' && c <= 'f');
         });
}

bool IsVersion(std::string_view text) {
  const base::Version version(text);
  return version.IsValid() && version.components().size() == 3;
}

// True if `file` is exactly `expected_size` bytes with SHA-256
// `expected_sha256` (lowercase hex). Reads from the start of the file.
bool FileMatches(base::File& file,
                 const std::string& expected_sha256,
                 int64_t expected_size) {
  if (!file.IsValid() || file.GetLength() != expected_size ||
      file.Seek(base::File::FROM_BEGIN, 0) != 0) {
    return false;
  }
  crypto::hash::Hasher hasher(crypto::hash::kSha256);
  std::vector<uint8_t> buffer(1 << 20);
  int64_t total = 0;
  while (true) {
    std::optional<size_t> read = file.ReadAtCurrentPos(buffer);
    if (!read) {
      return false;
    }
    if (*read == 0) {
      break;
    }
    total += static_cast<int64_t>(*read);
    hasher.Update(base::span(buffer).first(*read));
  }
  std::array<uint8_t, crypto::hash::kSha256Size> digest;
  hasher.Finish(digest);
  return total == expected_size &&
         base::HexEncodeLower(digest) == expected_sha256;
}

// Runs on a thread pool: checks the downloaded installer and moves it into
// place. Returns the final path, or an empty path (and deletes the file) if
// it does not match.
base::FilePath VerifyAndMove(base::FilePath temp,
                             base::FilePath final_path,
                             std::string expected_sha256,
                             int64_t expected_size) {
  base::File file(temp, base::File::FLAG_OPEN | base::File::FLAG_READ);
  const bool matches = FileMatches(file, expected_sha256, expected_size);
  file.Close();
  if (!matches) {
    base::DeleteFile(temp);
    return base::FilePath();
  }
  const base::FilePath target = base::GetUniquePath(final_path);
  if (target.empty() || !base::Move(temp, target)) {
    base::DeleteFile(temp);
    return base::FilePath();
  }
  return target;
}

#if BUILDFLAG(IS_WIN)
// <user data dir>/Khoj Update, emptied and created. Empty on failure.
// Thread pool.
base::FilePath PrepareUpdateDir() {
  base::FilePath user_data_dir;
  if (!base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir)) {
    return base::FilePath();
  }
  const base::FilePath dir = user_data_dir.Append(kUpdateDirName);
  // Leftovers of an earlier attempt are never reused.
  base::DeletePathRecursively(dir);
  if (!base::CreateDirectory(dir)) {
    return base::FilePath();
  }
  return dir;
}

// Thread pool, may wait for the installer. Checks the file against the
// signed manifest and runs it. Returns an empty string on success, or an
// error code for the log. The file is always deleted afterwards.
std::string VerifyAndRunInstaller(base::FilePath path,
                                  std::string expected_sha256,
                                  int64_t expected_size) {
  std::string error;
  {
    // Others may read the file but not change it while it is checked and
    // run, so it cannot be swapped between the check and the launch.
    base::File file(path, base::File::FLAG_OPEN | base::File::FLAG_READ |
                              base::File::FLAG_WIN_EXCLUSIVE_WRITE);
    if (!FileMatches(file, expected_sha256, expected_size)) {
      error = "mismatch";
    } else {
      base::CommandLine command_line(path);
      command_line.AppendSwitch(kDoNotLaunchChromeSwitch);
      base::LaunchOptions options;
      options.start_hidden = true;
      options.feedback_cursor_off = true;
      options.current_directory = path.DirName();
      base::Process process = base::LaunchProcess(command_line, options);
      int exit_code = -1;
      if (!process.IsValid()) {
        error = "launch";
      } else if (!process.WaitForExitWithTimeout(kInstallerTimeout,
                                                 &exit_code)) {
        error = "timeout";
      } else if (exit_code != 0) {
        // installer::InstallStatus (chrome/installer/util/util_constants.h).
        error = "installer:" + base::NumberToString(exit_code);
      }
    }
  }
  base::DeleteFile(path);
  return error;
}

// True if this browser was installed for the current user by Khoj's
// (Chromium's) installer and is the copy that installer registered.
bool IsPerUserInstall() {
  if (install_static::IsSystemInstall()) {
    return false;
  }
  base::win::RegKey key(HKEY_CURRENT_USER,
                        install_static::GetClientsKeyPath().c_str(),
                        KEY_QUERY_VALUE | KEY_WOW64_32KEY);
  std::wstring registered;
  if (!key.Valid() || key.ReadValue(L"pv", &registered) != ERROR_SUCCESS ||
      base::WideToUTF8(registered) != kChromiumVersion) {
    return false;
  }
  base::FilePath exe;
  return base::PathService::Get(base::FILE_EXE, &exe) &&
         base::DirectoryExists(exe.DirName().AppendASCII(kChromiumVersion));
}
#endif  // BUILDFLAG(IS_WIN)

const char* StatusName(UpdateChecker::Status status) {
  switch (status) {
    case UpdateChecker::Status::kNotConfigured:
      return "notConfigured";
    case UpdateChecker::Status::kIdle:
      return "idle";
    case UpdateChecker::Status::kChecking:
      return "checking";
    case UpdateChecker::Status::kUpToDate:
      return "upToDate";
    case UpdateChecker::Status::kAvailable:
      return "available";
    case UpdateChecker::Status::kCheckFailed:
      return "checkFailed";
    case UpdateChecker::Status::kDownloading:
      return "downloading";
    case UpdateChecker::Status::kDownloaded:
      return "downloaded";
    case UpdateChecker::Status::kDownloadFailed:
      return "downloadFailed";
    case UpdateChecker::Status::kInstalling:
      return "installing";
    case UpdateChecker::Status::kRestartRequired:
      return "restartRequired";
    case UpdateChecker::Status::kInstallFailed:
      return "installFailed";
  }
  return "idle";
}

const char* AutoInstallName(AutoInstall setting) {
  switch (setting) {
    case AutoInstall::kOff:
      return "off";
    case AutoInstall::kGuardian:
      return "guardian";
    case AutoInstall::kSchool:
      return "school";
    case AutoInstall::kTurnedOffBySchool:
      return "schoolOff";
  }
  return "off";
}

const char* EligibilityName(AutoInstallEligibility eligibility) {
  switch (eligibility) {
    case AutoInstallEligibility::kEligible:
      return "eligible";
    case AutoInstallEligibility::kNoDownload:
      return "noDownload";
    case AutoInstallEligibility::kSameChromium:
      return "sameChromium";
    case AutoInstallEligibility::kNotPerUserInstall:
      return "notPerUser";
    case AutoInstallEligibility::kUnsupportedPlatform:
      return "unsupported";
  }
  return "unsupported";
}

bool IsChromiumVersion(std::string_view text) {
  const base::Version version(text);
  return version.IsValid() && version.components().size() == 4;
}

}  // namespace

UpdateInfo::UpdateInfo() = default;
UpdateInfo::UpdateInfo(const UpdateInfo&) = default;
UpdateInfo& UpdateInfo::operator=(const UpdateInfo&) = default;
UpdateInfo::~UpdateInfo() = default;

bool UpdatesConfigured() {
  return !kUpdatePublicKeys.empty();
}

bool AutoInstallSupportedOnPlatform() {
#if BUILDFLAG(IS_WIN) && defined(ARCH_CPU_X86_64)
  return true;
#else
  return false;
#endif
}

AutoInstallEligibility CheckAutoInstallEligibility(
    const UpdateInfo& info,
    std::string_view running_chromium) {
  if (!AutoInstallSupportedOnPlatform()) {
    return AutoInstallEligibility::kUnsupportedPlatform;
  }
  if (!info.download_url.is_valid() ||
      !info.download_url.ExtractFileName().ends_with(".exe")) {
    return AutoInstallEligibility::kNoDownload;
  }
  // Chromium's installer names the install folder after the Chromium
  // version and cannot replace a running copy of the same version.
  const base::Version running(running_chromium);
  const base::Version release(info.chromium);
  if (!running.IsValid() || !release.IsValid() || release <= running) {
    return AutoInstallEligibility::kSameChromium;
  }
  return AutoInstallEligibility::kEligible;
}

bool VerifyUpdateManifest(std::string_view manifest,
                          std::string_view signature_b64) {
  std::optional<std::vector<uint8_t>> signature = base::Base64Decode(
      base::TrimWhitespaceASCII(signature_b64, base::TRIM_ALL));
  if (!signature || signature->size() != 64) {
    return false;
  }
  for (const UpdatePublicKey& key : kUpdatePublicKeys) {
    const crypto::keypair::PublicKey public_key =
        crypto::keypair::PublicKey::FromEd25519PublicKey(key);
    if (crypto::sign::Verify(crypto::sign::ED25519, public_key,
                             base::as_byte_span(manifest), *signature)) {
      return true;
    }
  }
  return false;
}

std::optional<UpdateInfo> ParseUpdateManifest(std::string_view json,
                                              std::string_view platform) {
  if (json.size() > kMaxManifestBytes) {
    return std::nullopt;
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict || dict->FindInt("schema") != 1) {
    return std::nullopt;
  }
  const std::string* version = dict->FindString("version");
  if (!version || !IsVersion(*version)) {
    return std::nullopt;
  }
  UpdateInfo info;
  info.version = *version;
  if (const base::Value* chromium = dict->Find("chromium")) {
    if (!chromium->is_string() || !IsChromiumVersion(chromium->GetString())) {
      return std::nullopt;
    }
    info.chromium = chromium->GetString();
  }
  if (const std::string* released = dict->FindString("released")) {
    info.released = released->substr(0, 10);
  }
  if (const std::string* notes = dict->FindString("notes_url")) {
    const GURL notes_url(*notes);
    if (notes_url.is_valid() && notes->starts_with(kNotesPrefix)) {
      info.notes_url = notes_url;
    }
  }
  info.critical = dict->FindBool("critical").value_or(false);
  const base::DictValue* downloads = dict->FindDict("downloads");
  const base::DictValue* entry =
      downloads ? downloads->FindDict(platform) : nullptr;
  if (entry) {
    const std::string* url = entry->FindString("url");
    const std::string* sha256 = entry->FindString("sha256");
    const std::optional<double> size = entry->FindDouble("size");
    if (!url || !url->starts_with(kDownloadPrefix) || !sha256 ||
        !IsHex64(*sha256) || !size || *size <= 0 ||
        *size > static_cast<double>(kMaxInstallerBytes) ||
        static_cast<double>(static_cast<int64_t>(*size)) != *size) {
      return std::nullopt;
    }
    info.download_url = GURL(*url);
    info.sha256 = *sha256;
    info.size = static_cast<int64_t>(*size);
    if (!info.download_url.is_valid() ||
        info.download_url.ExtractFileName().empty()) {
      return std::nullopt;
    }
  }
  return info;
}

UpdateChecker::UpdateChecker()
    : status_(UpdatesConfigured() ? Status::kIdle : Status::kNotConfigured) {}

UpdateChecker::~UpdateChecker() = default;

void UpdateChecker::Start() {
  if (!UpdatesConfigured()) {
    return;
  }
  // Learn early whether automatic install is on, for the page and for
  // retrying failed checks.
  RefreshAutoInstall();
  first_check_timer_.Start(FROM_HERE, kFirstCheckDelay,
                           base::BindOnce(&UpdateChecker::CheckNow,
                                          weak_factory_.GetWeakPtr()));
  daily_timer_.Start(FROM_HERE, kCheckInterval,
                     base::BindRepeating(&UpdateChecker::CheckNow,
                                         weak_factory_.GetWeakPtr()));
}

void UpdateChecker::CheckNow() {
  // Once an update is installed, only a restart changes anything.
  if (status_ == Status::kNotConfigured || status_ == Status::kChecking ||
      status_ == Status::kDownloading || status_ == Status::kInstalling ||
      status_ == Status::kRestartRequired) {
    return;
  }
  retry_timer_.Stop();
  status_ = Status::kChecking;
  std::unique_ptr<network::SimpleURLLoader> loader =
      MakeLoader(GURL(kManifestUrl));
  network::SimpleURLLoader* raw = loader.get();
  raw->DownloadToString(
      g_browser_process->shared_url_loader_factory().get(),
      base::BindOnce(&UpdateChecker::OnManifest, weak_factory_.GetWeakPtr(),
                     std::move(loader)),
      kMaxManifestBytes);
}

void UpdateChecker::OnManifest(
    std::unique_ptr<network::SimpleURLLoader> loader,
    std::optional<std::string> body) {
  if (!body) {
    CheckFailed("check");
    return;
  }
  std::unique_ptr<network::SimpleURLLoader> sig_loader =
      MakeLoader(GURL(kSignatureUrl));
  network::SimpleURLLoader* raw = sig_loader.get();
  raw->DownloadToString(
      g_browser_process->shared_url_loader_factory().get(),
      base::BindOnce(&UpdateChecker::OnSignature, weak_factory_.GetWeakPtr(),
                     std::move(*body), std::move(sig_loader)),
      kMaxSignatureBytes);
}

void UpdateChecker::OnSignature(
    std::string manifest,
    std::unique_ptr<network::SimpleURLLoader> loader,
    std::optional<std::string> body) {
  if (!body) {
    CheckFailed("check");
    return;
  }
  if (!VerifyUpdateManifest(manifest, *body)) {
    CheckFailed("signature");
    return;
  }
  std::optional<UpdateInfo> info = ParseUpdateManifest(manifest, kPlatformKey);
  if (!info) {
    CheckFailed("manifest");
    return;
  }
  last_checked_ = base::Time::Now();
  if (base::Version(info->version) > base::Version(kKhojVersion)) {
    available_ = std::move(info);
    status_ = Status::kAvailable;
    MaybeAutoInstall();
  } else {
    available_.reset();
    status_ = Status::kUpToDate;
  }
}

void UpdateChecker::Download(const base::FilePath& download_dir) {
  if (status_ != Status::kAvailable && status_ != Status::kDownloadFailed) {
    return;
  }
  if (!available_ || !available_->download_url.is_valid() ||
      download_dir.empty()) {
    status_ = Status::kDownloadFailed;
    return;
  }
  status_ = Status::kDownloading;
  progress_percent_ = 0;
  std::unique_ptr<network::SimpleURLLoader> loader =
      MakeLoader(available_->download_url);
  loader->SetOnDownloadProgressCallback(base::BindRepeating(
      &UpdateChecker::OnDownloadProgress, weak_factory_.GetWeakPtr()));
  network::SimpleURLLoader* raw = loader.get();
  const base::FilePath final_path = download_dir.AppendASCII(
      available_->download_url.ExtractFileName());
  raw->DownloadToFile(
      g_browser_process->shared_url_loader_factory().get(),
      base::BindOnce(&UpdateChecker::OnDownloaded, weak_factory_.GetWeakPtr(),
                     std::move(loader)),
      final_path.AddExtensionASCII("download"), available_->size);
}

void UpdateChecker::OnDownloadProgress(uint64_t current) {
  if (available_ && available_->size > 0) {
    progress_percent_ = static_cast<int>(
        std::min<uint64_t>(100, current * 100 /
                                    static_cast<uint64_t>(available_->size)));
  }
}

void UpdateChecker::OnDownloaded(
    std::unique_ptr<network::SimpleURLLoader> loader,
    base::FilePath path) {
  if (path.empty() || loader->NetError() != 0 || !available_) {
    if (!path.empty()) {
      base::ThreadPool::PostTask(
          FROM_HERE, {base::MayBlock()},
          base::BindOnce(base::IgnoreResult(&base::DeleteFile), path));
    }
    status_ = Status::kDownloadFailed;
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&VerifyAndMove, path, path.RemoveFinalExtension(),
                     available_->sha256, available_->size),
      base::BindOnce(&UpdateChecker::OnVerified, weak_factory_.GetWeakPtr()));
}

void UpdateChecker::OnVerified(base::FilePath final_path) {
  if (final_path.empty()) {
    status_ = Status::kDownloadFailed;
    return;
  }
  downloaded_file_ = final_path;
  progress_percent_ = 100;
  status_ = Status::kDownloaded;
}

// static
UpdateChecker::AutoInstallState UpdateChecker::ReadAutoInstallState() {
  AutoInstallState state;
#if BUILDFLAG(IS_WIN)
  state.per_user_install = IsPerUserInstall();
  // The school's policy comes first, as operating-system policies do for
  // the guardian's other settings (ADR 0007).
  base::win::RegKey policy(HKEY_LOCAL_MACHINE, kPolicyKey, KEY_QUERY_VALUE);
  DWORD value = 0;
  if (policy.Valid() &&
      policy.ReadValueDW(kAutoInstallValue, &value) == ERROR_SUCCESS) {
    state.setting =
        value == 1 ? AutoInstall::kSchool : AutoInstall::kTurnedOffBySchool;
    return state;
  }
  const GuardianState guardian = LoadGuardianState(GuardianDir());
  if (guardian.has_pin && guardian.settings.auto_install_updates) {
    state.setting = AutoInstall::kGuardian;
  }
#endif
  return state;
}

void UpdateChecker::MaybeAutoInstall() {
  if (available_) {
    eligibility_ = CheckAutoInstallEligibility(*available_, kChromiumVersion);
  }
  RefreshAutoInstall();
}

void UpdateChecker::RefreshAutoInstall() {
  if (!AutoInstallSupportedOnPlatform()) {
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
      base::BindOnce(&UpdateChecker::ReadAutoInstallState),
      base::BindOnce(&UpdateChecker::OnAutoInstallState,
                     weak_factory_.GetWeakPtr()));
}

void UpdateChecker::OnAutoInstallState(AutoInstallState state) {
  auto_install_ = state;
  if (status_ != Status::kAvailable || !available_) {
    return;
  }
  eligibility_ = CheckAutoInstallEligibility(*available_, kChromiumVersion);
  if (eligibility_ == AutoInstallEligibility::kEligible &&
      !state.per_user_install) {
    eligibility_ = AutoInstallEligibility::kNotPerUserInstall;
  }
  if (state.setting != AutoInstall::kGuardian &&
      state.setting != AutoInstall::kSchool) {
    return;
  }
  if (eligibility_ != AutoInstallEligibility::kEligible) {
    // The page explains why; the user can still download it by hand.
    return;
  }
#if BUILDFLAG(IS_WIN)
  status_ = Status::kInstalling;
  progress_percent_ = 0;
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
      base::BindOnce(&PrepareUpdateDir),
      base::BindOnce(&UpdateChecker::OnUpdateDirReady,
                     weak_factory_.GetWeakPtr()));
#endif
}

void UpdateChecker::OnUpdateDirReady(base::FilePath dir) {
  if (dir.empty() || !available_) {
    AutoInstallFailed("folder");
    return;
  }
  std::unique_ptr<network::SimpleURLLoader> loader =
      MakeLoader(available_->download_url);
  loader->SetOnDownloadProgressCallback(base::BindRepeating(
      &UpdateChecker::OnDownloadProgress, weak_factory_.GetWeakPtr()));
  network::SimpleURLLoader* raw = loader.get();
  raw->DownloadToFile(
      g_browser_process->shared_url_loader_factory().get(),
      base::BindOnce(&UpdateChecker::OnAutoDownloaded,
                     weak_factory_.GetWeakPtr(), std::move(loader)),
      dir.AppendASCII(available_->download_url.ExtractFileName()),
      available_->size);
}

void UpdateChecker::OnAutoDownloaded(
    std::unique_ptr<network::SimpleURLLoader> loader,
    base::FilePath path) {
  if (path.empty() || loader->NetError() != 0 || !available_) {
    if (!path.empty()) {
      base::ThreadPool::PostTask(
          FROM_HERE, {base::MayBlock()},
          base::BindOnce(base::IgnoreResult(&base::DeleteFile), path));
    }
    AutoInstallFailed("download");
    return;
  }
#if BUILDFLAG(IS_WIN)
  progress_percent_ = 100;
  // The installer runs on its own; the browser does not wait for it at
  // shutdown, and the next attempt cleans up any leftovers.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::WithBaseSyncPrimitives(),
       base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&VerifyAndRunInstaller, path, available_->sha256,
                     available_->size),
      base::BindOnce(&UpdateChecker::OnInstallerFinished,
                     weak_factory_.GetWeakPtr()));
#endif
}

void UpdateChecker::OnInstallerFinished(std::string error) {
  if (!error.empty()) {
    AutoInstallFailed(error);
    return;
  }
  failures_ = 0;
  next_retry_ = base::Time();
  restart_version_ = available_ ? available_->version : std::string();
  status_ = Status::kRestartRequired;
}

void UpdateChecker::AutoInstallFailed(const std::string& code) {
  AddLog(code);
  status_ = Status::kInstallFailed;
  ScheduleRetry();
}

void UpdateChecker::CheckFailed(const std::string& code) {
  status_ = Status::kCheckFailed;
  // With automatic install on, a failed check is retried sooner than the
  // daily check, so school computers do not stay a day behind.
  if (auto_install_.setting == AutoInstall::kGuardian ||
      auto_install_.setting == AutoInstall::kSchool) {
    AddLog(code);
    ScheduleRetry();
  }
}

void UpdateChecker::ScheduleRetry() {
  ++failures_;
  // 1, 2, 4, 8, 16 hours, then once a day.
  const base::TimeDelta delay = std::min(
      kFirstRetryDelay * (1 << std::min(failures_ - 1, 5)), kMaxRetryDelay);
  next_retry_ = base::Time::Now() + delay;
  retry_timer_.Start(FROM_HERE, delay,
                     base::BindOnce(&UpdateChecker::CheckNow,
                                    weak_factory_.GetWeakPtr()));
}

void UpdateChecker::AddLog(const std::string& code) {
  log_.push_back({base::Time::Now(), code});
  if (log_.size() > kMaxLogEntries) {
    log_.erase(log_.begin());
  }
}

base::DictValue UpdateChecker::ToDict() const {
  base::DictValue dict;
  dict.Set("status", StatusName(status_));
  dict.Set("currentVersion", kKhojVersion);
  dict.Set("lastChecked",
           last_checked_.is_null()
               ? std::string()
               : base::UTF16ToUTF8(
                     base::TimeFormatFriendlyDateAndTime(last_checked_)));
  dict.Set("progress", progress_percent_);
  if (available_) {
    dict.Set("version", available_->version);
    dict.Set("released", available_->released);
    dict.Set("notesUrl", available_->notes_url.is_valid()
                             ? available_->notes_url.spec()
                             : std::string());
    dict.Set("critical", available_->critical);
    dict.Set("canDownload", available_->download_url.is_valid());
    dict.Set("sizeMb",
             static_cast<int>((available_->size + (1 << 19)) >> 20));
  }
  dict.Set("fileName", downloaded_file_.BaseName().AsUTF8Unsafe());

  base::DictValue auto_install;
  auto_install.Set("supported", AutoInstallSupportedOnPlatform());
  auto_install.Set("setting", AutoInstallName(auto_install_.setting));
  auto_install.Set("eligibility", EligibilityName(eligibility_));
  auto_install.Set("restartVersion", restart_version_);
  auto_install.Set(
      "nextRetry",
      next_retry_.is_null()
          ? std::string()
          : base::UTF16ToUTF8(base::TimeFormatFriendlyDateAndTime(next_retry_)));
  base::ListValue log;
  for (const LogEntry& entry : log_) {
    base::DictValue item;
    item.Set("time", base::UTF16ToUTF8(
                         base::TimeFormatFriendlyDateAndTime(entry.time)));
    item.Set("code", entry.code);
    log.Append(std::move(item));
  }
  auto_install.Set("log", std::move(log));
  dict.Set("autoInstall", std::move(auto_install));
  return dict;
}

}  // namespace khoj
