// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/khoj/khoj_welcome_handler.h"

#include <string>

#include "base/functional/bind.h"
#include "chrome/browser/khoj/khoj_prefs.h"
#include "content/public/browser/web_ui.h"

namespace khoj {

WelcomeHandler::WelcomeHandler() = default;
WelcomeHandler::~WelcomeHandler() = default;

void WelcomeHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "getPageLanguage",
      base::BindRepeating(&WelcomeHandler::HandleGetPageLanguage,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setPageLanguage",
      base::BindRepeating(&WelcomeHandler::HandleSetPageLanguage,
                          base::Unretained(this)));
}

void WelcomeHandler::HandleGetPageLanguage(const base::ListValue& args) {
  base::DictValue reply;
  reply.Set("language", CurrentPageLanguage());
  reply.Set("chosen", HasChosenPageLanguage());
  AllowJavascript();
  ResolveJavascriptCallback(args[0], reply);
}

void WelcomeHandler::HandleSetPageLanguage(const base::ListValue& args) {
  const bool ok = args.size() > 1 && args[1].is_string() &&
                  (args[1].GetString() == "en" || args[1].GetString() == "hi") &&
                  StorePageLanguage(args[1].GetString());
  base::DictValue reply;
  reply.Set("ok", ok);
  AllowJavascript();
  ResolveJavascriptCallback(args[0], reply);
}

}  // namespace khoj
