// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_SAFETY_THROTTLE_H_
#define CHROME_BROWSER_KHOJ_KHOJ_SAFETY_THROTTLE_H_

#include <memory>
#include <string>
#include <string_view>

#include "base/memory/weak_ptr.h"
#include "content/public/browser/navigation_throttle.h"
#include "net/base/address_list.h"
#include "net/dns/public/host_resolver_results.h"
#include "net/dns/public/resolve_error_info.h"

namespace network {
class SimpleHostResolver;
}

namespace khoj {

// Shows Khoj's "This site is blocked" page instead of a network error when
// the family filter blocks a site:
//  - sites on Khoj's built-in blocklist are blocked before the request;
//  - when a page fails to load, the host is looked up again and, if the
//    family DNS answered 0.0.0.0 (how Cloudflare for Families blocks), the
//    Khoj page replaces the error page. Chromium's SSL error pages work the
//    same way.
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
  ThrottleCheckResult CheckBlocklist();
  // Adds the blocked page to today's count (khoj_learning.h).
  void RecordBlocked();
  void OnResolved(int result,
                  const net::ResolveErrorInfo& resolve_error_info,
                  const net::AddressList& resolved_addresses,
                  const net::HostResolverEndpointResults& endpoints);

  std::unique_ptr<network::SimpleHostResolver> resolver_;
  base::WeakPtrFactory<SafetyThrottle> weak_factory_{this};
};

// True if `host` or one of its parent domains is on the built-in blocklist.
bool IsOnBlocklist(std::string_view host);

// True if a DNS answer is the filter's "blocked" answer (only 0.0.0.0 / ::).
bool IsFilterBlockedAnswer(const net::AddressList& addresses);

// The blocked page, localized, naming `host`.
std::string BlockedPageHtml(std::string_view host);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_SAFETY_THROTTLE_H_
