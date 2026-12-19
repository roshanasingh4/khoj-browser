// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/khoj/khoj_update_handler.h"

#include "base/functional/bind.h"
#include "build/build_config.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_update.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/web_ui.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/lifetime/application_lifetime.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#endif

namespace khoj {

UpdateHandler::UpdateHandler(Profile* profile) : profile_(profile) {}

UpdateHandler::~UpdateHandler() = default;

void UpdateHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "getStatus", base::BindRepeating(&UpdateHandler::HandleGetStatus,
                                       base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "checkNow", base::BindRepeating(&UpdateHandler::HandleCheckNow,
                                      base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "download", base::BindRepeating(&UpdateHandler::HandleDownload,
                                      base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "showInFolder", base::BindRepeating(&UpdateHandler::HandleShowInFolder,
                                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "restart", base::BindRepeating(&UpdateHandler::HandleRestart,
                                     base::Unretained(this)));
}

void UpdateHandler::ReplyStatus(const base::ListValue& args) {
  UpdateChecker* checker = GetUpdateChecker();
  base::DictValue reply;
  if (checker) {
    reply = checker->ToDict();
  } else {
    reply.Set("status", "idle");
  }
  AllowJavascript();
  ResolveJavascriptCallback(args[0], reply);
}

void UpdateHandler::HandleGetStatus(const base::ListValue& args) {
  UpdateChecker* checker = GetUpdateChecker();
  if (checker && !refreshed_auto_install_) {
    // Picks up a guardian's or school's change to automatic install; the
    // page asks again shortly after it opens.
    refreshed_auto_install_ = true;
    checker->RefreshAutoInstall();
  }
  ReplyStatus(args);
}

void UpdateHandler::HandleCheckNow(const base::ListValue& args) {
  if (UpdateChecker* checker = GetUpdateChecker()) {
    checker->CheckNow();
  }
  ReplyStatus(args);
}

void UpdateHandler::HandleDownload(const base::ListValue& args) {
  UpdateChecker* checker = GetUpdateChecker();
#if BUILDFLAG(IS_ANDROID)
  // The APK URL comes from the signed manifest (khoj_update.cc only accepts
  // Khoj's own GitHub release downloads). Android's download manager fetches
  // it, and Android installs it only if it carries the same signature as the
  // installed Khoj, so a changed file cannot replace the app.
  if (checker && checker->available() &&
      checker->available()->download_url.is_valid()) {
    web_ui()->GetWebContents()->OpenURL(
        content::OpenURLParams(checker->available()->download_url,
                               content::Referrer(),
                               WindowOpenDisposition::kCurrentTab,
                               ui::PAGE_TRANSITION_LINK,
                               /*is_renderer_initiated=*/false),
        /*navigation_handle_callback=*/{});
  }
#else
  if (checker) {
    checker->Download(
        DownloadPrefs::FromBrowserContext(profile_)->DownloadPath());
  }
#endif
  ReplyStatus(args);
}

void UpdateHandler::HandleShowInFolder(const base::ListValue& args) {
  UpdateChecker* checker = GetUpdateChecker();
  if (checker && !checker->downloaded_file().empty()) {
    platform_util::ShowItemInFolder(profile_, checker->downloaded_file());
  }
  ReplyStatus(args);
}

void UpdateHandler::HandleRestart(const base::ListValue& args) {
  UpdateChecker* checker = GetUpdateChecker();
  [[maybe_unused]] const bool restart =
      checker && checker->status() == UpdateChecker::Status::kRestartRequired;
  ReplyStatus(args);
#if !BUILDFLAG(IS_ANDROID)
  // Chromium finishes an in-use update when the browser restarts: it swaps
  // in the new chrome.exe (upgrade_util::SwapNewChromeExeIfPresent) and
  // starts it. Open tabs come back as after any restart.
  if (restart) {
    chrome::AttemptRestart();
  }
#endif
}

}  // namespace khoj
