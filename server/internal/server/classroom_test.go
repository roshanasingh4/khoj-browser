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
	"net/url"
	"regexp"
	"strings"
	"testing"
	"time"

	"github.com/roshanasingh4/khoj-browser/server/internal/store"
)

// Class sessions and school time (docs/adr/0026-classroom-sessions.md).

type classroomReply struct {
	ServerTime string `json:"server_time"`
	SchoolName string `json:"school_name"`
	Session    *struct {
		ID            string   `json:"id"`
		Title         string   `json:"title"`
		Sites         []string `json:"sites"`
		LearningSites bool     `json:"learning_sites"`
		StartsAt      string   `json:"starts_at"`
		EndsAt        string   `json:"ends_at"`
	} `json:"session"`
	SchoolTime *struct {
		Zone             string   `json:"zone"`
		UTCOffsetMinutes int      `json:"utc_offset_minutes"`
		Sites            []string `json:"sites"`
		Periods          []struct {
			Day   int    `json:"day"`
			Start string `json:"start"`
			End   string `json:"end"`
		} `json:"periods"`
	} `json:"school_time"`
}

func (e *env) classroom(tok string) classroomReply {
	e.t.Helper()
	rec := e.do("POST", "/api/v1/classroom", "{}", bearer(tok)...)
	if rec.Code != 200 {
		e.t.Fatalf("classroom: %d %s", rec.Code, rec.Body)
	}
	var v classroomReply
	if err := json.Unmarshal(rec.Body.Bytes(), &v); err != nil {
		e.t.Fatal(err)
	}
	return v
}

func TestClassroomAPI(t *testing.T) {
	e := newEnv(t)
	ctx := context.Background()
	g, other := e.group("Class 8 B"), e.group("Class 9 A")
	devID, tok := e.enroll(g, "Ravi")
	_, otherTok := e.enroll(other, "Kabir")
	if err := e.st.SaveSettings(ctx, store.Settings{ServerName: "Sunrise Public School", RetentionDays: 400, ReportIntervalHours: 6}); err != nil {
		t.Fatal(err)
	}

	// Nothing set yet: no session, no school time, and the server's clock.
	rec := e.do("POST", "/api/v1/classroom", "{}", bearer(tok)...)
	if rec.Code != 200 || strings.TrimSpace(rec.Body.String()) !=
		`{"server_time":"2026-12-18T10:00:00Z","school_name":"Sunrise Public School","session":null,"school_time":null}` {
		t.Fatalf("empty: %d %s", rec.Code, rec.Body)
	}
	// An empty body is fine too; anything but JSON is not.
	if rec := e.do("POST", "/api/v1/classroom", "", bearer(tok)...); rec.Code != 200 {
		t.Errorf("empty body: %d", rec.Code)
	}
	if rec := e.do("POST", "/api/v1/classroom", "nope", bearer(tok)...); rec.Code != 400 {
		t.Errorf("not JSON: %d", rec.Code)
	}
	if rec := e.do("POST", "/api/v1/classroom", "{}"); rec.Code != 401 {
		t.Errorf("no token: %d", rec.Code)
	}
	if rec := e.do("GET", "/api/v1/classroom", "", bearer(tok)...); rec.Code != 405 {
		t.Errorf("GET: %d", rec.Code)
	}

	if err := e.st.StartClassSession(ctx, store.ClassSession{
		ID: "11111111-1111-4111-8111-111111111111", GroupID: g, Title: "Photosynthesis",
		Sites: []string{"*.ncert.nic.in", "diksha.gov.in"}, LearningSites: true,
		StartsAt: start, EndsAt: start.Add(40 * time.Minute), CreatedBy: "teacher@example.org",
	}); err != nil {
		t.Fatal(err)
	}
	if err := e.st.SaveSchoolTime(ctx, store.SchoolTime{
		GroupID: g, Zone: "Asia/Kolkata", Sites: []string{"www.google.com"},
		Periods:   []store.SchoolPeriod{{Day: 5, Start: 8 * 60, End: 14*60 + 30}, {Day: 1, Start: 8 * 60, End: 24 * 60}},
		UpdatedBy: "teacher@example.org", UpdatedAt: start,
	}); err != nil {
		t.Fatal(err)
	}
	v := e.classroom(tok)
	if v.Session == nil || v.Session.Title != "Photosynthesis" || !v.Session.LearningSites ||
		strings.Join(v.Session.Sites, ",") != "*.ncert.nic.in,diksha.gov.in" ||
		v.Session.StartsAt != "2026-12-18T10:00:00Z" || v.Session.EndsAt != "2026-12-18T10:40:00Z" {
		t.Errorf("session: %+v", v.Session)
	}
	if v.SchoolTime == nil || v.SchoolTime.Zone != "Asia/Kolkata" || v.SchoolTime.UTCOffsetMinutes != 330 ||
		strings.Join(v.SchoolTime.Sites, ",") != "www.google.com" || len(v.SchoolTime.Periods) != 2 ||
		v.SchoolTime.Periods[0].Day != 1 || v.SchoolTime.Periods[0].End != "24:00" || v.SchoolTime.Periods[1].Start != "08:00" {
		t.Errorf("school time: %+v", v.SchoolTime)
	}
	// Another group's browser sees neither.
	if o := e.classroom(otherTok); o.Session != nil || o.SchoolTime != nil {
		t.Errorf("other group sees %+v", o)
	}
	// The session ends on time.
	e.advance(40 * time.Minute)
	if v := e.classroom(tok); v.Session != nil || v.SchoolTime == nil {
		t.Errorf("after the end: %+v", v)
	}

	// The device's requests are not recorded anywhere.
	if dev, _ := e.st.Device(ctx, devID); !dev.LastReportAt.IsZero() {
		t.Error("asking for the classroom counted as a report")
	}
}

func TestClassroomRateLimit(t *testing.T) {
	e := newEnv(t)
	_, tok := e.enroll(e.group("G"), "Ravi")
	for i := 0; i < 120; i++ {
		if rec := e.do("POST", "/api/v1/classroom", "{}", bearer(tok)...); rec.Code != 200 {
			t.Fatalf("check %d: %d", i+1, rec.Code)
		}
	}
	if rec := e.do("POST", "/api/v1/classroom", "{}", bearer(tok)...); rec.Code != 429 || errorCode(t, rec) != "rate_limited" {
		t.Fatalf("121st check: %d", rec.Code)
	}
	e.advance(time.Hour + time.Second)
	if rec := e.do("POST", "/api/v1/classroom", "{}", bearer(tok)...); rec.Code != 200 {
		t.Fatalf("after an hour: %d", rec.Code)
	}
}

func TestClassroomStore(t *testing.T) {
	e := newEnv(t)
	ctx := context.Background()
	g := e.group("G")
	first := store.ClassSession{ID: "a", GroupID: g, Title: "One", Sites: []string{"example.com"}, StartsAt: start, EndsAt: start.Add(time.Hour), CreatedBy: "t1"}
	if err := e.st.StartClassSession(ctx, first); err != nil {
		t.Fatal(err)
	}
	// A second session ends the first.
	later := start.Add(10 * time.Minute)
	second := store.ClassSession{ID: "b", GroupID: g, Title: "Two", StartsAt: later, EndsAt: later.Add(30 * time.Minute), LearningSites: true, CreatedBy: "t2"}
	if err := e.st.StartClassSession(ctx, second); err != nil {
		t.Fatal(err)
	}
	cur, err := e.st.CurrentClassSession(ctx, g, later)
	if err != nil || cur.ID != "b" || len(cur.Sites) != 0 || !cur.LearningSites {
		t.Fatalf("current: %+v %v", cur, err)
	}
	list, _ := e.st.ListClassSessions(ctx, g, start.Add(-time.Hour), 10)
	if len(list) != 2 || list[1].ID != "a" || !list[1].EndsAt.Equal(later) || list[1].EndedBy != "t2" {
		t.Fatalf("list: %+v", list)
	}
	if err := e.st.EndClassSession(ctx, g+1, "b", "x", later); err != store.ErrNotFound {
		t.Errorf("another group's session: %v", err)
	}
	if err := e.st.EndClassSession(ctx, g, "b", "t3", later.Add(time.Minute)); err != nil {
		t.Fatal(err)
	}
	if err := e.st.EndClassSession(ctx, g, "b", "t3", later.Add(2*time.Minute)); err != store.ErrNotFound {
		t.Errorf("ending twice: %v", err)
	}
	if _, err := e.st.CurrentClassSession(ctx, g, later.Add(time.Minute)); err != store.ErrNotFound {
		t.Errorf("ended session still current: %v", err)
	}

	// School time: saving replaces, no periods removes.
	if _, err := e.st.SchoolTime(ctx, g); err != store.ErrNotFound {
		t.Errorf("unset school time: %v", err)
	}
	st := store.SchoolTime{GroupID: g, Zone: "Asia/Kolkata", Periods: []store.SchoolPeriod{{Day: 1, Start: 480, End: 840}}, UpdatedBy: "t", UpdatedAt: start}
	if err := e.st.SaveSchoolTime(ctx, st); err != nil {
		t.Fatal(err)
	}
	st.Periods = []store.SchoolPeriod{{Day: 2, Start: 540, End: 600}, {Day: 3, Start: 540, End: 600}}
	st.Sites = []string{"*.example.com"}
	if err := e.st.SaveSchoolTime(ctx, st); err != nil {
		t.Fatal(err)
	}
	got, err := e.st.SchoolTime(ctx, g)
	if err != nil || len(got.Periods) != 2 || got.Periods[0].Day != 2 || strings.Join(got.Sites, ",") != "*.example.com" {
		t.Errorf("replaced: %+v %v", got, err)
	}
	st.Periods = nil
	if err := e.st.SaveSchoolTime(ctx, st); err != nil {
		t.Fatal(err)
	}
	if _, err := e.st.SchoolTime(ctx, g); err != store.ErrNotFound {
		t.Errorf("cleared school time: %v", err)
	}

	// Ended sessions go after 30 days; deleting the group removes the rest.
	e.advance(31 * 24 * time.Hour)
	if err := Retention(ctx, e.st, slog.New(slog.NewTextHandler(io.Discard, nil)), e.clock()); err != nil {
		t.Fatal(err)
	}
	if list, _ := e.st.ListClassSessions(ctx, g, time.Time{}, 10); len(list) != 0 {
		t.Errorf("old sessions kept: %+v", list)
	}
	if err := e.st.SaveSchoolTime(ctx, store.SchoolTime{GroupID: g, Zone: "UTC", Periods: []store.SchoolPeriod{{Day: 1, Start: 0, End: 60}}}); err != nil {
		t.Fatal(err)
	}
	if err := e.st.DeleteGroup(ctx, g); err != nil {
		t.Fatal(err)
	}
	if _, err := e.st.SchoolTime(ctx, g); err != store.ErrNotFound {
		t.Errorf("school time kept after the group was deleted: %v", err)
	}
}

var sessionRe = regexp.MustCompile(`name="session" value="([^"]+)"`)

func TestClassroomDashboard(t *testing.T) {
	e := newEnv(t)
	ctx := context.Background()
	mine, other := e.group("Class 8 B"), e.group("Class 9 A")
	e.user("admin@example.org", "a long passphrase", store.RoleAdmin)
	uid := e.user("teacher@example.org", "a long passphrase", store.RoleViewer)
	e.st.AddMember(ctx, mine, uid)
	_, tok := e.enroll(mine, "Ravi")

	b := e.browser()
	b.login("teacher@example.org", "a long passphrase")
	page := fmt.Sprintf("/groups/%d/classroom", mine)
	code, body, _ := b.get(page)
	if code != 200 || !strings.Contains(body, "Start a lesson") || !strings.Contains(body, "Asia/Kolkata") {
		t.Fatalf("classroom page: %d", code)
	}
	if _, body, _ := b.get(fmt.Sprintf("/groups/%d", mine)); !strings.Contains(body, page) {
		t.Error("group page does not link to class sessions")
	}
	if code, _, _ := b.get(fmt.Sprintf("/groups/%d/classroom", other)); code != 404 {
		t.Errorf("another group: %d", code)
	}
	tok2 := b.csrf(page)
	startForm := func(v url.Values) url.Values {
		f := url.Values{"csrf": {tok2}, "title": {"Photosynthesis"}, "sites": {"diksha.gov.in\n*.ncert.nic.in"}, "learning": {"yes"}, "minutes": {"40"}}
		for k, vs := range v {
			f[k] = vs
		}
		return f
	}

	// Refused: no CSRF token, another group, bad input.
	if code, _, _ := b.post(page+"/start", url.Values{"title": {"x"}}); code != 403 {
		t.Errorf("without CSRF: %d", code)
	}
	if code, _, _ := b.post(fmt.Sprintf("/groups/%d/classroom/start", other), startForm(nil)); code != 404 {
		t.Errorf("another group's start: %d", code)
	}
	for _, tc := range []struct {
		form url.Values
		want string
	}{
		{url.Values{"title": {" "}}, "Type a lesson name"},
		{url.Values{"sites": {"not a site!"}}, "is not a site name"},
		{url.Values{"sites": {""}, "learning": {""}}, "Add at least one website"},
		{url.Values{"minutes": {"5"}}, "from 10 minutes to 4 hours"},
		{url.Values{"minutes": {"300"}}, "from 10 minutes to 4 hours"},
		{url.Values{"until": {"9am"}}, "Type the end time"},
		// 10:00 UTC is 15:30 in Kolkata; 15:35 is too soon.
		{url.Values{"until": {"15:35"}}, "from 10 minutes to 4 hours"},
	} {
		code, body, _ := b.post(page+"/start", startForm(tc.form))
		if code != 400 || !strings.Contains(body, tc.want) {
			t.Errorf("%v: %d, want %q", tc.form, code, tc.want)
		}
	}
	if c, _ := e.st.ListClassSessions(ctx, mine, time.Time{}, 10); len(c) != 0 {
		t.Fatalf("a refused form started a session: %+v", c)
	}

	// Start until 16:10 Kolkata time (40 minutes).
	code, _, hdr := b.post(page+"/start", startForm(url.Values{"until": {"16:10"}}))
	if code != 303 || hdr.Get("Location") != page+"?ok=class_started" {
		t.Fatalf("start: %d %s", code, hdr.Get("Location"))
	}
	v := e.classroom(tok)
	if v.Session == nil || v.Session.EndsAt != "2026-12-18T10:40:00Z" || strings.Join(v.Session.Sites, ",") != "*.ncert.nic.in,diksha.gov.in" {
		t.Fatalf("browser sees %+v", v.Session)
	}
	_, body, _ = b.get(page)
	if !strings.Contains(body, "Class now: Photosynthesis") || !strings.Contains(body, "16:10") || !strings.Contains(body, "*.ncert.nic.in") {
		t.Error("page does not show the running lesson")
	}
	if _, gbody, _ := b.get(fmt.Sprintf("/groups/%d", mine)); !strings.Contains(gbody, "Class now: Photosynthesis") {
		t.Error("group page does not show the running lesson")
	}
	m := sessionRe.FindStringSubmatch(body)
	if m == nil {
		t.Fatal("no end form")
	}
	code, _, hdr = b.post(page+"/end", url.Values{"csrf": {tok2}, "session": {m[1]}})
	if code != 303 || hdr.Get("Location") != page+"?ok=class_ended" {
		t.Fatalf("end: %d %s", code, hdr.Get("Location"))
	}
	if v := e.classroom(tok); v.Session != nil {
		t.Error("browser still sees the ended lesson")
	}
	if _, _, hdr = b.post(page+"/end", url.Values{"csrf": {tok2}, "session": {m[1]}}); hdr.Get("Location") != page+"?ok=class_already" {
		t.Errorf("ending twice: %s", hdr.Get("Location"))
	}
	_, body, _ = b.get(page)
	if !strings.Contains(body, "Recent lessons") || !strings.Contains(body, "ended early by teacher@example.org") {
		t.Error("recent lessons not listed")
	}

	// School time.
	school := fmt.Sprintf("/groups/%d/schooltime", mine)
	sched := url.Values{"csrf": {tok2}, "zone": {"Asia/Kolkata"}, "sites": {"www.google.com"},
		"d1s0": {"08:00"}, "d1e0": {"12:30"}, "d1s1": {"13:00"}, "d1e1": {"14:30"}, "d5s0": {"15:00"}, "d5e0": {"00:00"}}
	for _, tc := range []struct {
		key, value, want string
	}{
		{"d1e1", "12:00", "school time is not valid"},
		{"d1s1", "12:00", "overlap"},
		{"d2s0", "09:00", "school time is not valid"},
		{"zone", "Mars/Olympus", "time zone is not known"},
		{"sites", "bad site", "is not a site name"},
	} {
		f := url.Values{}
		for k, v := range sched {
			f[k] = v
		}
		f.Set(tc.key, tc.value)
		code, body, _ := b.post(school, f)
		if code != 400 || !strings.Contains(body, tc.want) {
			t.Errorf("%s=%s: %d, want %q", tc.key, tc.value, code, tc.want)
		}
	}
	code, _, hdr = b.post(school, sched)
	if code != 303 || hdr.Get("Location") != page+"?ok=school_saved#school" {
		t.Fatalf("save: %d %s", code, hdr.Get("Location"))
	}
	v = e.classroom(tok)
	if v.SchoolTime == nil || len(v.SchoolTime.Periods) != 3 || v.SchoolTime.Periods[2].End != "24:00" {
		t.Fatalf("browser sees %+v", v.SchoolTime)
	}
	// Friday 15:30 in Kolkata: school time until midnight.
	_, body, _ = b.get(page)
	if !strings.Contains(body, "School time now, until 00:00.") || !strings.Contains(body, `value="12:30"`) {
		t.Error("page does not show school time")
	}
	b.get("/lang/hi?next=/")
	_, body, _ = b.get(page)
	if !strings.Contains(body, "स्कूल का समय") || !strings.Contains(body, "सोमवार") {
		t.Error("page is not in Hindi")
	}
	if m := regexp.MustCompile(`>(class|school|day)\.[a-z_.0-9]+<`).FindString(body); m != "" {
		t.Errorf("untranslated key: %s", m)
	}
	code, _, _ = b.post(school, url.Values{"csrf": {tok2}, "clear": {"yes"}})
	if code != 303 {
		t.Fatalf("clear: %d", code)
	}
	if v := e.classroom(tok); v.SchoolTime != nil {
		t.Error("school time still sent after it was turned off")
	}

	// The audit log names the group and lesson, never a student or site.
	es, _ := e.st.ListAudit(ctx, 0, 100)
	actions := map[string]bool{}
	for _, a := range es {
		actions[a.Action] = true
		if strings.Contains(a.Detail, "diksha") || strings.Contains(a.Detail, "google") {
			t.Errorf("audit entry names a site: %+v", a)
		}
	}
	for _, want := range []string{"class.start", "class.end", "schooltime.save", "schooltime.clear"} {
		if !actions[want] {
			t.Errorf("no %s audit entry", want)
		}
	}
}
