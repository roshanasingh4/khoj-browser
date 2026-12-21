// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package server

import (
	"context"
	"encoding/json"
	"fmt"
	"io"
	"log/slog"
	"net/http"
	"net/url"
	"regexp"
	"strings"
	"testing"
	"time"

	"github.com/roshanasingh4/khoj-browser/server/internal/store"
)

func siteRequest(host, note string) string {
	return fmt.Sprintf(`{"host":%q,"note":%q}`, host, note)
}

// ask sends a website request and returns its id.
func (e *env) ask(tok, host, note string) string {
	e.t.Helper()
	rec := e.do("POST", "/api/v1/site-requests", siteRequest(host, note), bearer(tok)...)
	if rec.Code != http.StatusCreated {
		e.t.Fatalf("site request %s: %d %s", host, rec.Code, rec.Body)
	}
	var v struct {
		RequestID string `json:"request_id"`
		Status    string
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &v); err != nil || v.Status != "pending" {
		e.t.Fatalf("site request reply %s: %v", rec.Body, err)
	}
	return v.RequestID
}

type statusEntry struct {
	RequestID string `json:"request_id"`
	Status    string `json:"status"`
	Scope     string `json:"scope"`
}

func (e *env) statuses(tok string, ids ...string) []statusEntry {
	e.t.Helper()
	body, _ := json.Marshal(map[string][]string{"request_ids": ids})
	rec := e.do("POST", "/api/v1/site-requests/status", string(body), bearer(tok)...)
	if rec.Code != 200 {
		e.t.Fatalf("status: %d %s", rec.Code, rec.Body)
	}
	var v struct{ Requests []statusEntry }
	if err := json.Unmarshal(rec.Body.Bytes(), &v); err != nil {
		e.t.Fatal(err)
	}
	return v.Requests
}

func TestEnrollAdvertisesFeatures(t *testing.T) {
	e := newEnv(t)
	rec := e.do("POST", "/api/v1/enroll", enrollBody(e.code(e.group("G"), "Ravi", time.Hour)))
	var v struct{ Features []string }
	if err := json.Unmarshal(rec.Body.Bytes(), &v); err != nil || strings.Join(v.Features, ",") != "site_requests,classroom" {
		t.Fatalf("features: %s", rec.Body)
	}
}

func TestSiteRequestValidation(t *testing.T) {
	e := newEnv(t)
	_, tok := e.enroll(e.group("G"), "Ravi")
	for _, tc := range []struct{ name, body string }{
		{"missing host", `{"note":"hi"}`},
		{"upper case", siteRequest("Example.com", "")},
		{"IP address", siteRequest("192.168.1.10", "")},
		{"single label", siteRequest("localhost", "")},
		{"empty label", siteRequest("a..example.com", "")},
		{"trailing dot", siteRequest("example.com.", "")},
		{"leading hyphen", siteRequest("-bad.example.com", "")},
		{"path", siteRequest("example.com/page", "")},
		{"full URL", siteRequest("https://example.com", "")},
		{"unicode", siteRequest("उदाहरण.भारत", "")},
		{"long label", siteRequest(strings.Repeat("a", 64)+".com", "")},
		{"long note", siteRequest("example.com", strings.Repeat("a", 141))},
		{"newline in note", siteRequest("example.com", "line one\nline two")},
		{"not JSON", `host=example.com`},
	} {
		t.Run(tc.name, func(t *testing.T) {
			rec := e.do("POST", "/api/v1/site-requests", tc.body, bearer(tok)...)
			if rec.Code != 400 || errorCode(t, rec) != "bad_request" {
				t.Errorf("got %d %s", rec.Code, rec.Body)
			}
		})
	}
	if rec := e.do("POST", "/api/v1/site-requests", siteRequest("example.com", ""), bearer(strings.Repeat("x", 43))...); rec.Code != 401 {
		t.Errorf("unknown token: %d", rec.Code)
	}
	if rec := e.do("POST", "/api/v1/site-requests", siteRequest("example.com", "")); rec.Code != 401 {
		t.Errorf("no token: %d", rec.Code)
	}
	if rec := e.do("GET", "/api/v1/site-requests", "", bearer(tok)...); rec.Code != 405 {
		t.Errorf("GET: %d", rec.Code)
	}
	// Notes are trimmed; international names in xn-- form and a note in
	// Hindi are fine.
	id := e.ask(tok, "xn--p1b6ci4b4b3a.xn--11b5bs3a9aj6g", "  विज्ञान प्रोजेक्ट के लिए  ")
	sr, err := e.st.SiteRequest(context.Background(), id)
	if err != nil || sr.Note != "विज्ञान प्रोजेक्ट के लिए" || sr.Host != "xn--p1b6ci4b4b3a.xn--11b5bs3a9aj6g" {
		t.Errorf("stored %+v, %v", sr, err)
	}
}

func TestSiteRequestFlow(t *testing.T) {
	e := newEnv(t)
	ctx := context.Background()
	g := e.group("Sharma family")
	_, tok := e.enroll(g, "Ravi")
	_, otherTok := e.enroll(g, "Asha")

	id := e.ask(tok, "www.youtube.com", "Science video for homework")
	if again := e.ask(tok, "www.youtube.com", "Updated note"); again != id {
		t.Errorf("a second request for the same host made a new request")
	}
	if sr, _ := e.st.SiteRequest(ctx, id); sr.Note != "Updated note" {
		t.Errorf("note not refreshed: %q", sr.Note)
	}
	other := e.ask(otherTok, "games.example.com", "")

	got := e.statuses(tok, id, other, "00000000-0000-4000-8000-000000000000")
	want := []statusEntry{{id, "pending", ""}, {other, "expired", ""}, {"00000000-0000-4000-8000-000000000000", "expired", ""}}
	if fmt.Sprint(got) != fmt.Sprint(want) {
		t.Errorf("statuses %v, want %v (another device's request must not be visible)", got, want)
	}

	if err := e.st.DecideSiteRequest(ctx, id, store.RequestApproved, store.ScopeAlways, "parent@example.org", e.clock()); err != nil {
		t.Fatal(err)
	}
	if got := e.statuses(tok, id); got[0].Status != "approved" || got[0].Scope != "always" {
		t.Errorf("after approval: %v", got)
	}
	if err := e.st.DecideSiteRequest(ctx, id, store.RequestDenied, "", "x", e.clock()); err != store.ErrNotFound {
		t.Errorf("deciding twice: %v", err)
	}
	// A decided host can be asked for again (for example after "today").
	if again := e.ask(tok, "www.youtube.com", ""); again == id {
		t.Error("a decided request was reused")
	}

	for _, body := range []string{`{"request_ids":[]}`, `{"request_ids":["short"]}`, `{}`,
		`{"request_ids":[` + strings.TrimSuffix(strings.Repeat(`"00000000-0000-4000-8000-000000000000",`, 51), ",") + `]}`} {
		if rec := e.do("POST", "/api/v1/site-requests/status", body, bearer(tok)...); rec.Code != 400 {
			t.Errorf("status %s: %d", body, rec.Code)
		}
	}
}

func TestSiteRequestLimits(t *testing.T) {
	e := newEnv(t)
	_, tok := e.enroll(e.group("G"), "Ravi")
	for i := 0; i < 20; i++ {
		e.ask(tok, fmt.Sprintf("site%d.example.com", i), "")
	}
	rec := e.do("POST", "/api/v1/site-requests", siteRequest("one-more.example.com", ""), bearer(tok)...)
	if rec.Code != 429 || errorCode(t, rec) != "rate_limited" {
		t.Fatalf("21st request in an hour: %d", rec.Code)
	}
	// After an hour the rate limit has passed, but 20 are still pending.
	e.advance(time.Hour + time.Minute)
	if rec := e.do("POST", "/api/v1/site-requests", siteRequest("one-more.example.com", ""), bearer(tok)...); rec.Code != 429 {
		t.Fatalf("21st pending request: %d", rec.Code)
	}
}

func TestSiteRequestRetentionAndRemoval(t *testing.T) {
	e := newEnv(t)
	ctx := context.Background()
	g := e.group("G")
	dev, tok := e.enroll(g, "Ravi")
	old := e.ask(tok, "old.example.com", "")
	e.advance(29 * 24 * time.Hour)
	recent := e.ask(tok, "new.example.com", "")
	e.advance(2 * 24 * time.Hour)
	log := slog.New(slog.NewTextHandler(io.Discard, nil))
	if err := Retention(ctx, e.st, log, e.clock()); err != nil {
		t.Fatal(err)
	}
	if _, err := e.st.SiteRequest(ctx, old); err != store.ErrNotFound {
		t.Errorf("request older than 30 days kept: %v", err)
	}
	if _, err := e.st.SiteRequest(ctx, recent); err != nil {
		t.Errorf("recent request purged: %v", err)
	}
	if err := e.st.DeleteDevice(ctx, dev); err != nil {
		t.Fatal(err)
	}
	if _, err := e.st.SiteRequest(ctx, recent); err != store.ErrNotFound {
		t.Errorf("request kept after its device was removed: %v", err)
	}
}

var decideRe = regexp.MustCompile(`action="/requests/([0-9a-f-]{36})/decide"`)

func TestDecideOnDashboard(t *testing.T) {
	e := newEnv(t)
	ctx := context.Background()
	mine, other := e.group("Sharma family"), e.group("Class 9 A")
	e.user("admin@example.org", "a long passphrase", store.RoleAdmin)
	uid := e.user("parent@example.org", "a long passphrase", store.RoleViewer)
	e.st.AddMember(ctx, mine, uid)
	dev, tok := e.enroll(mine, "Ravi")
	_, otherTok := e.enroll(other, "Kabir")
	id := e.ask(tok, "www.youtube.com", "Science video")
	otherID := e.ask(otherTok, "games.example.com", "")

	b := e.browser()
	b.login("parent@example.org", "a long passphrase")
	_, body, _ := b.get(fmt.Sprintf("/groups/%d", mine))
	if !strings.Contains(body, "www.youtube.com") || !strings.Contains(body, "Science video") || !strings.Contains(body, "Waiting for a decision (1)") {
		t.Fatal("group page does not show the pending request")
	}
	if m := decideRe.FindStringSubmatch(body); m == nil || m[1] != id {
		t.Fatal("no decision form for the request")
	}
	tok2 := b.csrf("/devices/" + dev)

	// No CSRF token, a bad decision, and another group's request are refused.
	if code, _, _ := b.post("/requests/"+id+"/decide", url.Values{"decision": {"always"}}); code != 403 {
		t.Errorf("without CSRF: %d", code)
	}
	if code, _, _ := b.post("/requests/"+id+"/decide", url.Values{"csrf": {tok2}, "decision": {"maybe"}}); code != 400 {
		t.Errorf("bad decision: %d", code)
	}
	if code, _, _ := b.post("/requests/"+otherID+"/decide", url.Values{"csrf": {tok2}, "decision": {"always"}}); code != 404 {
		t.Errorf("other group's request: %d", code)
	}

	code, _, hdr := b.post("/requests/"+id+"/decide", url.Values{"csrf": {tok2}, "decision": {"today"}, "back": {"group"}})
	if code != 303 || hdr.Get("Location") != fmt.Sprintf("/groups/%d?ok=request_approved#requests", mine) {
		t.Fatalf("approve: %d %s", code, hdr.Get("Location"))
	}
	if got := e.statuses(tok, id); got[0].Status != "approved" || got[0].Scope != "today" {
		t.Errorf("browser sees %v", got)
	}
	sr, _ := e.st.SiteRequest(ctx, id)
	if sr.DecidedBy != "parent@example.org" || sr.DecidedAt.IsZero() {
		t.Errorf("decision not recorded: %+v", sr)
	}
	code, _, hdr = b.post("/requests/"+id+"/decide", url.Values{"csrf": {tok2}, "decision": {"deny"}})
	if code != 303 || !strings.Contains(hdr.Get("Location"), "ok=request_already") {
		t.Errorf("second decision: %d %s", code, hdr.Get("Location"))
	}
	if got, _ := e.st.SiteRequest(ctx, id); got.Status != "approved" {
		t.Error("second decision changed the first")
	}

	// The device page lists it as decided; the group page no longer shows it.
	_, body, _ = b.get("/devices/" + dev)
	if !strings.Contains(body, "www.youtube.com") || !strings.Contains(body, "Allowed: today") {
		t.Error("device page does not show the decision")
	}
	_, body, _ = b.get(fmt.Sprintf("/groups/%d", mine))
	if strings.Contains(body, "Waiting for a decision") {
		t.Error("decided request still waiting on the group page")
	}

	// The audit log, kept longer than requests, does not name the site.
	es, _ := e.st.ListAudit(ctx, 0, 100)
	for _, a := range es {
		if strings.Contains(a.Detail, "youtube") {
			t.Errorf("audit entry names the site: %+v", a)
		}
	}
	found := false
	for _, a := range es {
		found = found || a.Action == "request.decide" && a.Detail == "Ravi: approved (today)"
	}
	if !found {
		t.Error("no audit entry for the decision")
	}
}

func TestWeeklySummary(t *testing.T) {
	e := newEnv(t)
	ctx := context.Background()
	g := e.group("Class 8 B")
	e.user("admin@example.org", "a long passphrase", store.RoleAdmin)
	ravi, rtok := e.enroll(g, "Ravi")
	asha, _ := e.enroll(g, "Asha")
	date := func(off int) string { return start.Local().AddDate(0, 0, off).Format(time.DateOnly) }
	// This week (today and the 6 days before): 60 maths + 30 science.
	// The week before: 60 maths. The day before that is not counted.
	e.st.ReplaceDays(ctx, ravi, []store.Day{
		{Date: date(0), Minutes: map[string]int{"maths": 40, "science": 30}},
		{Date: date(-6), Minutes: map[string]int{"maths": 20}},
		{Date: date(-7), Minutes: map[string]int{"maths": 50}},
		{Date: date(-13), Minutes: map[string]int{"maths": 10}},
		{Date: date(-14), Minutes: map[string]int{"maths": 500}},
	}, e.clock())
	e.st.ReplaceDays(ctx, asha, []store.Day{{Date: date(-1), Minutes: map[string]int{"english": 15}}}, e.clock())
	e.ask(rtok, "www.youtube.com", "")
	e.advance(time.Minute)

	b := e.browser()
	b.login("admin@example.org", "a long passphrase")
	code, body, _ := b.get(fmt.Sprintf("/groups/%d/weekly", g))
	if code != 200 {
		t.Fatalf("weekly: %d", code)
	}
	text := regexp.MustCompile(`\s+`).ReplaceAllString(regexp.MustCompile(`<[^>]+>`).ReplaceAllString(body, " "), " ")
	for _, want := range []string{
		"Weekly summary: Class 8 B",
		"Learning time 1 h 30 min Change Up 30 min (50%) Active days 2 of 7", // Ravi
		"Learning time 15 min Change No learning time the week before",       // Asha
		"Mathematics 1 h 00 min 67%",
		"Science 30 min 33%",
		"www.youtube.com",
		"No website requests this week.",
		"Learning time this week 1 h 45 min",
	} {
		if !strings.Contains(text, want) {
			t.Errorf("weekly page lacks %q", want)
		}
	}
	if !strings.Contains(body, `data-print hidden`) {
		t.Error("no print button")
	}
	b.get("/lang/hi?next=/")
	_, body, _ = b.get(fmt.Sprintf("/groups/%d/weekly", g))
	if !strings.Contains(body, "साप्ताहिक सारांश") || !strings.Contains(body, "ज़्यादा (50%)") {
		t.Errorf("weekly page is not in Hindi")
	}
	// Host names look like message keys; leave them out of the check.
	noHosts := regexp.MustCompile(`<span class="mono">[^<]*</span>`).ReplaceAllString(body, "")
	if m := regexp.MustCompile(`>[a-z]+\.[a-z_.]+<`).FindString(noHosts); m != "" {
		t.Errorf("weekly page shows an untranslated key: %s", m)
	}

	// Viewers outside the group cannot see it.
	e.user("other@example.org", "a long passphrase", store.RoleViewer)
	b2 := e.browser()
	b2.login("other@example.org", "a long passphrase")
	if code, _, _ := b2.get(fmt.Sprintf("/groups/%d/weekly", g)); code != 404 {
		t.Errorf("outside viewer: %d", code)
	}
}

func TestChangeOf(t *testing.T) {
	// Kept in this package's tests through the rendered text above; this
	// checks rounding of the percentage in both directions.
	for _, tc := range []struct {
		now, prev int
		want      string
	}{
		{90, 60, "Up 30 min (50%)"},
		{40, 60, "Down 20 min (33%)"},
		{60, 60, "Same as the week before"},
		{0, 0, "No learning time in either week"},
		{10, 0, "No learning time the week before"},
		{0, 30, "Down 30 min (100%)"},
	} {
		e := newEnv(t)
		g := e.group("G")
		dev, _ := e.enroll(g, "R")
		ctx := context.Background()
		var days []store.Day
		if tc.now > 0 {
			days = append(days, store.Day{Date: start.Local().Format(time.DateOnly), Minutes: map[string]int{"maths": tc.now}})
		}
		if tc.prev > 0 {
			days = append(days, store.Day{Date: start.Local().AddDate(0, 0, -8).Format(time.DateOnly), Minutes: map[string]int{"maths": tc.prev}})
		}
		if len(days) > 0 {
			e.st.ReplaceDays(ctx, dev, days, e.clock())
		}
		e.user("a@example.org", "a long passphrase", store.RoleAdmin)
		b := e.browser()
		b.login("a@example.org", "a long passphrase")
		_, body, _ := b.get(fmt.Sprintf("/groups/%d/weekly", g))
		if !strings.Contains(body, tc.want) {
			t.Errorf("now %d, prev %d: want %q", tc.now, tc.prev, tc.want)
		}
	}
}
