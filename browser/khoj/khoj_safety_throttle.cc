// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_safety_throttle.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/strings/escape.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/khoj/khoj_learning.h"
#include "chrome/browser/khoj/khoj_services.h"
#include "chrome/browser/khoj/khoj_site_rules.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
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
#include "ui/base/page_transition_types.h"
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

// Opens the block page in the tab. Called from a posted task: starting a
// navigation from inside another navigation's throttle is not allowed.
void OpenBlockedPage(base::WeakPtr<content::WebContents> web_contents,
                     GURL url) {
  if (!web_contents) {
    return;
  }
  // Browser-initiated, so the web page that linked to the site cannot
  // open khoj:// pages itself.
  content::NavigationController::LoadURLParams params(url);
  params.transition_type = ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
  web_contents->GetController().LoadURLWithParams(params);
}

}  // namespace

WEB_CONTENTS_USER_DATA_KEY_IMPL(BlockedSiteInfo);

BlockedSiteInfo::BlockedSiteInfo(content::WebContents* contents)
    : content::WebContentsUserData<BlockedSiteInfo>(*contents) {}

BlockedSiteInfo::~BlockedSiteInfo() = default;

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

GURL BlockedPageUrl(std::string_view host, BlockReason reason) {
  return GURL(std::string("chrome://") + kBlockedHost +
              "/?host=" + base::EscapeQueryParamValue(host, /*use_plus=*/true) +
              "&reason=" + std::string(BlockReasonName(reason)));
}

// static
void SafetyThrottle::MaybeCreateAndAdd(
    content::NavigationThrottleRegistry& registry) {
  content::NavigationHandle& handle = registry.GetNavigationHandle();
  // Prerendered pages are checked too, so a blocked site cannot be shown by
  // activating a page that was loaded in the background.
  if (!handle.IsInPrimaryMainFrame() && !handle.IsInPrerenderedMainFrame()) {
    return;
  }
  registry.AddThrottle(std::make_unique<SafetyThrottle>(registry));
}

SafetyThrottle::SafetyThrottle(content::NavigationThrottleRegistry& registry)
    : content::NavigationThrottle(registry) {}

SafetyThrottle::~SafetyThrottle() = default;

content::NavigationThrottle::ThrottleCheckResult
SafetyThrottle::WillStartRequest() {
  return CheckBeforeRequest();
}

content::NavigationThrottle::ThrottleCheckResult
SafetyThrottle::WillRedirectRequest() {
  return CheckBeforeRequest();
}

std::optional<BlockReason> SafetyThrottle::CheckRules() {
  const GURL& url = navigation_handle()->GetURL();
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return std::nullopt;
  }
  // Khoj's adult list comes first: no approval can lift it.
  if (IsOnBlocklist(url.host())) {
    return BlockReason::kAdultList;
  }
  SiteRules* rules = GetSiteRules();
  if (rules && rules->IsBlockedByGuardian(NormalizeSiteHost(url.host()))) {
    return BlockReason::kGuardian;
  }
  return std::nullopt;
}

content::NavigationThrottle::ThrottleCheckResult
SafetyThrottle::CheckBeforeRequest() {
  if (!navigation_handle()->GetURL().SchemeIsHTTPOrHTTPS()) {
    return PROCEED;
  }
  SiteRules* rules = GetSiteRules();
  if (rules && !rules->loaded()) {
    // Only right after start-up: wait for the guardian's list.
    rules->WhenLoaded(base::BindOnce(&SafetyThrottle::OnRulesLoaded,
                                     weak_factory_.GetWeakPtr()));
    return DEFER;
  }
  std::optional<BlockReason> reason = CheckRules();
  return reason ? Block(*reason) : PROCEED;
}

void SafetyThrottle::OnRulesLoaded() {
  std::optional<BlockReason> reason = CheckRules();
  if (!reason) {
    Resume();
    return;
  }
  CancelDeferredNavigation(Block(*reason));
}

content::NavigationThrottle::ThrottleCheckResult SafetyThrottle::Block(
    BlockReason reason) {
  if (navigation_handle()->IsInPrerenderedMainFrame()) {
    return CANCEL;  // Nothing is shown; the prerender is dropped.
  }
  const GURL& url = navigation_handle()->GetURL();
  RecordBlocked();
  content::WebContents* web_contents = navigation_handle()->GetWebContents();
  BlockedSiteInfo::GetOrCreateForWebContents(web_contents)->set_url(url);
  std::string host = NormalizeSiteHost(url.host());
  if (host.empty()) {
    host = std::string(url.host());
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&OpenBlockedPage, web_contents->GetWeakPtr(),
                                BlockedPageUrl(host, reason)));
  return CANCEL;
}

content::NavigationThrottle::ThrottleCheckResult
SafetyThrottle::WillFailRequest() {
  const GURL& url = navigation_handle()->GetURL();
  if (!url.SchemeIsHTTPOrHTTPS() || url.HostIsIPAddress() ||
      navigation_handle()->IsInPrerenderedMainFrame() ||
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
  CancelDeferredNavigation(Block(BlockReason::kFamilyFilter));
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
