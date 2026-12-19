// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_blocked_page.h"

#include <string>

#include "base/strings/escape.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/page_transition_types.h"

namespace khoj {

WEB_CONTENTS_USER_DATA_KEY_IMPL(BlockedSiteInfo);

BlockedSiteInfo::BlockedSiteInfo(content::WebContents* contents)
    : content::WebContentsUserData<BlockedSiteInfo>(*contents) {}

BlockedSiteInfo::~BlockedSiteInfo() = default;

GURL BlockedPageUrl(std::string_view host, BlockReason reason) {
  return GURL(std::string("chrome://") + kBlockedHost +
              "/?host=" + base::EscapeQueryParamValue(host, /*use_plus=*/true) +
              "&reason=" + std::string(BlockReasonName(reason)));
}

void OpenBlockedPage(content::WebContents* web_contents,
                     const GURL& blocked_url,
                     BlockReason reason) {
  if (!web_contents) {
    return;
  }
  BlockedSiteInfo::GetOrCreateForWebContents(web_contents)
      ->set_url(blocked_url);
  std::string host = NormalizeSiteHost(blocked_url.host());
  if (host.empty()) {
    host = std::string(blocked_url.host());
  }
  content::NavigationController::LoadURLParams params(
      BlockedPageUrl(host, reason));
  params.transition_type = ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
  web_contents->GetController().LoadURLWithParams(params);
}

}  // namespace khoj
