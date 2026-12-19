// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_SAFETY_THROTTLE_H_
#define CHROME_BROWSER_KHOJ_KHOJ_SAFETY_THROTTLE_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/khoj/khoj_site_rules.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/web_contents_user_data.h"
#include "net/base/address_list.h"
#include "net/dns/public/host_resolver_results.h"
#include "net/dns/public/resolve_error_info.h"
#include "url/gurl.h"

namespace network {
class SimpleHostResolver;
}

namespace khoj {

// chrome://blocked, shown as khoj://blocked: Khoj's "This site is blocked"
// page (browser/webui/khoj/khoj_blocked_handler.h).
inline constexpr char kBlockedHost[] = "blocked";

// Shows Khoj's block page instead of the site, or of a network error, when
// Khoj blocks a site:
//  - sites on Khoj's built-in blocklist, and sites on the guardian's list
//    (khoj_site_rules.h) that the guardian has not approved, are blocked
//    before the request;
//  - when a page fails to load, the host is looked up again and, if the
//    family DNS answered 0.0.0.0 (how Cloudflare for Families blocks), the
//    block page replaces the error page.
// The navigation is cancelled and khoj://blocked/?host=...&reason=... is
// opened in the tab instead, so the page can offer "Ask my guardian".
// Prerendered pages that would be blocked are simply cancelled.
//
// Not handled here, because Chromium shows its own page for them: Safe
// Browsing warnings, a school's URLBlocklist policy, and extensions that
// block requests.
class SafetyThrottle : public content::NavigationThrottle {
 public:
  static void MaybeCreateAndAdd(content::NavigationThrottleRegistry& registry);

  explicit SafetyThrottle(content::NavigationThrottleRegistry& registry);
  SafetyThrottle(const SafetyThrottle&) = delete;
  SafetyThrottle& operator=(const SafetyThrottle&) = delete;
  ~SafetyThrottle() override;

  // content::NavigationThrottle:
  ThrottleCheckResult WillStartRequest() override;
  ThrottleCheckResult WillRedirectRequest() override;
  ThrottleCheckResult WillFailRequest() override;
  const char* GetNameForLogging() override;

 private:
  // Why the current URL is blocked before its request, if it is.
  std::optional<BlockReason> CheckRules();
  ThrottleCheckResult CheckBeforeRequest();
  // Cancels the navigation and opens the block page.
  ThrottleCheckResult Block(BlockReason reason);
  void OnRulesLoaded();
  // Adds the blocked page to today's count (khoj_learning.h).
  void RecordBlocked();
  void OnResolved(int result,
                  const net::ResolveErrorInfo& resolve_error_info,
                  const net::AddressList& resolved_addresses,
                  const net::HostResolverEndpointResults& endpoints);

  std::unique_ptr<network::SimpleHostResolver> resolver_;
  base::WeakPtrFactory<SafetyThrottle> weak_factory_{this};
};

// Remembers, per tab, the address that was last blocked, so khoj://blocked
// can open it once a guardian allows the site. It never leaves the device
// and is not saved.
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

// True if `host` or one of its parent domains is on the built-in blocklist.
bool IsOnBlocklist(std::string_view host);

// True if a DNS answer is the filter's "blocked" answer (only 0.0.0.0 / ::).
bool IsFilterBlockedAnswer(const net::AddressList& addresses);

// khoj://blocked/?host=<host>&reason=<reason> (as chrome://blocked).
GURL BlockedPageUrl(std::string_view host, BlockReason reason);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_SAFETY_THROTTLE_H_
