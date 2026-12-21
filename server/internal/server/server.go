// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Package server wires the device API and the dashboard into one HTTP
// server, with security headers, logging, the daily retention job and
// graceful shutdown.
package server

import (
	"context"
	"crypto/tls"
	"errors"
	"fmt"
	"log/slog"
	"net"
	"net/http"
	"strings"
	"time"

	"github.com/roshanasingh4/khoj-browser/server/internal/api"
	"github.com/roshanasingh4/khoj-browser/server/internal/auth"
	"github.com/roshanasingh4/khoj-browser/server/internal/clientip"
	"github.com/roshanasingh4/khoj-browser/server/internal/config"
	"github.com/roshanasingh4/khoj-browser/server/internal/store"
	"github.com/roshanasingh4/khoj-browser/server/internal/web"
)

// App is the assembled server.
type App struct {
	Handler http.Handler
	API     *api.API
	Web     *web.Web
	Store   store.Store
	Log     *slog.Logger
	IP      *clientip.Resolver
}

// New builds the HTTP handler for cfg on st.
func New(cfg config.Config, st store.Store, log *slog.Logger, version string) (*App, error) {
	ip, err := clientip.New(cfg.TrustedProxies)
	if err != nil {
		return nil, err
	}
	a := api.New(st, log, ip.IP)
	w, err := web.New(web.Options{
		Store:         st,
		Log:           log,
		BaseURL:       cfg.BaseURL,
		ClientIP:      ip.IP,
		IsHTTPS:       ip.IsHTTPS,
		SecureCookies: cfg.SecureCookies,
		Version:       version,
	})
	if err != nil {
		return nil, err
	}
	mux := http.NewServeMux()
	a.Register(mux)
	w.Register(mux)
	app := &App{API: a, Web: w, Store: st, Log: log, IP: ip}
	app.Handler = app.middleware(mux)
	return app, nil
}

// SetClock replaces the clock everywhere; for tests.
func (app *App) SetClock(now func() time.Time) {
	app.API.SetClock(now)
	app.Web.SetClock(now)
}

const csp = "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; " +
	"form-action 'self'; base-uri 'none'; frame-ancestors 'none'"

type statusWriter struct {
	http.ResponseWriter
	status int
}

func (s *statusWriter) WriteHeader(code int) {
	if s.status == 0 {
		s.status = code
	}
	s.ResponseWriter.WriteHeader(code)
}

func (s *statusWriter) Write(b []byte) (int, error) {
	if s.status == 0 {
		s.status = http.StatusOK
	}
	return s.ResponseWriter.Write(b)
}

func (s *statusWriter) Unwrap() http.ResponseWriter { return s.ResponseWriter }

func (app *App) middleware(next http.Handler) http.Handler {
	cop := http.NewCrossOriginProtection()
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		start := time.Now()
		h := w.Header()
		h.Set("Content-Security-Policy", csp)
		h.Set("X-Content-Type-Options", "nosniff")
		h.Set("Referrer-Policy", "no-referrer")
		h.Set("X-Frame-Options", "DENY")
		h.Set("Cross-Origin-Opener-Policy", "same-origin")
		h.Set("Cross-Origin-Resource-Policy", "same-origin")
		h.Set("Permissions-Policy", "camera=(), microphone=(), geolocation=(), payment=(), usb=()")
		if app.IP.IsHTTPS(r) {
			h.Set("Strict-Transport-Security", "max-age=31536000")
		}
		sw := &statusWriter{ResponseWriter: w}
		// Browsers' cross-site form posts are refused on dashboard routes
		// (in addition to per-form CSRF tokens). The device API is called
		// by the Khoj browser itself, not by web pages, and uses bearer
		// tokens, so it is exempt.
		if !strings.HasPrefix(r.URL.Path, "/api/") {
			if err := cop.Check(r); err != nil {
				http.Error(sw, "cross-origin request refused", http.StatusForbidden)
				app.logRequest(r, sw.status, start)
				return
			}
		}
		next.ServeHTTP(sw, r)
		app.logRequest(r, sw.status, start)
	})
}

// logRequest logs the route pattern, never the raw path or query, so
// invitation and setup tokens do not reach the log.
func (app *App) logRequest(r *http.Request, status int, start time.Time) {
	route := r.Pattern
	if route == "" {
		route = "unmatched"
	}
	// Browsers ask /api/v1/classroom about once a minute in school time;
	// like health checks, those requests are logged at debug level only.
	lvl := slog.LevelDebug
	if status >= 500 {
		lvl = slog.LevelError
	} else if r.URL.Path != "/healthz" && r.URL.Path != "/api/v1/classroom" && !strings.HasPrefix(r.URL.Path, "/static/") {
		lvl = slog.LevelInfo
	}
	app.Log.Log(r.Context(), lvl, "request", "method", r.Method, "route", route, "status", status,
		"ms", time.Since(start).Milliseconds())
}

// Retention runs the purge once.
func Retention(ctx context.Context, st store.Store, log *slog.Logger, now time.Time) error {
	s, err := st.Settings(ctx)
	if err != nil {
		return err
	}
	ps, err := st.Purge(ctx, now, s.RetentionDays, web.SessionIdle, web.SessionMaxAge)
	if err != nil {
		return err
	}
	log.Info("retention job finished", "retention_days", s.RetentionDays, "days_deleted", ps.Days,
		"sessions_deleted", ps.Sessions, "codes_deleted", ps.Codes, "invites_deleted", ps.Invites, "audit_deleted", ps.Audit,
		"requests_deleted", ps.Requests, "class_sessions_deleted", ps.Classes)
	return nil
}

func (app *App) retentionLoop(ctx context.Context) {
	timer := time.NewTimer(time.Minute)
	defer timer.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case <-timer.C:
			if err := Retention(ctx, app.Store, app.Log, time.Now()); err != nil && ctx.Err() == nil {
				app.Log.Error("retention job failed", "err", err)
			}
			timer.Reset(24 * time.Hour)
		}
	}
}

// localURL is where an operator on the server machine can reach it.
func localURL(cfg config.Config) string {
	if cfg.BaseURL != "" {
		return cfg.BaseURL
	}
	host, port, err := net.SplitHostPort(cfg.Listen)
	if err != nil {
		return "http://localhost:8080"
	}
	if host == "" || host == "0.0.0.0" || host == "::" {
		host = "localhost"
	}
	scheme := "http"
	if cfg.TLS() {
		scheme = "https"
	}
	return scheme + "://" + net.JoinHostPort(host, port)
}

// Run serves until ctx is cancelled, then shuts down gracefully.
func Run(ctx context.Context, cfg config.Config, st store.Store, log *slog.Logger, version string) error {
	app, err := New(cfg, st, log, version)
	if err != nil {
		return err
	}
	admins, err := st.CountAdmins(ctx)
	if err != nil {
		return err
	}
	if admins == 0 {
		tok := auth.NewToken()
		app.Web.SetSetupToken(tok)
		// The one secret this server ever logs, on purpose: it is the only
		// way to reach first-run setup, and it stops working once used.
		log.Warn("no admin account yet: open this one-time link to create one (or run 'khoj-server admin create')",
			"setup_url", localURL(cfg)+"/setup?token="+tok)
	}
	srv := &http.Server{
		Addr:              cfg.Listen,
		Handler:           app.Handler,
		ReadHeaderTimeout: 10 * time.Second,
		ReadTimeout:       30 * time.Second,
		WriteTimeout:      60 * time.Second,
		IdleTimeout:       120 * time.Second,
		MaxHeaderBytes:    32 << 10,
		ErrorLog:          slog.NewLogLogger(log.Handler(), slog.LevelWarn),
		TLSConfig:         &tls.Config{MinVersion: tls.VersionTLS12},
	}
	ln, err := net.Listen("tcp", cfg.Listen)
	if err != nil {
		return err
	}
	jobCtx, stopJobs := context.WithCancel(context.Background())
	defer stopJobs()
	go app.retentionLoop(jobCtx)

	errc := make(chan error, 1)
	go func() {
		log.Info("khoj-server listening", "addr", ln.Addr().String(), "tls", cfg.TLS(), "version", version)
		if cfg.TLS() {
			errc <- srv.ServeTLS(ln, cfg.TLSCert, cfg.TLSKey)
		} else {
			errc <- srv.Serve(ln)
		}
	}()
	select {
	case err := <-errc:
		if !errors.Is(err, http.ErrServerClosed) {
			return fmt.Errorf("serve: %w", err)
		}
		return nil
	case <-ctx.Done():
	}
	log.Info("shutting down")
	stopJobs()
	shCtx, cancel := context.WithTimeout(context.Background(), 20*time.Second)
	defer cancel()
	if err := srv.Shutdown(shCtx); err != nil {
		return fmt.Errorf("shutdown: %w", err)
	}
	return nil
}
