// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_SAFETY_PREFS_H_
#define CHROME_BROWSER_KHOJ_KHOJ_SAFETY_PREFS_H_

#include <map>
#include <memory>

#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_manager_observer.h"
#include "chrome/browser/profiles/profile_observer.h"

class PrefChangeRegistrar;
class Profile;

namespace khoj {

// Keeps SafeSearch and YouTube Restricted Mode at Khoj's safe defaults
// (patches/khoj/0003) in every regular profile. Only policy, which is how a
// guardian or school sets them, may lower them: whenever either is below
// Khoj's safe value without a policy, whatever caused it, the safe value is
// restored.
class SafetyPrefsGuard : public ProfileManagerObserver, public ProfileObserver {
 public:
  SafetyPrefsGuard();
  SafetyPrefsGuard(const SafetyPrefsGuard&) = delete;
  SafetyPrefsGuard& operator=(const SafetyPrefsGuard&) = delete;
  ~SafetyPrefsGuard() override;

  // ProfileManagerObserver:
  void OnProfileAdded(Profile* profile) override;
  void OnProfileManagerDestroying() override;

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

 private:
  void Watch(Profile* profile);

  std::map<Profile*, std::unique_ptr<PrefChangeRegistrar>> registrars_;
  base::ScopedMultiSourceObservation<Profile, ProfileObserver>
      profile_observations_{this};
  base::ScopedObservation<ProfileManager, ProfileManagerObserver>
      manager_observation_{this};
};

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_SAFETY_PREFS_H_
