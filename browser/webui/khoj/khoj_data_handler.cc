// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/khoj/khoj_data_handler.h"

#include <utility>

#include "base/functional/bind.h"
#include "chrome/browser/khoj/khoj_data_saver.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "content/public/browser/web_ui.h"

namespace khoj {

DataHandler::DataHandler(Page page) : page_(page) {}

DataHandler::~DataHandler() = default;

void DataHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "getDataSaverStatus",
      base::BindRepeating(&DataHandler::HandleGetDataSaverStatus,
                          base::Unretained(this)));
  if (page_ == Page::kNewTab) {
    return;
  }
  web_ui()->RegisterMessageCallback(
      "getDataUsage", base::BindRepeating(&DataHandler::HandleGetDataUsage,
                                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setDataSettings",
      base::BindRepeating(&DataHandler::HandleSetDataSettings,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setSiteImages", base::BindRepeating(&DataHandler::HandleSetSiteImages,
                                           base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "clearDataUsage",
      base::BindRepeating(&DataHandler::HandleClearDataUsage,
                          base::Unretained(this)));
}

void DataHandler::Reply(const base::ListValue& args, base::Value reply) {
  AllowJavascript();
  ResolveJavascriptCallback(args[0], reply);
}

void DataHandler::ReplyOk(const base::ListValue& args, bool ok) {
  base::DictValue reply;
  reply.Set("ok", ok);
  Reply(args, base::Value(std::move(reply)));
}

void DataHandler::HandleGetDataSaverStatus(const base::ListValue& args) {
  DataSaver* saver = GetDataSaver();
  Reply(args, base::Value(saver ? saver->GetStatus() : base::DictValue()));
}

void DataHandler::HandleGetDataUsage(const base::ListValue& args) {
  DataSaver* saver = GetDataSaver();
  Reply(args, base::Value(saver ? saver->GetUsage() : base::DictValue()));
}

void DataHandler::HandleSetDataSettings(const base::ListValue& args) {
  DataSaver* saver = GetDataSaver();
  ReplyOk(args, saver && args.size() > 1 && args[1].is_dict() &&
                    saver->SetSettings(args[1].GetDict()));
}

void DataHandler::HandleSetSiteImages(const base::ListValue& args) {
  DataSaver* saver = GetDataSaver();
  ReplyOk(args, saver && args.size() > 2 && args[1].is_string() &&
                    args[2].is_bool() &&
                    saver->SetSiteImages(args[1].GetString(),
                                         args[2].GetBool()));
}

void DataHandler::HandleClearDataUsage(const base::ListValue& args) {
  DataSaver* saver = GetDataSaver();
  if (saver) {
    saver->ClearUsage();
  }
  ReplyOk(args, saver != nullptr);
}

}  // namespace khoj
