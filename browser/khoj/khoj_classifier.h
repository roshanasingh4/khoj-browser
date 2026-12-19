// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KHOJ_KHOJ_CLASSIFIER_H_
#define CHROME_BROWSER_KHOJ_KHOJ_CLASSIFIER_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

class GURL;

// On-device classification of a page into an NCERT subject and topic, from
// the page's address and title only. The data is
// browser/khoj/ncert_taxonomy.json (compiled in by scripts/gen_webui.py). The
// algorithm is specified by scripts/classifier_ref.py, and the test cases in
// browser/khoj/classifier_test_cases.json apply to both.
namespace khoj {

struct Classification {
  // The learning or mixed domain from the taxonomy that the host matched,
  // such as "wikipedia.org" for en.wikipedia.org. Used to group time by site.
  std::string domain;
  // A subject id (docs/dashboard-protocol.md); "general" when the site is a
  // learning site but no topic matched.
  std::string subject;
  // A topic id such as "maths.fractions", or empty.
  std::string topic;
};

// Returns nullopt for pages that are not learning.
std::optional<Classification> Classify(const GURL& url,
                                       std::u16string_view title);

// True if the page's host is one of the taxonomy's learning or mixed sites
// (such as ncert.nic.in or youtube.com), whatever the page is about. Used by
// the time limit (khoj_time_limit.h) to let these sites open once the time
// for other sites is used up.
bool IsLearningOrMixedSite(const GURL& url);

// Subject ids in display order, "general" last.
const std::vector<std::string>& SubjectIds();
bool IsSubjectId(std::string_view id);

// Labels in the browser's UI language (Hindi or English). Empty if unknown.
std::string SubjectLabel(std::string_view id);
std::string TopicLabel(std::string_view id);

}  // namespace khoj

#endif  // CHROME_BROWSER_KHOJ_KHOJ_CLASSIFIER_H_
