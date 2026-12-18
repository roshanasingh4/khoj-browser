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

// True when the browser UI language is Hindi.
bool UseHindi();

// The strings of a Khoj page in the UI language (Hindi or English), plus
// "language" and "textdirection".
std::map<std::string, std::string> LocalizedStrings(
    base::span<const LocalizedText> texts);

// Replaces $i18n{key} placeholders in `html` with HTML-escaped strings.
std::string ExpandHtml(std::string_view html,
                       const std::map<std::string, std::string>& strings);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_STRINGS_H_
