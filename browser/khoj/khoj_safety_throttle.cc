// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_safety_throttle.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_strings.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/schemeful_site.h"
#include "services/network/public/cpp/simple_host_resolver.h"
#include "services/network/public/mojom/host_resolver.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "url/gurl.h"
#include "url/scheme_host_port.h"

namespace khoj {

namespace {

// Errors a page shows when its host resolved to 0.0.0.0 (or a name error,
// in case a future resolver answers that way).
bool MayBeFilterBlock(int net_error) {
  return net_error == net::ERR_ADDRESS_INVALID ||
         net_error == net::ERR_ADDRESS_UNREACHABLE ||
         net_error == net::ERR_CONNECTION_REFUSED ||
         net_error == net::ERR_CONNECTION_FAILED ||
         net_error == net::ERR_BLOCKED_BY_LOCAL_NETWORK_ACCESS_CHECKS ||
         net_error == net::ERR_NAME_NOT_RESOLVED;
}

}  // namespace

bool IsOnBlocklist(std::string_view host) {
  if (base::EndsWith(host, ".")) {
    host.remove_suffix(1);
  }
  while (!host.empty()) {
    for (std::string_view blocked : kBuiltInBlocklist) {
      if (base::EqualsCaseInsensitiveASCII(host, blocked)) {
        return true;
      }
    }
    const size_t dot = host.find('.');
    if (dot == std::string_view::npos) {
      break;
    }
    host.remove_prefix(dot + 1);
  }
  return false;
}

bool IsFilterBlockedAnswer(const net::AddressList& addresses) {
  if (addresses.empty()) {
    return false;
  }
  for (const net::IPEndPoint& endpoint : addresses.endpoints()) {
    if (!endpoint.address().IsZero()) {
      return false;
    }
  }
  return true;
}

std::string BlockedPageHtml(std::string_view host) {
  std::map<std::string, std::string> strings =
      LocalizedStrings(kBlockedStrings);
  strings["host"] = std::string(host);
  return ExpandHtml(kBlockedPageHtml, strings);
}

// static
void SafetyThrottle::MaybeCreateAndAdd(
    content::NavigationThrottleRegistry& registry) {
  content::NavigationHandle& handle = registry.GetNavigationHandle();
  if (!handle.IsInPrimaryMainFrame()) {
    return;
  }
  registry.AddThrottle(std::make_unique<SafetyThrottle>(registry));
}

SafetyThrottle::SafetyThrottle(content::NavigationThrottleRegistry& registry)
    : content::NavigationThrottle(registry) {}

SafetyThrottle::~SafetyThrottle() = default;

content::NavigationThrottle::ThrottleCheckResult
SafetyThrottle::WillStartRequest() {
  return CheckBlocklist();
}

content::NavigationThrottle::ThrottleCheckResult
SafetyThrottle::WillRedirectRequest() {
  return CheckBlocklist();
}

content::NavigationThrottle::ThrottleCheckResult
SafetyThrottle::CheckBlocklist() {
  const GURL& url = navigation_handle()->GetURL();
  if (!url.SchemeIsHTTPOrHTTPS() || !IsOnBlocklist(url.host())) {
    return PROCEED;
  }
  RecordBlocked();
  return ThrottleCheckResult(BLOCK_REQUEST, net::ERR_BLOCKED_BY_CLIENT,
                             BlockedPageHtml(url.host()));
}

content::NavigationThrottle::ThrottleCheckResult
SafetyThrottle::WillFailRequest() {
  const GURL& url = navigation_handle()->GetURL();
  if (!url.SchemeIsHTTPOrHTTPS() || url.HostIsIPAddress() ||
      !MayBeFilterBlock(navigation_handle()->GetNetErrorCode())) {
    return PROCEED;
  }

  content::StoragePartition* partition = navigation_handle()
                                             ->GetWebContents()
                                             ->GetBrowserContext()
                                             ->GetDefaultStoragePartition();
  resolver_ = network::SimpleHostResolver::Create(
      partition->GetNetworkContext());
  resolver_->ResolveHost(
      network::mojom::HostResolverHost::NewSchemeHostPort(
          url::SchemeHostPort(url)),
      net::NetworkAnonymizationKey::CreateSameSite(net::SchemefulSite(url)),
      network::mojom::ResolveHostParameters::New(),
      base::BindOnce(&SafetyThrottle::OnResolved,
                     weak_factory_.GetWeakPtr()));
  return DEFER;
}

void SafetyThrottle::OnResolved(
    int result,
    const net::ResolveErrorInfo& resolve_error_info,
    const net::AddressList& resolved_addresses,
    const net::HostResolverEndpointResults& endpoints) {
  if (result != net::OK || !IsFilterBlockedAnswer(resolved_addresses)) {
    Resume();  // Show the original error page.
    return;
  }
  const GURL& url = navigation_handle()->GetURL();
  RecordBlocked();
  CancelDeferredNavigation(ThrottleCheckResult(
      CANCEL, net::ERR_BLOCKED_BY_CLIENT, BlockedPageHtml(url.host())));
}

void SafetyThrottle::RecordBlocked() {
  // Counted for khoj://learning and the dashboard's daily total. Incognito
  // keeps no record.
  content::BrowserContext* context =
      navigation_handle()->GetWebContents()->GetBrowserContext();
  LearningTracker* tracker = GetLearningTracker();
  if (tracker && !context->IsOffTheRecord()) {
    tracker->RecordBlocked(context->GetPath());
  }
}

const char* SafetyThrottle::GetNameForLogging() {
  return "KhojSafetyThrottle";
}

}  // namespace khoj
