// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package classroom

import (
	"errors"
	"strings"
	"testing"
	"time"

	"github.com/roshanasingh4/khoj-browser/server/internal/hostname"
	"github.com/roshanasingh4/khoj-browser/server/internal/store"
)

func TestParseSites(t *testing.T) {
	got, err := ParseSites("diksha.gov.in\r\n*.NCERT.nic.in, https://www.example.com/page?x=1\n\n  diksha.gov.in  example.org.")
	if err != nil {
		t.Fatal(err)
	}
	if strings.Join(got, " ") != "*.ncert.nic.in diksha.gov.in example.org www.example.com" {
		t.Errorf("got %q", got)
	}
	if got, err := ParseSites("  \n "); err != nil || len(got) != 0 {
		t.Errorf("empty: %q %v", got, err)
	}
	for _, bad := range []string{"localhost", "192.168.1.1", "*.com.", "**.example.com", "a..b.com", "exa_mple.com", "*example.com", "उदाहरण.भारत"} {
		if _, err := ParseSites(bad); !errors.Is(err, ErrSites) {
			t.Errorf("%q: %v", bad, err)
		}
	}
	many := make([]string, MaxSites+1)
	for i := range many {
		many[i] = "s" + strings.Repeat("a", i%5) + string(rune('a'+i%26)) + string(rune('a'+i/26)) + ".example.com"
	}
	if _, err := ParseSites(strings.Join(many, "\n")); !errors.Is(err, ErrTooMany) {
		t.Errorf("101 sites: %v", err)
	}
	if !ValidSites([]string{"example.com", "*.example.org"}) || ValidSites([]string{"Example.com"}) {
		t.Error("ValidSites")
	}
}

func TestHostnameMatches(t *testing.T) {
	for _, tc := range []struct {
		host, pattern string
		want          bool
	}{
		{"example.com", "example.com", true},
		{"www.example.com", "example.com", false},
		{"www.example.com", "*.example.com", true},
		{"example.com", "*.example.com", true},
		{"badexample.com", "*.example.com", false},
		{"a.b.example.com", "*.example.com", true},
	} {
		if got := hostname.Matches(tc.host, tc.pattern); got != tc.want {
			t.Errorf("Matches(%q, %q) = %v", tc.host, tc.pattern, got)
		}
	}
}

func TestCleanTitle(t *testing.T) {
	if s, err := CleanTitle("  प्रकाश संश्लेषण "); err != nil || s != "प्रकाश संश्लेषण" {
		t.Errorf("%q %v", s, err)
	}
	for _, bad := range []string{"", "   ", strings.Repeat("a", 81), "line\nbreak"} {
		if _, err := CleanTitle(bad); err == nil {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestParseClock(t *testing.T) {
	for in, want := range map[string]int{"00:00": 0, "09:05": 545, "23:59": 1439, "24:00": 1440} {
		if got, ok := ParseClock(in); !ok || got != want {
			t.Errorf("%s: %d %v", in, got, ok)
		}
	}
	for _, bad := range []string{"", "9:00", "24:01", "12:60", "1200", "ab:cd", "12:00:00"} {
		if _, ok := ParseClock(bad); ok {
			t.Errorf("%q accepted", bad)
		}
	}
	if FormatClock(545) != "09:05" || FormatClock(1440) != "24:00" {
		t.Error("FormatClock")
	}
}

func TestCheckPeriods(t *testing.T) {
	ps, err := CheckPeriods([]store.SchoolPeriod{{Day: 2, Start: 600, End: 700}, {Day: 1, Start: 480, End: 720}, {Day: 1, Start: 720, End: 840}})
	if err != nil || ps[0].Day != 1 || ps[0].Start != 480 || ps[2].Day != 2 {
		t.Fatalf("%v %v", ps, err)
	}
	if _, err := CheckPeriods([]store.SchoolPeriod{{Day: 1, Start: 480, End: 721}, {Day: 1, Start: 720, End: 840}}); !errors.Is(err, ErrOverlap) {
		t.Errorf("overlap: %v", err)
	}
	for _, bad := range []store.SchoolPeriod{{Day: 0, Start: 1, End: 2}, {Day: 8, Start: 1, End: 2}, {Day: 1, Start: 600, End: 600}, {Day: 1, Start: 1440, End: 1440}, {Day: 1, Start: 0, End: 1441}} {
		if _, err := CheckPeriods([]store.SchoolPeriod{bad}); !errors.Is(err, ErrPeriod) {
			t.Errorf("%+v: %v", bad, err)
		}
	}
}

func TestInSchoolTime(t *testing.T) {
	st := store.SchoolTime{Zone: "Asia/Kolkata", Periods: []store.SchoolPeriod{
		{Day: 1, Start: 8 * 60, End: 10 * 60},
		{Day: 1, Start: 10 * 60, End: 12*60 + 30}, // back to back: one school time
		{Day: 1, Start: 13 * 60, End: 14 * 60},
		{Day: 5, Start: 22 * 60, End: 24 * 60}, // Friday night into Saturday
		{Day: 6, Start: 0, End: 60},
	}}
	ist := time.FixedZone("IST", 330*60)
	// 2026-12-21 is a Monday.
	at := func(day, h, m int) time.Time { return time.Date(2026, 12, day, h, m, 0, 0, ist) }
	for _, tc := range []struct {
		now  time.Time
		in   bool
		ends time.Time
	}{
		{at(21, 7, 59), false, time.Time{}},
		{at(21, 8, 0), true, at(21, 12, 30)},
		{at(21, 11, 0), true, at(21, 12, 30)},
		{at(21, 12, 30), false, time.Time{}},
		{at(21, 13, 30), true, at(21, 14, 0)},
		{at(22, 9, 0), false, time.Time{}},
		{at(25, 23, 0), true, at(26, 1, 0)},
		{at(26, 0, 30), true, at(26, 1, 0)},
	} {
		ends, in := InSchoolTime(st, tc.now.UTC())
		if in != tc.in || (in && !ends.Equal(tc.ends)) {
			t.Errorf("%v: got %v %v, want %v %v", tc.now, in, ends, tc.in, tc.ends)
		}
	}
	if _, in := InSchoolTime(store.SchoolTime{Zone: "Nowhere/City", Periods: st.Periods}, at(21, 9, 0)); in {
		t.Error("unknown zone counted as school time")
	}
	if UTCOffsetMinutes("Asia/Kolkata", at(21, 9, 0)) != 330 || UTCOffsetMinutes("Europe/London", time.Date(2026, 7, 1, 12, 0, 0, 0, time.UTC)) != 60 {
		t.Error("UTCOffsetMinutes")
	}
}

func TestLoadZone(t *testing.T) {
	for _, ok := range []string{"Asia/Kolkata", "UTC", "Europe/London"} {
		if _, err := LoadZone(ok); err != nil {
			t.Errorf("%s: %v", ok, err)
		}
	}
	for _, bad := range []string{"", "Local", "Asia/Nowhere", "../etc/passwd", "/etc/localtime"} {
		if _, err := LoadZone(bad); err == nil {
			t.Errorf("%q accepted", bad)
		}
	}
	t.Setenv("TZ", "Europe/London")
	if ServerZone() != "Europe/London" {
		t.Error("ServerZone ignores TZ")
	}
	t.Setenv("TZ", "")
	if ServerZone() != DefaultZone {
		t.Error("ServerZone default")
	}
}
