// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_BLOCKED_PAGE_H_
#define CHROME_BROWSER_KHOJ_KHOJ_BLOCKED_PAGE_H_

#include <string_view>

#include "chrome/browser/khoj/khoj_site_rules.h"
#include "content/public/browser/web_contents_user_data.h"
#include "url/gurl.h"

namespace content {
class WebContents;
}

// Khoj's block page, chrome://blocked shown as khoj://blocked
// (browser/webui/khoj/khoj_blocked_handler.h). It is opened by the safety
// throttle (khoj_safety_throttle.h) and, when today's time for other sites
// is used up, by the time limit (khoj_time_limit.h).
namespace khoj {

inline constexpr char kBlockedHost[] = "blocked";

// Remembers, per tab, the address that was last blocked, so khoj://blocked
// can open it once a guardian allows the site or adds time. It never leaves
// the device and is not saved.
class BlockedSiteInfo : public content::WebContentsUserData<BlockedSiteInfo> {
 public:
  ~BlockedSiteInfo() override;

  const GURL& url() const { return url_; }
  void set_url(const GURL& url) { url_ = url; }

 private:
  friend WebContentsUserData;
  explicit BlockedSiteInfo(content::WebContents* contents);

  GURL url_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

// khoj://blocked/?host=<host>&reason=<reason> (as chrome://blocked).
GURL BlockedPageUrl(std::string_view host, BlockReason reason);

// Remembers `blocked_url` in the tab and opens the block page there, as a
// browser-initiated navigation (so web pages cannot open khoj:// pages
// themselves). Must not be called from inside a navigation throttle; post a
// task instead.
void OpenBlockedPage(content::WebContents* web_contents,
                     const GURL& blocked_url,
                     BlockReason reason);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_BLOCKED_PAGE_H_
