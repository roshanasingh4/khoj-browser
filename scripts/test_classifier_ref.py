#!/usr/bin/env python3
"""Tests for the reference learning classifier (scripts/classifier_ref.py).

Run: python3 -m unittest scripts/test_classifier_ref.py
"""

import copy
import json
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import classifier_ref as ref  # noqa: E402


def load_cases():
    with open(ref.CASES_PATH, "rb") as f:
        raw = f.read()
    return json.loads(raw.decode("utf-8")), raw


def small_topic(taxonomy):
    """First topic with room for one more keyword."""
    return next(t for t in taxonomy["topics"] if len(t["keywords"]) < ref.MAX_KEYWORDS)


class TaxonomyTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.taxonomy, cls.raw = ref.load_taxonomy()

    def test_taxonomy_is_valid(self):
        self.assertEqual(ref.validate(self.taxonomy, self.raw), [])

    def test_topic_count_in_range(self):
        self.assertGreaterEqual(len(self.taxonomy["topics"]), 180)
        self.assertLessEqual(len(self.taxonomy["topics"]), 260)

    def test_general_has_no_topics(self):
        self.assertFalse([t for t in self.taxonomy["topics"] if t["subject"] == "general"])

    def test_no_search_engines(self):
        for d in self.taxonomy["learning_domains"] + self.taxonomy["mixed_domains"]:
            for engine in ("google.com", "bing.com", "duckduckgo.com", "yahoo.com"):
                self.assertFalse(ref.domain_matches(d, engine), d)

    def test_validate_catches_duplicate_keyword(self):
        t = copy.deepcopy(self.taxonomy)
        other = next(x for x in t["topics"] if x is not small_topic(t))
        small_topic(t)["keywords"].append(other["keywords"][0])
        self.assertTrue(any("in both" in e for e in ref.validate(t)))

    def test_validate_catches_short_keyword(self):
        t = copy.deepcopy(self.taxonomy)
        small_topic(t)["keywords"].append("abc")
        self.assertTrue(any("shorter" in e for e in ref.validate(t)))

    def test_validate_catches_unnormalized_keyword(self):
        t = copy.deepcopy(self.taxonomy)
        small_topic(t)["keywords"].append("Ohm's law")
        self.assertTrue(any("not normalized" in e for e in ref.validate(t)))

    def test_validate_catches_subject_order(self):
        t = copy.deepcopy(self.taxonomy)
        t["subjects"][0], t["subjects"][1] = t["subjects"][1], t["subjects"][0]
        self.assertTrue(any("subjects" in e for e in ref.validate(t)))

    def test_validate_catches_bad_classes(self):
        t = copy.deepcopy(self.taxonomy)
        t["topics"][0]["classes"] = [7, 6]
        t["topics"][1]["classes"] = [5]
        self.assertEqual(sum("classes" in e for e in ref.validate(t)), 2)

    def test_validate_catches_em_dash_and_formatting(self):
        t = copy.deepcopy(self.taxonomy)
        t["topics"][0]["en"] = "Fractions \u2014 basics"
        raw = (json.dumps(t, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
        self.assertTrue(any("em dash" in e for e in ref.validate(t, raw)))
        compact = json.dumps(self.taxonomy, ensure_ascii=False).encode("utf-8")
        self.assertTrue(any("pretty" in e for e in ref.validate(self.taxonomy, compact)))

    def test_validate_catches_too_few_topics(self):
        t = copy.deepcopy(self.taxonomy)
        sanskrit = [x for x in t["topics"] if x["subject"] == "sanskrit"]
        t["topics"] = [x for x in t["topics"] if x["subject"] != "sanskrit"] + sanskrit[:2]
        self.assertTrue(any("sanskrit" in e for e in ref.validate(t)))


class CasesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.taxonomy, _ = ref.load_taxonomy()
        cls.classifier = ref.Classifier(cls.taxonomy)
        cls.cases, cls.raw = load_cases()

    def test_cases_are_valid(self):
        self.assertEqual(ref.validate_cases(self.cases, self.taxonomy, self.raw), [])

    def test_case_coverage(self):
        self.assertGreaterEqual(len(self.cases), 120)
        subjects = {c["expect"]["subject"] for c in self.cases if c["expect"]}
        expected = {s[0] for s in ref.EXPECTED_SUBJECTS}
        self.assertEqual(subjects, expected)
        self.assertTrue(any(c["expect"] is None for c in self.cases))

    def test_all_cases(self):
        for c in self.cases:
            with self.subTest(url=c["url"], title=c["title"]):
                self.assertEqual(self.classifier.classify(c["url"], c["title"]), c["expect"])


class NormalizationTest(unittest.TestCase):
    def test_ascii_lowercase_and_punctuation(self):
        self.assertEqual(ref.normalize("Ohm's LAW!!"), " ohm s law ")

    def test_collapse_and_pad(self):
        self.assertEqual(ref.normalize("  a\t\n b  "), " a b ")

    def test_empty(self):
        self.assertEqual(ref.normalize(""), " ")
        self.assertEqual(ref.normalize("!!! ..."), " ")

    def test_digits_kept(self):
        self.assertEqual(ref.normalize("Revolt of 1857"), " revolt of 1857 ")

    def test_nbsp_and_latin1_punctuation_are_spaces(self):
        self.assertEqual(ref.normalize("a\u00a0b\u00abc\u00bbd\u00b7e"), " a b c d e ")

    def test_general_punctuation_is_space(self):
        # en dash, right single quote, zero width joiner, ellipsis
        self.assertEqual(ref.normalize("a\u2013b\u2019c\u200dd\u2026e"), " a b c d e ")

    def test_danda_is_space(self):
        self.assertEqual(ref.normalize("प्रकाश।संश्लेषण॥"), " प्रकाश संश्लेषण ")

    def test_devanagari_marks_kept(self):
        # Virama, matras, nukta, anusvara and visarga stay inside the word.
        for word in ("प्रकाश", "फ़्रांसीसी", "समासः", "लट्", "संधि"):
            self.assertEqual(ref.normalize(word), " " + word + " ")

    def test_non_ascii_letters_not_lowercased(self):
        # Only ASCII A-Z are lowercased; É (U+00C9) is kept as is.
        self.assertEqual(ref.normalize("ÉCOLE"), " École ")

    def test_other_non_ascii_counts_as_letter(self):
        self.assertEqual(ref.normalize("a\u00d7b"), " a\u00d7b ")

    def test_keyword_normalization(self):
        self.assertEqual(ref.normalize_keyword("  Newton's   Laws "), "newton s laws")


class UrlTest(unittest.TestCase):
    def test_percent_decode_utf8(self):
        self.assertEqual(ref.percent_decode("/wiki/%E0%A4%AD%E0%A4%BF%E0%A4%A8%E0%A5%8D%E0%A4%A8"), "/wiki/भिन्न")

    def test_percent_decode_malformed_kept(self):
        self.assertEqual(ref.percent_decode("/a%zzb%4"), "/a%zzb%4")
        self.assertEqual(ref.percent_decode("%"), "%")

    def test_percent_decode_invalid_utf8_replaced(self):
        self.assertEqual(ref.percent_decode("/x%FFy"), "/x\ufffdy")

    def test_path_text_separators(self):
        self.assertEqual(ref.path_text("/a-b_c.d+e=f%2Fg"), " a b c d e f g")

    def test_host_www_stripped_once(self):
        self.assertEqual(ref.host_of("https://www.www.example.org/x")[0], "www.example.org")
        self.assertEqual(ref.host_of("https://WWW.Wikipedia.org:443/x")[0], "wikipedia.org")

    def test_host_userinfo_ignored(self):
        self.assertEqual(ref.host_of("https://youtube.com@evil.example/x")[0], "evil.example")

    def test_unsupported_schemes(self):
        for url in ("ftp://ncert.nic.in/", "chrome://newtab/", "file:///x", "about:blank",
                    "javascript:alert(1)", "not a url"):
            self.assertIsNone(ref.host_of(url)[0], url)

    def test_domain_matches(self):
        self.assertTrue(ref.domain_matches("wikipedia.org", "wikipedia.org"))
        self.assertTrue(ref.domain_matches("hi.m.wikipedia.org", "wikipedia.org"))
        self.assertFalse(ref.domain_matches("fakewikipedia.org", "wikipedia.org"))
        self.assertFalse(ref.domain_matches("wikipedia.org.evil.example", "wikipedia.org"))

    def test_query_and_fragment_ignored(self):
        c = ref.Classifier(ref.load_taxonomy()[0])
        self.assertEqual(c.classify("https://en.wikipedia.org/w/index.php?title=Photosynthesis#Light", ""),
                         {"subject": "general", "topic": None})


class ScoringTest(unittest.TestCase):
    TAX = {
        "version": 1,
        "subjects": [],
        "learning_domains": ["learn.example"],
        "mixed_domains": ["video.example"],
        "topics": [
            {"id": "maths.a", "subject": "maths", "classes": [6], "en": "A", "hi": "अ",
             "keywords": ["alpha", "beta gamma"]},
            {"id": "science.b", "subject": "science", "classes": [6], "en": "B", "hi": "ब",
             "keywords": ["delta", "epsilon"]},
        ],
    }

    def setUp(self):
        self.c = ref.Classifier(self.TAX)

    def test_phrase_scores_word_count(self):
        self.assertEqual(self.c.best_topic("x beta gamma y"), (("maths.a", "maths"), 2))

    def test_keyword_counted_once(self):
        self.assertEqual(self.c.best_topic("alpha alpha alpha delta epsilon")[1], 2)
        self.assertEqual(self.c.best_topic("alpha alpha alpha delta epsilon")[0][0], "science.b")

    def test_whole_word_only(self):
        self.assertEqual(self.c.best_topic("alphabet betagamma"), (None, 0))

    def test_tie_goes_to_earlier_topic(self):
        self.assertEqual(self.c.best_topic("delta alpha")[0][0], "maths.a")

    def test_learning_threshold_one(self):
        self.assertEqual(self.c.classify("https://learn.example/", "alpha"),
                         {"subject": "maths", "topic": "maths.a"})
        self.assertEqual(self.c.classify("https://learn.example/", "nothing"),
                         {"subject": "general", "topic": None})

    def test_mixed_threshold_two(self):
        self.assertIsNone(self.c.classify("https://video.example/watch", "alpha"))
        self.assertEqual(self.c.classify("https://video.example/watch", "Beta-Gamma"),
                         {"subject": "maths", "topic": "maths.a"})
        self.assertEqual(self.c.classify("https://m.video.example/watch", "delta, epsilon"),
                         {"subject": "science", "topic": "science.b"})

    def test_path_contributes(self):
        self.assertEqual(self.c.classify("https://video.example/beta_gamma", ""),
                         {"subject": "maths", "topic": "maths.a"})

    def test_unknown_domain(self):
        self.assertIsNone(self.c.classify("https://shop.example/", "beta gamma"))


if __name__ == "__main__":
    unittest.main()
