// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package web

import (
	"io/fs"
	"regexp"
	"strings"
	"testing"
)

func TestMessageParity(t *testing.T) {
	en, hi := messages["en"], messages["hi"]
	for k := range en {
		if _, ok := hi[k]; !ok {
			t.Errorf("key %q has no Hindi message", k)
		}
	}
	for k := range hi {
		if _, ok := en[k]; !ok {
			t.Errorf("Hindi key %q has no English message", k)
		}
	}
	verbs := regexp.MustCompile(`%(\[\d\])?[dsvq]`)
	for k, e := range en {
		if h, ok := hi[k]; ok && len(verbs.FindAllString(e, -1)) != len(verbs.FindAllString(h, -1)) {
			t.Errorf("key %q: English and Hindi use different numbers of format arguments", k)
		}
	}
}

func TestMessageStyle(t *testing.T) {
	for lang, m := range messages {
		for k, v := range m {
			if strings.ContainsRune(v, '—') {
				t.Errorf("%s %q contains an em dash", lang, k)
			}
			if strings.TrimSpace(v) == "" {
				t.Errorf("%s %q is empty", lang, k)
			}
		}
	}
	for k, v := range messages["hi"] {
		if strings.Contains(v, "माता-पिता") || strings.Contains(v, "माता पिता") {
			t.Errorf("hi %q uses माता-पिता; use अभिभावक", k)
		}
	}
}

// TestTemplateKeysExist checks every literal key the templates translate.
func TestTemplateKeysExist(t *testing.T) {
	re := regexp.MustCompile(`\.T "([a-z0-9_.]+)"`)
	err := fs.WalkDir(templateFS, "templates", func(p string, d fs.DirEntry, err error) error {
		if err != nil || d.IsDir() {
			return err
		}
		b, err := templateFS.ReadFile(p)
		if err != nil {
			return err
		}
		for _, m := range re.FindAllStringSubmatch(string(b), -1) {
			if !hasKey(m[1]) {
				t.Errorf("%s uses unknown message key %q", p, m[1])
			}
		}
		return nil
	})
	if err != nil {
		t.Fatal(err)
	}
}

func TestAcceptLanguage(t *testing.T) {
	for h, want := range map[string]string{
		"":                        "en",
		"hi-IN,hi;q=0.9,en;q=0.8": "hi",
		"en-IN,en;q=0.9,hi;q=0.8": "en",
		"fr,hi;q=0.5":             "hi",
		"ta-IN":                   "en",
		"en;q=0.2, hi;q=0.7":      "hi",
	} {
		if got := fromAcceptLanguage(h); got != want {
			t.Errorf("fromAcceptLanguage(%q) = %q, want %q", h, got, want)
		}
	}
}

func TestFormatMinutes(t *testing.T) {
	for _, tc := range []struct {
		lang string
		m    int
		want string
	}{
		{"en", 0, "0 min"}, {"en", 59, "59 min"}, {"en", 61, "1 h 01 min"}, {"hi", 125, "2 घंटे 05 मिनट"},
	} {
		if got := formatMinutes(tc.lang, tc.m); got != tc.want {
			t.Errorf("formatMinutes(%s, %d) = %q, want %q", tc.lang, tc.m, got, tc.want)
		}
	}
	if got := T("hi", "tile.days.value", 3, 7); got != "7 में से 3" {
		t.Errorf("Hindi argument order: %q", got)
	}
}

func TestSafeNext(t *testing.T) {
	for in, want := range map[string]string{
		"/groups/1": "/groups/1", "": "/", "//evil.example": "/", "https://evil.example": "/",
		"/\\evil.example": "/", "groups": "/",
	} {
		if got := safeNext(in); got != want {
			t.Errorf("safeNext(%q) = %q, want %q", in, got, want)
		}
	}
}
