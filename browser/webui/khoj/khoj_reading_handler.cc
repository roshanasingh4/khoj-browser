// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/khoj/khoj_reading_handler.h"

#include <utility>

#include "base/functional/bind.h"
#include "chrome/browser/khoj/khoj_reading.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_students.h"
#include "content/public/browser/web_ui.h"

namespace khoj {

namespace {

std::string StringArg(const base::ListValue& args, size_t index) {
  return args.size() > index && args[index].is_string() ? args[index].GetString()
                                                        : std::string();
}

// Whose settings the page shows and changes: their key in reading.json, or
// empty while nobody can change any. For the guardian, `student_id` picks
// the student (the first one if it is not known) and is set to the one
// picked.
std::string TargetKey(std::string& student_id) {
  Students* students = GetStudents();
  switch (students->active()) {
    case ActiveLearner::kDevice:
      student_id.clear();
      return ReadingKey(std::string_view(), false);
    case ActiveLearner::kStudent: {
      const Student* student = students->active_student();
      student_id.clear();
      return student ? ReadingKey(student->id, student->legacy)
                     : std::string();
    }
    case ActiveLearner::kNobody:
      student_id.clear();
      return std::string();
    case ActiveLearner::kGuardian: {
      const Student* student = students->Find(student_id);
      if (!student && !students->list().empty()) {
        student = &students->list().front();
      }
      if (!student) {
        student_id.clear();
        return std::string();
      }
      student_id = student->id;
      return ReadingKey(student->id, student->legacy);
    }
  }
  return std::string();
}

const char* LearnerName(ActiveLearner active) {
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

}  // namespace

ReadingHandler::ReadingHandler() = default;
ReadingHandler::~ReadingHandler() = default;

void ReadingHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "getReading", base::BindRepeating(&ReadingHandler::HandleGetReading,
                                        base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setReading", base::BindRepeating(&ReadingHandler::HandleSetReading,
                                        base::Unretained(this)));
}

void ReadingHandler::HandleGetReading(const base::ListValue& args) {
  const std::string callback_id = args[0].GetString();
  const std::string student_id = StringArg(args, 1);
  // Both the students and the settings must be read first.
  GetStudents()->WhenLoaded(base::BindOnce(
      [](base::WeakPtr<ReadingHandler> handler, std::string callback_id,
         std::string student_id) {
        GetReading()->WhenLoaded(base::BindOnce(
            &ReadingHandler::ReplyReading, handler, callback_id, student_id));
      },
      weak_factory_.GetWeakPtr(), callback_id, student_id));
}

void ReadingHandler::ReplyReading(const std::string& callback_id,
                                  const std::string& requested_id) {
  Students* students = GetStudents();
  std::string student_id = requested_id;
  const std::string key = TargetKey(student_id);
  base::DictValue reply;
  reply.Set("learner", LearnerName(students->active()));
  if (const Student* student = students->active_student()) {
    reply.Set("name", student->name);
    reply.Set("color", student->color);
  }
  if (students->active() == ActiveLearner::kGuardian) {
    base::ListValue list;
    for (const Student& student : students->list()) {
      base::DictValue entry;
      entry.Set("id", student.id);
      entry.Set("name", student.name);
      entry.Set("color", student.color);
      list.Append(std::move(entry));
    }
    reply.Set("students", std::move(list));
    reply.Set("studentId", student_id);
  }
  reply.Set("canChange", !key.empty());
  reply.Set("settings", ReadingSettingsToDict(
                            key.empty() ? ReadingSettings()
                                        : GetReading()->Get(key)));
  AllowJavascript();
  ResolveJavascriptCallback(base::Value(callback_id), reply);
}

void ReadingHandler::HandleSetReading(const base::ListValue& args) {
  const base::Value& callback_id = args[0];
  std::string student_id = StringArg(args, 2);
  bool ok = false;
  if (args.size() > 1 && args[1].is_dict() && GetStudents()->loaded() &&
      GetReading()->loaded()) {
    const std::string key = TargetKey(student_id);
    // The guardian changes only the student they asked for.
    const bool right_student =
        GetStudents()->active() != ActiveLearner::kGuardian ||
        student_id == StringArg(args, 2);
    if (!key.empty() && right_student) {
      GetReading()->Set(key, ReadingSettingsFromDict(args[1].GetDict()));
      ok = true;
    }
  }
  base::DictValue reply;
  reply.Set("ok", ok);
  AllowJavascript();
  ResolveJavascriptCallback(callback_id, reply);
}

}  // namespace khoj
