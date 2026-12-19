// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_BLOCKED_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_BLOCKED_HANDLER_H_

#include <string>

#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "chrome/browser/khoj/khoj_dashboard.h"
#include "content/public/browser/web_ui_message_handler.h"
#include "url/gurl.h"

namespace khoj {

// Messages from khoj://blocked/?host=<host>&reason=<reason>, the page Khoj
// shows instead of a blocked site (khoj_safety_throttle.h). Every reply is a
// dictionary.
//
// The page's address is not trusted: the reason is worked out again here,
// and "Ask my guardian" is offered only for sites that the guardian's own
// list blocks right now (never Khoj's adult list or the family filter).
// For the daily time limit, the guardian can add time with the PIN.
class BlockedHandler : public content::WebUIMessageHandler {
 public:
  explicit BlockedHandler(const GURL& page_url);
  BlockedHandler(const BlockedHandler&) = delete;
  BlockedHandler& operator=(const BlockedHandler&) = delete;
  ~BlockedHandler() override;

  // content::WebUIMessageHandler:
  void RegisterMessages() override;

 private:
  // Each takes [callbackId, ...arguments].
  void HandleGetState(const base::ListValue& args);
  void HandleApprove(const base::ListValue& args);
  // [callbackId, pin, minutes]: the guardian adds time for today.
  void HandleAddTime(const base::ListValue& args);
  void HandleSendRequest(const base::ListValue& args);
  void HandleCheckAgain(const base::ListValue& args);
  void HandleOpenSite(const base::ListValue& args);
  void HandleGoBack(const base::ListValue& args);
  void HandleNewTab(const base::ListValue& args);

  // "adult", "filter", "guardian", "allowed" (no longer blocked),
  // "timelimit" (today's time for other sites is used up), "timeAvailable"
  // (time was added or a new day began) or "unknown".
  std::string CurrentReason() const;
  void ReplyState(const std::string& callback_id);
  void OnPinState(const std::string& callback_id, bool has_pin);
  void OnDashboardState(const std::string& callback_id,
                        bool has_pin,
                        DashboardState dashboard);
  void OnVerified(const std::string& callback_id,
                  std::string scope,
                  bool ok);
  void OnTimeVerified(const std::string& callback_id, int minutes, bool ok);
  void Reply(const std::string& callback_id, base::DictValue reply);
  void Navigate(const GURL& url);

  std::string host_;          // Normalized; empty if the address had none.
  std::string asked_reason_;  // From the address, not trusted.
  base::WeakPtrFactory<BlockedHandler> weak_factory_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_UI_WEBUI_KHOJ_KHOJ_BLOCKED_HANDLER_H_
