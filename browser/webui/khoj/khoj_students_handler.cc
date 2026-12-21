// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/khoj/khoj_students_handler.h"

#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/i18n/time_formatting.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/khoj/khoj_dashboard.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_students.h"
#include "chrome/common/webui_url_constants.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace khoj {

namespace {

constexpr base::TaskTraits kFileTaskTraits = {
    base::MayBlock(), base::TaskPriority::USER_BLOCKING,
    base::TaskShutdownBehavior::BLOCK_SHUTDOWN};

const char* ActiveName(ActiveLearner active) {
  switch (active) {
    case ActiveLearner::kDevice:
      return "device";
    case ActiveLearner::kStudent:
      return "student";
    case ActiveLearner::kNobody:
      return "nobody";
    case ActiveLearner::kGuardian:
      return "guardian";
  }
  return "device";
}

// What every page may know about a student: no PIN hash, ever.
base::DictValue PublicStudent(const Student& student) {
  base::DictValue entry;
  entry.Set("id", student.id);
  entry.Set("name", student.name);
  entry.Set("grade", student.grade);
  entry.Set("color", student.color);
  return entry;
}

std::string StringArg(const base::ListValue& args, size_t index) {
  return args.size() > index && args[index].is_string() ? args[index].GetString()
                                                        : std::string();
}

}  // namespace

StudentsHandler::StudentsHandler(Page page) : page_(page) {}
StudentsHandler::~StudentsHandler() = default;

void StudentsHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "getStudents", base::BindRepeating(&StudentsHandler::HandleGetStudents,
                                         base::Unretained(this)));
  if (page_ == Page::kReadOnly) {
    return;
  }
  web_ui()->RegisterMessageCallback(
      "choose", base::BindRepeating(&StudentsHandler::HandleChoose,
                                    base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "chooseGuardian",
      base::BindRepeating(&StudentsHandler::HandleChooseGuardian,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "unlock", base::BindRepeating(&StudentsHandler::HandleUnlock,
                                    base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "lock", base::BindRepeating(&StudentsHandler::HandleLock,
                                  base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "saveStudent", base::BindRepeating(&StudentsHandler::HandleSaveStudent,
                                         base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "removeStudent",
      base::BindRepeating(&StudentsHandler::HandleRemoveStudent,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "saveSwitchSettings",
      base::BindRepeating(&StudentsHandler::HandleSaveSwitchSettings,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getStudentDashboard",
      base::BindRepeating(&StudentsHandler::HandleGetDashboard,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "linkStudentDashboard",
      base::BindRepeating(&StudentsHandler::HandleLinkDashboard,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "unlinkStudentDashboard",
      base::BindRepeating(&StudentsHandler::HandleUnlinkDashboard,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "openNewTab", base::BindRepeating(&StudentsHandler::HandleOpenNewTab,
                                        base::Unretained(this)));
}

void StudentsHandler::Reply(const std::string& callback_id,
                            base::DictValue reply) {
  AllowJavascript();
  ResolveJavascriptCallback(base::Value(callback_id), reply);
}

void StudentsHandler::ReplyOk(const std::string& callback_id,
                              bool ok,
                              const std::string& error) {
  base::DictValue reply;
  reply.Set("ok", ok);
  if (!error.empty()) {
    reply.Set("error", error);
  }
  Reply(callback_id, std::move(reply));
}

void StudentsHandler::HandleGetStudents(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  GetStudents()->WhenLoaded(base::BindOnce(
      [](base::WeakPtr<StudentsHandler> handler, std::string callback_id) {
        if (!handler) {
          return;
        }
        base::ThreadPool::PostTaskAndReplyWithResult(
            FROM_HERE, kFileTaskTraits,
            base::BindOnce(
                [] { return LoadGuardianState(GuardianDir()).has_pin; }),
            base::BindOnce(&StudentsHandler::ReplyStudents, handler,
                           callback_id));
      },
      weak_factory_.GetWeakPtr(), callback_id));
}

void StudentsHandler::ReplyStudents(const std::string& callback_id,
                                    bool has_guardian_pin) {
  Students* students = GetStudents();
  if (!has_guardian_pin) {
    unlocked_ = false;
  }
  base::DictValue reply;
  base::ListValue list;
  for (const Student& student : students->list()) {
    base::DictValue entry = PublicStudent(student);
    if (page_ == Page::kStudents) {
      // The picker asks for a PIN only if the student has one.
      entry.Set("hasPin", student.has_pin());
      if (unlocked_) {
        entry.Set("ownLimit", student.own_limit);
        entry.Set("weekdayMinutes", student.weekday_minutes);
        entry.Set("weekendMinutes", student.weekend_minutes);
        DashboardClient* client = GetStudentDashboardClient(student.id);
        entry.Set("dashboardLinked", client && client->linked());
      }
    }
    list.Append(std::move(entry));
  }
  reply.Set("students", std::move(list));
  base::DictValue active;
  active.Set("kind", ActiveName(students->active()));
  if (const Student* student = students->active_student()) {
    active.Merge(PublicStudent(*student));
  }
  reply.Set("active", std::move(active));
  reply.Set("hasGuardianPin", has_guardian_pin);
  if (page_ == Page::kStudents) {
    reply.Set("unlocked", unlocked_);
    reply.Set("maxStudents", static_cast<int>(kMaxStudents));
    reply.Set("retryAfterSeconds", students->PinRetryAfterSeconds());
    reply.Set("guardianRetryAfterSeconds", PinRetryAfterSeconds());
    base::DictValue settings;
    settings.Set("closeTabs", students->switch_settings().close_tabs);
    settings.Set("clearData", students->switch_settings().clear_data);
    reply.Set("settings", std::move(settings));
  }
  Reply(callback_id, std::move(reply));
}

void StudentsHandler::HandleChoose(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  const std::string id = StringArg(args, 1);
  const std::string pin = StringArg(args, 2);
  Students* students = GetStudents();
  const Student* student = students->Find(id);
  if (!student) {
    ReplyOk(callback_id, false, "invalid");
    return;
  }
  auto choose = [](base::WeakPtr<StudentsHandler> handler,
                   std::string callback_id, std::string id, bool ok) {
    if (!handler) {
      return;
    }
    if (ok) {
      GetStudents()->Choose(id, handler->web_ui()->GetWebContents());
    }
    base::DictValue reply;
    reply.Set("ok", ok);
    if (!ok) {
      reply.Set("error", "wrong_pin");
    }
    reply.Set("retryAfterSeconds", GetStudents()->PinRetryAfterSeconds());
    handler->Reply(callback_id, std::move(reply));
  };
  if (!student->has_pin()) {
    choose(weak_factory_.GetWeakPtr(), callback_id, id, true);
    return;
  }
  students->VerifyPin(id, pin,
                      base::BindOnce(choose, weak_factory_.GetWeakPtr(),
                                     callback_id, id));
}

void StudentsHandler::HandleChooseGuardian(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  const std::string pin = StringArg(args, 1);
  if (PinRetryAfterSeconds() > 0) {
    OnGuardianPinChecked(callback_id, /*for_guardian_use=*/true, false);
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kFileTaskTraits,
      base::BindOnce(
          [](std::string pin) { return VerifyGuardianPin(GuardianDir(), pin); },
          pin),
      base::BindOnce(&StudentsHandler::OnGuardianPinChecked,
                     weak_factory_.GetWeakPtr(), callback_id,
                     /*for_guardian_use=*/true));
}

void StudentsHandler::HandleUnlock(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  const std::string pin = StringArg(args, 1);
  if (PinRetryAfterSeconds() > 0) {
    OnGuardianPinChecked(callback_id, /*for_guardian_use=*/false, false);
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kFileTaskTraits,
      base::BindOnce(
          [](std::string pin) { return VerifyGuardianPin(GuardianDir(), pin); },
          pin),
      base::BindOnce(&StudentsHandler::OnGuardianPinChecked,
                     weak_factory_.GetWeakPtr(), callback_id,
                     /*for_guardian_use=*/false));
}

void StudentsHandler::OnGuardianPinChecked(const std::string& callback_id,
                                           bool for_guardian_use,
                                           bool ok) {
  // Shared with khoj://guardian and khoj://blocked: wrong guardian PINs
  // count toward the same wait.
  if (PinRetryAfterSeconds() == 0) {
    RecordPinAttempt(ok);
  }
  if (ok) {
    unlocked_ = true;
    if (for_guardian_use) {
      GetStudents()->ChooseGuardian(web_ui()->GetWebContents());
    }
  }
  base::DictValue reply;
  reply.Set("ok", ok);
  if (!ok) {
    reply.Set("error", "wrong_pin");
  }
  reply.Set("retryAfterSeconds", PinRetryAfterSeconds());
  Reply(callback_id, std::move(reply));
}

void StudentsHandler::HandleLock(const base::ListValue& args) {
  unlocked_ = false;
  ReplyOk(args[0].GetString(), true);
}

void StudentsHandler::HandleSaveStudent(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  const base::DictValue* dict =
      args.size() > 1 && args[1].is_dict() ? &args[1].GetDict() : nullptr;
  if (!unlocked_ || !dict) {
    ReplyOk(callback_id, false, unlocked_ ? "invalid" : "locked");
    return;
  }
  Student student;
  if (const std::string* id = dict->FindString("id")) {
    student.id = *id;
  }
  if (const std::string* name = dict->FindString("name")) {
    student.name = *name;
  }
  student.grade = dict->FindInt("grade").value_or(0);
  student.color = dict->FindInt("color").value_or(0);
  student.own_limit = dict->FindBool("ownLimit").value_or(false);
  student.weekday_minutes = dict->FindInt("weekdayMinutes").value_or(60);
  student.weekend_minutes =
      dict->FindInt("weekendMinutes").value_or(student.weekday_minutes);
  // No "pin" keeps the student's PIN; "removePin" takes it away.
  std::optional<std::string> pin;
  if (dict->FindBool("removePin").value_or(false)) {
    pin = std::string();
  } else if (const std::string* new_pin = dict->FindString("pin")) {
    if (!new_pin->empty()) {
      pin = *new_pin;
    }
  }
  GetStudents()->SaveStudent(
      std::move(student), std::move(pin),
      base::BindOnce(
          [](base::WeakPtr<StudentsHandler> handler, std::string callback_id,
             const std::string& error, const std::string& id) {
            if (!handler) {
              return;
            }
            base::DictValue reply;
            reply.Set("ok", error.empty());
            if (!error.empty()) {
              reply.Set("error", error);
            }
            reply.Set("id", id);
            handler->Reply(callback_id, std::move(reply));
          },
          weak_factory_.GetWeakPtr(), callback_id));
}

void StudentsHandler::HandleRemoveStudent(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  if (!unlocked_) {
    ReplyOk(callback_id, false, "locked");
    return;
  }
  ReplyOk(callback_id, GetStudents()->RemoveStudent(StringArg(args, 1)));
}

void StudentsHandler::HandleSaveSwitchSettings(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  const base::DictValue* dict =
      args.size() > 1 && args[1].is_dict() ? &args[1].GetDict() : nullptr;
  if (!unlocked_ || !dict) {
    ReplyOk(callback_id, false, "locked");
    return;
  }
  StudentSwitchSettings settings = GetStudents()->switch_settings();
  settings.close_tabs = dict->FindBool("closeTabs").value_or(settings.close_tabs);
  settings.clear_data = dict->FindBool("clearData").value_or(settings.clear_data);
  GetStudents()->SaveSwitchSettings(settings);
  ReplyOk(callback_id, true);
}

void StudentsHandler::HandleGetDashboard(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  DashboardClient* client = GetStudentDashboardClient(StringArg(args, 1));
  if (!unlocked_ || !client) {
    ReplyOk(callback_id, false, unlocked_ ? "invalid" : "locked");
    return;
  }
  client->GetState(base::BindOnce(
      [](base::WeakPtr<StudentsHandler> handler, std::string callback_id,
         DashboardState state) {
        if (!handler) {
          return;
        }
        base::DictValue reply;
        reply.Set("ok", true);
        reply.Set("linked", state.linked);
        reply.Set("revoked", state.revoked);
        reply.Set("serverName", state.server_name);
        reply.Set("serverUrl", state.server_url);
        reply.Set("deviceName", state.device_name);
        reply.Set("lastReport",
                  state.last_report.is_null()
                      ? std::string()
                      : base::UTF16ToUTF8(base::TimeFormatFriendlyDateAndTime(
                            state.last_report)));
        handler->Reply(callback_id, std::move(reply));
      },
      weak_factory_.GetWeakPtr(), callback_id));
}

void StudentsHandler::HandleLinkDashboard(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  DashboardClient* client = GetStudentDashboardClient(StringArg(args, 1));
  if (!unlocked_ || !client) {
    ReplyOk(callback_id, false, "locked");
    return;
  }
  // A pairing code of its own: the dashboard sees this student as their own
  // device (docs/dashboard-protocol.md).
  client->Link(StringArg(args, 2), StringArg(args, 3), StringArg(args, 4),
               base::BindOnce(
                   [](base::WeakPtr<StudentsHandler> handler,
                      std::string callback_id, const std::string& error) {
                     if (handler) {
                       handler->ReplyOk(callback_id, error.empty(), error);
                     }
                   },
                   weak_factory_.GetWeakPtr(), callback_id));
}

void StudentsHandler::HandleUnlinkDashboard(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  DashboardClient* client = GetStudentDashboardClient(StringArg(args, 1));
  if (!unlocked_ || !client) {
    ReplyOk(callback_id, false, "locked");
    return;
  }
  client->Unlink(base::BindOnce(
      [](base::WeakPtr<StudentsHandler> handler, std::string callback_id,
         bool ok) {
        if (handler) {
          handler->ReplyOk(callback_id, ok, ok ? std::string() : "server");
        }
      },
      weak_factory_.GetWeakPtr(), callback_id));
}

void StudentsHandler::HandleOpenNewTab(const base::ListValue& args) {
  ReplyOk(args[0].GetString(), true);
  // The new tab page of this platform: Khoj's on computers, Android's own
  // native page on Android.
#if BUILDFLAG(IS_ANDROID)
  content::NavigationController::LoadURLParams params{
      GURL(chrome::kChromeUINativeNewTabURL)};
#else
  content::NavigationController::LoadURLParams params{
      GURL(chrome::kChromeUINewTabURL)};
#endif
  params.transition_type = ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
  web_ui()->GetWebContents()->GetController().LoadURLWithParams(params);
}

}  // namespace khoj
