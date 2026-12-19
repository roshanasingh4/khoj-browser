// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_REPORT_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_REPORT_HANDLER_H_

#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "chrome/browser/khoj/khoj_dashboard.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "content/public/browser/web_ui_message_handler.h"

class Profile;

namespace khoj {

// Messages from khoj://report ("Report a problem"). The page builds a plain
// text report that the user reads before copying, saving or opening it on
// GitHub; nothing is sent from here. See docs/adr/0019-report-a-problem.md.
//
// "getReportInfo" replies with the only facts a report may contain:
// versions, the platform and its version, and whether each Khoj feature is
// on. Never history, addresses, cookies, file paths, device or account
// names, dashboard addresses or tokens.
class ReportHandler : public content::WebUIMessageHandler {
 public:
  explicit ReportHandler(Profile* profile);
  ReportHandler(const ReportHandler&) = delete;
  ReportHandler& operator=(const ReportHandler&) = delete;
  ~ReportHandler() override;

  // content::WebUIMessageHandler:
  void RegisterMessages() override;

 private:
  void HandleGetReportInfo(const base::ListValue& args);
  void OnGuardianState(const std::string& callback_id,
                       const GuardianState& state);
  void OnDashboardState(const std::string& callback_id,
                        bool guardian,
                        const std::string& extension_mode,
                        DashboardState state);

  raw_ptr<Profile> profile_;
  base::WeakPtrFactory<ReportHandler> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_REPORT_HANDLER_H_
