// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_UPDATE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_UPDATE_HANDLER_H_

#include "base/memory/raw_ptr.h"
#include "base/values.h"
#include "content/public/browser/web_ui_message_handler.h"

class Profile;

namespace khoj {

// Messages from khoj://update. Every message replies with the update state
// (UpdateChecker::ToDict()); the page polls while checking or downloading.
class UpdateHandler : public content::WebUIMessageHandler {
 public:
  explicit UpdateHandler(Profile* profile);
  UpdateHandler(const UpdateHandler&) = delete;
  UpdateHandler& operator=(const UpdateHandler&) = delete;
  ~UpdateHandler() override;

  // content::WebUIMessageHandler:
  void RegisterMessages() override;

 private:
  void HandleGetStatus(const base::ListValue& args);
  void HandleCheckNow(const base::ListValue& args);
  void HandleDownload(const base::ListValue& args);
  void HandleShowInFolder(const base::ListValue& args);
  void HandleRestart(const base::ListValue& args);
  void ReplyStatus(const base::ListValue& args);

  raw_ptr<Profile> profile_;
  bool refreshed_auto_install_ = false;
};

}  // namespace khoj

#endif  // CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_UPDATE_HANDLER_H_
