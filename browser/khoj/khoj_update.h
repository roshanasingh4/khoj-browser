// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_UPDATE_H_
#define CHROME_BROWSER_KHOJ_KHOJ_UPDATE_H_

#include <memory>
#include <optional>
#include <string>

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
// manifest. Installing stays with the user: Khoj is not code-signed yet, so
// it does not replace itself silently.
namespace khoj {

struct UpdateInfo {
  UpdateInfo();
  UpdateInfo(const UpdateInfo&);
  UpdateInfo& operator=(const UpdateInfo&);
  ~UpdateInfo();

  std::string version;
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

  Status status_;
  std::optional<UpdateInfo> available_;
  base::Time last_checked_;
  base::FilePath downloaded_file_;
  int progress_percent_ = 0;
  base::RepeatingTimer daily_timer_;
  base::OneShotTimer first_check_timer_;
  base::WeakPtrFactory<UpdateChecker> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_UPDATE_H_
