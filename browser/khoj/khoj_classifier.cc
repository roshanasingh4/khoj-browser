// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/khoj/khoj_classifier.h"

#include <algorithm>
#include <map>
#include <optional>
#include <utility>

#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/strings/escape.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/values.h"
#include "chrome/browser/khoj/khoj_strings.h"
#include "chrome/browser/khoj/khoj_webui_resources.h"
#include "url/gurl.h"

namespace khoj {

namespace {

// Minimum topic score: one single-word keyword is enough on a learning site;
// mixed sites (such as YouTube) need more evidence.
constexpr int kLearningThreshold = 1;
constexpr int kMixedThreshold = 2;

struct Keyword {
  std::u16string padded;  // " keyword ", normalized.
  int words = 1;
};

struct Topic {
  std::string id;
  std::string subject;
  std::string en;
  std::string hi;
  std::vector<Keyword> keywords;
};

struct Label {
  std::string en;
  std::string hi;
};

struct Taxonomy {
  std::vector<std::string> subject_ids;
  std::map<std::string, Label, std::less<>> subjects;
  std::vector<std::string> learning_domains;
  std::vector<std::string> mixed_domains;
  std::vector<Topic> topics;
  std::map<std::string, size_t, std::less<>> topic_index;
};

// True for UTF-16 code units that count as part of a word: ASCII letters and
// digits, and everything from U+0080 except Latin-1 punctuation
// (U+00A0..U+00BF), General Punctuation (U+2000..U+206F) and the Devanagari
// dandas (U+0964, U+0965). Surrogates count as letters, so this matches the
// code point rule of scripts/classifier_ref.py.
bool IsWordUnit(char16_t c) {
  if (c < 0x80) {
    return base::IsAsciiAlpha(c) || base::IsAsciiDigit(c);
  }
  if (c >= 0xA0 && c <= 0xBF) {
    return false;
  }
  if (c >= 0x2000 && c <= 0x206F) {
    return false;
  }
  return c != 0x0964 && c != 0x0965;
}

// Lowercases ASCII, turns every non-word character into a space, collapses
// spaces and pads the result with one space on each side.
std::u16string Normalize(std::u16string_view text) {
  std::u16string out = u" ";
  for (char16_t c : text) {
    if (IsWordUnit(c)) {
      out.push_back(base::ToLowerASCII(c));
    } else if (out.back() != u' ') {
      out.push_back(u' ');
    }
  }
  if (out.back() != u' ') {
    out.push_back(u' ');
  }
  return out;
}

int CountWords(const std::u16string& padded) {
  // Words are separated by single spaces; padded has one more space than
  // words.
  return std::max(1, static_cast<int>(std::ranges::count(padded, u' ')) - 1);
}

std::vector<std::string> ReadStrings(const base::DictValue& dict,
                                     std::string_view key) {
  std::vector<std::string> out;
  if (const base::ListValue* list = dict.FindList(key)) {
    for (const base::Value& value : *list) {
      if (value.is_string()) {
        out.push_back(value.GetString());
      }
    }
  }
  return out;
}

Taxonomy LoadTaxonomy() {
  Taxonomy taxonomy;
  std::optional<base::DictValue> root =
      base::JSONReader::ReadDict(kNcertTaxonomyJson, base::JSON_PARSE_RFC);
  if (!root) {
    LOG(ERROR) << "Khoj: the built-in NCERT taxonomy does not parse";
    return taxonomy;
  }
  if (const base::ListValue* subjects = root->FindList("subjects")) {
    for (const base::Value& value : *subjects) {
      const base::DictValue* subject = value.GetIfDict();
      const std::string* id = subject ? subject->FindString("id") : nullptr;
      if (!id) {
        continue;
      }
      const std::string* en = subject->FindString("en");
      const std::string* hi = subject->FindString("hi");
      taxonomy.subject_ids.push_back(*id);
      taxonomy.subjects[*id] = {en ? *en : *id, hi ? *hi : std::string()};
    }
  }
  taxonomy.learning_domains = ReadStrings(*root, "learning_domains");
  taxonomy.mixed_domains = ReadStrings(*root, "mixed_domains");
  if (const base::ListValue* topics = root->FindList("topics")) {
    for (const base::Value& value : *topics) {
      const base::DictValue* dict = value.GetIfDict();
      if (!dict) {
        continue;
      }
      const std::string* id = dict->FindString("id");
      const std::string* subject = dict->FindString("subject");
      if (!id || !subject || !taxonomy.subjects.contains(*subject)) {
        continue;
      }
      Topic topic;
      topic.id = *id;
      topic.subject = *subject;
      if (const std::string* en = dict->FindString("en")) {
        topic.en = *en;
      }
      if (const std::string* hi = dict->FindString("hi")) {
        topic.hi = *hi;
      }
      for (const std::string& keyword : ReadStrings(*dict, "keywords")) {
        std::u16string padded = Normalize(base::UTF8ToUTF16(keyword));
        if (padded.size() > 2) {
          const int words = CountWords(padded);
          topic.keywords.push_back({std::move(padded), words});
        }
      }
      taxonomy.topic_index[topic.id] = taxonomy.topics.size();
      taxonomy.topics.push_back(std::move(topic));
    }
  }
  return taxonomy;
}

const Taxonomy& GetTaxonomy() {
  static const base::NoDestructor<Taxonomy> taxonomy(LoadTaxonomy());
  return *taxonomy;
}

// The entry of `domains` that `host` equals or is a subdomain of.
std::optional<std::string> MatchDomain(std::string_view host,
                                       const std::vector<std::string>& domains) {
  for (const std::string& domain : domains) {
    if (host == domain ||
        (host.size() > domain.size() && host.ends_with(domain) &&
         host[host.size() - domain.size() - 1] == '.')) {
      return domain;
    }
  }
  return std::nullopt;
}

}  // namespace

std::optional<Classification> Classify(const GURL& url,
                                       std::u16string_view title) {
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return std::nullopt;
  }
  const Taxonomy& taxonomy = GetTaxonomy();
  std::string_view host = url.host();
  if (host.starts_with("www.")) {
    host.remove_prefix(4);
  }
  bool mixed = false;
  std::optional<std::string> domain =
      MatchDomain(host, taxonomy.learning_domains);
  if (!domain) {
    domain = MatchDomain(host, taxonomy.mixed_domains);
    mixed = true;
  }
  if (!domain) {
    return std::nullopt;
  }

  const std::string path = base::UnescapeURLComponent(
      url.path(), base::UnescapeRule::SPACES |
                      base::UnescapeRule::PATH_SEPARATORS |
                      base::UnescapeRule::
                          URL_SPECIAL_CHARS_EXCEPT_PATH_SEPARATORS);
  std::u16string text(title);
  text += u' ';
  text += base::UTF8ToUTF16(path);
  const std::u16string normalized = Normalize(text);

  const Topic* best = nullptr;
  int best_score = 0;
  for (const Topic& topic : taxonomy.topics) {
    int score = 0;
    for (const Keyword& keyword : topic.keywords) {
      if (normalized.find(keyword.padded) != std::u16string::npos) {
        score += keyword.words;
      }
    }
    // Strictly greater: ties go to the earlier topic.
    if (score > best_score) {
      best = &topic;
      best_score = score;
    }
  }

  const int threshold = mixed ? kMixedThreshold : kLearningThreshold;
  if (best && best_score >= threshold) {
    return Classification{*domain, best->subject, best->id};
  }
  if (mixed) {
    return std::nullopt;
  }
  return Classification{*domain, "general", std::string()};
}

bool IsLearningOrMixedSite(const GURL& url) {
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  const Taxonomy& taxonomy = GetTaxonomy();
  std::string_view host = url.host();
  if (host.starts_with("www.")) {
    host.remove_prefix(4);
  }
  return MatchDomain(host, taxonomy.learning_domains).has_value() ||
         MatchDomain(host, taxonomy.mixed_domains).has_value();
}

const std::vector<std::string>& SubjectIds() {
  return GetTaxonomy().subject_ids;
}

bool IsSubjectId(std::string_view id) {
  return GetTaxonomy().subjects.contains(id);
}

std::string SubjectLabel(std::string_view id) {
  const Taxonomy& taxonomy = GetTaxonomy();
  auto it = taxonomy.subjects.find(id);
  if (it == taxonomy.subjects.end()) {
    return std::string();
  }
  return UseHindi() && !it->second.hi.empty() ? it->second.hi : it->second.en;
}

std::string TopicLabel(std::string_view id) {
  const Taxonomy& taxonomy = GetTaxonomy();
  auto it = taxonomy.topic_index.find(id);
  if (it == taxonomy.topic_index.end()) {
    return std::string();
  }
  const Topic& topic = taxonomy.topics[it->second];
  return UseHindi() && !topic.hi.empty() ? topic.hi : topic.en;
}

}  // namespace khoj
