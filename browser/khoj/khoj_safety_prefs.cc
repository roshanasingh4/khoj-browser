// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_safety_prefs.h"

#include <string_view>

#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/values.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/safe_search_api/safe_search_util.h"

namespace khoj {

namespace {

// Each pref with the least safe value Khoj allows without policy. Both grow
// safer as their value grows (false < true; YouTube off < moderate <
// strict). These match the defaults in patches/khoj/0003.
struct SafetyPref {
  std::string_view name;
  int minimum;
};
constexpr SafetyPref kSafetyPrefs[] = {
    {policy::policy_prefs::kForceGoogleSafeSearch, 1},
    {policy::policy_prefs::kForceYouTubeRestrict,
     safe_search_api::YOUTUBE_RESTRICT_MODERATE},
};

int AsInt(const base::Value* value) {
  if (!value) {
    return 0;
  }
  if (value->is_bool()) {
    return value->GetBool() ? 1 : 0;
  }
  return value->is_int() ? value->GetInt() : 0;
}

// Raises `pref` to Khoj's minimum when it is below it and no policy sets it.
// Clearing a stored value is enough when the default is safe; otherwise
// (another part of the browser replaced the default) the safe value is
// stored.
void Enforce(PrefService* prefs, SafetyPref pref) {
  if (prefs->IsManagedPreference(pref.name) ||
      AsInt(&prefs->GetValue(pref.name)) >= pref.minimum) {
    return;
  }
  LOG(WARNING) << "Khoj: restoring the safe value of " << pref.name;
  if (prefs->GetUserPrefValue(pref.name)) {
    prefs->ClearPref(pref.name);
  }
  if (AsInt(&prefs->GetValue(pref.name)) >= pref.minimum) {
    return;
  }
  if (prefs->GetValue(pref.name).is_bool()) {
    prefs->SetBoolean(pref.name, pref.minimum != 0);
  } else {
    prefs->SetInteger(pref.name, pref.minimum);
  }
}

}  // namespace

SafetyPrefsGuard::SafetyPrefsGuard() {
  ProfileManager* manager = g_browser_process->profile_manager();
  if (!manager) {
    return;
  }
  manager_observation_.Observe(manager);
  for (Profile* profile : manager->GetLoadedProfiles()) {
    OnProfileAdded(profile);
  }
}

SafetyPrefsGuard::~SafetyPrefsGuard() = default;

void SafetyPrefsGuard::OnProfileAdded(Profile* profile) {
  if (!profile || !profile->IsRegularProfile() ||
      registrars_.contains(profile)) {
    return;
  }
  Watch(profile);
}

void SafetyPrefsGuard::OnProfileManagerDestroying() {
  profile_observations_.RemoveAllObservations();
  registrars_.clear();
  manager_observation_.Reset();
}

void SafetyPrefsGuard::OnProfileWillBeDestroyed(Profile* profile) {
  registrars_.erase(profile);
  if (profile_observations_.IsObservingSource(profile)) {
    profile_observations_.RemoveObservation(profile);
  }
}

void SafetyPrefsGuard::Watch(Profile* profile) {
  PrefService* prefs = profile->GetPrefs();
  auto registrar = std::make_unique<PrefChangeRegistrar>();
  registrar->Init(prefs);
  for (const SafetyPref& pref : kSafetyPrefs) {
    // `prefs` outlives the registrar, which is dropped before the profile.
    registrar->Add(pref.name, base::BindRepeating(&Enforce, prefs, pref));
    Enforce(prefs, pref);
  }
  registrars_[profile] = std::move(registrar);
  profile_observations_.AddObservation(profile);
}

}  // namespace khoj
