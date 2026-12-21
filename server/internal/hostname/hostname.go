// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Package hostname checks host names and site patterns as the browser
// writes them. The browser applies the same rules (NormalizeSiteHost and
// MatchesSitePatterns in browser/khoj/khoj_site_rules.h).
package hostname

import "strings"

// MaxLen is the longest host name.
const MaxLen = 253

// Valid reports whether h is a host name as browsers write it: lower case,
// ASCII (international names in their xn-- form), at least two labels, no
// trailing dot, and not an IP address.
func Valid(h string) bool {
	if len(h) < 3 || len(h) > MaxLen {
		return false
	}
	labels := strings.Split(h, ".")
	if len(labels) < 2 {
		return false
	}
	for _, l := range labels {
		if len(l) < 1 || len(l) > 63 || l[0] == '-' || l[len(l)-1] == '-' {
			return false
		}
		for i := 0; i < len(l); i++ {
			c := l[i]
			if !(c >= 'a' && c <= 'z' || c >= '0' && c <= '9' || c == '-') {
				return false
			}
		}
	}
	// A top-level label of digits only would make this an IPv4 address.
	tld := labels[len(labels)-1]
	return strings.Trim(tld, "0123456789") != ""
}

// ValidPattern reports whether p is a site pattern: a host name
// ("example.com", that host only) or "*." and a host name ("*.example.com",
// the host and every subdomain).
func ValidPattern(p string) bool {
	return Valid(strings.TrimPrefix(p, "*."))
}

// Matches reports whether host is allowed by pattern.
func Matches(host, pattern string) bool {
	if base, ok := strings.CutPrefix(pattern, "*."); ok {
		return host == base || strings.HasSuffix(host, "."+base)
	}
	return host == pattern
}
