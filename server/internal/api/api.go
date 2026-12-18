// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Package api implements the device API in docs/dashboard-protocol.md:
// enrollment with a pairing code, daily-total reports and unlinking.
package api

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"log/slog"
	"mime"
	"net/http"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"

	"github.com/roshanasingh4/khoj-browser/server/internal/auth"
	"github.com/roshanasingh4/khoj-browser/server/internal/ratelimit"
	"github.com/roshanasingh4/khoj-browser/server/internal/store"
	"github.com/roshanasingh4/khoj-browser/server/internal/subjects"
)

// Protocol limits.
const (
	MaxBodyBytes      = 64 << 10
	MaxDeviceNameLen  = 64
	MaxVersionLen     = 32
	MaxDaysPerReport  = 31
	MaxMinutes        = 1440
	MaxBlocked        = 100000
	MaxPastDays       = 60
	FutureSlackDays   = 1
	EnrollLimit       = 10
	EnrollWindow      = 15 * time.Minute
	ReportLimit       = 60
	ReportWindow      = time.Hour
	SchemaVersion     = 1
	PairingCodeTTL    = 24 * time.Hour
	deviceTokenLength = 43
)

// Error codes.
const (
	errBadRequest   = "bad_request"
	errCodeInvalid  = "code_invalid"
	errRateLimited  = "rate_limited"
	errUnauthorized = "unauthorized"
	errNotFound     = "not_found"
	errInternal     = "internal_error"
)

// API serves /api/v1/ and /healthz.
type API struct {
	Store    store.Store
	Log      *slog.Logger
	Now      func() time.Time
	ClientIP func(*http.Request) string

	enrollLimit *ratelimit.Limiter
	reportLimit *ratelimit.Limiter
}

// New returns an API with protocol rate limits.
func New(st store.Store, log *slog.Logger, clientIP func(*http.Request) string) *API {
	return &API{
		Store:       st,
		Log:         log,
		Now:         time.Now,
		ClientIP:    clientIP,
		enrollLimit: ratelimit.New(EnrollLimit, EnrollWindow),
		reportLimit: ratelimit.New(ReportLimit, ReportWindow),
	}
}

// SetClock replaces the clock, including the rate limiters'; for tests.
func (a *API) SetClock(now func() time.Time) {
	a.Now = now
	a.enrollLimit.SetClock(now)
	a.reportLimit.SetClock(now)
}

// Register adds the API routes to mux.
func (a *API) Register(mux *http.ServeMux) {
	mux.HandleFunc("POST /api/v1/enroll", a.enroll)
	mux.HandleFunc("POST /api/v1/report", a.report)
	mux.HandleFunc("POST /api/v1/unenroll", a.unenroll)
	mux.HandleFunc("/api/", func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/api/v1/enroll", "/api/v1/report", "/api/v1/unenroll":
			w.Header().Set("Allow", http.MethodPost)
			writeError(w, http.StatusMethodNotAllowed, "method_not_allowed")
		default:
			writeError(w, http.StatusNotFound, errNotFound)
		}
	})
	mux.HandleFunc("GET /healthz", a.healthz)
}

func writeJSON(w http.ResponseWriter, status int, v any) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.Header().Set("Cache-Control", "no-store")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(v)
}

func writeError(w http.ResponseWriter, status int, code string) {
	writeJSON(w, status, map[string]string{"error": code})
}

// decode reads a JSON body of at most MaxBodyBytes into v.
func decode(w http.ResponseWriter, r *http.Request, v any) error {
	if ct := r.Header.Get("Content-Type"); ct != "" {
		mt, _, err := mime.ParseMediaType(ct)
		if err != nil || mt != "application/json" {
			return errors.New("content type is not application/json")
		}
	}
	body, err := io.ReadAll(http.MaxBytesReader(w, r.Body, MaxBodyBytes))
	if err != nil {
		return err
	}
	if !utf8.Valid(body) {
		return errors.New("body is not UTF-8")
	}
	dec := json.NewDecoder(bytes.NewReader(body))
	if err := dec.Decode(v); err != nil {
		return err
	}
	if dec.More() {
		return errors.New("trailing data after JSON value")
	}
	return nil
}

func (a *API) audit(ctx context.Context, action, detail string) {
	if err := a.Store.AddAudit(ctx, store.AuditEntry{At: a.Now(), Action: action, Detail: detail}); err != nil {
		a.Log.Error("audit log write failed", "action", action, "err", err)
	}
}

type enrollRequest struct {
	PairingCode string `json:"pairing_code"`
	DeviceName  string `json:"device_name"`
	Platform    string `json:"platform"`
	KhojVersion string `json:"khoj_version"`
}

type enrollResponse struct {
	DeviceID            string `json:"device_id"`
	DeviceToken         string `json:"device_token"`
	ServerName          string `json:"server_name"`
	ReportIntervalHours int    `json:"report_interval_hours"`
}

var platforms = map[string]bool{"windows": true, "macos": true, "linux": true, "android": true}

// ValidDeviceName reports whether s is 1 to 64 printable characters.
func ValidDeviceName(s string) bool {
	n := utf8.RuneCountInString(s)
	if n < 1 || n > MaxDeviceNameLen || strings.TrimSpace(s) == "" {
		return false
	}
	for _, r := range s {
		if !unicode.IsPrint(r) && r != ' ' {
			return false
		}
	}
	return true
}

func validVersion(s string) bool {
	if s == "" || len(s) > MaxVersionLen {
		return false
	}
	for _, r := range s {
		ok := r >= '0' && r <= '9' || r >= 'a' && r <= 'z' || r >= 'A' && r <= 'Z' || strings.ContainsRune(".-+_", r)
		if !ok {
			return false
		}
	}
	return true
}

func (a *API) enroll(w http.ResponseWriter, r *http.Request) {
	if !a.enrollLimit.Allow(a.ClientIP(r)) {
		w.Header().Set("Retry-After", fmt.Sprint(int(EnrollWindow.Seconds())))
		writeError(w, http.StatusTooManyRequests, errRateLimited)
		return
	}
	var req enrollRequest
	if err := decode(w, r, &req); err != nil {
		writeError(w, http.StatusBadRequest, errBadRequest)
		return
	}
	if req.PairingCode == "" || !ValidDeviceName(req.DeviceName) || !platforms[req.Platform] || !validVersion(req.KhojVersion) {
		writeError(w, http.StatusBadRequest, errBadRequest)
		return
	}
	code, ok := auth.NormalizePairingCode(req.PairingCode)
	if !ok {
		writeError(w, http.StatusNotFound, errCodeInvalid)
		return
	}
	ctx := r.Context()
	settings, err := a.Store.Settings(ctx)
	if err != nil {
		a.internal(w, "read settings", err)
		return
	}
	token := auth.NewToken()
	dev, err := a.Store.Enroll(ctx, auth.HashToken(code), auth.HashToken(token), store.Device{
		ID:          auth.NewUUID(),
		DeviceName:  strings.TrimSpace(req.DeviceName),
		Platform:    req.Platform,
		KhojVersion: req.KhojVersion,
	}, a.Now())
	if errors.Is(err, store.ErrNotFound) {
		writeError(w, http.StatusNotFound, errCodeInvalid)
		return
	}
	if err != nil {
		a.internal(w, "enroll", err)
		return
	}
	a.Log.Info("device enrolled", "device", dev.ID, "group", dev.GroupID)
	a.audit(ctx, "device.enroll", fmt.Sprintf("%s (%s, %s)", dev.Nickname, dev.Platform, dev.KhojVersion))
	writeJSON(w, http.StatusCreated, enrollResponse{
		DeviceID:            dev.ID,
		DeviceToken:         token,
		ServerName:          settings.ServerName,
		ReportIntervalHours: settings.ReportIntervalHours,
	})
}

// authDevice returns the device named by the bearer token, or writes 401.
func (a *API) authDevice(w http.ResponseWriter, r *http.Request) (store.Device, bool) {
	h := r.Header.Get("Authorization")
	scheme, tok, ok := strings.Cut(h, " ")
	tok = strings.TrimSpace(tok)
	if !ok || !strings.EqualFold(scheme, "Bearer") || len(tok) != deviceTokenLength {
		w.Header().Set("WWW-Authenticate", `Bearer realm="khoj"`)
		writeError(w, http.StatusUnauthorized, errUnauthorized)
		return store.Device{}, false
	}
	dev, err := a.Store.DeviceByTokenHash(r.Context(), auth.HashToken(tok))
	if errors.Is(err, store.ErrNotFound) {
		w.Header().Set("WWW-Authenticate", `Bearer realm="khoj", error="invalid_token"`)
		writeError(w, http.StatusUnauthorized, errUnauthorized)
		return store.Device{}, false
	}
	if err != nil {
		a.internal(w, "device lookup", err)
		return store.Device{}, false
	}
	return dev, true
}

type reportDay struct {
	Date            string          `json:"date"`
	LearningMinutes map[string]*int `json:"learning_minutes"`
	BlockedCount    *int            `json:"blocked_count"`
}

type reportRequest struct {
	Schema *int        `json:"schema"`
	Days   []reportDay `json:"days"`
}

// ValidateReport checks a report against the protocol limits, relative to
// now, and returns the days to store.
func ValidateReport(req reportRequest, now time.Time) ([]store.Day, error) {
	if req.Schema == nil || *req.Schema != SchemaVersion {
		return nil, errors.New("unsupported schema")
	}
	if len(req.Days) < 1 || len(req.Days) > MaxDaysPerReport {
		return nil, errors.New("days must have 1 to 31 entries")
	}
	// Dates are in the browser's time zone, so allow one day either side
	// of the server's UTC date.
	today := time.Date(now.UTC().Year(), now.UTC().Month(), now.UTC().Day(), 0, 0, 0, 0, time.UTC)
	latest := today.AddDate(0, 0, FutureSlackDays)
	earliest := today.AddDate(0, 0, -MaxPastDays-FutureSlackDays)
	seen := map[string]bool{}
	out := make([]store.Day, 0, len(req.Days))
	for _, d := range req.Days {
		t, err := time.Parse(time.DateOnly, d.Date)
		if err != nil || t.Format(time.DateOnly) != d.Date {
			return nil, fmt.Errorf("bad date %q", d.Date)
		}
		if t.After(latest) || t.Before(earliest) {
			return nil, fmt.Errorf("date %s out of range", d.Date)
		}
		if seen[d.Date] {
			return nil, fmt.Errorf("duplicate date %s", d.Date)
		}
		seen[d.Date] = true
		if d.BlockedCount == nil || *d.BlockedCount < 0 || *d.BlockedCount > MaxBlocked {
			return nil, errors.New("bad blocked_count")
		}
		day := store.Day{Date: d.Date, Blocked: *d.BlockedCount, Minutes: make(map[string]int, len(d.LearningMinutes))}
		for subj, m := range d.LearningMinutes {
			if !subjects.Valid(subj) {
				return nil, fmt.Errorf("unknown subject %q", subj)
			}
			if m == nil || *m < 0 || *m > MaxMinutes {
				return nil, fmt.Errorf("bad minutes for %s", subj)
			}
			day.Minutes[subj] = *m
		}
		out = append(out, day)
	}
	return out, nil
}

func (a *API) report(w http.ResponseWriter, r *http.Request) {
	dev, ok := a.authDevice(w, r)
	if !ok {
		return
	}
	if !a.reportLimit.Allow(dev.ID) {
		w.Header().Set("Retry-After", "3600")
		writeError(w, http.StatusTooManyRequests, errRateLimited)
		return
	}
	var req reportRequest
	if err := decode(w, r, &req); err != nil {
		writeError(w, http.StatusBadRequest, errBadRequest)
		return
	}
	days, err := ValidateReport(req, a.Now())
	if err != nil {
		a.Log.Debug("report rejected", "device", dev.ID, "reason", err.Error())
		writeError(w, http.StatusBadRequest, errBadRequest)
		return
	}
	if err := a.Store.ReplaceDays(r.Context(), dev.ID, days, a.Now()); err != nil {
		if errors.Is(err, store.ErrNotFound) { // removed while we were working
			writeError(w, http.StatusUnauthorized, errUnauthorized)
			return
		}
		a.internal(w, "store report", err)
		return
	}
	resp := map[string]int{"accepted_days": len(days)}
	// Repeat the report interval so a changed setting reaches devices that
	// enrolled before it changed.
	if settings, err := a.Store.Settings(r.Context()); err == nil {
		resp["report_interval_hours"] = settings.ReportIntervalHours
	}
	writeJSON(w, http.StatusOK, resp)
}

func (a *API) unenroll(w http.ResponseWriter, r *http.Request) {
	dev, ok := a.authDevice(w, r)
	if !ok {
		return
	}
	if err := a.Store.DeleteDevice(r.Context(), dev.ID); err != nil && !errors.Is(err, store.ErrNotFound) {
		a.internal(w, "unenroll", err)
		return
	}
	a.Log.Info("device unenrolled", "device", dev.ID, "group", dev.GroupID)
	a.audit(r.Context(), "device.unenroll", dev.Nickname)
	w.Header().Set("Cache-Control", "no-store")
	w.WriteHeader(http.StatusNoContent)
}

func (a *API) healthz(w http.ResponseWriter, r *http.Request) {
	ctx, cancel := context.WithTimeout(r.Context(), 2*time.Second)
	defer cancel()
	if err := a.Store.Ping(ctx); err != nil {
		a.Log.Error("health check failed", "err", err)
		writeJSON(w, http.StatusServiceUnavailable, map[string]string{"status": "unavailable"})
		return
	}
	writeJSON(w, http.StatusOK, map[string]string{"status": "ok"})
}

func (a *API) internal(w http.ResponseWriter, what string, err error) {
	a.Log.Error("api error", "op", what, "err", err)
	writeError(w, http.StatusInternalServerError, errInternal)
}
