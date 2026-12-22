// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_STRINGS_H_
#define CHROME_BROWSER_KHOJ_KHOJ_STRINGS_H_

#include <map>
#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"

namespace khoj {

// The language of Khoj's own pages. kBrowser follows the browser's UI
// language; the others are the choice made on khoj://welcome (stored in the
// "khoj.page_language" local state pref, see khoj_prefs.h).
enum class PageLanguage { kBrowser, kEnglish, kHindi };

// Sets the language of Khoj's pages. Safe to call from any thread.
void SetPageLanguage(PageLanguage language);

// True when Khoj's pages are shown in Hindi: the language chosen on
// khoj://welcome, or else the browser UI language. Safe on any thread.
bool UseHindi();

// True when the browser UI language is Hindi.
bool BrowserUsesHindi();

// The strings of a Khoj page in the UI language (Hindi or English), plus
// "language" and "textdirection".
std::map<std::string, std::string> LocalizedStrings(
    base::span<const LocalizedText> texts);

// The version line on About Khoj, such as "Khoj 0.3.0 Alpha (based on
// Chromium 159.0.8154.113)", in the UI language.
std::u16string AboutVersionString();

// Replaces $i18n{key} placeholders in `html` with HTML-escaped strings.
std::string ExpandHtml(std::string_view html,
                       const std::map<std::string, std::string>& strings);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_STRINGS_H_
