// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_update.h"

#include <utility>

#include "base/base64.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/i18n/time_formatting.h"
#include "base/json/json_reader.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/version.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/khoj/khoj_update_key.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "crypto/hash.h"
#include "crypto/keypair.h"
#include "crypto/sign.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"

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

constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("khoj_update_check", R"(
      semantics {
        sender: "Khoj update check"
        description:
          "Fetches the signed description of the latest Khoj release from "
          "GitHub, and the installer when the user asks for it."
        trigger:
          "A minute after start, once a day, and when the user presses "
          "Check now or Download in khoj://update."
        data: "None. The request carries no cookies or identifiers."
        destination: OTHER
        destination_other: "GitHub Releases (github.com)."
      }
      policy {
        cookies_allowed: NO
        setting: "None yet."
        policy_exception_justification: "Not controlled by policy yet."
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

// Runs on a thread pool: checks the downloaded installer and moves it into
// place. Returns the final path, or an empty path (and deletes the file) if
// it does not match.
base::FilePath VerifyAndMove(base::FilePath temp,
                             base::FilePath final_path,
                             std::string expected_sha256,
                             int64_t expected_size) {
  base::File file(temp, base::File::FLAG_OPEN | base::File::FLAG_READ);
  if (!file.IsValid() || file.GetLength() != expected_size) {
    base::DeleteFile(temp);
    return base::FilePath();
  }
  crypto::hash::Hasher hasher(crypto::hash::kSha256);
  std::vector<uint8_t> buffer(1 << 20);
  while (true) {
    std::optional<size_t> read = file.ReadAtCurrentPos(buffer);
    if (!read) {
      base::DeleteFile(temp);
      return base::FilePath();
    }
    if (*read == 0) {
      break;
    }
    hasher.Update(base::span(buffer).first(*read));
  }
  file.Close();
  std::array<uint8_t, crypto::hash::kSha256Size> digest;
  hasher.Finish(digest);
  if (base::HexEncodeLower(digest) != expected_sha256) {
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
  }
  return "idle";
}

}  // namespace

UpdateInfo::UpdateInfo() = default;
UpdateInfo::UpdateInfo(const UpdateInfo&) = default;
UpdateInfo& UpdateInfo::operator=(const UpdateInfo&) = default;
UpdateInfo::~UpdateInfo() = default;

bool UpdatesConfigured() {
  return !kUpdatePublicKeys.empty();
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
        *size > static_cast<double>(kMaxInstallerBytes)) {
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
  first_check_timer_.Start(FROM_HERE, kFirstCheckDelay,
                           base::BindOnce(&UpdateChecker::CheckNow,
                                          weak_factory_.GetWeakPtr()));
  daily_timer_.Start(FROM_HERE, kCheckInterval,
                     base::BindRepeating(&UpdateChecker::CheckNow,
                                         weak_factory_.GetWeakPtr()));
}

void UpdateChecker::CheckNow() {
  if (status_ == Status::kNotConfigured || status_ == Status::kChecking ||
      status_ == Status::kDownloading) {
    return;
  }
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
    status_ = Status::kCheckFailed;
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
  if (!body || !VerifyUpdateManifest(manifest, *body)) {
    status_ = Status::kCheckFailed;
    return;
  }
  std::optional<UpdateInfo> info = ParseUpdateManifest(manifest, kPlatformKey);
  if (!info) {
    status_ = Status::kCheckFailed;
    return;
  }
  last_checked_ = base::Time::Now();
  if (base::Version(info->version) > base::Version(kKhojVersion)) {
    available_ = std::move(info);
    status_ = Status::kAvailable;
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
  return dict;
}

}  // namespace khoj
