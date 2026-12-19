#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests for the string rewriting in apply_branding.py (no Chromium needed)."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apply_branding as ab  # noqa: E402


class ChromiumWordTest(unittest.TestCase):
    def test_desktop_strings_keep_project_credit(self):
        text = ('<message name="A">Chromium is great</message>'
                '<message name="B"><ph name="BEGIN_LINK_CHROMIUM">&lt;a&gt;</ph>Chromium'
                '<ph name="END_LINK_CHROMIUM">&lt;/a&gt;</ph> project</message>')
        out = ab.rebrand_source(text)
        self.assertIn('>Khoj is great<', out)
        self.assertIn('</ph>Chromium<ph name="END_LINK_CHROMIUM">', out)

    def test_examples_are_left_alone(self):
        out = ab.rebrand_source('<message name="A">Open <ph name="X">%1$s<ex>Chromium</ex></ph> Chromium</message>')
        self.assertEqual(out, '<message name="A">Open <ph name="X">%1$s<ex>Chromium</ex></ph> Khoj</message>')


class AndroidChromeWordTest(unittest.TestCase):
    CASES = {
        'Make Chrome your default browser': 'Make Khoj your default browser',
        'Use Lite mode on Google Chrome': 'Use Lite mode on Khoj',
        'Help improve Chrome\u2019s features': 'Help improve Khoj\u2019s features',
        'Visit Chrome Web Store': 'Visit Chrome Web Store',
        'Works on ChromeOS, Chrome OS and Chromebooks': 'Works on ChromeOS, Chrome OS and Chromebooks',
        'Chrome Enterprise and Chrome Remote Desktop': 'Chrome Enterprise and Chrome Remote Desktop',
        'Chromium stays': 'Chromium stays',
    }

    def test_only_the_browser_name_changes(self):
        for before, after in self.CASES.items():
            with self.subTest(before):
                self.assertEqual(ab.CHROME_WORD.sub(ab.PRODUCT, before), after)

    def test_hindi_transliteration(self):
        xtb = '<translation id="1">क्रोम में खोलें, Chrome में</translation>'
        out = ab.rebrand_translation(xtb, 'hi', ab.CHROME_WORD, ab.ANDROID_TRANSLITERATIONS)
        self.assertEqual(out, '<translation id="1">Khoj में खोलें, Khoj में</translation>')

    def test_desktop_hindi_unchanged_by_android_rules(self):
        xtb = '<translation id="1">क्रोमियम</translation>'
        self.assertEqual(ab.rebrand_translation(xtb, 'hi'), '<translation id="1">Khoj</translation>')


if __name__ == '__main__':
    unittest.main()
