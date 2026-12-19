// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package web

import (
	"fmt"
	"net/http"
	"strconv"
	"strings"
	"time"

	"github.com/roshanasingh4/khoj-browser/server/internal/subjects"
)

// Languages are the supported UI languages.
var Languages = []string{"en", "hi"}

// T returns the message for key in lang, formatted with args. Missing keys
// fall back to English, then to the key itself.
func T(lang, key string, args ...any) string {
	msg, ok := messages[lang][key]
	if !ok {
		msg, ok = messages["en"][key]
		if !ok {
			return key
		}
	}
	if len(args) > 0 {
		return fmt.Sprintf(msg, args...)
	}
	return msg
}

func hasKey(key string) bool {
	_, ok := messages["en"][key]
	return ok
}

// lang picks the UI language: the khoj_lang cookie, else Accept-Language,
// else English.
func (w *Web) lang(r *http.Request) string {
	if c, err := r.Cookie("khoj_lang"); err == nil && (c.Value == "en" || c.Value == "hi") {
		return c.Value
	}
	return fromAcceptLanguage(r.Header.Get("Accept-Language"))
}

func fromAcceptLanguage(h string) string {
	best, bestQ := "en", -1.0
	for _, part := range strings.Split(h, ",") {
		tag, params, _ := strings.Cut(strings.TrimSpace(part), ";")
		q := 1.0
		if v, ok := strings.CutPrefix(strings.TrimSpace(params), "q="); ok {
			if f, err := strconv.ParseFloat(v, 64); err == nil {
				q = f
			}
		}
		base, _, _ := strings.Cut(strings.ToLower(tag), "-")
		if (base == "en" || base == "hi") && q > bestQ {
			best, bestQ = base, q
		}
	}
	return best
}

func (w *Web) setLang(rw http.ResponseWriter, r *http.Request) {
	l := r.PathValue("lang")
	if l != "en" && l != "hi" {
		w.notFound(rw, r)
		return
	}
	http.SetCookie(rw, &http.Cookie{
		Name: "khoj_lang", Value: l, Path: "/", MaxAge: 365 * 24 * 3600,
		HttpOnly: true, Secure: w.secure(r), SameSite: http.SameSiteLaxMode,
	})
	http.Redirect(rw, r, safeNext(r.URL.Query().Get("next")), http.StatusSeeOther)
}

func subjectName(id, lang string) string { return subjects.Name(id, lang) }

func formatDate(lang string, v any) string {
	var t time.Time
	switch x := v.(type) {
	case time.Time:
		if x.IsZero() {
			return ""
		}
		t = x.Local()
	case string:
		p, err := time.Parse(time.DateOnly, x)
		if err != nil {
			return x
		}
		t = p
	default:
		return fmt.Sprint(v)
	}
	return fmt.Sprintf("%d %s %d", t.Day(), T(lang, "month."+strconv.Itoa(int(t.Month()))), t.Year())
}

func formatShortDate(lang, date string) string {
	t, err := time.Parse(time.DateOnly, date)
	if err != nil {
		return date
	}
	return fmt.Sprintf("%d %s", t.Day(), T(lang, "month."+strconv.Itoa(int(t.Month()))))
}

func formatDateTime(lang string, t time.Time) string {
	if t.IsZero() {
		return ""
	}
	t = t.Local()
	return fmt.Sprintf("%s, %02d:%02d", formatDate(lang, t), t.Hour(), t.Minute())
}

func formatMinutes(lang string, m int) string {
	if m < 60 {
		return T(lang, "fmt.m", m)
	}
	return T(lang, "fmt.hm", m/60, m%60)
}

func formatChange(lang string, c weekChange) string {
	switch {
	case c.Minutes == 0 && c.HasPrev:
		return T(lang, "change.same")
	case !c.HasPrev && c.Minutes == 0:
		return T(lang, "change.none")
	case !c.HasPrev:
		return T(lang, "change.new")
	case c.Minutes > 0:
		return T(lang, "change.up", formatMinutes(lang, c.Minutes), c.Percent)
	default:
		return T(lang, "change.down", formatMinutes(lang, -c.Minutes), -c.Percent)
	}
}

func formatAgo(lang string, t, now time.Time) string {
	if t.IsZero() {
		return T(lang, "ago.never")
	}
	d := now.Sub(t)
	switch {
	case d < 2*time.Minute:
		return T(lang, "ago.now")
	case d < time.Hour:
		return T(lang, "ago.minutes", int(d.Minutes()))
	case d < 48*time.Hour:
		return T(lang, "ago.hours", int(d.Hours()))
	default:
		return T(lang, "ago.days", int(d.Hours()/24))
	}
}
