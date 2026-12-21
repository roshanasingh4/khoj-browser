// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_EXAM_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_EXAM_HANDLER_H_

#include <string>

#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "content/public/browser/web_ui_message_handler.h"

namespace khoj {

// Messages from khoj://exam (chrome/browser/khoj/khoj_exam.h,
// docs/adr/0025-exam-mode.md). Every reply is a dictionary.
//
// "getExamState": ExamMode::GetStatus() with "hasPin" (a guardian PIN is
//   set) and "pinRetryAfterSeconds".
// "checkExamFile" (text): checks a chosen exam file and replies "ok" with
//   "exam" (what the confirm step shows), or "error" (ExamFileErrorName).
// "startExam" (text): starts it; "ok" or "error".
// "finishWithCode" (code): ends the exam if the quit code matches; "ok", or
//   "error" ("wrong_code", "retry", "not_running") and
//   "retryAfterSeconds".
// "finishWithPin" (pin): ends the exam with the guardian PIN; "ok", or
//   "error" ("wrong_pin", "retry", "no_pin", "not_running").
// "clearExamResult": forgets the finish screen.
//
// Making an exam file happens in the page itself (WebCrypto): nothing about
// it reaches the browser.
class ExamHandler : public content::WebUIMessageHandler {
 public:
  ExamHandler();
  ExamHandler(const ExamHandler&) = delete;
  ExamHandler& operator=(const ExamHandler&) = delete;
  ~ExamHandler() override;

  // content::WebUIMessageHandler:
  void RegisterMessages() override;

 private:
  void HandleGetState(const base::ListValue& args);
  void OnPinState(const std::string& callback_id, bool has_pin);
  void HandleCheckFile(const base::ListValue& args);
  void HandleStart(const base::ListValue& args);
  void HandleFinishWithCode(const base::ListValue& args);
  void OnCodeChecked(const std::string& callback_id,
                     const std::string& config_key,
                     bool ok);
  void HandleFinishWithPin(const base::ListValue& args);
  // `result`: the PinCheck values in khoj_exam_handler.cc.
  void OnPinChecked(const std::string& callback_id, int result);
  void HandleClearResult(const base::ListValue& args);
  void Reply(const std::string& callback_id, base::DictValue reply);

  base::WeakPtrFactory<ExamHandler> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_EXAM_HANDLER_H_
