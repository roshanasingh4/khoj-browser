// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_strings.h"

#include <atomic>

#include "base/i18n/rtl.h"
#include "base/strings/escape.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"

namespace khoj {

namespace {

// Read on any thread (learning summaries are built on a file thread).
std::atomic<PageLanguage> g_page_language{PageLanguage::kBrowser};

}  // namespace

void SetPageLanguage(PageLanguage language) {
  g_page_language.store(language, std::memory_order_relaxed);
}

bool BrowserUsesHindi() {
  return base::StartsWith(base::i18n::GetConfiguredLocale(), "hi",
                          base::CompareCase::INSENSITIVE_ASCII);
}

bool UseHindi() {
  switch (g_page_language.load(std::memory_order_relaxed)) {
    case PageLanguage::kEnglish:
      return false;
    case PageLanguage::kHindi:
      return true;
    case PageLanguage::kBrowser:
      return BrowserUsesHindi();
  }
  return false;
}

std::map<std::string, std::string> LocalizedStrings(
    base::span<const LocalizedText> texts) {
  const bool hindi = UseHindi();
  std::map<std::string, std::string> strings;
  for (const LocalizedText& text : texts) {
    strings[std::string(text.key)] =
        std::string(hindi && !text.hi.empty() ? text.hi : text.en);
  }
  strings["language"] = hindi ? "hi" : "en";
  // Hindi and English are both left to right; only follow the browser's
  // direction when the pages follow its language.
  const bool follows_browser =
      g_page_language.load(std::memory_order_relaxed) == PageLanguage::kBrowser;
  strings["textdirection"] =
      follows_browser && base::i18n::IsRTL() ? "rtl" : "ltr";
  return strings;
}

std::string ExpandHtml(std::string_view html,
                       const std::map<std::string, std::string>& strings) {
  std::string out(html);
  for (const auto& [key, value] : strings) {
    base::ReplaceSubstringsAfterOffset(&out, 0, "$i18n{" + key + "}",
                                       base::EscapeForHTML(value));
  }
  return out;
}

std::u16string AboutVersionString() {
  const auto strings = LocalizedStrings(kBrowserStrings);
  const auto it = strings.find("aboutVersion");
  std::string text = it == strings.end() ? std::string("Khoj $1 Alpha") : it->second;
  base::ReplaceSubstringsAfterOffset(&text, 0, "$1", kKhojVersion);
  base::ReplaceSubstringsAfterOffset(&text, 0, "$2", kChromiumVersion);
  return base::UTF8ToUTF16(text);
}

}  // namespace khoj
