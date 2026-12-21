// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_guardian.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>

#include "base/base64.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/path_service.h"
#include "base/rand_util.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "chrome/common/chrome_paths.h"
#include "third_party/boringssl/src/include/openssl/digest.h"
#include "third_party/boringssl/src/include/openssl/evp.h"
#include "third_party/boringssl/src/include/openssl/mem.h"

namespace khoj {

namespace {

constexpr base::FilePath::CharType kPinFile[] =
    FILE_PATH_LITERAL("guardian.json");
constexpr base::FilePath::CharType kPolicyDir[] = FILE_PATH_LITERAL("managed");
constexpr base::FilePath::CharType kPolicyFile[] =
    FILE_PATH_LITERAL("guardian.json");

constexpr int kFormatVersion = 1;
constexpr int kIterations = 200000;
constexpr size_t kSaltBytes = 16;
constexpr size_t kHashBytes = 32;

constexpr char kFamilyDnsTemplate[] =
    "https://family.cloudflare-dns.com/dns-query";

std::optional<std::array<uint8_t, kHashBytes>> HashPin(
    std::string_view pin,
    base::span<const uint8_t> salt,
    int iterations) {
  std::array<uint8_t, kHashBytes> out;
  if (!PKCS5_PBKDF2_HMAC(pin.data(), pin.size(), salt.data(), salt.size(),
                         static_cast<unsigned>(iterations), EVP_sha256(),
                         out.size(), out.data())) {
    return std::nullopt;
  }
  return out;
}

std::optional<base::DictValue> ReadPinFile(const base::FilePath& dir) {
  std::string json;
  if (!base::ReadFileToStringWithMaxSize(dir.Append(kPinFile), &json,
                                         64 * 1024)) {
    return std::nullopt;
  }
  std::optional<base::DictValue> dict = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict || dict->FindInt("version") != kFormatVersion) {
    return std::nullopt;
  }
  return dict;
}

bool WriteJson(const base::FilePath& path, const base::DictValue& dict) {
  std::optional<std::string> json = base::WriteJson(dict);
  return json && base::CreateDirectory(path.DirName()) &&
         base::ImportantFileWriter::WriteFileAtomically(path, *json);
}

bool WritePolicies(const base::FilePath& dir,
                   const GuardianSettings& settings) {
  return WriteJson(dir.Append(kPolicyDir).Append(kPolicyFile),
                   GuardianPolicies(settings));
}

constexpr char kModeAll[] = "all";
constexpr char kModeApproved[] = "approved";
constexpr char kModeNone[] = "none";

const char* ModeName(ExtensionMode mode) {
  switch (mode) {
    case ExtensionMode::kAll:
      return kModeAll;
    case ExtensionMode::kApproved:
      return kModeApproved;
    case ExtensionMode::kNone:
      return kModeNone;
  }
  return kModeAll;
}

// Wrong PIN attempts (PinRetryAfterSeconds).
struct Attempts {
  int failures = 0;
  base::TimeTicks retry_at;
};

Attempts& GetAttempts() {
  // Trivially destructible, so a plain function-local static is fine.
  static Attempts attempts;
  return attempts;
}

}  // namespace

int PinRetryAfterSeconds() {
  const base::TimeDelta left = GetAttempts().retry_at - base::TimeTicks::Now();
  return left.is_positive() ? static_cast<int>(left.InSecondsF()) + 1 : 0;
}

void RecordPinAttempt(bool ok) {
  Attempts& attempts = GetAttempts();
  if (ok) {
    attempts = Attempts();
    return;
  }
  ++attempts.failures;
  if (attempts.failures >= 5) {
    const int doublings = std::min(attempts.failures - 5, 7);
    attempts.retry_at = base::TimeTicks::Now() +
                        std::min(base::Seconds(30) * (1 << doublings),
                                 base::Hours(1));
  }
}

GuardianSettings::GuardianSettings() = default;
GuardianSettings::GuardianSettings(const GuardianSettings&) = default;
GuardianSettings& GuardianSettings::operator=(const GuardianSettings&) =
    default;
GuardianSettings::~GuardianSettings() = default;

bool IsValidExtensionId(std::string_view id) {
  if (id.size() != 32) {
    return false;
  }
  for (char c : id) {
    if (c < 'a' || c > 'p') {
      return false;
    }
  }
  return true;
}

base::FilePath GuardianDir() {
  base::FilePath user_data_dir;
  if (!base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir)) {
    return base::FilePath();
  }
  return user_data_dir.Append(kGuardianDirName);
}

bool IsValidPin(std::string_view pin) {
  if (pin.size() < 4 || pin.size() > 12) {
    return false;
  }
  for (char c : pin) {
    if (!base::IsAsciiDigit(c)) {
      return false;
    }
  }
  return true;
}

base::DictValue SettingsToDict(const GuardianSettings& settings) {
  base::DictValue dict;
  dict.Set("familyFilter", settings.family_filter);
  dict.Set("allowIncognito", settings.allow_incognito);
  dict.Set("extensionMode", ModeName(settings.extension_mode));
  base::ListValue approved;
  for (const std::string& id : settings.approved_extensions) {
    approved.Append(id);
  }
  dict.Set("approvedExtensions", std::move(approved));
  dict.Set("autoInstallUpdates", settings.auto_install_updates);
  base::DictValue time_limit;
  time_limit.Set("enabled", settings.time_limit);
  time_limit.Set("weekdayMinutes", settings.time_limit_weekday_minutes);
  time_limit.Set("weekendMinutes", settings.time_limit_weekend_minutes);
  dict.Set("timeLimit", std::move(time_limit));
  base::DictValue eye_care;
  eye_care.Set("breakMinutes", settings.eye_break_minutes);
  eye_care.Set("locked", settings.eye_break_locked);
  dict.Set("eyeCare", std::move(eye_care));
  return dict;
}

GuardianSettings SettingsFromDict(const base::DictValue& dict) {
  GuardianSettings settings;
  settings.family_filter =
      dict.FindBool("familyFilter").value_or(settings.family_filter);
  settings.allow_incognito =
      dict.FindBool("allowIncognito").value_or(settings.allow_incognito);
  settings.auto_install_updates =
      dict.FindBool("autoInstallUpdates")
          .value_or(settings.auto_install_updates);
  if (const std::string* mode = dict.FindString("extensionMode")) {
    if (*mode == kModeApproved) {
      settings.extension_mode = ExtensionMode::kApproved;
    } else if (*mode == kModeNone) {
      settings.extension_mode = ExtensionMode::kNone;
    }
  }
  if (const base::DictValue* time_limit = dict.FindDict("timeLimit")) {
    auto minutes = [&](const char* key, int fallback) {
      return std::clamp(time_limit->FindInt(key).value_or(fallback),
                        kMinTimeLimitMinutes, kMaxTimeLimitMinutes);
    };
    settings.time_limit =
        time_limit->FindBool("enabled").value_or(settings.time_limit);
    settings.time_limit_weekday_minutes =
        minutes("weekdayMinutes", settings.time_limit_weekday_minutes);
    settings.time_limit_weekend_minutes =
        minutes("weekendMinutes", settings.time_limit_weekday_minutes);
  }
  if (const base::DictValue* eye_care = dict.FindDict("eyeCare")) {
    const int minutes = eye_care->FindInt("breakMinutes")
                            .value_or(settings.eye_break_minutes);
    if (minutes == 0 || minutes == 30 || minutes == 45 || minutes == 60) {
      settings.eye_break_minutes = minutes;
    }
    settings.eye_break_locked =
        eye_care->FindBool("locked").value_or(settings.eye_break_locked);
  }
  if (const base::ListValue* approved = dict.FindList("approvedExtensions")) {
    for (const base::Value& id : *approved) {
      if (id.is_string() && IsValidExtensionId(id.GetString()) &&
          settings.approved_extensions.size() < kMaxApprovedExtensions) {
        settings.approved_extensions.push_back(id.GetString());
      }
    }
  }
  std::ranges::sort(settings.approved_extensions);
  auto duplicates = std::ranges::unique(settings.approved_extensions);
  settings.approved_extensions.erase(duplicates.begin(), duplicates.end());
  return settings;
}

GuardianState LoadGuardianState(const base::FilePath& dir) {
  GuardianState state;
  std::optional<base::DictValue> dict = ReadPinFile(dir);
  if (!dict || !dict->FindString("hash")) {
    return state;
  }
  state.has_pin = true;
  if (const base::DictValue* settings = dict->FindDict("settings")) {
    state.settings = SettingsFromDict(*settings);
  }
  return state;
}

base::DictValue HashPinForStorage(std::string_view pin) {
  std::array<uint8_t, kSaltBytes> salt;
  base::RandBytes(salt);
  std::optional<std::array<uint8_t, kHashBytes>> hash =
      HashPin(pin, salt, kIterations);
  base::DictValue stored;
  if (!hash) {
    return stored;
  }
  stored.Set("iterations", kIterations);
  stored.Set("salt", base::Base64Encode(salt));
  stored.Set("hash", base::Base64Encode(*hash));
  return stored;
}

bool VerifyStoredPin(const base::DictValue& stored, std::string_view pin) {
  const std::string* salt_b64 = stored.FindString("salt");
  const std::string* hash_b64 = stored.FindString("hash");
  const std::optional<int> iterations = stored.FindInt("iterations");
  if (!salt_b64 || !hash_b64 || !iterations || *iterations < 1 ||
      *iterations > 10 * kIterations) {
    return false;
  }
  std::optional<std::vector<uint8_t>> salt = base::Base64Decode(*salt_b64);
  std::optional<std::vector<uint8_t>> expected = base::Base64Decode(*hash_b64);
  if (!salt || !expected || expected->size() != kHashBytes) {
    return false;
  }
  std::optional<std::array<uint8_t, kHashBytes>> actual =
      HashPin(pin, *salt, *iterations);
  return actual &&
         CRYPTO_memcmp(actual->data(), expected->data(), kHashBytes) == 0;
}

bool SetGuardianPin(const base::FilePath& dir,
                    std::string_view pin,
                    const GuardianSettings& settings) {
  if (dir.empty() || !IsValidPin(pin)) {
    return false;
  }
  base::DictValue dict = HashPinForStorage(pin);
  if (dict.empty()) {
    return false;
  }
  dict.Set("version", kFormatVersion);
  dict.Set("settings", SettingsToDict(settings));
  // Write the policies first: a PIN without its locks would be misleading.
  return WritePolicies(dir, settings) &&
         WriteJson(dir.Append(kPinFile), dict);
}

bool VerifyGuardianPin(const base::FilePath& dir, std::string_view pin) {
  if (!IsValidPin(pin)) {
    return false;
  }
  std::optional<base::DictValue> dict = ReadPinFile(dir);
  return dict && VerifyStoredPin(*dict, pin);
}

bool SaveGuardianSettings(const base::FilePath& dir,
                          const GuardianSettings& settings) {
  std::optional<base::DictValue> dict = ReadPinFile(dir);
  if (!dict) {
    return false;
  }
  dict->Set("settings", SettingsToDict(settings));
  return WritePolicies(dir, settings) &&
         WriteJson(dir.Append(kPinFile), *dict);
}

bool RemoveGuardian(const base::FilePath& dir) {
  // Remove the PIN last, so a failure never leaves locks without a PIN to
  // change them.
  return base::DeleteFile(dir.Append(kPolicyDir).Append(kPolicyFile)) &&
         base::DeleteFile(dir.Append(kPinFile));
}

base::DictValue GuardianPolicies(const GuardianSettings& settings) {
  base::DictValue policies;
  policies.Set("ForceGoogleSafeSearch", true);
  policies.Set("ForceYouTubeRestrict", 1);  // Moderate.
  policies.Set("BrowserGuestModeEnabled", false);
  if (settings.family_filter) {
    policies.Set("DnsOverHttpsMode", "secure");
    policies.Set("DnsOverHttpsTemplates", kFamilyDnsTemplate);
  } else {
    policies.Set("DnsOverHttpsMode", "automatic");
  }
  if (!settings.allow_incognito) {
    policies.Set("IncognitoModeAvailability", 1);  // Disabled.
  }
  if (settings.extension_mode != ExtensionMode::kAll) {
    // Blocking "*" also disables extensions that are already installed.
    base::ListValue all;
    all.Append("*");
    policies.Set("ExtensionInstallBlocklist", std::move(all));
  }
  if (settings.extension_mode == ExtensionMode::kApproved &&
      !settings.approved_extensions.empty()) {
    base::ListValue approved;
    for (const std::string& id : settings.approved_extensions) {
      approved.Append(id);
    }
    policies.Set("ExtensionInstallAllowlist", std::move(approved));
  }
  return policies;
}

std::vector<std::string> GuardianPolicyNames() {
  return {"ForceGoogleSafeSearch",     "ForceYouTubeRestrict",
          "BrowserGuestModeEnabled",   "DnsOverHttpsMode",
          "DnsOverHttpsTemplates",     "IncognitoModeAvailability",
          "ExtensionInstallBlocklist", "ExtensionInstallAllowlist",
          // Written by tracker blocking (khoj_trackers.cc) next to these,
          // only while a PIN is set.
          "BlockThirdPartyCookies"};
}

}  // namespace khoj
