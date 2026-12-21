// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_tab_memory.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "chrome/browser/khoj/khoj_classifier.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "components/performance_manager/public/decorators/page_live_state_decorator.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace khoj {

namespace {

constexpr base::TimeDelta kSweepInterval = base::Seconds(30);

// Marks a tab's WebContents whose "auto discardable" state Khoj changed, so
// Khoj only undoes its own change and never one made by an extension.
const char kKhojProtectedKey = 0;

bool ProtectedByKhoj(content::WebContents* contents) {
  return contents->GetUserData(&kKhojProtectedKey) != nullptr;
}

void UpdateTab(content::WebContents* contents) {
  const bool learning =
      Classify(contents->GetLastCommittedURL(), contents->GetTitle())
          .has_value();
  if (learning && !ProtectedByKhoj(contents)) {
    contents->SetUserData(&kKhojProtectedKey,
                          std::make_unique<base::SupportsUserData::Data>());
    performance_manager::PageLiveStateDecorator::SetIsAutoDiscardable(
        contents, false);
  } else if (!learning && ProtectedByKhoj(contents)) {
    contents->RemoveUserData(&kKhojProtectedKey);
    performance_manager::PageLiveStateDecorator::SetIsAutoDiscardable(
        contents, true);
  }
}

}  // namespace

TabMemoryGuard::TabMemoryGuard() = default;
TabMemoryGuard::~TabMemoryGuard() = default;

void TabMemoryGuard::Start() {
  timer_.Start(FROM_HERE, kSweepInterval,
               base::BindRepeating(&TabMemoryGuard::Sweep,
                                   base::Unretained(this)));
}

void TabMemoryGuard::Sweep() {
  GlobalBrowserCollection::GetInstance()->ForEach(
      [](BrowserWindowInterface* browser) {
        if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
          return true;
        }
        for (tabs::TabInterface* tab : browser->GetAllTabInterfaces()) {
          if (content::WebContents* contents = tab->GetContents()) {
            UpdateTab(contents);
          }
        }
        return true;
      });
}

}  // namespace khoj
