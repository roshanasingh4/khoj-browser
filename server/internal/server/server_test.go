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
	"net/http/cookiejar"
	"net/http/httptest"
	"net/url"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"sync"
	"testing"
	"time"

	"github.com/roshanasingh4/khoj-browser/server/internal/auth"
	"github.com/roshanasingh4/khoj-browser/server/internal/config"
	"github.com/roshanasingh4/khoj-browser/server/internal/store"
	"github.com/roshanasingh4/khoj-browser/server/internal/store/sqlite"
)

func TestMain(m *testing.M) {
	// Cheap argon2 parameters keep the suite fast; production uses DefaultParams.
	auth.CurrentParams = auth.Params{MemoryKiB: 1024, Time: 1, Threads: 1}
	os.Exit(m.Run())
}

var start = time.Date(2026, 12, 18, 10, 0, 0, 0, time.UTC)

type env struct {
	t   *testing.T
	app *App
	st  *sqlite.DB

	mu  sync.Mutex
	now time.Time
}

func newEnv(t *testing.T) *env {
	t.Helper()
	st, err := sqlite.Open(context.Background(), filepath.Join(t.TempDir(), "khoj.db"))
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { st.Close() })
	cfg := config.Config{Listen: ":0", DataDir: t.TempDir(), SecureCookies: "auto", LogLevel: "error"}
	log := slog.New(slog.NewTextHandler(io.Discard, nil))
	app, err := New(cfg, st, log, "test")
	if err != nil {
		t.Fatal(err)
	}
	e := &env{t: t, app: app, st: st, now: start}
	app.SetClock(e.clock)
	return e
}

func (e *env) clock() time.Time {
	e.mu.Lock()
	defer e.mu.Unlock()
	return e.now
}

func (e *env) advance(d time.Duration) {
	e.mu.Lock()
	e.now = e.now.Add(d)
	e.mu.Unlock()
}

// do sends a request straight to the handler.
func (e *env) do(method, path, body string, hdr ...string) *httptest.ResponseRecorder {
	e.t.Helper()
	req := httptest.NewRequest(method, path, strings.NewReader(body))
	req.RemoteAddr = "192.0.2.10:5555"
	if body != "" {
		req.Header.Set("Content-Type", "application/json")
	}
	for i := 0; i+1 < len(hdr); i += 2 {
		req.Header.Set(hdr[i], hdr[i+1])
	}
	rec := httptest.NewRecorder()
	e.app.Handler.ServeHTTP(rec, req)
	return rec
}

func bearer(tok string) []string { return []string{"Authorization", "Bearer " + tok} }

func errorCode(t *testing.T, rec *httptest.ResponseRecorder) string {
	t.Helper()
	var v struct{ Error string }
	if err := json.Unmarshal(rec.Body.Bytes(), &v); err != nil {
		t.Fatalf("response is not JSON: %q", rec.Body.String())
	}
	return v.Error
}

// group creates a group and returns its id.
func (e *env) group(name string) int64 {
	id, err := e.st.CreateGroup(context.Background(), name, e.clock())
	if err != nil {
		e.t.Fatal(err)
	}
	return id
}

// code creates a pairing code valid for ttl and returns its display form.
func (e *env) code(groupID int64, nick string, ttl time.Duration) string {
	disp, norm := auth.NewPairingCode()
	now := e.clock()
	if _, err := e.st.CreatePairingCode(context.Background(), auth.HashToken(norm), groupID, nick, "test", now, now.Add(ttl)); err != nil {
		e.t.Fatal(err)
	}
	return disp
}

func enrollBody(code string) string {
	return fmt.Sprintf(`{"pairing_code":%q,"device_name":"Ravi's laptop","platform":"windows","khoj_version":"0.1.0"}`, code)
}

// enroll links a new device and returns its id and token.
func (e *env) enroll(groupID int64, nick string) (string, string) {
	e.t.Helper()
	rec := e.do("POST", "/api/v1/enroll", enrollBody(e.code(groupID, nick, 24*time.Hour)), "X-Test-Ip", nick)
	if rec.Code != http.StatusCreated {
		e.t.Fatalf("enroll: %d %s", rec.Code, rec.Body)
	}
	var raw map[string]any
	_ = json.Unmarshal(rec.Body.Bytes(), &raw)
	return raw["device_id"].(string), raw["device_token"].(string)
}

func TestEnroll(t *testing.T) {
	e := newEnv(t)
	g := e.group("Class 8 B")
	if err := e.st.SaveSettings(context.Background(), store.Settings{ServerName: "Sunrise Public School", RetentionDays: 400, ReportIntervalHours: 4}); err != nil {
		t.Fatal(err)
	}

	valid := e.code(g, "Ravi", 24*time.Hour)
	rec := e.do("POST", "/api/v1/enroll", enrollBody(strings.ToLower(strings.ReplaceAll(valid, "-", " "))))
	if rec.Code != http.StatusCreated {
		t.Fatalf("happy path: %d %s", rec.Code, rec.Body)
	}
	var resp map[string]any
	if err := json.Unmarshal(rec.Body.Bytes(), &resp); err != nil {
		t.Fatal(err)
	}
	if !regexp.MustCompile(`^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$`).MatchString(resp["device_id"].(string)) {
		t.Errorf("device_id %v is not a UUID", resp["device_id"])
	}
	if !regexp.MustCompile(`^[A-Za-z0-9_-]{43}$`).MatchString(resp["device_token"].(string)) {
		t.Errorf("device_token %v is not 43 base64url characters", resp["device_token"])
	}
	if resp["server_name"] != "Sunrise Public School" || resp["report_interval_hours"] != 4.0 {
		t.Errorf("settings not returned: %v", resp)
	}
	if ct := rec.Header().Get("Content-Type"); !strings.HasPrefix(ct, "application/json") {
		t.Errorf("Content-Type %q", ct)
	}
	dev, err := e.st.Device(context.Background(), resp["device_id"].(string))
	if err != nil || dev.Nickname != "Ravi" || dev.GroupID != g || dev.DeviceName != "Ravi's laptop" {
		t.Errorf("stored device %+v, %v", dev, err)
	}
	if _, err := e.st.DeviceByTokenHash(context.Background(), auth.HashToken(resp["device_token"].(string))); err != nil {
		t.Errorf("token hash not stored: %v", err)
	}

	expired := e.code(g, "Old", time.Hour)
	e.advance(time.Hour + time.Second)

	tests := []struct {
		name   string
		body   string
		status int
		code   string
	}{
		{"used code", enrollBody(valid), 404, "code_invalid"},
		{"expired code", enrollBody(expired), 404, "code_invalid"},
		{"unknown code", enrollBody("ABCD-EFGH"), 404, "code_invalid"},
		{"malformed code", enrollBody("ABC"), 404, "code_invalid"},
		{"missing code", `{"device_name":"x","platform":"linux","khoj_version":"0.1.0"}`, 400, "bad_request"},
		{"bad platform", `{"pairing_code":"ABCD-EFGH","device_name":"x","platform":"ios","khoj_version":"0.1.0"}`, 400, "bad_request"},
		{"empty device name", `{"pairing_code":"ABCD-EFGH","device_name":"  ","platform":"linux","khoj_version":"0.1.0"}`, 400, "bad_request"},
		{"long device name", fmt.Sprintf(`{"pairing_code":"ABCD-EFGH","device_name":%q,"platform":"linux","khoj_version":"0.1.0"}`, strings.Repeat("ab", 33)), 400, "bad_request"},
		{"bad version", `{"pairing_code":"ABCD-EFGH","device_name":"x","platform":"linux","khoj_version":"<script>"}`, 400, "bad_request"},
		{"not JSON", `pairing_code=ABCD`, 400, "bad_request"},
	}
	for _, tc := range tests {
		t.Run(tc.name, func(t *testing.T) {
			rec := e.do("POST", "/api/v1/enroll", tc.body, "X-Forwarded-For", tc.name)
			if rec.Code != tc.status || errorCode(t, rec) != tc.code {
				t.Errorf("got %d %s, want %d %s", rec.Code, rec.Body, tc.status, tc.code)
			}
		})
	}
}

func TestEnrollRateLimit(t *testing.T) {
	e := newEnv(t)
	for i := 1; i <= 10; i++ {
		if rec := e.do("POST", "/api/v1/enroll", enrollBody("ABCD-EFGH")); rec.Code != 404 {
			t.Fatalf("attempt %d: %d", i, rec.Code)
		}
	}
	rec := e.do("POST", "/api/v1/enroll", enrollBody("ABCD-EFGH"))
	if rec.Code != 429 || errorCode(t, rec) != "rate_limited" {
		t.Fatalf("11th attempt: %d %s", rec.Code, rec.Body)
	}
	// A different address is not affected.
	req := httptest.NewRequest("POST", "/api/v1/enroll", strings.NewReader(enrollBody("ABCD-EFGH")))
	req.RemoteAddr = "198.51.100.7:1"
	other := httptest.NewRecorder()
	e.app.Handler.ServeHTTP(other, req)
	if other.Code != 404 {
		t.Fatalf("other address: %d", other.Code)
	}
	e.advance(15*time.Minute + time.Second)
	if rec := e.do("POST", "/api/v1/enroll", enrollBody("ABCD-EFGH")); rec.Code != 404 {
		t.Fatalf("after the window: %d", rec.Code)
	}
}

func day(date string, minutes string, blocked int) string {
	return fmt.Sprintf(`{"date":%q,"learning_minutes":{%s},"blocked_count":%d}`, date, minutes, blocked)
}

func report(days ...string) string {
	return `{"schema":1,"days":[` + strings.Join(days, ",") + `]}`
}

func TestReportValidation(t *testing.T) {
	e := newEnv(t)
	_, tok := e.enroll(e.group("G"), "Ravi")
	d := func(off int) string { return start.AddDate(0, 0, off).Format(time.DateOnly) }
	many := make([]string, 32)
	for i := range many {
		many[i] = day(d(-i), "", 0)
	}
	tests := []struct {
		name   string
		body   string
		status int
	}{
		{"valid", report(day(d(0), `"maths":34,"science":12,"general":5`, 3)), 200},
		{"no subjects", report(day(d(0), ``, 0)), 200},
		{"every subject", report(day(d(0), `"maths":1,"science":1,"physics":1,"chemistry":1,"biology":1,"history":1,"geography":1,"political_science":1,"economics":1,"english":1,"hindi":1,"sanskrit":1,"computer_science":1,"accountancy":1,"business_studies":1,"general":1`, 0)), 200},
		{"31 days", report(many[:31]...), 200},
		{"tomorrow (time zone slack)", report(day(d(1), `"maths":1`, 0)), 200},
		{"61 days ago (time zone slack)", report(day(d(-61), `"maths":1`, 0)), 200},
		{"limits", report(day(d(0), `"maths":1440`, 100000)), 200},
		{"unknown subject", report(day(d(0), `"astrology":5`, 0)), 400},
		{"subject wrong case", report(day(d(0), `"Maths":5`, 0)), 400},
		{"two days ahead", report(day(d(2), `"maths":1`, 0)), 400},
		{"62 days ago", report(day(d(-62), `"maths":1`, 0)), 400},
		{"32 days", report(many...), 400},
		{"no days", report(), 400},
		{"duplicate date", report(day(d(0), ``, 0), day(d(0), ``, 0)), 400},
		{"minutes too high", report(day(d(0), `"maths":1441`, 0)), 400},
		{"negative minutes", report(day(d(0), `"maths":-1`, 0)), 400},
		{"fractional minutes", report(day(d(0), `"maths":1.5`, 0)), 400},
		{"null minutes", report(day(d(0), `"maths":null`, 0)), 400},
		{"blocked too high", report(day(d(0), ``, 100001)), 400},
		{"blocked missing", report(fmt.Sprintf(`{"date":%q,"learning_minutes":{}}`, d(0))), 400},
		{"bad date", report(day("2026-13-01", ``, 0)), 400},
		{"non-canonical date", report(day("2026-12-8", ``, 0)), 400},
		{"wrong schema", `{"schema":2,"days":[` + day(d(0), ``, 0) + `]}`, 400},
		{"missing schema", `{"days":[` + day(d(0), ``, 0) + `]}`, 400},
		{"trailing data", report(day(d(0), ``, 0)) + `{}`, 400},
		{"too large", `{"schema":1,"pad":"` + strings.Repeat("x", 65<<10) + `","days":[]}`, 400},
	}
	for _, tc := range tests {
		t.Run(tc.name, func(t *testing.T) {
			rec := e.do("POST", "/api/v1/report", tc.body, bearer(tok)...)
			if rec.Code != tc.status {
				t.Fatalf("got %d %s, want %d", rec.Code, rec.Body, tc.status)
			}
			if tc.status == 400 && errorCode(t, rec) != "bad_request" {
				t.Errorf("error code %s", rec.Body)
			}
		})
	}
	req := httptest.NewRequest("POST", "/api/v1/report", strings.NewReader(report(day(d(0), ``, 0))))
	req.Header.Set("Content-Type", "text/plain")
	req.Header.Set("Authorization", "Bearer "+tok)
	rec := httptest.NewRecorder()
	e.app.Handler.ServeHTTP(rec, req)
	if rec.Code != 400 {
		t.Errorf("text/plain body accepted: %d", rec.Code)
	}
}

func TestReportReplaceAndAccess(t *testing.T) {
	e := newEnv(t)
	ctx := context.Background()
	g := e.group("G")
	id, tok := e.enroll(g, "Ravi")
	today := start.Format(time.DateOnly)
	yesterday := start.AddDate(0, 0, -1).Format(time.DateOnly)

	rec := e.do("POST", "/api/v1/report", report(day(yesterday, `"maths":30`, 1), day(today, `"maths":10,"science":5`, 2)), bearer(tok)...)
	if rec.Code != 200 || strings.TrimSpace(rec.Body.String()) != `{"accepted_days":2,"features":["site_requests","classroom"],"report_interval_hours":6}` {
		t.Fatalf("first report: %d %s", rec.Code, rec.Body)
	}
	// Sending today again replaces it, including dropping a subject.
	rec = e.do("POST", "/api/v1/report", report(day(today, `"maths":25`, 4)), bearer(tok)...)
	if rec.Code != 200 {
		t.Fatalf("second report: %d %s", rec.Code, rec.Body)
	}
	days, err := e.st.DailyTotals(ctx, store.Scope{DeviceID: id}, yesterday, today)
	if err != nil {
		t.Fatal(err)
	}
	if len(days) != 2 || days[0].Date != today || days[0].Total != 25 || days[0].Blocked != 4 ||
		days[0].Minutes["science"] != 0 || days[1].Total != 30 || days[1].Blocked != 1 {
		t.Fatalf("replace semantics broken: %+v", days)
	}
	dev, _ := e.st.Device(ctx, id)
	if !dev.LastReportAt.Equal(start) {
		t.Errorf("last report time %v", dev.LastReportAt)
	}

	for name, hdr := range map[string][]string{
		"no header":     nil,
		"unknown token": bearer(auth.NewToken()),
		"basic auth":    {"Authorization", "Basic " + tok},
		"short token":   bearer("abc"),
	} {
		rec := e.do("POST", "/api/v1/report", report(day(today, ``, 0)), hdr...)
		if rec.Code != 401 || errorCode(t, rec) != "unauthorized" {
			t.Errorf("%s: %d %s", name, rec.Code, rec.Body)
		}
	}

	// Removing the device on the dashboard revokes the token and its data.
	if err := e.st.DeleteDevice(ctx, id); err != nil {
		t.Fatal(err)
	}
	if rec := e.do("POST", "/api/v1/report", report(day(today, ``, 0)), bearer(tok)...); rec.Code != 401 {
		t.Fatalf("report after removal: %d", rec.Code)
	}
	if totals, _ := e.st.SubjectTotals(ctx, store.Scope{GroupID: g}, yesterday, today); len(totals) != 0 {
		t.Fatalf("data survived device removal: %v", totals)
	}
}

func TestReportRateLimit(t *testing.T) {
	e := newEnv(t)
	_, tok := e.enroll(e.group("G"), "Ravi")
	body := report(day(start.Format(time.DateOnly), `"maths":1`, 0))
	for i := 1; i <= 60; i++ {
		if rec := e.do("POST", "/api/v1/report", body, bearer(tok)...); rec.Code != 200 {
			t.Fatalf("report %d: %d", i, rec.Code)
		}
	}
	rec := e.do("POST", "/api/v1/report", body, bearer(tok)...)
	if rec.Code != 429 || errorCode(t, rec) != "rate_limited" {
		t.Fatalf("61st report: %d %s", rec.Code, rec.Body)
	}
	// Another device has its own budget.
	_, tok2 := e.enroll(e.group("H"), "Asha")
	if rec := e.do("POST", "/api/v1/report", body, bearer(tok2)...); rec.Code != 200 {
		t.Fatalf("other device: %d", rec.Code)
	}
	e.advance(time.Hour + time.Second)
	if rec := e.do("POST", "/api/v1/report", body, bearer(tok)...); rec.Code != 200 {
		t.Fatalf("after an hour: %d", rec.Code)
	}
}

func TestUnenroll(t *testing.T) {
	e := newEnv(t)
	id, tok := e.enroll(e.group("G"), "Ravi")
	e.do("POST", "/api/v1/report", report(day(start.Format(time.DateOnly), `"maths":5`, 0)), bearer(tok)...)
	rec := e.do("POST", "/api/v1/unenroll", "", bearer(tok)...)
	if rec.Code != 204 || rec.Body.Len() != 0 {
		t.Fatalf("unenroll: %d %q", rec.Code, rec.Body)
	}
	if _, err := e.st.Device(context.Background(), id); err != store.ErrNotFound {
		t.Fatalf("device still stored: %v", err)
	}
	if rec := e.do("POST", "/api/v1/unenroll", "", bearer(tok)...); rec.Code != 401 {
		t.Fatalf("second unenroll: %d", rec.Code)
	}
	if rec := e.do("POST", "/api/v1/report", report(day(start.Format(time.DateOnly), ``, 0)), bearer(tok)...); rec.Code != 401 {
		t.Fatalf("report after unenroll: %d", rec.Code)
	}
}

func TestAPIMisc(t *testing.T) {
	e := newEnv(t)
	if rec := e.do("GET", "/healthz", ""); rec.Code != 200 {
		t.Errorf("healthz: %d", rec.Code)
	}
	if rec := e.do("GET", "/api/v1/enroll", ""); rec.Code != 405 {
		t.Errorf("GET enroll: %d", rec.Code)
	}
	if rec := e.do("POST", "/api/v2/enroll", "{}"); rec.Code != 404 || errorCode(t, rec) != "not_found" {
		t.Errorf("unknown API path: %d %s", rec.Code, rec.Body)
	}
	rec := e.do("GET", "/login", "")
	for h, want := range map[string]string{
		"X-Content-Type-Options": "nosniff",
		"Referrer-Policy":        "no-referrer",
		"X-Frame-Options":        "DENY",
	} {
		if got := rec.Header().Get(h); got != want {
			t.Errorf("%s = %q", h, got)
		}
	}
	if csp := rec.Header().Get("Content-Security-Policy"); !strings.Contains(csp, "frame-ancestors 'none'") || strings.Contains(csp, "unsafe-inline") {
		t.Errorf("CSP %q", csp)
	}
	if rec.Header().Get("Strict-Transport-Security") != "" {
		t.Error("HSTS sent over plain HTTP")
	}
}

// --- dashboard ---

type browser struct {
	t   *testing.T
	srv *httptest.Server
	c   *http.Client
}

func (e *env) browser() *browser {
	srv := httptest.NewServer(e.app.Handler)
	e.t.Cleanup(srv.Close)
	jar, _ := cookiejar.New(nil)
	return &browser{t: e.t, srv: srv, c: &http.Client{Jar: jar, CheckRedirect: func(*http.Request, []*http.Request) error {
		return http.ErrUseLastResponse
	}}}
}

var csrfRe = regexp.MustCompile(`name="csrf" value="([^"]+)"`)

func (b *browser) get(path string) (int, string, http.Header) {
	b.t.Helper()
	resp, err := b.c.Get(b.srv.URL + path)
	if err != nil {
		b.t.Fatal(err)
	}
	defer resp.Body.Close()
	body, _ := io.ReadAll(resp.Body)
	return resp.StatusCode, string(body), resp.Header
}

func (b *browser) post(path string, form url.Values) (int, string, http.Header) {
	b.t.Helper()
	resp, err := b.c.PostForm(b.srv.URL+path, form)
	if err != nil {
		b.t.Fatal(err)
	}
	defer resp.Body.Close()
	body, _ := io.ReadAll(resp.Body)
	return resp.StatusCode, string(body), resp.Header
}

// csrf fetches path and returns the form token on it.
func (b *browser) csrf(path string) string {
	b.t.Helper()
	_, body, _ := b.get(path)
	m := csrfRe.FindStringSubmatch(body)
	if m == nil {
		b.t.Fatalf("no CSRF token on %s", path)
	}
	return m[1]
}

func (e *env) user(email, pw string, role store.Role) int64 {
	h, err := auth.HashPassword(pw)
	if err != nil {
		e.t.Fatal(err)
	}
	id, err := e.st.CreateUser(context.Background(), email, h, role, e.clock())
	if err != nil {
		e.t.Fatal(err)
	}
	return id
}

func (b *browser) login(email, pw string) int {
	b.t.Helper()
	tok := b.csrf("/login")
	code, _, _ := b.post("/login", url.Values{"csrf": {tok}, "email": {email}, "password": {pw}, "next": {"/groups"}})
	return code
}

func TestFirstRunSetup(t *testing.T) {
	e := newEnv(t)
	e.app.Web.SetSetupToken("setup-secret-token")
	b := e.browser()
	if code, _, _ := b.get("/setup?token=wrong"); code != 403 {
		t.Fatalf("wrong setup token: %d", code)
	}
	tok := b.csrf("/setup?token=setup-secret-token")
	form := url.Values{"csrf": {tok}, "token": {"setup-secret-token"}, "email": {"Admin@School.Example"},
		"password": {"a long passphrase"}, "confirm": {"a long passphrase"}, "server_name": {"Sunrise"}}
	if code, _, h := b.post("/setup", form); code != 303 || !strings.HasPrefix(h.Get("Location"), "/groups") {
		t.Fatalf("setup: %d %v", code, h)
	}
	u, err := e.st.UserByEmail(context.Background(), "admin@school.example")
	if err != nil || u.Role != store.RoleAdmin {
		t.Fatalf("admin not created: %+v %v", u, err)
	}
	if code, body, _ := b.get("/groups"); code != 200 || !strings.Contains(body, "Sunrise") {
		t.Fatalf("not signed in after setup: %d", code)
	}
	// The token is single-use.
	if code, _, h := b.post("/setup", form); code != 403 {
		t.Fatalf("second setup: %d %v", code, h)
	}
	if code, _, _ := b.get("/setup?token=setup-secret-token"); code != 303 {
		t.Fatalf("setup page after setup: %d", code)
	}
	if n, _ := e.st.CountAdmins(context.Background()); n != 1 {
		t.Fatalf("%d admins", n)
	}
}

func TestLoginAndCSRF(t *testing.T) {
	e := newEnv(t)
	e.user("admin@example.org", "a long passphrase", store.RoleAdmin)
	b := e.browser()

	if code, _, h := b.get("/groups"); code != 303 || !strings.HasPrefix(h.Get("Location"), "/login") {
		t.Fatalf("anonymous /groups: %d", code)
	}
	if code := b.login("admin@example.org", "wrong password!"); code != 401 {
		t.Fatalf("wrong password: %d", code)
	}
	// Login form without the CSRF token is refused.
	if code, _, _ := b.post("/login", url.Values{"email": {"admin@example.org"}, "password": {"a long passphrase"}}); code != 403 {
		t.Fatalf("login without CSRF: %d", code)
	}
	if code := b.login("ADMIN@example.org", "a long passphrase"); code != 303 {
		t.Fatalf("login: %d", code)
	}
	if code, _, _ := b.get("/groups"); code != 200 {
		t.Fatalf("groups after login: %d", code)
	}
	// Authenticated POSTs need the session's CSRF token.
	for name, form := range map[string]url.Values{
		"missing": {"name": {"Class 8"}},
		"wrong":   {"name": {"Class 8"}, "csrf": {auth.NewToken()}},
	} {
		if code, _, _ := b.post("/groups", form); code != 403 {
			t.Errorf("%s CSRF token: %d", name, code)
		}
	}
	gs, _ := e.st.ListGroups(context.Background(), 0)
	if len(gs) != 0 {
		t.Fatal("group created without a valid CSRF token")
	}
	tok := b.csrf("/groups")
	if code, _, _ := b.post("/groups", url.Values{"name": {"Class 8"}, "csrf": {tok}}); code != 303 {
		t.Fatalf("create group: %d", code)
	}
	// A cross-site form post is refused even with a valid token.
	req, _ := http.NewRequest("POST", b.srv.URL+"/groups", strings.NewReader(url.Values{"name": {"X"}, "csrf": {tok}}.Encode()))
	req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	req.Header.Set("Sec-Fetch-Site", "cross-site")
	resp, err := b.c.Do(req)
	if err != nil {
		t.Fatal(err)
	}
	resp.Body.Close()
	if resp.StatusCode != 403 {
		t.Fatalf("cross-site post: %d", resp.StatusCode)
	}
	// Sign out ends the session server-side.
	tok = b.csrf("/groups")
	b.post("/logout", url.Values{"csrf": {tok}})
	if code, _, _ := b.get("/groups"); code != 303 {
		t.Fatalf("still signed in after logout: %d", code)
	}
}

func TestLoginRateLimit(t *testing.T) {
	e := newEnv(t)
	e.user("admin@example.org", "a long passphrase", store.RoleAdmin)
	b := e.browser()
	for i := 0; i < 5; i++ {
		if code := b.login("admin@example.org", "nope nope nope"); code != 401 {
			t.Fatalf("attempt %d: %d", i, code)
		}
	}
	if code := b.login("admin@example.org", "a long passphrase"); code != 429 {
		t.Fatalf("right password while locked: %d", code)
	}
	e.advance(16 * time.Minute)
	if code := b.login("admin@example.org", "a long passphrase"); code != 303 {
		t.Fatalf("after backoff: %d", code)
	}
}

func TestSessionExpiry(t *testing.T) {
	e := newEnv(t)
	e.user("admin@example.org", "a long passphrase", store.RoleAdmin)
	b := e.browser()
	b.login("admin@example.org", "a long passphrase")

	// Activity keeps the session alive past the idle limit...
	for i := 0; i < 3; i++ {
		e.advance(11 * time.Hour)
		if code, _, _ := b.get("/groups"); code != 200 {
			t.Fatalf("active session expired after %d checks", i+1)
		}
	}
	// ...but not when idle.
	e.advance(12*time.Hour + time.Minute)
	if code, _, _ := b.get("/groups"); code != 303 {
		t.Fatalf("idle session still valid: %d", code)
	}

	// The absolute limit applies even to an active session.
	b.login("admin@example.org", "a long passphrase")
	for elapsed := time.Duration(0); elapsed < 7*24*time.Hour; elapsed += 10 * time.Hour {
		e.advance(10 * time.Hour)
		code, _, _ := b.get("/groups")
		if elapsed+10*time.Hour > 7*24*time.Hour {
			if code != 303 {
				t.Fatalf("session older than 7 days still valid")
			}
		} else if code != 200 {
			t.Fatalf("session expired early after %v", elapsed+10*time.Hour)
		}
	}
}

func TestViewerAccess(t *testing.T) {
	e := newEnv(t)
	ctx := context.Background()
	mine, other := e.group("Sharma family"), e.group("Class 9 A")
	e.user("admin@example.org", "a long passphrase", store.RoleAdmin)
	uid := e.user("parent@example.org", "a long passphrase", store.RoleViewer)
	if err := e.st.AddMember(ctx, mine, uid); err != nil {
		t.Fatal(err)
	}
	dev, _ := e.enroll(other, "Kabir")
	b := e.browser()
	b.login("parent@example.org", "a long passphrase")
	for path, want := range map[string]int{
		fmt.Sprintf("/groups/%d", mine):             200,
		fmt.Sprintf("/groups/%d/export.csv", mine):  200,
		fmt.Sprintf("/groups/%d", other):            404,
		fmt.Sprintf("/groups/%d/export.csv", other): 404,
		"/devices/" + dev:                           404,
		fmt.Sprintf("/groups/%d/pairing", mine):     403,
		"/users":                                    403,
		"/settings":                                 403,
		"/audit":                                    403,
		"/account":                                  200,
	} {
		if code, _, _ := b.get(path); code != want {
			t.Errorf("GET %s: %d, want %d", path, code, want)
		}
	}
	_, body, _ := b.get("/groups")
	if strings.Contains(body, "Class 9 A") || !strings.Contains(body, "Sharma family") {
		t.Error("viewer's group list is wrong")
	}
}

func TestExportCSV(t *testing.T) {
	e := newEnv(t)
	g := e.group("G")
	e.user("admin@example.org", "a long passphrase", store.RoleAdmin)
	_, tok := e.enroll(g, "=HYPERLINK(1)")
	today := start.Format(time.DateOnly)
	e.do("POST", "/api/v1/report", report(day(today, `"maths":10,"science":5`, 2)), bearer(tok)...)
	b := e.browser()
	b.login("admin@example.org", "a long passphrase")
	code, body, h := b.get(fmt.Sprintf("/groups/%d/export.csv", g))
	if code != 200 || !strings.HasPrefix(h.Get("Content-Type"), "text/csv") {
		t.Fatalf("export: %d %v", code, h)
	}
	want := "date,device_nickname,subject,minutes,blocked_count\n" +
		today + ",'=HYPERLINK(1),maths,10,2\n" +
		today + ",'=HYPERLINK(1),science,5,2\n"
	if body != want {
		t.Fatalf("CSV:\n%s\nwant:\n%s", body, want)
	}
}

func TestDashboardPagesRender(t *testing.T) {
	e := newEnv(t)
	g := e.group("Class 8 B")
	e.user("admin@example.org", "a long passphrase", store.RoleAdmin)
	dev, tok := e.enroll(g, "Ravi")
	e.do("POST", "/api/v1/report", report(day(start.Format(time.DateOnly), `"maths":10`, 1)), bearer(tok)...)
	b := e.browser()
	b.login("admin@example.org", "a long passphrase")
	for _, lang := range []string{"en", "hi"} {
		b.get("/lang/" + lang + "?next=/")
		for _, p := range []string{"/groups", fmt.Sprintf("/groups/%d", g), fmt.Sprintf("/groups/%d?range=30", g),
			fmt.Sprintf("/groups/%d/pairing", g), fmt.Sprintf("/groups/%d/weekly", g), "/devices/" + dev, "/users", "/settings", "/audit", "/account"} {
			code, body, _ := b.get(p)
			if code != 200 {
				t.Errorf("%s %s: %d", lang, p, code)
			}
			if strings.Contains(body, "audit.a.") || regexp.MustCompile(`>[a-z]+\.[a-z_.]+<`).MatchString(body) {
				t.Errorf("%s %s shows an untranslated key", lang, p)
			}
		}
	}
	// Pairing code creation shows a code that enrolls.
	tok2 := b.csrf(fmt.Sprintf("/groups/%d/pairing", g))
	_, body, _ := b.post(fmt.Sprintf("/groups/%d/pairing", g), url.Values{"csrf": {tok2}, "nickname": {"Asha"}})
	m := regexp.MustCompile(`id="newcode">([A-Z0-9-]{9})<`).FindStringSubmatch(body)
	if m == nil {
		t.Fatal("no code shown")
	}
	if rec := e.do("POST", "/api/v1/enroll", enrollBody(m[1])); rec.Code != 201 {
		t.Fatalf("enroll with dashboard code: %d", rec.Code)
	}
}

func TestRetention(t *testing.T) {
	e := newEnv(t)
	ctx := context.Background()
	id, _ := e.enroll(e.group("G"), "Ravi")
	var days []store.Day
	for _, off := range []int{0, -30, -399, -400, -401, -500} {
		days = append(days, store.Day{Date: start.AddDate(0, 0, off).Format(time.DateOnly), Minutes: map[string]int{"maths": 5}, Blocked: 1})
	}
	if err := e.st.ReplaceDays(ctx, id, days, start); err != nil {
		t.Fatal(err)
	}
	e.st.CreateSession(ctx, auth.HashToken("old"), e.user("a@example.org", "a long passphrase", store.RoleAdmin), "x", start.Add(-13*time.Hour))
	e.code(e.group("H"), "expired", -time.Minute)
	e.st.AddAudit(ctx, store.AuditEntry{At: start.AddDate(0, 0, -401), Action: "group.create"})

	log := slog.New(slog.NewTextHandler(io.Discard, nil))
	if err := Retention(ctx, e.st, log, start); err != nil {
		t.Fatal(err)
	}
	got, _ := e.st.DailyTotals(ctx, store.Scope{DeviceID: id}, "2000-01-01", "2100-01-01")
	var dates []string
	for _, d := range got {
		dates = append(dates, d.Date)
	}
	want := []string{"2026-12-18", "2026-11-18", "2025-11-14", "2025-11-13"}
	if strings.Join(dates, " ") != strings.Join(want, " ") {
		t.Fatalf("kept %v, want %v", dates, want)
	}
	if _, _, err := e.st.SessionByHash(ctx, auth.HashToken("old")); err != store.ErrNotFound {
		t.Error("idle session not purged")
	}
	if es, _ := e.st.ListAudit(ctx, 0, 100); len(es) != 1 { // the enrollment entry remains
		t.Errorf("audit entries after purge: %d", len(es))
	}

	// A shorter retention setting applies on the next run.
	s, _ := e.st.Settings(ctx)
	s.RetentionDays = 30
	e.st.SaveSettings(ctx, s)
	Retention(ctx, e.st, log, start)
	got, _ = e.st.DailyTotals(ctx, store.Scope{DeviceID: id}, "2000-01-01", "2100-01-01")
	if len(got) != 2 {
		t.Fatalf("after 30-day retention: %d days", len(got))
	}
}
