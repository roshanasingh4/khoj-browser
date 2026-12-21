// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_STUDENTS_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_STUDENTS_HANDLER_H_

#include <string>

#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "chrome/browser/khoj/khoj_dashboard.h"
#include "content/public/browser/web_ui_message_handler.h"

namespace khoj {

// Messages about the students sharing this device (khoj_students.h). Every
// reply is a dictionary. Students' PIN hashes never leave the browser
// process.
class StudentsHandler : public content::WebUIMessageHandler {
 public:
  // The page the handler serves. Each page gets only the messages it sends.
  enum class Page {
    // khoj://students: "Who is using Khoj?", and the guardian's list of
    // students once the page is unlocked with the guardian PIN.
    kStudents,
    // khoj://guardian, khoj://learning and the new tab page: getStudents
    // only, with names, colours and classes, read only.
    kReadOnly,
  };

  explicit StudentsHandler(Page page);
  StudentsHandler(const StudentsHandler&) = delete;
  StudentsHandler& operator=(const StudentsHandler&) = delete;
  ~StudentsHandler() override;

  // content::WebUIMessageHandler:
  void RegisterMessages() override;

 private:
  // Each takes [callbackId, ...arguments].
  void HandleGetStudents(const base::ListValue& args);
  // [callbackId, studentId, pin]
  void HandleChoose(const base::ListValue& args);
  // [callbackId, guardianPin]
  void HandleChooseGuardian(const base::ListValue& args);
  // [callbackId, guardianPin]: unlocks the list for changes.
  void HandleUnlock(const base::ListValue& args);
  void HandleLock(const base::ListValue& args);
  // [callbackId, {id?, name, grade, color, pin?, removePin?, ownLimit,
  //  weekdayMinutes, weekendMinutes}]
  void HandleSaveStudent(const base::ListValue& args);
  // [callbackId, studentId]
  void HandleRemoveStudent(const base::ListValue& args);
  // [callbackId, {closeTabs, clearData}]
  void HandleSaveSwitchSettings(const base::ListValue& args);
  // [callbackId, studentId]
  void HandleGetDashboard(const base::ListValue& args);
  // [callbackId, studentId, serverUrl, pairingCode, deviceName]
  void HandleLinkDashboard(const base::ListValue& args);
  // [callbackId, studentId]
  void HandleUnlinkDashboard(const base::ListValue& args);
  // [callbackId]: opens this platform's new tab page in this tab.
  void HandleOpenNewTab(const base::ListValue& args);

  void ReplyStudents(const std::string& callback_id, bool has_guardian_pin);
  void OnGuardianPinChecked(const std::string& callback_id,
                            bool for_guardian_use,
                            bool ok);
  void ReplyOk(const std::string& callback_id,
               bool ok,
               const std::string& error = std::string());
  void Reply(const std::string& callback_id, base::DictValue reply);

  const Page page_;
  // Unlocked with the guardian PIN on this page; lasts until the page
  // closes or is locked again.
  bool unlocked_ = false;
  base::WeakPtrFactory<StudentsHandler> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_STUDENTS_HANDLER_H_
