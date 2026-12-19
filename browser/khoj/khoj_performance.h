// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_PERFORMANCE_H_
#define CHROME_BROWSER_KHOJ_KHOJ_PERFORMANCE_H_

class PrefRegistrySimple;

// Defaults that help Khoj run on low-cost computers (4 GB of memory is
// common in Indian homes and schools). See
// docs/adr/0018-low-memory-defaults.md.
namespace khoj {

// Changes the default values of browser-wide (Local State) preferences:
//  - Memory Saver on (Chromium's default: off). Inactive tabs are discarded
//    to free memory and reload when they are opened again.
//  - Energy Saver on whenever the computer runs on battery (Chromium's
//    default: only below 20% battery).
//  - Background apps do not keep running after the last window closes
//    (Chromium's default: they do, on Windows and Linux).
// Only defaults change: the settings stay in chrome://settings/performance
// and chrome://settings/system, a user's own choice is kept, and policies
// still apply. Nothing changes on Android, where these prefs do not exist.
// Must be called from chrome::RegisterLocalState() after the prefs are
// registered (patches/khoj/0012).
void SetLocalStateDefaults(PrefRegistrySimple* registry);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_PERFORMANCE_H_
