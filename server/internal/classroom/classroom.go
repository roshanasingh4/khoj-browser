// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Package classroom holds the rules for class sessions and school time
// (docs/adr/0026-classroom-sessions.md): the limits teachers' forms are
// checked against, and when a weekly schedule is in school time. The
// browser applies the same schedule rules on the device
// (browser/khoj/khoj_classroom.h).
package classroom

import (
	"errors"
	"fmt"
	"os"
	"sort"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"

	"github.com/roshanasingh4/khoj-browser/server/internal/hostname"
	"github.com/roshanasingh4/khoj-browser/server/internal/store"
)

// Limits.
const (
	MaxTitleLen    = 80
	MaxSites       = 100
	MinMinutes     = 10
	MaxMinutes     = 240
	MaxPeriods     = 35
	MinutesPerDay  = 24 * 60
	DefaultZone    = "Asia/Kolkata"
	maxSiteListLen = 8 << 10
)

// Errors returned by the parsers. Their text is not shown to users.
var (
	ErrTitle    = errors.New("title must be 1 to 80 characters on one line")
	ErrSites    = errors.New("a site is not a host name or *.host name")
	ErrTooMany  = errors.New("too many sites")
	ErrLength   = errors.New("length must be 10 to 240 minutes")
	ErrPeriod   = errors.New("a school time range is not valid")
	ErrOverlap  = errors.New("school time ranges overlap")
	ErrZone     = errors.New("unknown time zone")
	ErrNoPeriod = errors.New("no school time ranges")
)

// CleanTitle trims a lesson title and checks it.
func CleanTitle(s string) (string, error) {
	s = strings.TrimSpace(s)
	n := utf8.RuneCountInString(s)
	if n < 1 || n > MaxTitleLen {
		return "", ErrTitle
	}
	for _, r := range s {
		if !unicode.IsPrint(r) && r != ' ' {
			return "", ErrTitle
		}
	}
	return s, nil
}

// ParseSites reads site patterns typed by a teacher, one per line (commas
// and spaces also separate them). Each may be a host ("example.com"), a
// host with every subdomain ("*.example.com") or a web address, whose host
// is used. The result is lower case, sorted and without duplicates.
func ParseSites(text string) ([]string, error) {
	if len(text) > maxSiteListLen {
		return nil, ErrTooMany
	}
	fields := strings.FieldsFunc(text, func(r rune) bool {
		return r == '\n' || r == '\r' || r == ',' || r == ' ' || r == '\t'
	})
	seen := map[string]bool{}
	var out []string
	for _, f := range fields {
		p := strings.ToLower(f)
		if rest, ok := strings.CutPrefix(p, "https://"); ok {
			p = rest
		} else if rest, ok := strings.CutPrefix(p, "http://"); ok {
			p = rest
		}
		if i := strings.IndexAny(p, "/?#"); i >= 0 {
			p = p[:i]
		}
		p = strings.TrimSuffix(p, ".")
		if !hostname.ValidPattern(p) {
			return nil, fmt.Errorf("%w: %q", ErrSites, f)
		}
		if !seen[p] {
			seen[p] = true
			out = append(out, p)
		}
	}
	if len(out) > MaxSites {
		return nil, ErrTooMany
	}
	sort.Strings(out)
	return out, nil
}

// ValidSites reports whether every entry is a site pattern, as the
// protocol sends them.
func ValidSites(sites []string) bool {
	if len(sites) > MaxSites {
		return false
	}
	for _, s := range sites {
		if !hostname.ValidPattern(s) {
			return false
		}
	}
	return true
}

// ParseClock reads "HH:MM" (24-hour) as minutes after midnight. "24:00" is
// allowed as the end of the day.
func ParseClock(s string) (int, bool) {
	if len(s) != 5 || s[2] != ':' {
		return 0, false
	}
	for _, i := range []int{0, 1, 3, 4} {
		if s[i] < '0' || s[i] > '9' {
			return 0, false
		}
	}
	h := int(s[0]-'0')*10 + int(s[1]-'0')
	m := int(s[3]-'0')*10 + int(s[4]-'0')
	if m > 59 || h > 24 || (h == 24 && m != 0) {
		return 0, false
	}
	return h*60 + m, true
}

// FormatClock writes minutes after midnight as "HH:MM".
func FormatClock(m int) string { return fmt.Sprintf("%02d:%02d", m/60, m%60) }

// CheckPeriods sorts periods and checks that each is valid and that none
// overlap on the same day.
func CheckPeriods(ps []store.SchoolPeriod) ([]store.SchoolPeriod, error) {
	if len(ps) > MaxPeriods {
		return nil, ErrPeriod
	}
	out := append([]store.SchoolPeriod(nil), ps...)
	sort.Slice(out, func(i, j int) bool {
		if out[i].Day != out[j].Day {
			return out[i].Day < out[j].Day
		}
		return out[i].Start < out[j].Start
	})
	for i, p := range out {
		if p.Day < 1 || p.Day > 7 || p.Start < 0 || p.Start >= MinutesPerDay || p.End <= p.Start || p.End > MinutesPerDay {
			return nil, ErrPeriod
		}
		if i > 0 && out[i-1].Day == p.Day && out[i-1].End > p.Start {
			return nil, ErrOverlap
		}
	}
	return out, nil
}

// LoadZone loads an IANA time zone name. "Local" and "" are refused: the
// browser needs a real zone name.
func LoadZone(name string) (*time.Location, error) {
	if name == "" || name == "Local" || len(name) > 64 || strings.HasPrefix(name, "/") || strings.Contains(name, "..") {
		return nil, ErrZone
	}
	loc, err := time.LoadLocation(name)
	if err != nil {
		return nil, ErrZone
	}
	return loc, nil
}

// ServerZone is the zone new schedules start with: the server's TZ setting
// if it names a zone, else Asia/Kolkata.
func ServerZone() string {
	tz := strings.TrimPrefix(os.Getenv("TZ"), ":")
	if _, err := LoadZone(tz); err == nil {
		return tz
	}
	return DefaultZone
}

// isoDay is Go's weekday as an ISO weekday (Monday 1 to Sunday 7).
func isoDay(d time.Weekday) int {
	if d == time.Sunday {
		return 7
	}
	return int(d)
}

// InSchoolTime reports whether now falls in one of st's periods, and when
// that school time ends. Back-to-back periods (one ending at 10:00, the
// next starting at 10:00, or one ending at midnight and the next day's
// starting at 00:00) count as one.
func InSchoolTime(st store.SchoolTime, now time.Time) (time.Time, bool) {
	loc, err := LoadZone(st.Zone)
	if err != nil {
		return time.Time{}, false
	}
	t := now.In(loc)
	day := isoDay(t.Weekday())
	minute := t.Hour()*60 + t.Minute()
	midnight := time.Date(t.Year(), t.Month(), t.Day(), 0, 0, 0, 0, loc)
	for _, p := range st.Periods {
		if p.Day != day || minute < p.Start || minute >= p.End {
			continue
		}
		end, endDay, endMidnight := p.End, day, midnight
		for steps := 0; steps < MaxPeriods; steps++ {
			if end == MinutesPerDay {
				endDay = endDay%7 + 1
				endMidnight = endMidnight.AddDate(0, 0, 1)
				end = 0
			}
			found := false
			for _, q := range st.Periods {
				if q.Day == endDay && q.Start == end {
					end, found = q.End, true
					break
				}
			}
			if !found {
				break
			}
		}
		// Wall time in the zone; time.Date resolves daylight saving gaps.
		return time.Date(endMidnight.Year(), endMidnight.Month(), endMidnight.Day(), end/60, end%60, 0, 0, loc), true
	}
	return time.Time{}, false
}

// UTCOffsetMinutes is the zone's offset from UTC at now, in minutes.
func UTCOffsetMinutes(zone string, now time.Time) int {
	loc, err := LoadZone(zone)
	if err != nil {
		return 0
	}
	_, off := now.In(loc).Zone()
	return off / 60
}
