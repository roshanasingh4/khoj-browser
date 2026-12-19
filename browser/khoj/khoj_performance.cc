// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_performance.h"

#include "base/values.h"
#include "build/build_config.h"
#include "chrome/common/buildflags.h"
#include "components/prefs/pref_registry_simple.h"

#if !BUILDFLAG(IS_ANDROID)
#include "components/performance_manager/public/user_tuning/prefs.h"
#endif

#if BUILDFLAG(ENABLE_BACKGROUND_MODE)
#include "chrome/common/pref_names.h"
#endif

namespace khoj {

void SetLocalStateDefaults(PrefRegistrySimple* registry) {
#if !BUILDFLAG(IS_ANDROID)
  namespace tuning = performance_manager::user_tuning::prefs;
  // Registered by tuning::RegisterLocalStatePrefs() on every desktop
  // platform.
  registry->SetDefaultPrefValue(
      tuning::kMemorySaverModeState,
      base::Value(static_cast<int>(tuning::MemorySaverModeState::kEnabled)));
  registry->SetDefaultPrefValue(
      tuning::kBatterySaverModeState,
      base::Value(static_cast<int>(
          tuning::BatterySaverModeState::kEnabledOnBattery)));
#endif

#if BUILDFLAG(ENABLE_BACKGROUND_MODE)
  // Registered by BackgroundModeManager::RegisterPrefs().
  registry->SetDefaultPrefValue(prefs::kBackgroundModeEnabled,
                                base::Value(false));
#endif
}

}  // namespace khoj
