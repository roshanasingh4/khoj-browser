// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_READING_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_READING_HANDLER_H_

#include <string>

#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "content/public/browser/web_ui_message_handler.h"

namespace khoj {

// Messages from khoj://reading (chrome/browser/khoj/khoj_reading.h).
//
// A student changes their own settings, with no PIN: they only change how
// pages look for them. While the guardian uses Khoj (after the guardian PIN
// on khoj://students), the guardian can change any student's settings.
// While nobody has picked their name, nothing can be changed.
class ReadingHandler : public content::WebUIMessageHandler {
 public:
  ReadingHandler();
  ReadingHandler(const ReadingHandler&) = delete;
  ReadingHandler& operator=(const ReadingHandler&) = delete;
  ~ReadingHandler() override;

  // content::WebUIMessageHandler:
  void RegisterMessages() override;

 private:
  // [callbackId, studentId?] -> {learner: "device" | "student" | "nobody" |
  // "guardian", name, students: [{id, name, color}] (guardian only),
  // studentId (whose settings, guardian only), settings}
  void HandleGetReading(const base::ListValue& args);
  // [callbackId, settings, studentId?] -> {ok}
  void HandleSetReading(const base::ListValue& args);

  void ReplyReading(const std::string& callback_id,
                    const std::string& student_id);

  base::WeakPtrFactory<ReadingHandler> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_READING_HANDLER_H_
