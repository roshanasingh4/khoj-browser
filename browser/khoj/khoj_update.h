// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_UPDATE_H_
#define CHROME_BROWSER_KHOJ_KHOJ_UPDATE_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "url/gurl.h"

namespace network {
class SimpleURLLoader;
}

// Khoj's own update check (docs/update-protocol.md, khoj://update).
//
// Once a day, Khoj fetches a signed manifest of the latest release from
// GitHub, with no cookies or identifiers, and tells the user when a newer
// version is available. On request it downloads the installer to the
// Downloads folder and checks its size and SHA-256 against the signed
// manifest; the user installs it.
//
// Automatic install (docs/adr/0020-automatic-install-for-schools.md): on
// Windows, when a school (registry policy) or a guardian (khoj://guardian)
// turns it on and Khoj was installed for the current user, Khoj downloads
// the installer itself, checks it the same way, runs it silently and asks
// the user to restart. Every check fails closed: a file that does not match
// the signed manifest is deleted and never run.
namespace khoj {

// Who decides whether updates install automatically.
enum class AutoInstall {
  kOff,                // Nobody turned it on.
  kGuardian,           // On, set by a guardian at khoj://guardian.
  kSchool,             // On, set by the school's AutoInstallUpdates policy.
  kTurnedOffBySchool,  // The school's policy turns it off.
};

// True on platforms where Khoj can install updates itself: Windows x64.
// It also needs a per-user install (see AutoInstallEligibility).
bool AutoInstallSupportedOnPlatform();

struct UpdateInfo {
  UpdateInfo();
  UpdateInfo(const UpdateInfo&);
  UpdateInfo& operator=(const UpdateInfo&);
  ~UpdateInfo();

  std::string version;
  std::string chromium;   // Chromium version of the release; may be empty.
  std::string released;   // YYYY-MM-DD.
  GURL notes_url;
  bool critical = false;
  GURL download_url;      // For this computer; invalid if none.
  std::string sha256;     // Lowercase hex.
  int64_t size = 0;
};

// Parses and checks update.json. `platform` is the download key, such as
// "windows-x64". Returns nullopt if anything is missing or malformed.
std::optional<UpdateInfo> ParseUpdateManifest(std::string_view json,
                                              std::string_view platform);

// True if `signature_b64` is a valid signature of `manifest` by one of the
// built-in keys (khoj_update_key.h).
bool VerifyUpdateManifest(std::string_view manifest,
                          std::string_view signature_b64);

// True if Khoj has a key to verify updates with.
bool UpdatesConfigured();

// Why an available update can or cannot install automatically.
enum class AutoInstallEligibility {
  kEligible,
  kNoDownload,          // No installer for this platform in the manifest.
  kSameChromium,        // The release keeps the running Chromium version;
                        // Chromium's installer cannot replace a running
                        // copy of the same version, so it is manual.
  kNotPerUserInstall,   // Installed for all users (needs an administrator)
                        // or not installed with Khoj's installer.
  kUnsupportedPlatform,
};

// Checks `info` (from a verified manifest) against the running Chromium
// version `running_chromium`. Install-type checks are done separately.
AutoInstallEligibility CheckAutoInstallEligibility(
    const UpdateInfo& info,
    std::string_view running_chromium);

class UpdateChecker {
 public:
  enum class Status {
    kNotConfigured,  // No public key built in.
    kIdle,           // Not checked yet.
    kChecking,
    kUpToDate,
    kAvailable,
    kCheckFailed,
    kDownloading,
    kDownloaded,
    kDownloadFailed,  // Network error, or the file did not match.
    // Automatic install (Windows):
    kInstalling,       // Downloading, checking and running the installer.
    kRestartRequired,  // Installed; a restart finishes the update.
    kInstallFailed,    // Will try again later (see retry time and log).
  };

  // One line of the automatic install log shown at khoj://update.
  struct LogEntry {
    base::Time time;
    std::string code;  // Such as "download", "mismatch", "installer:7".
  };

  UpdateChecker();
  UpdateChecker(const UpdateChecker&) = delete;
  UpdateChecker& operator=(const UpdateChecker&) = delete;
  ~UpdateChecker();

  // Checks after a minute, then once a day. UI thread.
  void Start();
  void CheckNow();
  // Downloads the installer for this computer into `download_dir`.
  void Download(const base::FilePath& download_dir);
  // Re-reads the automatic install setting (after a guardian or school
  // change) and installs an available update if it is now on.
  void RefreshAutoInstall();

  Status status() const { return status_; }
  const std::optional<UpdateInfo>& available() const { return available_; }
  base::Time last_checked() const { return last_checked_; }
  const base::FilePath& downloaded_file() const { return downloaded_file_; }
  // 0 to 100 while downloading.
  int progress_percent() const { return progress_percent_; }

  // The state for khoj://update.
  base::DictValue ToDict() const;

 private:
  void OnManifest(std::unique_ptr<network::SimpleURLLoader> loader,
                  std::optional<std::string> body);
  void OnSignature(std::string manifest,
                   std::unique_ptr<network::SimpleURLLoader> loader,
                   std::optional<std::string> body);
  void OnDownloadProgress(uint64_t current);
  void OnDownloaded(std::unique_ptr<network::SimpleURLLoader> loader,
                    base::FilePath path);
  void OnVerified(base::FilePath final_path);

  // Automatic install.
  struct AutoInstallState {
    AutoInstall setting = AutoInstall::kOff;
    bool per_user_install = false;
  };
  static AutoInstallState ReadAutoInstallState();
  void MaybeAutoInstall();
  void OnAutoInstallState(AutoInstallState state);
  void OnUpdateDirReady(base::FilePath dir);
  void OnAutoDownloaded(std::unique_ptr<network::SimpleURLLoader> loader,
                        base::FilePath path);
  void OnInstallerFinished(std::string error);
  void AutoInstallFailed(const std::string& code);
  void CheckFailed(const std::string& code);
  void ScheduleRetry();
  void AddLog(const std::string& code);

  Status status_;
  std::optional<UpdateInfo> available_;
  base::Time last_checked_;
  base::FilePath downloaded_file_;
  int progress_percent_ = 0;
  AutoInstallState auto_install_;
  AutoInstallEligibility eligibility_ = AutoInstallEligibility::kEligible;
  std::string restart_version_;  // Installed, waiting for a restart.
  int failures_ = 0;             // Automatic install failures in a row.
  base::Time next_retry_;
  std::vector<LogEntry> log_;    // Newest last; at most kMaxLogEntries.
  base::RepeatingTimer daily_timer_;
  base::OneShotTimer first_check_timer_;
  base::OneShotTimer retry_timer_;
  base::WeakPtrFactory<UpdateChecker> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_UPDATE_H_
