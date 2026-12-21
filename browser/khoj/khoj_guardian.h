// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_GUARDIAN_H_
#define CHROME_BROWSER_KHOJ_KHOJ_GUARDIAN_H_

#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/values.h"

// Guardian controls (khoj://guardian).
//
// A guardian sets a PIN. While a PIN is set, Khoj's protections are applied
// as browser policies written to
//   <user data dir>/Khoj Guardian/managed/guardian.json
// which Chromium loads with its standard JSON policy loader (registered in
// ChromeBrowserPolicyConnector by patches/khoj/0004). Chromium then shows
// those settings as managed, so they cannot be changed in Settings.
// Policies from the operating system (a school's Group Policy or MDM) take
// priority over the guardian's.
//
// The PIN is stored only as a salted PBKDF2-HMAC-SHA256 hash, in
//   <user data dir>/Khoj Guardian/guardian.json
//
// Limitation: both files live in the student's own profile folder. Someone
// with access to the computer's files can delete them. For stronger
// protection, give students a standard (non-administrator) account and use
// operating-system policies (see docs/school-setup.md).
//
// All functions that take a directory do blocking file I/O.
namespace khoj {

// Folder name inside the user data dir. Must match patches/khoj/0004.
inline constexpr base::FilePath::CharType kGuardianDirName[] =
    FILE_PATH_LITERAL("Khoj Guardian");

// Which extensions a student may install and run.
enum class ExtensionMode {
  kAll,       // Any extension (Chromium's default).
  kApproved,  // Only extensions whose ids the guardian approved.
  kNone,      // No extensions.
};

// At most this many approved extensions.
inline constexpr size_t kMaxApprovedExtensions = 100;

// A daily time limit for sites that are not learning sites
// (khoj_time_limit.h) is between these many minutes.
inline constexpr int kMinTimeLimitMinutes = 5;
inline constexpr int kMaxTimeLimitMinutes = 720;

struct GuardianSettings {
  GuardianSettings();
  GuardianSettings(const GuardianSettings&);
  GuardianSettings& operator=(const GuardianSettings&);
  ~GuardianSettings();

  bool family_filter = true;     // Secure DNS via Cloudflare for Families.
  bool allow_incognito = false;  // Incognito windows.
  ExtensionMode extension_mode = ExtensionMode::kAll;
  // Extension ids allowed in kApproved mode: sorted, unique, valid.
  std::vector<std::string> approved_extensions;
  // Install Khoj updates automatically (Windows, per-user installs; see
  // khoj_update.h). Not a Chromium policy: read by the update checker.
  bool auto_install_updates = false;
  // A daily limit for time on sites that are not learning sites
  // (khoj_time_limit.h), in minutes, Monday to Friday and on Saturday and
  // Sunday. Not a Chromium policy: read by the time limit. Off by default.
  bool time_limit = false;
  int time_limit_weekday_minutes = 60;
  int time_limit_weekend_minutes = 60;
  // Eye care breaks (khoj_eye_care.h): the default break length for every
  // student (0 off, 30, 45 or 60 minutes), and whether students may turn
  // reminders off. Not a Chromium policy: read by the eye care service.
  int eye_break_minutes = 45;
  bool eye_break_locked = false;
};

// True for a Chrome Web Store extension id: 32 letters from a to p.
bool IsValidExtensionId(std::string_view id);

struct GuardianState {
  bool has_pin = false;
  GuardianSettings settings;
};

// <user data dir>/Khoj Guardian, or empty if the user data dir is unknown.
base::FilePath GuardianDir();

// A PIN is 4 to 12 digits.
bool IsValidPin(std::string_view pin);

GuardianState LoadGuardianState(const base::FilePath& dir);

// Sets or replaces the PIN and writes the policies for `settings`.
bool SetGuardianPin(const base::FilePath& dir,
                    std::string_view pin,
                    const GuardianSettings& settings);

// True if `pin` matches the stored PIN.
bool VerifyGuardianPin(const base::FilePath& dir, std::string_view pin);

// A salted PBKDF2-HMAC-SHA256 hash of `pin`, as the guardian PIN is stored:
// {"iterations", "salt", "hash"}. Also used for students' own PINs
// (khoj_students.h). Slow on purpose: call on a background sequence. Empty
// if hashing failed.
base::DictValue HashPinForStorage(std::string_view pin);

// True if `pin` matches a hash made by HashPinForStorage(). Slow on purpose.
bool VerifyStoredPin(const base::DictValue& stored, std::string_view pin);

// Changes the settings of an existing PIN and rewrites the policies.
bool SaveGuardianSettings(const base::FilePath& dir,
                          const GuardianSettings& settings);

// Removes the PIN and every guardian policy.
bool RemoveGuardian(const base::FilePath& dir);

// Wrong PINs, counted for the browser session and shared by every page that
// asks for the PIN (khoj://guardian and khoj://blocked): after 5 in a row,
// the guardian waits 30 seconds, doubling up to an hour. UI thread.
// Seconds left before the PIN may be tried again, or 0.
int PinRetryAfterSeconds();
void RecordPinAttempt(bool ok);

// The policies applied while a PIN is set.
base::DictValue GuardianPolicies(const GuardianSettings& settings);

// Names of every policy the guardian may set.
std::vector<std::string> GuardianPolicyNames();

base::DictValue SettingsToDict(const GuardianSettings& settings);
GuardianSettings SettingsFromDict(const base::DictValue& dict);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_GUARDIAN_H_
