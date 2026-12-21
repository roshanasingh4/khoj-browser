// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_TAB_MEMORY_H_
#define CHROME_BROWSER_KHOJ_KHOJ_TAB_MEMORY_H_

#include "base/timer/timer.h"

// Learning-aware tab memory saver
// (docs/adr/0031-network-audit-and-tab-memory.md). Desktop only: Android has
// its own tab handling.
//
// Chromium's Memory Saver (on by default in Khoj, ADR 0018) discards
// background tabs to free memory, and under memory pressure Chromium
// discards more. Khoj knows which tabs are learning, so it keeps those:
//  - Every 30 seconds it checks each tab with the on-device classifier
//    (khoj_classifier.h, from the address and title only) and marks learning
//    tabs as not automatically discardable. This is the same switch as the
//    chrome.tabs "autoDiscardable" extension API
//    (performance_manager::PageLiveStateDecorator::SetIsAutoDiscardable).
//  - Memory Saver then leaves learning tabs alone. Under real memory
//    pressure Chromium counts them as protected
//    (DiscardEligibilityPolicy::CanDiscard returns kProtected), which sorts
//    them after every other tab, so other tabs are discarded first. Learning
//    tabs can still be discarded when nothing else is left, so the browser
//    never runs out of memory because of this.
//  - When a tab leaves a learning page, Khoj removes the mark again. Khoj
//    only ever removes a mark it set itself.
// Nothing is stored or sent.
namespace khoj {

class TabMemoryGuard {
 public:
  TabMemoryGuard();
  TabMemoryGuard(const TabMemoryGuard&) = delete;
  TabMemoryGuard& operator=(const TabMemoryGuard&) = delete;
  ~TabMemoryGuard();

  // Starts the checks. UI thread.
  void Start();

 private:
  void Sweep();

  base::RepeatingTimer timer_;
};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_TAB_MEMORY_H_
