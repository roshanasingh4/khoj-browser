// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_strings.h"

#include "base/i18n/rtl.h"
#include "base/strings/escape.h"
#include "base/strings/string_util.h"

namespace khoj {

bool UseHindi() {
  return base::StartsWith(base::i18n::GetConfiguredLocale(), "hi",
                          base::CompareCase::INSENSITIVE_ASCII);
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
  strings["textdirection"] = base::i18n::IsRTL() ? "rtl" : "ltr";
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

}  // namespace khoj
