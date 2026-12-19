// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_PREFS_H_
#define CHROME_BROWSER_KHOJ_KHOJ_PREFS_H_

#include <string>
#include <string_view>

class PrefRegistrySimple;
class Profile;

namespace user_prefs {
class PrefRegistrySyncable;
}

// Khoj's preferences and the Chromium defaults Khoj changes. Registered from
// chrome/browser/prefs/browser_prefs.cc (patches/khoj/0007), after
// Chromium's own prefs, so the defaults below can be replaced. Every value
// stays on the device; none of these prefs is synced.
namespace khoj {

// Local state: the language of Khoj's pages, chosen on khoj://welcome.
// "" follows the browser's UI language; otherwise "en" or "hi".
inline constexpr char kPageLanguagePref[] = "khoj.page_language";

// Profile: true once khoj://welcome has been opened for the profile.
inline constexpr char kWelcomeShownPref[] = "khoj.welcome_shown";

// chrome://welcome, shown as khoj://welcome.
inline constexpr char kWelcomeURL[] = "chrome://welcome/";

// Khoj's brand blue (#1446A0, the logo's background), the default browser
// colour for new profiles. Users can still change it in Customize Chrome.
inline constexpr unsigned int kBrandColor = 0xFF1446A0;

// The pinned toolbar action of the Khoj button. Must match the name of
// kActionKhojMenu in chrome/browser/ui/actions/chrome_action_id.h
// (patches/khoj/0009).
inline constexpr char kToolbarActionName[] = "kActionKhojMenu";

// Registers Khoj's local state prefs and replaces the default of
// Chromium's desktop first-run screen with "already finished", so
// khoj://welcome replaces it.
void RegisterLocalStatePrefs(PrefRegistrySimple* registry);

// Registers Khoj's profile prefs and changes two defaults on desktop: the
// browser colour is Khoj's blue, and the Khoj button is pinned.
void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

// Applies the stored page language (kPageLanguagePref) to Khoj's strings.
// UI thread.
void LoadPageLanguage();

// Stores the page language ("en", "hi" or "" for the browser's language) and
// applies it. Returns false for any other value. UI thread.
bool StorePageLanguage(std::string_view language);

// The language Khoj's pages use now: "en" or "hi". UI thread.
std::string CurrentPageLanguage();

// True if a language was chosen on khoj://welcome. UI thread.
bool HasChosenPageLanguage();

// True the first time it is called for a new, regular profile (not
// Incognito or Guest); marks the welcome page as shown. UI thread.
bool TakeWelcomeTab(Profile* profile);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_PREFS_H_
