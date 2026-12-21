// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/khoj/khoj_exam_handler.h"

#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/khoj/khoj_exam.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "content/public/browser/web_ui.h"

namespace khoj {

namespace {

constexpr base::TaskTraits kTaskTraits = {
    base::MayBlock(), base::TaskPriority::USER_BLOCKING,
    base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN};

// The result of checking the guardian PIN.
enum PinCheck { kNoPin = 0, kWrongPin = 1, kRightPin = 2 };

std::string StringArg(const base::ListValue& args, size_t index) {
  return args.size() > index && args[index].is_string()
             ? args[index].GetString()
             : std::string();
}

base::DictValue Error(const char* error) {
  base::DictValue reply;
  reply.Set("ok", false);
  reply.Set("error", error);
  return reply;
}

// What the confirm step on khoj://exam shows about a chosen file.
base::DictValue Summary(const ExamConfig& config) {
  base::DictValue exam;
  exam.Set("title", config.title);
  exam.Set("startUrl", config.start_url.spec());
  base::ListValue sites;
  for (const std::string& site : config.sites) {
    sites.Append(site);
  }
  exam.Set("sites", std::move(sites));
  exam.Set("durationMinutes", config.duration_minutes);
  if (config.end_time) {
    exam.Set("endTime", config.end_time->InMillisecondsFSinceUnixEpoch());
  }
  // When it would end if it started now.
  exam.Set("endsAt", ExamEndTime(config, base::Time::Now())
                         .InMillisecondsFSinceUnixEpoch());
  exam.Set("allowPrinting", config.allow_printing);
  exam.Set("clearSiteData", config.clear_site_data);
  exam.Set("configKey", config.config_key);
  return exam;
}

}  // namespace

ExamHandler::ExamHandler() = default;

ExamHandler::~ExamHandler() = default;

void ExamHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "getExamState", base::BindRepeating(&ExamHandler::HandleGetState,
                                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "checkExamFile", base::BindRepeating(&ExamHandler::HandleCheckFile,
                                           base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "startExam", base::BindRepeating(&ExamHandler::HandleStart,
                                       base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "finishWithCode",
      base::BindRepeating(&ExamHandler::HandleFinishWithCode,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "finishWithPin", base::BindRepeating(&ExamHandler::HandleFinishWithPin,
                                           base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "clearExamResult", base::BindRepeating(&ExamHandler::HandleClearResult,
                                             base::Unretained(this)));
}

void ExamHandler::Reply(const std::string& callback_id,
                        base::DictValue reply) {
  AllowJavascript();
  ResolveJavascriptCallback(base::Value(callback_id), reply);
}

void ExamHandler::HandleGetState(const base::ListValue& args) {
  const std::string callback_id = StringArg(args, 0);
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kTaskTraits,
      base::BindOnce([] { return LoadGuardianState(GuardianDir()).has_pin; }),
      base::BindOnce(&ExamHandler::OnPinState, weak_factory_.GetWeakPtr(),
                     callback_id));
}

void ExamHandler::OnPinState(const std::string& callback_id, bool has_pin) {
  ExamMode* exam = GetExamMode();
  exam->WhenLoaded(base::BindOnce(
      [](base::WeakPtr<ExamHandler> handler, std::string callback_id,
         bool has_pin) {
        if (!handler) {
          return;
        }
        base::DictValue reply = GetExamMode()->GetStatus();
        reply.Set("hasPin", has_pin);
        reply.Set("pinRetryAfterSeconds", PinRetryAfterSeconds());
        handler->Reply(callback_id, std::move(reply));
      },
      weak_factory_.GetWeakPtr(), callback_id, has_pin));
}

void ExamHandler::HandleCheckFile(const base::ListValue& args) {
  const std::string callback_id = StringArg(args, 0);
  const std::string text = StringArg(args, 1);
  base::expected<ExamConfig, ExamFileError> config =
      ParseExamFile(text, base::Time::Now());
  if (!config.has_value()) {
    Reply(callback_id, Error(ExamFileErrorName(config.error())));
    return;
  }
  base::DictValue reply;
  reply.Set("ok", true);
  reply.Set("exam", Summary(config.value()));
  Reply(callback_id, std::move(reply));
}

void ExamHandler::HandleStart(const base::ListValue& args) {
  const std::string callback_id = StringArg(args, 0);
  std::string text = StringArg(args, 1);
  ExamMode* exam = GetExamMode();
  base::expected<void, ExamFileError> started =
      exam->Begin(std::move(text), web_ui()->GetWebContents());
  if (!started.has_value()) {
    Reply(callback_id, Error(ExamFileErrorName(started.error())));
    return;
  }
  base::DictValue reply;
  reply.Set("ok", true);
  Reply(callback_id, std::move(reply));
}

void ExamHandler::HandleFinishWithCode(const base::ListValue& args) {
  const std::string callback_id = StringArg(args, 0);
  const std::string code = StringArg(args, 1);
  ExamMode* exam = GetExamMode();
  const ExamQuitCode* quit_code = exam->quit_code();
  if (!quit_code) {
    Reply(callback_id, Error("not_running"));
    return;
  }
  if (exam->QuitCodeRetryAfterSeconds() > 0) {
    base::DictValue reply = Error("retry");
    reply.Set("retryAfterSeconds", exam->QuitCodeRetryAfterSeconds());
    Reply(callback_id, std::move(reply));
    return;
  }
  // The exam this code is for; it must still be the running one when the
  // slow check is done.
  const std::string config_key = *exam->config_key();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kTaskTraits,
      base::BindOnce(&VerifyExamQuitCode, *quit_code, code),
      base::BindOnce(&ExamHandler::OnCodeChecked, weak_factory_.GetWeakPtr(),
                     callback_id, config_key));
}

void ExamHandler::OnCodeChecked(const std::string& callback_id,
                                const std::string& config_key,
                                bool ok) {
  ExamMode* exam = GetExamMode();
  const std::string* running = exam->config_key();
  if (!running || *running != config_key) {
    Reply(callback_id, Error("not_running"));
    return;
  }
  exam->RecordQuitCodeAttempt(ok);
  if (!ok) {
    base::DictValue reply = Error("wrong_code");
    reply.Set("retryAfterSeconds", exam->QuitCodeRetryAfterSeconds());
    Reply(callback_id, std::move(reply));
    return;
  }
  exam->End(ExamEndReason::kQuitCode);
  base::DictValue reply;
  reply.Set("ok", true);
  Reply(callback_id, std::move(reply));
}

void ExamHandler::HandleFinishWithPin(const base::ListValue& args) {
  const std::string callback_id = StringArg(args, 0);
  const std::string pin = StringArg(args, 1);
  if (!GetExamMode()->active()) {
    Reply(callback_id, Error("not_running"));
    return;
  }
  // Shared with every other page that asks for the PIN.
  if (PinRetryAfterSeconds() > 0) {
    base::DictValue reply = Error("retry");
    reply.Set("retryAfterSeconds", PinRetryAfterSeconds());
    Reply(callback_id, std::move(reply));
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, kTaskTraits,
      base::BindOnce(
          [](std::string pin) -> int {
            const base::FilePath dir = GuardianDir();
            if (!LoadGuardianState(dir).has_pin) {
              return kNoPin;
            }
            return VerifyGuardianPin(dir, pin) ? kRightPin : kWrongPin;
          },
          pin),
      base::BindOnce(&ExamHandler::OnPinChecked, weak_factory_.GetWeakPtr(),
                     callback_id));
}

void ExamHandler::OnPinChecked(const std::string& callback_id, int result) {
  if (result == kNoPin) {
    Reply(callback_id, Error("no_pin"));
    return;
  }
  RecordPinAttempt(result == kRightPin);
  if (result != kRightPin) {
    base::DictValue reply = Error("wrong_pin");
    reply.Set("retryAfterSeconds", PinRetryAfterSeconds());
    Reply(callback_id, std::move(reply));
    return;
  }
  ExamMode* exam = GetExamMode();
  if (!exam->active()) {
    Reply(callback_id, Error("not_running"));
    return;
  }
  exam->End(ExamEndReason::kGuardian);
  base::DictValue reply;
  reply.Set("ok", true);
  Reply(callback_id, std::move(reply));
}

void ExamHandler::HandleClearResult(const base::ListValue& args) {
  GetExamMode()->ClearResult();
  base::DictValue reply;
  reply.Set("ok", true);
  Reply(StringArg(args, 0), std::move(reply));
}

}  // namespace khoj
