#!/usr/bin/env python3
# Copyright (c) 2026 The Khoj Authors. All rights reserved.
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests for the tracker list (browser/khoj/trackers/, docs/adr/0030).

Checks that trackers.txt is well formed and never blocks a learning site, a
mixed site such as YouTube, or a host in keep.txt that learning sites,
video playback or Khoj itself need.

Run: python3 -m unittest scripts/test_tracker_list.py
"""

import json
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import update_tracker_list as trackers  # noqa: E402


def is_tracker(host, entries):
    """The C++ matching rule (khoj::IsTrackerHost): host or a parent."""
    labels = host.split('.')
    return any('.'.join(labels[i:]) in entries for i in range(len(labels)))


class TrackerListTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.entries = trackers.read_list()
        cls.present = set(cls.entries)
        cls.taxonomy = json.loads(trackers.TAXONOMY.read_text('utf-8'))

    def test_list_is_valid(self):
        self.assertEqual(trackers.check(self.entries), [])
        self.assertGreater(len(self.entries), 1000)

    def test_learning_sites_are_never_blocked(self):
        for domain in (self.taxonomy['learning_domains'] +
                       self.taxonomy['mixed_domains']):
            for host in (domain, 'www.' + domain, 'static.' + domain):
                self.assertFalse(is_tracker(host, self.present), host)

    def test_needed_hosts_are_never_blocked(self):
        needed = [
            # NCERT, DIKSHA, Khan Academy, Wikipedia
            'ncert.nic.in', 'diksha.gov.in', 'obj.diksha.gov.in',
            'cdn.kastatic.org', 'www.khanacademy.org',
            'upload.wikimedia.org', 'en.wikipedia.org', 'hi.wikipedia.org',
            # YouTube video playback
            'www.youtube.com', 'm.youtube.com', 'i.ytimg.com',
            'rr1---sn-ci5gup-qxa6.googlevideo.com', 'yt3.ggpht.com',
            'www.youtube-nocookie.com', 'youtubei.googleapis.com',
            # Fonts, scripts, sign-in and Khoj's own hosts
            'fonts.googleapis.com', 'fonts.gstatic.com', 'www.gstatic.com',
            'www.google.com', 'accounts.google.com', 'cdn.jsdelivr.net',
            'cdnjs.cloudflare.com', 'github.com',
            'objects.githubusercontent.com', 'family.cloudflare-dns.com',
        ]
        for host in needed:
            self.assertFalse(is_tracker(host, self.present), host)
        hosts, domains = trackers.keep_rules()
        for host in hosts:
            self.assertFalse(is_tracker(host, self.present), host)
        for domain in domains:
            self.assertFalse(any(e == domain or e.endswith('.' + domain)
                                 for e in self.entries), domain)

    def test_common_trackers_are_blocked(self):
        for host in ['www.google-analytics.com', 'www.googletagmanager.com',
                     'securepubads.g.doubleclick.net',
                     'pagead2.googlesyndication.com', 'connect.facebook.net',
                     'sb.scorecardresearch.com', 'static.hotjar.com']:
            self.assertTrue(is_tracker(host, self.present), host)

    def test_keep_rules_drop_entries(self):
        source = ('# License:\n# CC Attribution 3.0\n'
                  '127.0.0.1 localhost\n127.0.0.1 ads.example.com\n'
                  '0.0.0.0 tracker.example.net\n127.0.0.1 example.net\n'
                  '127.0.0.1 r1.googlevideo.com\n127.0.0.1 1.2.3.4\n'
                  '127.0.0.1 khanacademy.org\n')
        built = trackers.build(source)
        self.assertIn('ads.example.com', built)
        self.assertIn('example.net', built)
        self.assertNotIn('tracker.example.net', built)  # covered by parent
        self.assertNotIn('r1.googlevideo.com', built)
        self.assertNotIn('khanacademy.org', built)
        self.assertNotIn('localhost', built)
        self.assertNotIn('1.2.3.4', built)

    def test_licence_change_stops_the_refresh(self):
        with self.assertRaises(SystemExit):
            trackers.build('# License: something else\n127.0.0.1 a.example\n')


if __name__ == '__main__':
    unittest.main()
