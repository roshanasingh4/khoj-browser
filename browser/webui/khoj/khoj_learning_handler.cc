// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/khoj/khoj_learning_handler.h"

#include <utility>

#include "base/functional/bind.h"
#include "chrome/browser/khoj/khoj_classroom.h"
#include "chrome/browser/khoj/khoj_dashboard.h"
#include "chrome/browser/khoj/khoj_eye_care.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_time_limit.h"
#include "content/public/browser/web_ui.h"

namespace khoj {

LearningHandler::LearningHandler(const base::FilePath& profile_dir, Page page)
    : profile_dir_(profile_dir), page_(page) {}

LearningHandler::~LearningHandler() = default;

void LearningHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "getLearning", base::BindRepeating(&LearningHandler::HandleGetLearning,
                                         base::Unretained(this)));
  // Read only: today's time on other sites and the daily limit.
  web_ui()->RegisterMessageCallback(
      "getTimeLimit", base::BindRepeating(&LearningHandler::HandleGetTimeLimit,
                                          base::Unretained(this)));
  // Read only: a class session or school time from the school.
  web_ui()->RegisterMessageCallback(
      "getClassroom", base::BindRepeating(&LearningHandler::HandleGetClassroom,
                                          base::Unretained(this)));
  if (page_ == Page::kNewTab) {
    return;
  }
  web_ui()->RegisterMessageCallback(
      "setSiteSubject",
      base::BindRepeating(&LearningHandler::HandleSetSiteSubject,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "clearHistory", base::BindRepeating(&LearningHandler::HandleClearHistory,
                                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getSharing", base::BindRepeating(&LearningHandler::HandleGetSharing,
                                        base::Unretained(this)));
  // Eye care: the student's own page only. "Check your eyes" is a health
  // inference and is never sent to the new tab page or a guardian page.
  web_ui()->RegisterMessageCallback(
      "getEyeCare", base::BindRepeating(&LearningHandler::HandleGetEyeCare,
                                        base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setEyeCare", base::BindRepeating(&LearningHandler::HandleSetEyeCare,
                                        base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "hideEyeCheck",
      base::BindRepeating(&LearningHandler::HandleHideEyeCheck,
                          base::Unretained(this)));
}

void LearningHandler::Reply(const std::string& callback_id,
                            base::Value reply) {
  AllowJavascript();
  ResolveJavascriptCallback(base::Value(callback_id), reply);
}

void LearningHandler::ReplyOk(const std::string& callback_id, bool ok) {
  base::DictValue reply;
  reply.Set("ok", ok);
  Reply(callback_id, base::Value(std::move(reply)));
}

void LearningHandler::HandleGetLearning(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  LearningTracker* tracker = GetLearningTracker();
  int days = args.size() > 1 && args[1].is_int() ? args[1].GetInt() : 7;
  // The new tab page shows today's learning time only.
  if (page_ == Page::kNewTab) {
    days = 1;
  }
  if (!tracker) {
    Reply(callback_id, base::Value(base::DictValue()));
    return;
  }
  tracker->GetSummary(
      profile_dir_, days,
      base::BindOnce(
          [](base::WeakPtr<LearningHandler> handler, std::string callback_id,
             base::DictValue summary) {
            if (handler) {
              handler->Reply(callback_id, base::Value(std::move(summary)));
            }
          },
          weak_factory_.GetWeakPtr(), callback_id));
}

void LearningHandler::HandleGetClassroom(const base::ListValue& args) {
  ClassroomClient* classroom = GetClassroom();
  Reply(args[0].GetString(),
        base::Value(classroom ? classroom->GetStatus() : base::DictValue()));
}

void LearningHandler::HandleGetTimeLimit(const base::ListValue& args) {
  TimeLimit* limit = GetTimeLimit();
  Reply(args[0].GetString(),
        base::Value(limit ? limit->GetStatus() : base::DictValue()));
}

void LearningHandler::HandleSetSiteSubject(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  LearningTracker* tracker = GetLearningTracker();
  if (!tracker || args.size() < 3 || !args[1].is_string() ||
      !args[2].is_string()) {
    ReplyOk(callback_id, false);
    return;
  }
  tracker->SetSiteOverride(
      profile_dir_, args[1].GetString(), args[2].GetString(),
      base::BindOnce(&LearningHandler::ReplyOk, weak_factory_.GetWeakPtr(),
                     callback_id));
}

void LearningHandler::HandleClearHistory(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  LearningTracker* tracker = GetLearningTracker();
  if (!tracker) {
    ReplyOk(callback_id, false);
    return;
  }
  tracker->ClearHistory(profile_dir_,
                        base::BindOnce(&LearningHandler::ReplyOk,
                                       weak_factory_.GetWeakPtr(),
                                       callback_id));
}

void LearningHandler::HandleGetSharing(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  DashboardClient* client = GetDashboardClient();
  if (!client) {
    Reply(callback_id, base::Value(base::DictValue()));
    return;
  }
  // The student sees who receives their daily totals, but not the token or
  // address details.
  client->GetState(base::BindOnce(
      [](base::WeakPtr<LearningHandler> handler, std::string callback_id,
         DashboardState state) {
        if (!handler) {
          return;
        }
        base::DictValue reply;
        reply.Set("linked", state.linked);
        reply.Set("serverName", state.server_name);
        handler->Reply(callback_id, base::Value(std::move(reply)));
      },
      weak_factory_.GetWeakPtr(), callback_id));
}

void LearningHandler::HandleGetEyeCare(const base::ListValue& args) {
  EyeCare* eye_care = GetEyeCare();
  Reply(args[0].GetString(),
        base::Value(eye_care ? eye_care->GetStatus() : base::DictValue()));
}

void LearningHandler::HandleSetEyeCare(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  EyeCare* eye_care = GetEyeCare();
  if (!eye_care || args.size() < 3 || !args[1].is_int() ||
      !args[2].is_bool()) {
    ReplyOk(callback_id, false);
    return;
  }
  ReplyOk(callback_id,
          eye_care->SetChoices(args[1].GetInt(), args[2].GetBool()));
}

void LearningHandler::HandleHideEyeCheck(const base::ListValue& args) {
  if (EyeCare* eye_care = GetEyeCare()) {
    eye_care->HideEyeCheck();
  }
  ReplyOk(args[0].GetString(), true);
}

}  // namespace khoj
