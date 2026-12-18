#!/usr/bin/env python3
"""Reference implementation of the Khoj on-device learning classifier.

This file defines the behaviour that browser/khoj/khoj_classifier.cc mirrors.
It is pure standard library and runs offline.

Algorithm (keep in sync with the C++):

1. Parse the URL. Only http and https URLs can be classified; anything else
   is "not learning" (None). host = URL host, lowercased, port and userinfo
   removed, one leading "www." stripped.
2. A host matches a domain entry when host == entry or host ends with
   "." + entry. Learning domains are checked first, then mixed domains. If
   the host matches neither list the result is None.
3. text = title + " " + decoded_path. decoded_path is the URL path only (no
   query, no fragment), percent-decoded byte-wise (a "%" not followed by two
   hex digits is kept literally), the bytes decoded as UTF-8 with each
   invalid sequence replaced by U+FFFD, then "/ - _ . + =" replaced by spaces.
4. normalize(text): lowercase ASCII A-Z only; every code point that is not a
   word character becomes a space; runs of spaces collapse to one; the result
   is padded with one leading and one trailing space (an input with no word
   characters normalizes to a single space). A word character is ASCII a-z
   or 0-9, or any code point >= 0x80 except U+00A0..U+00BF, the General
   Punctuation block U+2000..U+206F, and the dandas U+0964/U+0965.
5. A keyword (normalized the same way, without padding) matches when
   " " + keyword + " " occurs in the padded text. Each keyword counts once.
   Topic score = sum over matched keywords of the keyword's word count.
6. Best topic = highest score; ties go to the earlier topic in the array.
   Learning domain: best topic with score >= 1 gives {subject, topic},
   otherwise {subject: "general", topic: None}. Mixed domain: best topic with
   score >= 2 gives {subject, topic}, otherwise None.

CLI: python3 scripts/classifier_ref.py --check
     validates browser/khoj/ncert_taxonomy.json and runs every case in
     browser/khoj/classifier_test_cases.json. Exit status 1 on any failure.
     python3 scripts/classifier_ref.py URL [TITLE] classifies one page.
"""

import json
import os
import re
import sys
from urllib.parse import urlsplit

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TAXONOMY_PATH = os.path.join(ROOT, "browser", "khoj", "ncert_taxonomy.json")
CASES_PATH = os.path.join(ROOT, "browser", "khoj", "classifier_test_cases.json")

MIXED_DOMAIN_MIN_SCORE = 2
LEARNING_DOMAIN_MIN_SCORE = 1

EXPECTED_SUBJECTS = [
    ("maths", "Mathematics", "गणित"),
    ("science", "Science", "विज्ञान"),
    ("physics", "Physics", "भौतिकी"),
    ("chemistry", "Chemistry", "रसायन विज्ञान"),
    ("biology", "Biology", "जीव विज्ञान"),
    ("history", "History", "इतिहास"),
    ("geography", "Geography", "भूगोल"),
    ("political_science", "Political Science", "राजनीति विज्ञान"),
    ("economics", "Economics", "अर्थशास्त्र"),
    ("english", "English", "अंग्रेज़ी"),
    ("hindi", "Hindi", "हिन्दी"),
    ("sanskrit", "Sanskrit", "संस्कृत"),
    ("computer_science", "Computer Science", "कंप्यूटर विज्ञान"),
    ("accountancy", "Accountancy", "लेखाशास्त्र"),
    ("business_studies", "Business Studies", "व्यवसाय अध्ययन"),
    ("general", "General learning", "सामान्य अध्ययन"),
]

EM_DASH = "\u2014"
MIN_TOPICS_PER_SUBJECT = 5
MIN_KEYWORDS, MAX_KEYWORDS = 3, 12
MIN_ASCII_KEYWORD_LEN = 4
MIN_NON_ASCII_KEYWORD_LEN = 2

# --------------------------------------------------------------------------
# Normalization


def is_word_char(cp):
    """cp is a code point of already ASCII-lowercased text."""
    if 0x61 <= cp <= 0x7A or 0x30 <= cp <= 0x39:
        return True
    if cp < 0x80:
        return False
    if 0x00A0 <= cp <= 0x00BF:
        return False
    if 0x2000 <= cp <= 0x206F:
        return False
    if cp in (0x0964, 0x0965):
        return False
    return True


def _words(text):
    out = []
    for ch in text:
        cp = ord(ch)
        if 0x41 <= cp <= 0x5A:
            cp += 0x20
        out.append(chr(cp) if is_word_char(cp) else " ")
    return "".join(out).split(" ")


def normalize_keyword(keyword):
    """Normalized keyword without padding, single spaces between words."""
    return " ".join(w for w in _words(keyword) if w)


def normalize(text):
    """Normalized, padded text: " w1 w2 ... wn " (or " " when empty)."""
    core = normalize_keyword(text)
    return " " + core + " " if core else " "


# --------------------------------------------------------------------------
# URL handling

_HEX = "0123456789abcdefABCDEF"


def percent_decode(path):
    """Byte-wise percent decoding, then UTF-8 decoding with U+FFFD."""
    raw = path.encode("utf-8")
    out = bytearray()
    i = 0
    while i < len(raw):
        b = raw[i]
        if (b == 0x25 and i + 2 < len(raw)
                and chr(raw[i + 1]) in _HEX and chr(raw[i + 2]) in _HEX):
            out.append(int(raw[i + 1:i + 3].decode("ascii"), 16))
            i += 3
        else:
            out.append(b)
            i += 1
    return out.decode("utf-8", errors="replace")


def path_text(path):
    decoded = percent_decode(path)
    for ch in "/-_.+=":
        decoded = decoded.replace(ch, " ")
    return decoded


def host_of(url):
    """Returns (host, path) or (None, None) for unsupported URLs."""
    try:
        parts = urlsplit(url)
        host = parts.hostname
    except ValueError:
        return None, None
    if parts.scheme.lower() not in ("http", "https") or not host:
        return None, None
    host = host.lower()
    if host.startswith("www."):
        host = host[4:]
    return host, parts.path


def domain_matches(host, entry):
    return host == entry or host.endswith("." + entry)


# --------------------------------------------------------------------------
# Classifier


class Classifier:
    def __init__(self, taxonomy):
        self.learning = list(taxonomy["learning_domains"])
        self.mixed = list(taxonomy["mixed_domains"])
        self.topics = []
        for t in taxonomy["topics"]:
            kws = []
            seen = set()
            for kw in t["keywords"]:
                n = normalize_keyword(kw)
                if not n or n in seen:
                    continue
                seen.add(n)
                kws.append((" " + n + " ", len(n.split(" "))))
            self.topics.append((t["id"], t["subject"], kws))

    def domain_kind(self, host):
        if any(domain_matches(host, d) for d in self.learning):
            return "learning"
        if any(domain_matches(host, d) for d in self.mixed):
            return "mixed"
        return None

    def best_topic(self, text):
        padded = normalize(text)
        best = None
        best_score = 0
        for tid, subject, kws in self.topics:
            score = sum(words for kw, words in kws if kw in padded)
            if score > best_score:
                best, best_score = (tid, subject), score
        return best, best_score

    def classify(self, url, title=""):
        host, path = host_of(url)
        if host is None:
            return None
        kind = self.domain_kind(host)
        if kind is None:
            return None
        text = (title or "") + " " + path_text(path)
        best, score = self.best_topic(text)
        if kind == "learning":
            if best and score >= LEARNING_DOMAIN_MIN_SCORE:
                return {"subject": best[1], "topic": best[0]}
            return {"subject": "general", "topic": None}
        if best and score >= MIXED_DOMAIN_MIN_SCORE:
            return {"subject": best[1], "topic": best[0]}
        return None


def load_taxonomy(path=TAXONOMY_PATH):
    with open(path, "rb") as f:
        raw = f.read()
    return json.loads(raw.decode("utf-8")), raw


# --------------------------------------------------------------------------
# Validation

_ID_RE = re.compile(r"^[a-z][a-z0-9_]*\.[a-z0-9]+(?:_[a-z0-9]+)*$")
_DOMAIN_RE = re.compile(r"^[a-z0-9]([a-z0-9-]*[a-z0-9])?(\.[a-z0-9]([a-z0-9-]*[a-z0-9])?)+$")


def _has_devanagari(s):
    return any(0x0900 <= ord(c) <= 0x097F for c in s)


def validate(taxonomy, raw=None):
    """Returns a list of error strings (empty when valid)."""
    errors = []
    if raw is not None:
        try:
            text = raw.decode("utf-8")
        except UnicodeDecodeError as e:
            return ["taxonomy is not UTF-8: %s" % e]
        if EM_DASH in text:
            errors.append("taxonomy contains an em dash")
        pretty = json.dumps(taxonomy, ensure_ascii=False, indent=2) + "\n"
        if text != pretty:
            errors.append("taxonomy is not pretty-printed (indent=2, "
                          "ensure_ascii=False, trailing newline)")
    if not isinstance(taxonomy, dict):
        return errors + ["taxonomy must be an object"]
    expected_keys = {"version", "subjects", "learning_domains",
                     "mixed_domains", "topics"}
    if set(taxonomy) != expected_keys:
        errors.append("top-level keys must be %s" % sorted(expected_keys))
        return errors
    if taxonomy["version"] != 1:
        errors.append("version must be 1")

    subjects = taxonomy["subjects"]
    got = [(s.get("id"), s.get("en"), s.get("hi")) for s in subjects]
    if got != EXPECTED_SUBJECTS:
        errors.append("subjects differ from the fixed list/order")
    for s in subjects:
        if set(s) != {"id", "en", "hi"}:
            errors.append("subject %r has wrong keys" % s.get("id"))
    subject_ids = [s[0] for s in EXPECTED_SUBJECTS]

    domains_seen = set()
    for key in ("learning_domains", "mixed_domains"):
        lst = taxonomy[key]
        if not isinstance(lst, list) or not lst:
            errors.append("%s must be a non-empty list" % key)
            continue
        for d in lst:
            if not isinstance(d, str) or not _DOMAIN_RE.match(d):
                errors.append("%s: bad domain %r" % (key, d))
            elif d.startswith("www."):
                errors.append("%s: %r must not start with www." % (key, d))
            if d in domains_seen:
                errors.append("domain %r listed twice" % d)
            domains_seen.add(d)
    for d in taxonomy["mixed_domains"]:
        for l in taxonomy["learning_domains"]:
            if domain_matches(d, l) or domain_matches(l, d):
                errors.append("mixed domain %r overlaps learning %r" % (d, l))

    topic_ids = set()
    kw_owner = {}
    per_subject = {s: 0 for s in subject_ids}
    topic_keys = {"id", "subject", "classes", "en", "hi", "keywords"}
    for t in taxonomy["topics"]:
        tid = t.get("id")
        if set(t) != topic_keys:
            errors.append("topic %r has wrong keys" % tid)
            continue
        if not isinstance(tid, str) or not _ID_RE.match(tid):
            errors.append("bad topic id %r" % tid)
            continue
        if tid in topic_ids:
            errors.append("duplicate topic id %r" % tid)
        topic_ids.add(tid)
        subj = t["subject"]
        if subj not in subject_ids or subj == "general":
            errors.append("%s: bad subject %r" % (tid, subj))
        elif not tid.startswith(subj + "."):
            errors.append("%s: id must start with %s." % (tid, subj))
        else:
            per_subject[subj] += 1
        cl = t["classes"]
        if (not isinstance(cl, list) or not cl or cl != sorted(set(cl))
                or any(not isinstance(c, int) or c < 6 or c > 12 for c in cl)):
            errors.append("%s: classes must be sorted unique ints in 6..12" % tid)
        for lang in ("en", "hi"):
            if not isinstance(t[lang], str) or not t[lang].strip():
                errors.append("%s: empty %s name" % (tid, lang))
        if isinstance(t["hi"], str) and not _has_devanagari(t["hi"]):
            errors.append("%s: hi name has no Devanagari" % tid)
        kws = t["keywords"]
        if not isinstance(kws, list) or not MIN_KEYWORDS <= len(kws) <= MAX_KEYWORDS:
            errors.append("%s: needs %d to %d keywords" % (tid, MIN_KEYWORDS, MAX_KEYWORDS))
            continue
        for kw in kws:
            if not isinstance(kw, str):
                errors.append("%s: keyword %r is not a string" % (tid, kw))
                continue
            if kw != normalize_keyword(kw):
                errors.append("%s: keyword %r is not normalized "
                              "(lowercase, letters/digits, single spaces)" % (tid, kw))
            is_ascii = all(ord(c) < 0x80 for c in kw)
            min_len = MIN_ASCII_KEYWORD_LEN if is_ascii else MIN_NON_ASCII_KEYWORD_LEN
            if len(kw) < min_len:
                errors.append("%s: keyword %r shorter than %d" % (tid, kw, min_len))
            n = normalize_keyword(kw)
            if n in kw_owner:
                errors.append("keyword %r in both %s and %s" % (kw, kw_owner[n], tid))
            else:
                kw_owner[n] = tid
    for subj, n in per_subject.items():
        if subj != "general" and n < MIN_TOPICS_PER_SUBJECT:
            errors.append("subject %s has %d topics (< %d)" % (subj, n, MIN_TOPICS_PER_SUBJECT))
    return errors


def validate_cases(cases, taxonomy, raw=None):
    errors = []
    if raw is not None and EM_DASH in raw.decode("utf-8"):
        errors.append("test cases contain an em dash")
    topics = {t["id"]: t["subject"] for t in taxonomy["topics"]}
    subjects = {s["id"] for s in taxonomy["subjects"]}
    for i, c in enumerate(cases):
        if set(c) != {"url", "title", "expect"}:
            errors.append("case %d has wrong keys" % i)
            continue
        e = c["expect"]
        if e is None:
            continue
        if set(e) != {"subject", "topic"} or e["subject"] not in subjects:
            errors.append("case %d: bad expect %r" % (i, e))
        elif e["topic"] is None:
            if e["subject"] != "general":
                errors.append("case %d: topic null needs subject general" % i)
        elif topics.get(e["topic"]) != e["subject"]:
            errors.append("case %d: topic %r not in subject %r" % (i, e["topic"], e["subject"]))
    return errors


def run_cases(classifier, cases):
    failures = []
    for c in cases:
        got = classifier.classify(c["url"], c["title"])
        if got != c["expect"]:
            failures.append((c, got))
    return failures


def check():
    taxonomy, raw = load_taxonomy()
    errors = validate(taxonomy, raw)
    with open(CASES_PATH, "rb") as f:
        cases_raw = f.read()
    cases = json.loads(cases_raw.decode("utf-8"))
    errors += validate_cases(cases, taxonomy, cases_raw)
    for e in errors:
        print("INVALID: " + e)
    failures = run_cases(Classifier(taxonomy), cases)
    for c, got in failures:
        print("FAIL: %s | %s\n  expected %s\n  got      %s" % (
            c["url"], c["title"], json.dumps(c["expect"], ensure_ascii=False),
            json.dumps(got, ensure_ascii=False)))
    print("%d topics, %d learning domains, %d mixed domains, %d cases, "
          "%d invalid, %d failed" % (
              len(taxonomy["topics"]), len(taxonomy["learning_domains"]),
              len(taxonomy["mixed_domains"]), len(cases), len(errors), len(failures)))
    return 1 if errors or failures else 0


def main(argv):
    if len(argv) >= 2 and argv[1] == "--check":
        return check()
    if len(argv) >= 2:
        taxonomy, _ = load_taxonomy()
        title = argv[2] if len(argv) > 2 else ""
        print(json.dumps(Classifier(taxonomy).classify(argv[1], title), ensure_ascii=False))
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
