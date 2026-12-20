// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// The update status on khoj://settings/help (About Khoj), backed by Khoj's
// own update check (chrome/browser/khoj/khoj_update.h), which reads the
// signed update.json of the latest GitHub release. Chromium's version of
// this class asks Google's updater, which Khoj does not ship, so the page
// showed "An error occurred while checking for updates". patches/khoj/0016
// takes Chromium's VersionUpdater::Create() out of the build on desktop.

#include <memory>
#include <string>
#include <utility>

#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_strings.h"
#include "chrome/browser/khoj/khoj_update.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/help/version_updater.h"
#include "content/public/browser/web_contents.h"

namespace {

using khoj::UpdateChecker;

// How often the page's status is refreshed while a check or download runs.
constexpr base::TimeDelta kPollInterval = base::Milliseconds(500);

std::u16string Text(const char* key, const std::string& version = {}) {
  const auto strings = khoj::LocalizedStrings(khoj::kBrowserStrings);
  const auto it = strings.find(key);
  std::string text = it == strings.end() ? std::string() : it->second;
  base::ReplaceSubstringsAfterOffset(&text, 0, "$1", version);
  return base::UTF8ToUTF16(text);
}

class KhojVersionUpdater : public VersionUpdater {
 public:
  explicit KhojVersionUpdater(content::WebContents* web_contents)
      : web_contents_(web_contents ? web_contents->GetWeakPtr() : nullptr) {}
  KhojVersionUpdater(const KhojVersionUpdater&) = delete;
  KhojVersionUpdater& operator=(const KhojVersionUpdater&) = delete;
  ~KhojVersionUpdater() override = default;

  void CheckForUpdate(StatusCallback status_callback,
                      PromoteCallback promote_callback) override {
    callback_ = std::move(status_callback);
#if BUILDFLAG(IS_MAC)
    if (promote_callback) {
      promote_callback.Run(PROMOTE_HIDDEN);
    }
#endif
    UpdateChecker* checker = khoj::GetUpdateChecker();
    if (!checker) {
      Report(DISABLED);
      return;
    }
    switch (checker->status()) {
      case UpdateChecker::Status::kIdle:
      case UpdateChecker::Status::kUpToDate:
      case UpdateChecker::Status::kCheckFailed:
      case UpdateChecker::Status::kDownloadFailed:
        // Opening About Khoj checks again, like Chromium's page does.
        checker->CheckNow();
        break;
      default:
        break;
    }
    Refresh();
    timer_.Start(FROM_HERE, kPollInterval,
                 base::BindRepeating(&KhojVersionUpdater::Refresh,
                                     weak_factory_.GetWeakPtr()));
  }

#if BUILDFLAG(IS_MAC)
  // Khoj has no system-wide updater to promote.
  void PromoteUpdater() override {}
#endif

 private:
  void Refresh() {
    UpdateChecker* checker = khoj::GetUpdateChecker();
    if (!checker) {
      Report(DISABLED);
      timer_.Stop();
      return;
    }
    const std::string version =
        checker->available() ? checker->available()->version : std::string();
    switch (checker->status()) {
      case UpdateChecker::Status::kNotConfigured:
        Report(DISABLED);
        break;
      case UpdateChecker::Status::kIdle:
      case UpdateChecker::Status::kChecking:
        Report(CHECKING);
        return;  // Keep polling.
      case UpdateChecker::Status::kUpToDate:
        Report(UPDATED);
        break;
      case UpdateChecker::Status::kAvailable:
        // The same download as khoj://update's button: the installer goes to
        // the Downloads folder and is checked against the signed manifest.
        if (!download_started_ && web_contents_) {
          download_started_ = true;
          checker->Download(DownloadPrefs::FromBrowserContext(
                                web_contents_->GetBrowserContext())
                                ->DownloadPath());
        }
        Report(UPDATING, 0, version);
        return;
      case UpdateChecker::Status::kDownloading:
      case UpdateChecker::Status::kInstalling:
        Report(UPDATING, checker->progress_percent(), version);
        return;
      case UpdateChecker::Status::kDownloaded:
        // Shown without an icon: the person opens the installer themselves.
        Report(DEFERRED, 0, version, Text("updaterDownloaded", version));
        break;
      case UpdateChecker::Status::kRestartRequired:
        Report(NEARLY_UPDATED, 0, version);
        break;
      case UpdateChecker::Status::kCheckFailed:
        Report(FAILED, 0, version, Text("updaterCheckFailed"));
        break;
      case UpdateChecker::Status::kDownloadFailed:
        Report(FAILED, 0, version, Text("updaterDownloadFailed"));
        break;
      case UpdateChecker::Status::kInstallFailed:
        Report(FAILED, 0, version, Text("updaterInstallFailed"));
        break;
    }
    timer_.Stop();
  }

  void Report(Status status,
              int progress = 0,
              const std::string& version = {},
              const std::u16string& message = {}) {
    if (callback_) {
      callback_.Run(status, progress, /*rollback=*/false, /*powerwash=*/false,
                    version, /*update_size=*/0, message);
    }
  }

  base::WeakPtr<content::WebContents> web_contents_;
  StatusCallback callback_;
  bool download_started_ = false;
  base::RepeatingTimer timer_;
  base::WeakPtrFactory<KhojVersionUpdater> weak_factory_{this};
};

}  // namespace

std::unique_ptr<VersionUpdater> VersionUpdater::Create(
    content::WebContents* web_contents) {
  return std::make_unique<KhojVersionUpdater>(web_contents);
}
