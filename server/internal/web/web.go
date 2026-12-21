// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Package web is the dashboard: server-rendered pages for admins and for
// viewers (parents and teachers) that show daily learning totals.
package web

import (
	"bytes"
	"context"
	"crypto/sha256"
	"embed"
	"encoding/hex"
	"errors"
	"fmt"
	"html/template"
	"io/fs"
	"log/slog"
	"net/http"
	"net/url"
	"path"
	"strings"
	"sync"
	"time"

	"github.com/roshanasingh4/khoj-browser/server/internal/auth"
	"github.com/roshanasingh4/khoj-browser/server/internal/ratelimit"
	"github.com/roshanasingh4/khoj-browser/server/internal/store"
)

//go:embed templates/*.html
var templateFS embed.FS

//go:embed static
var staticFS embed.FS

// Session lifetimes.
const (
	SessionIdle     = 12 * time.Hour
	SessionMaxAge   = 7 * 24 * time.Hour
	sessionTouchGap = time.Minute
	InviteTTL       = 7 * 24 * time.Hour
	PairingCodeTTL  = 24 * time.Hour
	maxFormBytes    = 16 << 10
	loginIPLimit    = 30
	loginUserLimit  = 5
	loginWindow     = 15 * time.Minute
)

// Options configure the dashboard.
type Options struct {
	Store    store.Store
	Log      *slog.Logger
	BaseURL  string // public URL, may be empty
	ClientIP func(*http.Request) string
	IsHTTPS  func(*http.Request) bool
	// SecureCookies is "auto", "true" or "false".
	SecureCookies string
	Version       string
}

// Web serves the dashboard.
type Web struct {
	opt   Options
	st    store.Store
	log   *slog.Logger
	Now   func() time.Time
	pages map[string]*template.Template

	assetVersion map[string]string

	loginIP   *ratelimit.Limiter
	loginUser *ratelimit.Limiter

	setupMu    sync.Mutex
	setupToken string
}

// New parses templates and returns the dashboard.
func New(opt Options) (*Web, error) {
	w := &Web{
		opt:          opt,
		st:           opt.Store,
		log:          opt.Log,
		Now:          time.Now,
		assetVersion: map[string]string{},
		loginIP:      ratelimit.New(loginIPLimit, loginWindow),
		loginUser:    ratelimit.New(loginUserLimit, loginWindow),
	}
	if err := fs.WalkDir(staticFS, "static", func(p string, d fs.DirEntry, err error) error {
		if err != nil || d.IsDir() {
			return err
		}
		b, err := staticFS.ReadFile(p)
		if err != nil {
			return err
		}
		sum := sha256.Sum256(b)
		w.assetVersion[strings.TrimPrefix(p, "static/")] = hex.EncodeToString(sum[:6])
		return nil
	}); err != nil {
		return nil, err
	}
	if err := w.parseTemplates(); err != nil {
		return nil, err
	}
	return w, nil
}

func (w *Web) parseTemplates() error {
	funcs := template.FuncMap{
		"asset": func(name string) string {
			return "/static/" + name + "?v=" + w.assetVersion[name]
		},
		"add1": func(i int) int { return i + 1 },
	}
	base, err := template.New("layout.html").Funcs(funcs).ParseFS(templateFS, "templates/layout.html")
	if err != nil {
		return err
	}
	names, err := fs.Glob(templateFS, "templates/*.html")
	if err != nil {
		return err
	}
	w.pages = map[string]*template.Template{}
	for _, n := range names {
		name := path.Base(n)
		if name == "layout.html" {
			continue
		}
		t, err := base.Clone()
		if err != nil {
			return err
		}
		if _, err := t.ParseFS(templateFS, n); err != nil {
			return fmt.Errorf("%s: %w", name, err)
		}
		w.pages[strings.TrimSuffix(name, ".html")] = t
	}
	return nil
}

// SetSetupToken enables the first-run setup page with token.
func (w *Web) SetSetupToken(tok string) {
	w.setupMu.Lock()
	w.setupToken = tok
	w.setupMu.Unlock()
}

func (w *Web) checkSetupToken(tok string) bool {
	w.setupMu.Lock()
	defer w.setupMu.Unlock()
	return w.setupToken != "" && auth.Equal(w.setupToken, tok)
}

// SetClock replaces the clock; for tests.
func (w *Web) SetClock(now func() time.Time) {
	w.Now = now
	w.loginIP.SetClock(now)
	w.loginUser.SetClock(now)
}

// Register adds the dashboard routes to mux.
func (w *Web) Register(mux *http.ServeMux) {
	static, _ := fs.Sub(staticFS, "static")
	fileServer := http.FileServerFS(static)
	mux.Handle("GET /static/", http.StripPrefix("/static/", http.HandlerFunc(func(rw http.ResponseWriter, r *http.Request) {
		if v := r.URL.Query().Get("v"); v != "" && v == w.assetVersion[r.URL.Path] {
			rw.Header().Set("Cache-Control", "public, max-age=31536000, immutable")
		} else {
			rw.Header().Set("Cache-Control", "public, max-age=300")
		}
		fileServer.ServeHTTP(rw, r)
	})))
	mux.HandleFunc("GET /favicon.ico", func(rw http.ResponseWriter, r *http.Request) {
		http.Redirect(rw, r, "/static/favicon.svg", http.StatusMovedPermanently)
	})

	mux.HandleFunc("GET /{$}", w.withUser(w.home))
	mux.HandleFunc("GET /lang/{lang}", w.setLang)
	mux.HandleFunc("GET /login", w.loginPage)
	mux.HandleFunc("POST /login", w.loginSubmit)
	mux.HandleFunc("POST /logout", w.withUser(w.logout))
	mux.HandleFunc("GET /setup", w.setupPage)
	mux.HandleFunc("POST /setup", w.setupSubmit)
	mux.HandleFunc("GET /invite/{token}", w.invitePage)
	mux.HandleFunc("POST /invite/{token}", w.inviteSubmit)

	mux.HandleFunc("GET /groups", w.withUser(w.groupsPage))
	mux.HandleFunc("POST /groups", w.withAdmin(w.groupCreate))
	mux.HandleFunc("GET /groups/{id}", w.withUser(w.groupPage))
	mux.HandleFunc("GET /groups/{id}/export.csv", w.withUser(w.groupExport))
	mux.HandleFunc("GET /groups/{id}/weekly", w.withUser(w.weeklyPage))
	mux.HandleFunc("POST /groups/{id}/rename", w.withAdmin(w.groupRename))
	mux.HandleFunc("POST /groups/{id}/delete", w.withAdmin(w.groupDelete))
	mux.HandleFunc("POST /groups/{id}/members", w.withAdmin(w.memberAdd))
	mux.HandleFunc("POST /groups/{id}/members/{uid}/remove", w.withAdmin(w.memberRemove))
	mux.HandleFunc("GET /groups/{id}/pairing", w.withAdmin(w.pairingPage))
	mux.HandleFunc("POST /groups/{id}/pairing", w.withAdmin(w.pairingCreate))
	mux.HandleFunc("POST /groups/{id}/pairing/{cid}/revoke", w.withAdmin(w.pairingRevoke))
	mux.HandleFunc("GET /groups/{id}/classroom", w.withUser(w.classroomPage))
	mux.HandleFunc("POST /groups/{id}/classroom/start", w.withUser(w.classStart))
	mux.HandleFunc("POST /groups/{id}/classroom/end", w.withUser(w.classEnd))
	mux.HandleFunc("POST /groups/{id}/schooltime", w.withUser(w.schoolTimeSave))

	mux.HandleFunc("GET /devices/{id}", w.withUser(w.devicePage))
	mux.HandleFunc("POST /devices/{id}/rename", w.withAdmin(w.deviceRename))
	mux.HandleFunc("POST /devices/{id}/remove", w.withAdmin(w.deviceRemove))
	mux.HandleFunc("POST /requests/{rid}/decide", w.withUser(w.decideRequest))

	mux.HandleFunc("GET /users", w.withAdmin(w.usersPage))
	mux.HandleFunc("POST /users/invite", w.withAdmin(w.inviteCreate))
	mux.HandleFunc("POST /users/invites/{iid}/revoke", w.withAdmin(w.inviteRevoke))
	mux.HandleFunc("POST /users/{uid}/role", w.withAdmin(w.userRole))
	mux.HandleFunc("POST /users/{uid}/delete", w.withAdmin(w.userDelete))

	mux.HandleFunc("GET /settings", w.withAdmin(w.settingsPage))
	mux.HandleFunc("POST /settings", w.withAdmin(w.settingsSubmit))
	mux.HandleFunc("GET /audit", w.withAdmin(w.auditPage))

	mux.HandleFunc("GET /account", w.withUser(w.accountPage))
	mux.HandleFunc("POST /account/password", w.withUser(w.accountPassword))
	mux.HandleFunc("POST /account/signout-all", w.withUser(w.accountSignoutAll))
}

// --- request context ---

type ctxKey int

const reqKey ctxKey = 0

// reqState is the per-request dashboard state.
type reqState struct {
	user      *store.User
	session   store.Session
	tokenHash []byte
	lang      string
}

func state(r *http.Request) *reqState {
	if s, ok := r.Context().Value(reqKey).(*reqState); ok {
		return s
	}
	return &reqState{}
}

// --- cookies ---

func (w *Web) secure(r *http.Request) bool {
	switch w.opt.SecureCookies {
	case "true":
		return true
	case "false":
		return false
	}
	return w.opt.IsHTTPS(r)
}

// cookieName uses the __Host- prefix when cookies are Secure, which makes
// browsers refuse the cookie unless it is Secure, host-only and Path=/.
func (w *Web) cookieName(r *http.Request, base string) string {
	if w.secure(r) {
		return "__Host-" + base
	}
	return base
}

func (w *Web) readCookie(r *http.Request, base string) string {
	if c, err := r.Cookie(w.cookieName(r, base)); err == nil {
		return c.Value
	}
	return ""
}

func (w *Web) setCookie(rw http.ResponseWriter, r *http.Request, base, value string, maxAge time.Duration) {
	c := &http.Cookie{
		Name:     w.cookieName(r, base),
		Value:    value,
		Path:     "/",
		HttpOnly: true,
		Secure:   w.secure(r),
		SameSite: http.SameSiteLaxMode,
	}
	if maxAge < 0 {
		c.MaxAge = -1
	} else if maxAge > 0 {
		c.MaxAge = int(maxAge.Seconds())
	}
	http.SetCookie(rw, c)
}

// --- sessions ---

// loadSession returns the request's valid session, or ok=false.
func (w *Web) loadSession(r *http.Request) (store.Session, store.User, []byte, bool) {
	tok := w.readCookie(r, "khoj_session")
	if tok == "" || len(tok) > 64 {
		return store.Session{}, store.User{}, nil, false
	}
	h := auth.HashToken(tok)
	se, u, err := w.st.SessionByHash(r.Context(), h)
	if err != nil {
		if !errors.Is(err, store.ErrNotFound) {
			w.log.Error("session lookup", "err", err)
		}
		return se, u, nil, false
	}
	now := w.Now()
	if now.Sub(se.LastSeenAt) > SessionIdle || now.Sub(se.CreatedAt) > SessionMaxAge {
		_ = w.st.DeleteSession(r.Context(), h)
		return se, u, nil, false
	}
	if now.Sub(se.LastSeenAt) > sessionTouchGap {
		if err := w.st.TouchSession(r.Context(), h, now); err != nil {
			w.log.Error("session touch", "err", err)
		}
	}
	return se, u, h, true
}

// startSession signs u in, replacing any session the request carried.
func (w *Web) startSession(rw http.ResponseWriter, r *http.Request, u store.User) error {
	if old := w.readCookie(r, "khoj_session"); old != "" {
		_ = w.st.DeleteSession(r.Context(), auth.HashToken(old))
	}
	tok := auth.NewToken()
	if err := w.st.CreateSession(r.Context(), auth.HashToken(tok), u.ID, auth.NewToken(), w.Now()); err != nil {
		return err
	}
	w.setCookie(rw, r, "khoj_session", tok, 0)
	return nil
}

type handler func(rw http.ResponseWriter, r *http.Request, st *reqState)

func (w *Web) withUser(h handler) http.HandlerFunc {
	return func(rw http.ResponseWriter, r *http.Request) {
		se, u, th, ok := w.loadSession(r)
		if !ok {
			next := r.URL.Path
			if r.Method != http.MethodGet {
				next = "/"
			}
			http.Redirect(rw, r, "/login?next="+url.QueryEscape(next), http.StatusSeeOther)
			return
		}
		st := &reqState{user: &u, session: se, tokenHash: th, lang: w.lang(r)}
		r = r.WithContext(context.WithValue(r.Context(), reqKey, st))
		if r.Method == http.MethodPost {
			if !w.parseForm(rw, r) || !auth.Equal(r.PostFormValue("csrf"), se.CSRF) {
				w.errorPage(rw, r, http.StatusForbidden, "err.csrf")
				return
			}
		}
		h(rw, r, st)
	}
}

func (w *Web) withAdmin(h handler) http.HandlerFunc {
	return w.withUser(func(rw http.ResponseWriter, r *http.Request, st *reqState) {
		if st.user.Role != store.RoleAdmin {
			w.errorPage(rw, r, http.StatusForbidden, "err.forbidden")
			return
		}
		h(rw, r, st)
	})
}

func (w *Web) parseForm(rw http.ResponseWriter, r *http.Request) bool {
	r.Body = http.MaxBytesReader(rw, r.Body, maxFormBytes)
	return r.ParseForm() == nil
}

// anonCSRF returns the double-submit token for forms shown before sign-in,
// setting the cookie if needed.
func (w *Web) anonCSRF(rw http.ResponseWriter, r *http.Request) string {
	if v := w.readCookie(r, "khoj_csrf"); len(v) == 43 {
		return v
	}
	v := auth.NewToken()
	w.setCookie(rw, r, "khoj_csrf", v, 0)
	return v
}

func (w *Web) checkAnonCSRF(rw http.ResponseWriter, r *http.Request) bool {
	if !w.parseForm(rw, r) {
		return false
	}
	c := w.readCookie(r, "khoj_csrf")
	return c != "" && auth.Equal(c, r.PostFormValue("csrf"))
}

// --- rendering ---

// Page is the data every template receives.
type Page struct {
	Lang       string
	Title      string
	Nav        string
	User       *store.User
	CSRF       string
	ServerName string
	Flash      string
	Error      string
	Path       string
	Version    string
	Data       any
	now        time.Time
}

// T translates key into the page language.
func (p *Page) T(key string, args ...any) string { return T(p.Lang, key, args...) }

// IsAdmin reports whether the signed-in user is an admin.
func (p *Page) IsAdmin() bool { return p.User != nil && p.User.Role == store.RoleAdmin }

// Date formats a date (time or YYYY-MM-DD string) for display.
func (p *Page) Date(v any) string { return formatDate(p.Lang, v) }

// DateTime formats a time in the server's time zone.
func (p *Page) DateTime(t time.Time) string { return formatDateTime(p.Lang, t) }

// Minutes formats a number of minutes as hours and minutes.
func (p *Page) Minutes(m int) string { return formatMinutes(p.Lang, m) }

// Subject returns a subject's display name.
func (p *Page) Subject(id string) string { return subjectName(id, p.Lang) }

// Change describes a week-on-week change in learning time.
func (p *Page) Change(c weekChange) string { return formatChange(p.Lang, c) }

// Ago formats a time relative to now.
func (p *Page) Ago(t time.Time) string { return formatAgo(p.Lang, t, p.now) }

func (w *Web) render(rw http.ResponseWriter, r *http.Request, status int, name string, p *Page) {
	t, ok := w.pages[name]
	if !ok {
		panic("unknown template " + name)
	}
	st := state(r)
	if p.Lang == "" {
		p.Lang = st.lang
		if p.Lang == "" {
			p.Lang = w.lang(r)
		}
	}
	if st.user != nil {
		p.User = st.user
		p.CSRF = st.session.CSRF
	}
	if p.ServerName == "" {
		if s, err := w.st.Settings(r.Context()); err == nil {
			p.ServerName = s.ServerName
		}
	}
	if p.Flash == "" {
		if f := r.URL.Query().Get("ok"); f != "" && hasKey("flash."+f) {
			p.Flash = "flash." + f
		}
	}
	p.now = w.Now()
	p.Path = r.URL.RequestURI()
	p.Version = w.opt.Version
	var buf bytes.Buffer
	if err := t.ExecuteTemplate(&buf, "layout.html", p); err != nil {
		w.log.Error("render", "template", name, "err", err)
		http.Error(rw, "internal error", http.StatusInternalServerError)
		return
	}
	rw.Header().Set("Content-Type", "text/html; charset=utf-8")
	rw.Header().Set("Cache-Control", "no-store")
	rw.WriteHeader(status)
	_, _ = buf.WriteTo(rw)
}

func (w *Web) errorPage(rw http.ResponseWriter, r *http.Request, status int, msgKey string) {
	w.render(rw, r, status, "error", &Page{Title: "err.title", Data: msgKey})
}

func (w *Web) notFound(rw http.ResponseWriter, r *http.Request) {
	w.errorPage(rw, r, http.StatusNotFound, "err.notfound")
}

func (w *Web) internal(rw http.ResponseWriter, r *http.Request, what string, err error) {
	w.log.Error("dashboard error", "op", what, "err", err)
	w.errorPage(rw, r, http.StatusInternalServerError, "err.internal")
}

func (w *Web) audit(r *http.Request, action, detail string) {
	actor := ""
	if u := state(r).user; u != nil {
		actor = u.Email
	}
	if err := w.st.AddAudit(r.Context(), store.AuditEntry{At: w.Now(), Actor: actor, Action: action, Detail: detail}); err != nil {
		w.log.Error("audit log write failed", "action", action, "err", err)
	}
}

func redirect(rw http.ResponseWriter, r *http.Request, to, flash string) {
	if flash != "" {
		sep := "?"
		if strings.Contains(to, "?") {
			sep = "&"
		}
		to += sep + "ok=" + url.QueryEscape(flash)
	}
	http.Redirect(rw, r, to, http.StatusSeeOther)
}

// safeNext returns next if it is a local path, else "/".
func safeNext(next string) string {
	if next == "" || !strings.HasPrefix(next, "/") || strings.HasPrefix(next, "//") || strings.ContainsAny(next, "\\\r\n") {
		return "/"
	}
	return next
}

// baseURL is the public URL of the server, for invite links and the
// address guardians type into the browser.
func (w *Web) baseURL(r *http.Request) string {
	if w.opt.BaseURL != "" {
		return w.opt.BaseURL
	}
	scheme := "http"
	if w.opt.IsHTTPS(r) {
		scheme = "https"
	}
	return scheme + "://" + r.Host
}

func withState(ctx context.Context, st *reqState) context.Context {
	return context.WithValue(ctx, reqKey, st)
}
