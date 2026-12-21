// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_LEARNING_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_LEARNING_HANDLER_H_

#include <string>

#include "base/files/file_path.h"
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "content/public/browser/web_ui_message_handler.h"

namespace khoj {

// Messages from khoj://learning and the new tab page, for the profile the
// page is open in.
class LearningHandler : public content::WebUIMessageHandler {
 public:
  // The page the handler serves. Each page gets only the messages it sends.
  enum class Page {
    // khoj://learning: every message.
    kLearning,
    // The new tab page: getLearning for today only and getTimeLimit, read
    // only.
    kNewTab,
  };

  LearningHandler(const base::FilePath& profile_dir, Page page);
  LearningHandler(const LearningHandler&) = delete;
  LearningHandler& operator=(const LearningHandler&) = delete;
  ~LearningHandler() override;

  // content::WebUIMessageHandler:
  void RegisterMessages() override;

 private:
  // [callbackId, days]
  void HandleGetLearning(const base::ListValue& args);
  // [callbackId]: the daily time limit (khoj_time_limit.h), read only.
  void HandleGetTimeLimit(const base::ListValue& args);
  void HandleGetClassroom(const base::ListValue& args);
  // [callbackId, domain, subject id | "not_learning" | ""]
  void HandleSetSiteSubject(const base::ListValue& args);
  // [callbackId]
  void HandleClearHistory(const base::ListValue& args);
  // [callbackId]
  void HandleGetSharing(const base::ListValue& args);
  // Eye care breaks (khoj_eye_care.h), khoj://learning only:
  // [callbackId]
  void HandleGetEyeCare(const base::ListValue& args);
  // [callbackId, breakMinutes (0, 30, 45 or 60), twenty (bool)]
  void HandleSetEyeCare(const base::ListValue& args);
  // [callbackId]: hides "Check your eyes".
  void HandleHideEyeCheck(const base::ListValue& args);

  void Reply(const std::string& callback_id, base::Value reply);
  void ReplyOk(const std::string& callback_id, bool ok);

  const base::FilePath profile_dir_;
  const Page page_;
  base::WeakPtrFactory<LearningHandler> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_LEARNING_HANDLER_H_
