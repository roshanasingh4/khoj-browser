// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_GUARDIAN_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_GUARDIAN_HANDLER_H_

#include <string>

#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "chrome/browser/khoj/khoj_dashboard.h"
#include "chrome/browser/khoj/khoj_guardian.h"
#include "content/public/browser/web_ui_message_handler.h"

namespace khoj {

// Messages from khoj://guardian, khoj://privacy and the new tab page. Every
// reply is a dictionary. Changing anything needs the page to be unlocked with
// the PIN (or no PIN to be set yet); unlocking lasts until the page is closed
// or locked again.
class GuardianHandler : public content::WebUIMessageHandler {
 public:
  // The page the handler serves. Each page gets only the messages it sends,
  // so a compromised page cannot reach messages that change settings.
  enum class Page {
    // khoj://guardian: every message.
    kGuardian,
    // khoj://privacy: getManagement, getDashboard and getTrackers, all read
    // only.
    kPrivacy,
    // The new tab page: getManagement only.
    kNewTab,
  };

  explicit GuardianHandler(Page page);
  GuardianHandler(const GuardianHandler&) = delete;
  GuardianHandler& operator=(const GuardianHandler&) = delete;
  ~GuardianHandler() override;

  // content::WebUIMessageHandler:
  void RegisterMessages() override;

 private:
  // Each takes [callbackId, ...arguments].
  void HandleGetState(const base::ListValue& args);
  void HandleSetPin(const base::ListValue& args);
  void HandleUnlock(const base::ListValue& args);
  void HandleSaveSettings(const base::ListValue& args);
  void HandleRemovePin(const base::ListValue& args);
  void HandleLock(const base::ListValue& args);
  void HandleGetManagement(const base::ListValue& args);
  void HandleGetDashboard(const base::ListValue& args);
  void HandleLinkDashboard(const base::ListValue& args);
  void HandleUnlinkDashboard(const base::ListValue& args);
  void HandleGetSites(const base::ListValue& args);
  void HandleChangeSite(const base::ListValue& args);
  void HandleGetTrackers(const base::ListValue& args);
  void HandleChangeTrackers(const base::ListValue& args);

  void ReplyState(const std::string& callback_id, const GuardianState& state);
  void OnPinSet(const std::string& callback_id, bool ok);
  void OnVerified(const std::string& callback_id, bool ok);
  void OnWritten(const std::string& callback_id, bool ok);
  void OnManagement(const std::string& callback_id, const GuardianState& state);
  void OnDashboardState(const std::string& callback_id,
                        DashboardState state);
  void OnLinked(const std::string& callback_id, const std::string& error);
  void Reply(const std::string& callback_id, base::DictValue reply);
  // The guardian's website lists and requests (khoj_site_rules.h), or only
  // {"ok": false} while the page is locked.
  base::DictValue SitesReply();
  // Tracker blocking (khoj_trackers.h); the allowed sites only on an
  // unlocked khoj://guardian.
  base::DictValue TrackersReply();

  const Page page_;
  bool unlocked_ = false;
  base::WeakPtrFactory<GuardianHandler> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_GUARDIAN_HANDLER_H_
