// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_prefs.h"

#include <string_view>
#include <utility>

#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/khoj/khoj_strings.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/pref_names.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/pref_store.h"

namespace khoj {

namespace {

// Chromium's names for the prefs whose defaults Khoj changes to keep data on
// the device (PRIVACY.md). Written out like the ones below; checked against
// Chromium 159.
//   prefs::kSearchSuggestEnabled (chrome/common/pref_names.h): suggestions
//   from the search engine while typing in the address bar.
constexpr char kSearchSuggestPref[] = "search.suggest_enabled";
//   translate::prefs::kOfferTranslateEnabled: Google Translate offers.
constexpr char kOfferTranslatePref[] = "translate.enabled";
//   prefs::kCookieControlsMode (components/content_settings/core/common/
//   pref_names.h): 1 is CookieControlsMode::kBlockThirdParty
//   (components/content_settings/core/browser/cookie_settings.h).
constexpr char kCookieControlsModePref[] = "profile.cookie_controls_mode";
constexpr int kBlockThirdPartyCookies = 1;
#if !BUILDFLAG(IS_ANDROID)
//   lens::prefs::kLensOverlaySettings: 1 turns Google Lens off.
constexpr char kLensOverlayPref[] = "lens.policy.lens_overlay_settings";
//   omnibox::kAIModeSettings: 1 turns Google's AI Mode off in the address bar.
constexpr char kAiModePref[] = "omnibox.ai_mode_settings";
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
// Chromium's names for the prefs whose defaults Khoj changes. Written out
// rather than included because their headers are behind build flags or in
// //chrome/browser/ui; checked against Chromium 159 (see the decision record
// docs/adr/0016-khoj-look-and-feel.md). If one is renamed upstream,
// ReplaceDefault() leaves Chromium's default in place.
//   prefs::kFirstRunFinished (chrome/common/pref_names.h, Dice platforms)
constexpr char kFirstRunFinishedPref[] = "browser.first_run_finished";
//   prefs::kPinnedActions (chrome/browser/ui/toolbar/toolbar_pref_names.h)
constexpr char kPinnedActionsPref[] = "toolbar.pinned_actions";
#endif  // !BUILDFLAG(IS_ANDROID)

// The registered default of `name`, or null if it is not registered.
const base::Value* RegisteredDefault(PrefRegistry* registry,
                                     std::string_view name) {
  const base::Value* value = nullptr;
  if (!registry->default_store()->GetValue(name, &value)) {
    return nullptr;
  }
  return value;
}

// Replaces the default of a registered pref of the same type.
void ReplaceDefault(PrefRegistry* registry,
                    std::string_view name,
                    base::Value value) {
  const base::Value* current = RegisteredDefault(registry, name);
  if (current && current->type() == value.type()) {
    registry->SetDefaultPrefValue(name, std::move(value));
  }
}

PageLanguage ToPageLanguage(std::string_view value) {
  if (value == "en") {
    return PageLanguage::kEnglish;
  }
  if (value == "hi") {
    return PageLanguage::kHindi;
  }
  return PageLanguage::kBrowser;
}

PrefService* LocalState() {
  return g_browser_process ? g_browser_process->local_state() : nullptr;
}

}  // namespace

void RegisterLocalStatePrefs(PrefRegistrySimple* registry) {
  registry->RegisterStringPref(kPageLanguagePref, std::string());
#if !BUILDFLAG(IS_ANDROID)
  // Khoj's welcome page (khoj://welcome) replaces Chromium's desktop
  // first-run screen, which offers Google sign-in and sync.
  ReplaceDefault(registry, kFirstRunFinishedPref, base::Value(true));
#endif
}

void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterBooleanPref(kWelcomeShownPref, false);

  // Off by default so nothing typed or read leaves the device (PRIVACY.md).
  // Only defaults: a guardian or student can turn them on in Settings.
  ReplaceDefault(registry, kSearchSuggestPref, base::Value(false));
  ReplaceDefault(registry, kOfferTranslatePref, base::Value(false));
  // Third-party cookies are blocked by default (docs/adr/0030): Khoj is for
  // children, who should not be tracked across sites. A default, so a
  // guardian's PIN or a school's BlockThirdPartyCookies policy can lock it,
  // and sites can still be allowed in Settings.
  ReplaceDefault(registry, kCookieControlsModePref,
                 base::Value(kBlockThirdPartyCookies));
#if !BUILDFLAG(IS_ANDROID)
  // Google Lens sends screenshots to Google; AI Mode sends searches to
  // Google's AI. Khoj has no cloud AI.
  ReplaceDefault(registry, kLensOverlayPref, base::Value(1));
  ReplaceDefault(registry, kAiModePref, base::Value(1));
#endif
#if !BUILDFLAG(IS_ANDROID)
  // Khoj's blue as the browser colour. Users who pick another colour (or
  // "Default") in Customize Chrome store their own value, which wins.
  ReplaceDefault(registry, prefs::kUserColor,
                 base::Value(static_cast<int>(kBrandColor)));

  // The Khoj button joins Chromium's default pinned toolbar actions.
  if (const base::Value* pinned =
          RegisteredDefault(registry, kPinnedActionsPref);
      pinned && pinned->is_list()) {
    base::ListValue actions = pinned->GetList().Clone();
    if (!actions.contains(kToolbarActionName)) {
      actions.Insert(actions.begin(), base::Value(kToolbarActionName));
    }
    registry->SetDefaultPrefValue(kPinnedActionsPref,
                                  base::Value(std::move(actions)));
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

void LoadPageLanguage() {
  if (const PrefService* local_state = LocalState()) {
    SetPageLanguage(ToPageLanguage(local_state->GetString(kPageLanguagePref)));
  }
}

bool StorePageLanguage(std::string_view language) {
  if (!(language.empty() || language == "en" || language == "hi")) {
    return false;
  }
  PrefService* local_state = LocalState();
  if (!local_state) {
    return false;
  }
  local_state->SetString(kPageLanguagePref, language);
  SetPageLanguage(ToPageLanguage(language));
  return true;
}

std::string CurrentPageLanguage() {
  LoadPageLanguage();
  return UseHindi() ? "hi" : "en";
}

bool HasChosenPageLanguage() {
  const PrefService* local_state = LocalState();
  return local_state && !local_state->GetString(kPageLanguagePref).empty();
}

bool TakeWelcomeTab(Profile* profile) {
  if (!profile || !profile->IsRegularProfile() || !profile->IsNewProfile()) {
    return false;
  }
  PrefService* prefs = profile->GetPrefs();
  if (prefs->GetBoolean(kWelcomeShownPref)) {
    return false;
  }
  prefs->SetBoolean(kWelcomeShownPref, true);
  return true;
}

}  // namespace khoj
