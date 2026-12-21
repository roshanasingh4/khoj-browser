// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_DATA_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_DATA_HANDLER_H_

#include <string>

#include "base/values.h"
#include "content/public/browser/web_ui_message_handler.h"

namespace khoj {

// Messages from khoj://data and the new tab page for the data meter and
// data saver (chrome/browser/khoj/khoj_data_saver.h). No PIN: the settings
// are about the cost of the data plan, not about safety (ADR 0027).
class DataHandler : public content::WebUIMessageHandler {
 public:
  enum class Page {
    // khoj://data: every message.
    kData,
    // The new tab page: getDataSaverStatus only, read only.
    kNewTab,
  };

  explicit DataHandler(Page page);
  DataHandler(const DataHandler&) = delete;
  DataHandler& operator=(const DataHandler&) = delete;
  ~DataHandler() override;

  // content::WebUIMessageHandler:
  void RegisterMessages() override;

 private:
  // [callbackId]
  void HandleGetDataSaverStatus(const base::ListValue& args);
  // [callbackId]
  void HandleGetDataUsage(const base::ListValue& args);
  // [callbackId, settings]
  void HandleSetDataSettings(const base::ListValue& args);
  // [callbackId, site, show]
  void HandleSetSiteImages(const base::ListValue& args);
  // [callbackId]
  void HandleClearDataUsage(const base::ListValue& args);

  void Reply(const base::ListValue& args, base::Value reply);
  void ReplyOk(const base::ListValue& args, bool ok);

  const Page page_;
};

}  // namespace khoj

#endif  // CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_DATA_HANDLER_H_
