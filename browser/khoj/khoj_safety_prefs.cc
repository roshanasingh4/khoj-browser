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

namespace khoj {

namespace {

constexpr std::string_view kSafetyPrefs[] = {
    policy::policy_prefs::kForceGoogleSafeSearch,
    policy::policy_prefs::kForceYouTubeRestrict,
};

// Clears `name` from the profile's own settings when it holds a less safe
// value than Khoj's default. Policy values are left alone.
void Enforce(PrefService* prefs, std::string_view name) {
  if (prefs->IsManagedPreference(name)) {
    return;
  }
  const base::Value* user_value = prefs->GetUserPrefValue(name);
  const base::Value* default_value = prefs->GetDefaultPrefValue(name);
  if (!user_value || !default_value ||
      user_value->type() != default_value->type()) {
    return;
  }
  // Both prefs grow safer as their value grows (false < true, and
  // YouTube's off < moderate < strict), so a smaller value is less safe.
  const bool less_safe =
      user_value->is_bool()
          ? (!user_value->GetBool() && default_value->GetBool())
          : (user_value->is_int() &&
             user_value->GetInt() < default_value->GetInt());
  if (less_safe) {
    LOG(WARNING) << "Khoj: restoring the safe default of " << name;
    prefs->ClearPref(name);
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
  for (std::string_view name : kSafetyPrefs) {
    // `prefs` outlives the registrar, which is dropped before the profile.
    registrar->Add(name, base::BindRepeating(&Enforce, prefs, name));
    Enforce(prefs, name);
  }
  registrars_[profile] = std::move(registrar);
  profile_observations_.AddObservation(profile);
}

}  // namespace khoj
