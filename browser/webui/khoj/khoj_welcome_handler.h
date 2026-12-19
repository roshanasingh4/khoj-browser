// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_WELCOME_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_WELCOME_HANDLER_H_

#include "base/values.h"
#include "content/public/browser/web_ui_message_handler.h"

namespace khoj {

// Messages from khoj://welcome. The chosen language is stored in local
// state (khoj_prefs.h) and never leaves the device.
class WelcomeHandler : public content::WebUIMessageHandler {
 public:
  WelcomeHandler();
  WelcomeHandler(const WelcomeHandler&) = delete;
  WelcomeHandler& operator=(const WelcomeHandler&) = delete;
  ~WelcomeHandler() override;

  // content::WebUIMessageHandler:
  void RegisterMessages() override;

 private:
  // [callbackId] -> {language: "en" | "hi", chosen: bool}
  void HandleGetPageLanguage(const base::ListValue& args);
  // [callbackId, "en" | "hi"] -> {ok: bool}
  void HandleSetPageLanguage(const base::ListValue& args);
};

}  // namespace khoj

#endif  // CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_WELCOME_HANDLER_H_
