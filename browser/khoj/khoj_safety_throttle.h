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
#include "chrome/browser/khoj/khoj_blocked_page.h"
#include "chrome/browser/khoj/khoj_site_rules.h"
#include "content/public/browser/navigation_throttle.h"
#include "net/base/address_list.h"
#include "net/dns/public/host_resolver_results.h"
#include "net/dns/public/resolve_error_info.h"
#include "url/gurl.h"

namespace network {
class SimpleHostResolver;
}

namespace khoj {

// Shows Khoj's block page instead of the site, or of a network error, when
// Khoj blocks a site:
//  - sites on Khoj's built-in blocklist, and sites on the guardian's list
//    (khoj_site_rules.h) that the guardian has not approved, are blocked
//    before the request;
//  - once today's time for other sites is used up (khoj_time_limit.h),
//    sites that are neither learning nor mixed sites are blocked before the
//    request. Mixed sites (such as YouTube) open, and the time limit checks
//    each page on screen as it counts time;
//  - when a page fails to load, the host is looked up again and, if the
//    family DNS answered 0.0.0.0 (how Cloudflare for Families blocks), the
//    block page replaces the error page.
// The navigation is cancelled and khoj://blocked/?host=...&reason=... is
// opened in the tab instead, so the page can offer "Ask my guardian".
// Prerendered pages that would be blocked are simply cancelled.
//
// While an exam runs (khoj_exam.h), only the exam's sites, khoj://exam and
// about:blank open; anything else, Khoj's other pages and Chromium's
// settings included, opens khoj://exam/?blocked=<host> instead. Khoj's
// adult list still applies; the guardian's list and the time limit do not
// apply to the exam's sites. Requests to the exam's https sites get the
// X-Khoj-Exam-Key header, on redirects too.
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
  // True (and waits) while the guardian's list or exam mode is loading.
  bool WaitUntilLoaded();
  // The decision once both are loaded.
  ThrottleCheckResult Check();
  // While an exam runs: the exam's sites proceed with the exam key header,
  // anything else opens khoj://exam.
  ThrottleCheckResult CheckExam();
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
  // The exam key header was added to this navigation's request.
  bool exam_header_ = false;
  base::WeakPtrFactory<SafetyThrottle> weak_factory_{this};
};

// True if `host` or one of its parent domains is on the built-in blocklist.
bool IsOnBlocklist(std::string_view host);

// True if a DNS answer is the filter's "blocked" answer (only 0.0.0.0 / ::).
bool IsFilterBlockedAnswer(const net::AddressList& addresses);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_SAFETY_THROTTLE_H_
